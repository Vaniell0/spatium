#pragma once

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/core/concepts.hpp>
#  include <spatium/core/epsilon.hpp>
#  include <spatium/algebra/vector.hpp>
#  include <spatium/core/interval.hpp>
#  include <spatium/spaces/sphere.hpp>
#  include <cmath>
#  include <cstddef>
#  include <span>
#  include <type_traits>
#  include <vector>
#endif

SPATIUM_EXPORT namespace spatium {

// ── The same geometry for distributions sized at run time ─────────
//
// A model's read-out has as many outcomes as its vocabulary, known when its weights are read, so the closed forms are
// also written over spans of any scalar: a double for the number, an Interval for its enclosure, a Dual for its exact
// derivative. `Categorical<V>` below reads its distance from them.

// sum_i sqrt(p_i q_i), the Bhattacharyya coefficient
template<Scalar T>
T bhattacharyya(std::span<const T> p, std::span<const T> q) {
    using std::sqrt;
    T s{};
    for (std::size_t i = 0; i < p.size(); ++i) s = s + sqrt(p[i]) * sqrt(q[i]);
    return s;
}

// the squared Hellinger distance 1 - BC, as (1/2) ||sqrt p - sqrt q||^2, which does not cancel where 1 - BC does
template<Scalar T>
T hellinger2(std::span<const T> p, std::span<const T> q) {
    using std::sqrt;
    T s{};
    for (std::size_t i = 0; i < p.size(); ++i) {
        const T d = sqrt(p[i]) - sqrt(q[i]);
        s = s + d * d;
    }
    return s / T{2};
}

// 4 asin(||sqrt p - sqrt q|| / 2), the chord form of 2 acos(sum sqrt(p_i q_i)): the two are equal, but acos of a coefficient
// rounded to 1 reads no distance below about 3e-8 (its error is eps / sin(d / 2)), where the chord's is a few eps whatever d
// is -- the cases are two near-uniform distributions and two consecutive states of a loop
template<Scalar T>
T fisher_rao_distance(std::span<const T> p, std::span<const T> q) {
    using std::asin;
    using std::sqrt;
    const T half = sqrt(T{2} * hellinger2(p, q)) / T{2};
    return T{4} * asin(half < T{1} ? half : T{1});
}

// p = softmax(z) into `p`; shifted by the largest score where the scalar is a plain number (an enclosure or a dual number
// takes the unshifted form, the same function, and its scores are the caller's to keep from overflow)
template<Scalar T>
void softmax(std::span<const T> z, std::span<T> p) {
    using std::exp;
    T shift{};
    if constexpr (std::is_floating_point_v<T>) {
        shift = z[0];
        for (const T& x : z) shift = x < shift ? shift : x;
    }
    T s{};
    for (std::size_t i = 0; i < z.size(); ++i) p[i] = exp(z[i] - shift), s = s + p[i];
    for (auto& x : p) x = x / s;
}

// The Fisher metric pulled back through h -> softmax(W h), W of V rows and d columns, row-major:
//   G = W^T (diag p - p p^T) W     (d x d into `G`, row-major)
// since dp/dz = diag p - p p^T and sum_i dp_i^2 / p_i = dz^T (diag p - p p^T) dz. O(V d^2), no V x V object.
template<Scalar T>
void softmax_fisher(std::span<const T> W, std::size_t d, std::span<const T> h, std::span<T> G) {
    const std::size_t V = W.size() / d;
    std::vector<T> z(V), p(V), m(d);
    for (std::size_t i = 0; i < V; ++i) {
        T s{};
        for (std::size_t k = 0; k < d; ++k) s = s + W[i * d + k] * h[k];
        z[i] = s;
    }
    softmax<T>(z, p);
    for (std::size_t k = 0; k < d; ++k) {
        T s{};
        for (std::size_t i = 0; i < V; ++i) s = s + p[i] * W[i * d + k];
        m[k] = s;
    }
    for (std::size_t a = 0; a < d; ++a)
        for (std::size_t b = 0; b < d; ++b) {
            T s{};
            for (std::size_t i = 0; i < V; ++i) s = s + p[i] * W[i * d + a] * W[i * d + b];
            G[a * d + b] = s - m[a] * m[b];
        }
}

// The Jacobian of u = 2 sqrt(p) in h, J = diag(1 / sqrt p) (diag p - p p^T) W (V x d into `J`, row-major): its Gram matrix
// J^T J is G, the certificate that the Fisher metric is the Euclidean one in u.
template<Scalar T>
void softmax_fisher_jacobian(std::span<const T> W, std::size_t d, std::span<const T> h, std::span<T> J) {
    using std::sqrt;
    const std::size_t V = W.size() / d;
    std::vector<T> z(V), p(V), m(d);
    for (std::size_t i = 0; i < V; ++i) {
        T s{};
        for (std::size_t k = 0; k < d; ++k) s = s + W[i * d + k] * h[k];
        z[i] = s;
    }
    softmax<T>(z, p);
    for (std::size_t k = 0; k < d; ++k) {
        T s{};
        for (std::size_t i = 0; i < V; ++i) s = s + p[i] * W[i * d + k];
        m[k] = s;
    }
    for (std::size_t i = 0; i < V; ++i)
        for (std::size_t k = 0; k < d; ++k) J[i * d + k] = p[i] * (W[i * d + k] - m[k]) / sqrt(p[i]);
}

// The distance between two distributions known only as enclosures (an Interval each probability, as a softmax of boxed
// scores gives): the chord form with the sum of squares taken per component, a difference whose interval holds 0 adding
// nothing to the lower end, and the sum's own rounding, gamma_n of its length, on both ends; the square root and the arcsine
// of the ends are the interval's own.
template<Scalar T>
Interval<T> fisher_rao_enclosure(std::span<const Interval<T>> p, std::span<const Interval<T>> q) {
    using std::sqrt;
    using std::asin;
    T lo2{}, hi2{};
    for (std::size_t i = 0; i < p.size(); ++i) {
        const Interval<T> d = sqrt(q[i]) - sqrt(p[i]);
        const T a = d.lo * d.lo, b = d.hi * d.hi;
        lo2 = lo2 + (d.lo <= T{0} && d.hi >= T{0} ? T{0} : (a < b ? a : b));
        hi2 = hi2 + (a < b ? b : a);
    }
    const T u = std::numeric_limits<T>::epsilon() / T{2}, n = T(p.size()), g = n * u / (T{1} - n * u);
    const Interval<T> s2(interval_detail::down(lo2 * (T{1} - g)), interval_detail::up(hi2 * (T{1} + g)));
    const Interval<T> half = sqrt(s2) / Interval<T>(T{2});
    return Interval<T>(T{4}) * asin(Interval<T>(half.lo, half.hi < T{1} ? half.hi : T{1}));
}

// The distributions over V outcomes with the Fisher-Rao metric.
//
// A point is a probability vector p (every p_i > 0, sum 1); a tangent vector is a change dp of it (sum 0). The Fisher
// information metric is g_p(a, b) = sum_i a_i b_i / p_i, and under u = 2 sqrt(p) it is the Euclidean metric of the
// sphere of radius 2: du = dp / sqrt(p), so |du|^2 = sum dp^2 / p. The open simplex is the positive orthant of that
// sphere, and every geometric question is the sphere's, asked through the map:
//
//   distance(p, q) = 2 arccos( sum_i sqrt(p_i q_i) )        (twice the Bhattacharyya angle)
//   exp_p(t dp)    = the sphere's exp at u in the direction dp / sqrt(p), squared back
//   log_p(q)       = the sphere's log, times sqrt(p)
//
// so nothing here is a second implementation of a geodesic: Sphere<V - 1> with radius 2 does it. exp_map follows the
// geodesic while it stays inside the orthant; past the boundary (a probability reaching 0) squaring folds it back onto
// the simplex, which is a point of it but no longer the geodesic's.
//
// The metric of a model's parameters is this one pulled back through the map h -> softmax(W h) (spaces/pullback.hpp).
template<std::size_t V, Scalar T = double>
struct Categorical {
    static_assert(V >= 2, "a distribution over fewer than two outcomes has no geometry");

    using ScalarType    = T;
    using PointType     = Vec<T, V>;
    using TangentVector = Vec<T, V>;

    static constexpr std::size_t dimension = V - 1;
    static constexpr bool is_complete = false;   // the boundary of the simplex is at finite distance and not in the space

    Sphere<V - 1, T> sphere{T{2}};

    // u = 2 sqrt(p) and back
    static PointType lift(const PointType& p) {
        using std::sqrt;
        PointType u{};
        for (std::size_t i = 0; i < V; ++i) u[i] = T{2} * sqrt(p[i]);
        return u;
    }
    static PointType lower(const PointType& u) {
        PointType p{};
        for (std::size_t i = 0; i < V; ++i) p[i] = u[i] * u[i] / T{4};
        return p;
    }

    bool contains(const PointType& p) const {
        using std::abs;
        T sum{};
        for (std::size_t i = 0; i < V; ++i) {
            if (!(p[i] > T{0})) return false;
            sum = sum + p[i];
        }
        return abs(sum - T{1}) < epsilon<T>() * T(V);
    }

    // 4 asin(||sqrt p - sqrt q|| / 2), the chord form of 2 acos(sum sqrt(p_i q_i)): the two are equal, but acos of a coefficient rounded to 1 reads no distance below
    // about 3e-8 (its error is eps / sin(d / 2)), where the chord's is a few eps whatever d is -- the cases are two near-uniform distributions and two consecutive states of a loop
    ScalarType distance(const PointType& p, const PointType& q) const {
        return fisher_rao_distance<T>(std::span<const T>(p.data), std::span<const T>(q.data));
    }

    PointType exp_map(const PointType& p, const TangentVector& dp, ScalarType t) const {
        using std::sqrt;
        TangentVector du{};
        for (std::size_t i = 0; i < V; ++i) du[i] = dp[i] / sqrt(p[i]);
        return lower(sphere.exp_map(lift(p), du, t));
    }

    TangentVector log_map(const PointType& p, const PointType& q) const {
        using std::sqrt;
        const TangentVector du = sphere.log_map(lift(p), lift(q));
        TangentVector dp{};
        for (std::size_t i = 0; i < V; ++i) dp[i] = du[i] * sqrt(p[i]);
        return dp;
    }

    // the Fisher information metric at p
    ScalarType metric_at(const PointType& p, const TangentVector& a, const TangentVector& b) const {
        T sum{};
        for (std::size_t i = 0; i < V; ++i) sum = sum + a[i] * b[i] / p[i];
        return sum;
    }

    // the nearest point of the simplex by the cheapest route: the absolute values, normalised
    PointType project(const PointType& p) const {
        using std::abs;
        PointType q{};
        T sum{};
        for (std::size_t i = 0; i < V; ++i) q[i] = abs(p[i]), sum = sum + q[i];
        return q * (T{1} / sum);
    }
};

static_assert(RiemannianManifold<Categorical<3>>);
static_assert(MetricSpace<Categorical<258>>);

} // namespace spatium
