#pragma once

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/algebra/concepts.hpp>
#  include <spatium/algebra/dual.hpp>
#  include <spatium/algebra/linear_solve.hpp>
#  include <spatium/algebra/matrix.hpp>
#  include <spatium/algebra/vector.hpp>
#  include <spatium/core/access.hpp>
#  include <spatium/core/concepts.hpp>
#  include <spatium/core/epsilon.hpp>
#  include <cmath>
#  include <cstddef>
#  include <limits>
#  include <vector>
#endif

SPATIUM_EXPORT namespace spatium {
inline namespace algebra {

// An object described as a function, not a hand-derived formula: any plain
// callable F: Domain -> Codomain (lambda, function pointer, functor) — no
// wrapper type required. gradient()/integrate() below work on anything
// matching this shape directly.
template<typename F, typename Domain, typename Codomain>
concept Function = requires(F f, Domain x) {
    { f(x) } -> std::convertible_to<Codomain>;
};

// Gradient of a scalar field f: Vec<T,N> -> T at point p, via forward-mode AD:
// one Dual-seeded evaluation of f per axis (N evaluations for N dimensions).
// f must be generic over its scalar type (e.g. a templated lambda) so it can
// be called with Vec<Dual<T>,N> here and with Vec<T,N> anywhere else — the
// same f serves both plain evaluation and differentiation, unchanged.
// Typical use: surface normal of an implicit surface F(p) = 0 is
// gradient(F, p).normalized().
template<Scalar T, std::size_t N, typename F>
    requires Function<F, Vec<Dual<T>, N>, Dual<T>>
Vec<T, N> gradient(F&& f, const Vec<T, N>& p) {
    Vec<T, N> g{};
    for (std::size_t i = 0; i < N; ++i) {
        Vec<Dual<T>, N> dp;
        for (std::size_t j = 0; j < N; ++j)
            dp[j] = (j == i) ? Dual<T>::variable(p[j]) : Dual<T>::constant(p[j]);
        g[i] = f(dp).deriv;
    }
    return g;
}

// The derivative at 0 of g, a function of one number, by central differences, with the bound the
// differences carry themselves: D(s) = (g(s) - g(-s)) / 2s at h and at h/2, the second the estimate.
// Its truncation is a third of D(h) - D(h/2) where the error goes as h^2 (Richardson); the bound
// takes 4/3 of that difference, plus the rounding of two evaluations, 8 eps (|g(0)| + 1) / h. A
// smooth g gets a tight bound and a noisy one a loose one, stated, in place of a tolerance typed in.
// For a gradient along a direction d at x: g(s) = f(x + s d).
template<Scalar T> struct Difference {
    T value, bound;
};

template<Scalar T, typename G>
Difference<T> central_difference(G&& g, T h) {
    using std::abs;
    auto d = [&](T s) { return (g(s) - g(-s)) / (T{2} * s); };
    const T d1 = d(h), d2 = d(h / T{2});
    return {d2, T{4} / T{3} * abs(d1 - d2) + T{8} * std::numeric_limits<T>::epsilon() * (abs(g(T{0})) + T{1}) / h};
}

namespace calculus_detail {

// One Simpson panel over [a,b] given f at the two endpoints and the midpoint.
template<Scalar T>
constexpr T simpson_panel(T a, T b, T fa, T fm, T fb) {
    return (b - a) / T{6} * (fa + T{4} * fm + fb);
}

// What the recursion accumulates besides the value.
template<Scalar T>
struct SimpsonState {
    T error{0};             // sum of the panels' |left + right - whole| / 15
    T first{0};             // the estimate of the whole interval, level 0
    T second{0};            // the sum of the estimates of its two halves, level 1
    long evaluations = 0;
    bool finite = true;     // false at the first value that is NaN or infinite
    bool capped = false;    // a panel was accepted only because the depth ran out
};

// A value the rule can use. Read through the primal: a Dual's derivative has
// no magnitude, and every comparison with NaN is false, which is how a NaN
// used to walk the recursion to its depth limit instead of stopping.
template<Scalar T>
bool usable(const T& x) { return std::isfinite(primal_double(x)); }

// Adaptive refinement: recurse into a half only if its Simpson estimate
// doesn't already agree with the whole-panel estimate to within eps.
// `depth` bounds recursion so a pathological f can't spin forever.
template<Scalar T, typename F>
T adaptive_simpson(F& f, T a, T b, T fa, T fm, T fb, T whole, T eps, int depth,
                   SimpsonState<T>& st, int level = 0) {
    if (!st.finite) return T{0};
    T m = (a + b) / T{2};
    T lm = (a + m) / T{2};
    T rm = (m + b) / T{2};
    T flm = f(lm);
    T frm = f(rm);
    st.evaluations += 2;
    if (!usable(flm) || !usable(frm)) { st.finite = false; return T{0}; }
    T left = simpson_panel(a, m, fa, flm, fm);
    T right = simpson_panel(m, b, fm, frm, fb);

    using std::abs;
    const T diff = abs(T(left + right - whole));
    if (level == 0) st.first = diff / T{15};
    if (level == 1) st.second = st.second + diff / T{15};
    // The whole interval is never accepted on its first look: five samples are
    // no evidence of convergence, and the second level is what the rate of
    // convergence is read from.
    if (depth <= 0 || (level >= 1 && diff <= T{15} * eps)) {
        if (diff > T{15} * eps) st.capped = true;
        st.error = st.error + diff / T{15};
        return left + right + (left + right - whole) / T{15};
    }

    return adaptive_simpson(f, a, m, fa, flm, fm, left, eps / T{2}, depth - 1, st, level + 1)
         + adaptive_simpson(f, m, b, fm, frm, fb, right, eps / T{2}, depth - 1, st, level + 1);
}

} // namespace calculus_detail

// What a rule can say about its own answer. `converged` as one bool joined
// three cases that must not be: converged with a small estimate (good),
// "converged" with a small estimate that the rule has reason to doubt
// (dangerous, and it looks exactly like the first), and not converged with
// an estimate that says so (honestly bad).
//
//   Converged    every panel met its tolerance, and the estimate fell between
//                the first two levels at the rate a smooth integrand's does
//   Suspicious   every panel met its tolerance, but the estimate did not fall
//                as it should -- under-sampling or an oscillation the first
//                levels cannot resolve (sin(20x) at eps = 1e-6): the value is
//                a number the rule cannot vouch for. It is not a detector of
//                every small-and-wrong estimate: x^0.7 at a loose tolerance
//                passes as Converged with a true error several times its
//                estimate, which only a second witness sees
//   DepthCapped  panels were accepted only because the depth ran out; the
//                estimate is large and says so
//   Failed       a bound or a value was NaN or infinite; the value is NaN
//   Divergent    the integral does not exist, and the series of the
//                integrand at an end proves it (`integrate(f, checked(domain))`, the
//                p-test: f ~ d^p at distance d from a finite end diverges for
//                p <= -1, and f ~ x^-p at infinity for p <= 1); no number is
//                computed, the value is NaN
//
// Two rules that agree and are both under-sampling are still both wrong; no
// status of one rule can see that. It takes a third witness that samples
// differently (tanh-sinh, or intervals on a partition), and a disagreement
// among witnesses is the signal.
enum class IntegralStatus { Converged, Suspicious, DepthCapped, Failed, Divergent };

// The answer of a quadrature: the value, and what the rule knows about it.
//
// `error_estimate` is the rule's own estimate of |value - integral|, the sum
// over accepted panels of |two halves - whole| / 15 -- an estimate, not a
// bound: nothing here proves it, and a pathological integrand can fool it.
// A proven bound is `Certified<T>`'s (interval arithmetic); an answer that
// carries neither is a number with no region where it is true. `status` says
// which of the cases above this is; a bound of the interval or a value of f
// that is NaN or infinite gives NaN at once, not after the recursion has
// spent its depth. `evaluations` is the second half of the answer: an
// estimate means little without what it cost.
template<Scalar T>
struct IntegralResult {
    T value{};
    T error_estimate{};
    long evaluations = 0;
    IntegralStatus status = IntegralStatus::Failed;

    // Converged, and nothing in how it converged gives a reason to look twice.
    constexpr bool trusted() const { return status == IntegralStatus::Converged; }
};

// Definite integral of f: T -> T over [a,b] via adaptive Simpson's rule, with
// the rule's error estimate and its cost.
// Scoped to 1-D on purpose — region-aware integration over Spatium's own
// geometry (Box/Sphere/Polygon volumes, intersection overlap) is a separate,
// bigger next step, not folded in here.
template<Scalar T, typename F>
    requires Function<F, T, T>
IntegralResult<T> integrate_with_error(F&& f, T a, T b, T eps = epsilon<T>() * T{1000}) {
    const T nan = T(std::numeric_limits<double>::quiet_NaN());
    // Endpoints must be finite: the rule samples them, and an interval with an
    // infinite end is a different problem (a change of variable), not this one.
    if (!calculus_detail::usable(a) || !calculus_detail::usable(b))
        return {nan, nan, 0, IntegralStatus::Failed};
    calculus_detail::SimpsonState<T> st;
    T fa = f(a);
    T fb = f(b);
    T fm = f((a + b) / T{2});
    st.evaluations = 3;
    if (!calculus_detail::usable(fa) || !calculus_detail::usable(fb) || !calculus_detail::usable(fm))
        return {nan, nan, st.evaluations, IntegralStatus::Failed};
    T whole = calculus_detail::simpson_panel(a, b, fa, fm, fb);
    const T value = calculus_detail::adaptive_simpson(f, a, b, fa, fm, fb, whole, eps, 20, st);
    if (!st.finite) return {nan, nan, st.evaluations, IntegralStatus::Failed};
    if (st.capped) return {value, st.error, st.evaluations, IntegralStatus::DepthCapped};
    // The estimate of a smooth integrand falls about eight-fold from the whole
    // interval to the sum over its halves (two panels, each sixteen times
    // smaller). Less than a three-fold fall, above the noise, is not smooth.
    const T noise = T{15} * eps;
    const bool rate_ok = st.first <= noise || st.second * T{3} <= st.first;
    return {value, st.error, st.evaluations,
            rate_ok ? IntegralStatus::Converged : IntegralStatus::Suspicious};
}

// The value alone, for a caller that wants no more.
template<Scalar T, typename F>
    requires Function<F, T, T>
T integrate(F&& f, T a, T b, T eps = epsilon<T>() * T{1000}) {
    return integrate_with_error(f, a, b, eps).value;
}

// Calibration, not a trained model: minimizes a scalar loss f: Vec<T,N> -> T
// from an initial guess theta0, via gradient descent with Armijo
// backtracking line search. f must be generic over its scalar type — same
// requirement as gradient() — so it can be evaluated both with Vec<T,N>
// (line search) and Vec<Dual<T>,N> (gradient, via the function above).
//
// Re-solves from scratch on every call, no learning or generalization
// across cases — e.g. fitting a contact solver's (compliance, friction,
// damping) to eliminate penetration in one specific scene. "The model"
// (RL/search-trained) only ever covers which op/family to calibrate here,
// not this fit.
template<Scalar T, std::size_t N, typename F>
    requires Function<F, Vec<Dual<T>, N>, Dual<T>> && Function<F, Vec<T, N>, T>
Vec<T, N> minimize(F&& f, Vec<T, N> theta,
                    T grad_tol = epsilon<T>() * T{1000}, int max_iters = 200) {
    using std::sqrt;
    const T armijo_c = T{1} / T{10000};

    for (int iter = 0; iter < max_iters; ++iter) {
        Vec<T, N> g = gradient(f, theta);
        T g2 = g.dot(g);
        if (sqrt(g2) < grad_tol) break;

        T f0 = f(theta);
        T step = T{1};
        for (int ls = 0; ls < 50; ++ls) {
            Vec<T, N> candidate = theta - g * step;
            if (f(candidate) <= f0 - armijo_c * step * g2) {
                theta = candidate;
                break;
            }
            step = step / T{2};
        }
    }
    return theta;
}

// ── Riemannian optimization ─────────────────────────────────────

// gradient() above returns the ordinary coordinate gradient of f in the
// ambient basis: components d f / d p_i, i.e. a covector, not yet a vector
// in the space's own ambient bilinear form. raise_gradient() converts it
// into the g satisfying metric_at(p, g, e_i) == d f / d p_i for every
// ambient basis vector e_i -- index-raising with the inverse of that form.
// For a Euclidean ambient metric (Euclidean, Sphere) this is the identity;
// for a Minkowski one (Hyperbolic) it isn't -- same reason
// physics/relativity/geodesic.hpp inverts g_{mu nu} via the general
// invert() rather than assuming a diagonal Euclidean shortcut, and needed
// for the same reason here: skipping it silently returns a vector that
// only happens to be right when the ambient metric is Euclidean.
template<typename S>
    requires RiemannianManifold<S>
typename S::TangentVector raise_gradient(const S& space, const typename S::PointType& p,
                                         const typename S::TangentVector& ambient_grad) {
    using T = typename S::ScalarType;
    constexpr auto M = S::PointType::size;

    Matrix<T, M, M> B{};
    for (std::size_t i = 0; i < M; ++i) {
        typename S::TangentVector ei{};
        ei[i] = T{1};
        for (std::size_t j = 0; j < M; ++j) {
            typename S::TangentVector ej{};
            ej[j] = T{1};
            B(i, j) = space.metric_at(p, ei, ej);
        }
    }
    auto inv = invert(B);
    Matrix<T, M, M> Binv = inv ? *inv : Matrix<T, M, M>{};
    return Binv * ambient_grad;
}

// Projects an ambient-space vector v at point p onto the tangent space of
// any Surface (HasNormal) + RiemannianManifold, via the space's own
// metric_at() rather than an assumed-orthonormal Euclidean normal:
//   v_tan = v - n * <n,v> / <n,n>,  n = space.normal(p)
// This is what makes it correct unchanged for both a Euclidean-metric
// space like Sphere and a Minkowski-metric one like Hyperbolic.
template<typename S>
    requires RiemannianManifold<S> && HasNormal<S>
typename S::TangentVector project_tangent(const S& space,
                                          const typename S::PointType& p,
                                          const typename S::TangentVector& v) {
    auto n = space.normal(p);
    auto denom = space.metric_at(p, n, n);
    return v - n * (space.metric_at(p, n, v) / denom);
}

// Riemannian gradient descent: minimizes a scalar field f defined over a
// manifold's coordinates (its ambient embedding, or its own), via retraction (exp_map) instead of a flat
// update -- every iterate lands exactly back on the manifold rather than
// drifting off and needing a separate projection step. Reuses the same
// Dual<T>-seeded gradient() as minimize() above; raise_gradient() +
// project_tangent() convert its ambient covector into the actual
// Riemannian gradient before retracting along the manifold.
template<typename S, typename F>
    requires RiemannianManifold<S>
          && Function<F, Vec<Dual<typename S::ScalarType>, S::PointType::size>, Dual<typename S::ScalarType>>
          && Function<F, typename S::PointType, typename S::ScalarType>
typename S::PointType riemannian_minimize(const S& space, F&& f, typename S::PointType theta,
                                          typename S::ScalarType grad_tol
                                              = epsilon<typename S::ScalarType>() * typename S::ScalarType{1000},
                                          int max_iters = 200) {
    using T = typename S::ScalarType;
    using std::sqrt; using std::abs;
    const T armijo_c = T{1} / T{10000};

    for (int iter = 0; iter < max_iters; ++iter) {
        typename S::TangentVector g = raise_gradient(space, theta, gradient(f, theta));
        // A hypersurface of an ambient space (a Surface: Sphere, Hyperbolic) has a normal, and
        // the raised gradient must lose its normal part. A space whose points are coordinates
        // of the manifold itself (the kappa family, a chart) has none, and nothing to lose:
        // the raised gradient is already tangent.
        if constexpr (HasNormal<S>) g = project_tangent(space, theta, g);
        T g2 = abs(space.metric_at(theta, g, g));
        if (sqrt(g2) < grad_tol) break;

        T f0 = f(theta);
        T step = T{1};
        for (int ls = 0; ls < 50; ++ls) {
            auto candidate = space.exp_map(theta, g, -step);
            if (f(candidate) <= f0 - armijo_c * step * g2) {
                theta = candidate;
                break;
            }
            step = step / T{2};
        }
    }
    return theta;
}

// ── Riemannian statistics ───────────────────────────────────────

// Fréchet/Karcher mean: the point minimizing the sum of squared geodesic
// distances to a set of samples. Not built on riemannian_minimize() above
// -- that machinery needs the objective itself to be scalar-type-generic
// (evaluable at both T and Dual<T>), which a call into `space`'s own
// distance()/log_map() (locked to one fixed T) isn't. Instead this uses
// the standard closed-form fact that grad_p distance(p,q)^2 = -2 log_map(p,q)
// on any Riemannian manifold, giving a direct fixed-point iteration with
// no autodiff needed: average the tangent vectors pointing at every
// sample, retract, repeat until that average is ~zero. Same mechanism as
// spaces/spd.hpp's frechet_mean_affine_invariant(), generalized here to
// any RiemannianManifold (Sphere, Hyperbolic, ShapeSurface-wrapped
// shapes, ...) instead of being reimplemented per space.
//
// Asks only for the Riemannian basis (exp, log, metric) through the
// customization points in core/access.hpp, not for the member-based
// RiemannianManifold -- which would also demand distance() and contains(),
// neither of which this uses. So a space modelled by ADL functions alone
// gets a mean too.
template<typename S>
    requires spaces::Riemannian<S>
spaces::point_t<S> frechet_mean(
        const S& space,
        const std::vector<spaces::point_t<S>>& points,
        spaces::point_t<S> initial_guess,
        spaces::scalar_t<S> tol
            = epsilon<spaces::scalar_t<S>>() * spaces::scalar_t<S>{1000},
        int max_iters = 100) {
    using T = spaces::scalar_t<S>;
    using Tangent = spaces::tangent_t<S>;
    using std::sqrt; using std::abs;

    auto mean = initial_guess;
    T inv_n = T{1} / static_cast<T>(points.size());

    // The variance F(m) = mean of d(m, p_i)^2, whose descent the iteration is:
    // -avg is half its gradient. A step of 1 is exact in a flat space and
    // right near the mean of a positively curved one, but where curvature is
    // negative it overshoots as soon as d coth d passes 2 -- a spread of about
    // 1.5 -- and the iteration ran off to NaN (found by the dimension axis of
    // the connectivity matrix, at H^8, where random tangents are longer). So
    // the step is taken whole and halved until F falls by a fraction of what
    // the gradient promises; near the solution that is the first try.
    const auto variance = [&](const spaces::point_t<S>& m) {
        T acc{0};
        for (const auto& p : points) {
            const T d = spaces::distance(space, m, p);
            acc += d * d;
        }
        return acc * inv_n;
    };

    for (int iter = 0; iter < max_iters; ++iter) {
        Tangent avg{};
        for (const auto& p : points)
            avg = Tangent{avg + spaces::log_map(space, mean, p)};
        avg = Tangent{avg * inv_n};

        T avg_norm2 = abs(spaces::metric(space, mean, avg, avg));
        if (sqrt(avg_norm2) < tol) break;

        const T f0 = variance(mean);
        // Rounding of F itself: near the solution the promised decrease is
        // below it, and without the slack every step would be refused.
        const T slack = T(8 * machine_epsilon<T>()) * (f0 + T{1});
        T step{1};
        auto next = spaces::exp_map(space, mean, avg, step);
        for (int back = 0; back < 30; ++back) {
            // Armijo: F(next) <= F(mean) - c * step * 2 |avg|^2 (+ rounding).
            // A NaN fails the comparison and is backed away from.
            if (variance(next) <= f0 - T{1e-4} * T{2} * step * avg_norm2 + slack) break;
            step = step * T{0.5};
            next = spaces::exp_map(space, mean, avg, step);
        }
        mean = next;
    }
    return mean;
}

// Convenience overload: starts the iteration from the first sample instead
// of requiring an explicit initial guess.
template<typename S>
    requires spaces::Riemannian<S>
spaces::point_t<S> frechet_mean(
        const S& space,
        const std::vector<spaces::point_t<S>>& points,
        spaces::scalar_t<S> tol
            = epsilon<spaces::scalar_t<S>>() * spaces::scalar_t<S>{1000},
        int max_iters = 100) {
    return frechet_mean(space, points, points.front(), tol, max_iters);
}

} // namespace algebra
} // namespace spatium
