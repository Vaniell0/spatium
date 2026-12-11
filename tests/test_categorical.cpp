// The Fisher-Rao space of distributions over V outcomes (spaces/categorical.hpp).
//
// Each check sets the space, which is the sphere of radius 2 seen through p -> 2 sqrt(p), against something that does
// not come from the sphere: the Bhattacharyya closed form for the distance, the Fisher information written with
// 1/p, the Kullback-Leibler divergence (half the squared distance near a point), and the space's own exp and log
// against each other.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <spatium/spaces/categorical.hpp>
#include <spatium/spaces/pullback.hpp>
#include <array>
#include <span>
#include <cmath>

using namespace spatium;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::size_t V = 6;
using Space = Categorical<V>;
using P = Space::PointType;

// a point of the open simplex from positive weights
P dist(std::initializer_list<double> w) {
    P p{};
    double s = 0;
    std::size_t i = 0;
    for (double x : w) p[i++] = x, s += x;
    for (std::size_t j = 0; j < V; ++j) p[j] /= s;
    return p;
}
const P p0 = dist({1, 2, 3, 4, 5, 6}), p1 = dist({6, 1, 5, 2, 4, 3}), p2 = dist({3, 3, 1, 1, 8, 2});

double bhattacharyya_distance(const P& p, const P& q) {
    double bc = 0;
    for (std::size_t i = 0; i < V; ++i) bc += std::sqrt(p[i] * q[i]);
    return 2.0 * std::acos(std::min(1.0, bc));
}
double kl(const P& p, const P& q) {
    double s = 0;
    for (std::size_t i = 0; i < V; ++i) s += p[i] * std::log(p[i] / q[i]);
    return s;
}
// a tangent vector at p: dp with sum 0
Space::TangentVector tangent(const P& p, std::initializer_list<double> d) {
    Space::TangentVector v{};
    std::size_t i = 0;
    double mean = 0;
    for (double x : d) {
        v[i] = x * p[i];
        mean += v[i];
        ++i;
    }
    for (std::size_t j = 0; j < V; ++j) v[j] -= mean * p[j];   // sum_j p_j (d_j - mean) = 0
    return v;
}
constexpr double eps = 64 * std::numeric_limits<double>::epsilon();   // a few dozen roundings of a sum of V terms

}  // namespace

TEST_CASE("Categorical: the distance is the Bhattacharyya closed form", "[categorical]") {
    const Space s;
    for (const auto& [a, b] : {std::pair{p0, p1}, std::pair{p1, p2}, std::pair{p0, p2}})
        REQUIRE_THAT(s.distance(a, b), WithinAbs(bhattacharyya_distance(a, b), eps));
    REQUIRE_THAT(s.distance(p0, p0), WithinAbs(0.0, 1e-7));   // acos is flat at 1: a few ulp of the cosine is 1e-8 of the angle
    REQUIRE_THAT(s.distance(p0, p1), WithinAbs(s.distance(p1, p0), eps));
}

TEST_CASE("Categorical: the distance of two near points is read to its own precision", "[categorical]") {
    // d about 1e-7: the cosine form rounds sum sqrt(p q) to 1 and reads a few 1e-8 at best; the chord form is exact to a few ulp, against long double
    const Space s;
    for (double rel : {1e-7, 1e-5, 1e-3}) {
        P q = p0;
        for (std::size_t i = 0; i < V; ++i) q[i] *= 1.0 + rel * (i % 2 ? 1.0 : -1.0);
        double sum = 0;
        for (std::size_t i = 0; i < V; ++i) sum += q[i];
        for (std::size_t i = 0; i < V; ++i) q[i] /= sum;
        long double s2 = 0;
        for (std::size_t i = 0; i < V; ++i) {
            const long double d = std::sqrt(static_cast<long double>(p0[i])) - std::sqrt(static_cast<long double>(q[i]));
            s2 += d * d;
        }
        const long double ref = 4.0L * std::asin(std::sqrt(s2) / 2.0L);
        REQUIRE_THAT(s.distance(p0, q), WithinAbs(static_cast<double>(ref), 1e-14 + 1e-12 * static_cast<double>(ref)));
    }
}

TEST_CASE("Categorical: the triangle inequality", "[categorical]") {
    const Space s;
    REQUIRE(s.distance(p0, p2) <= s.distance(p0, p1) + s.distance(p1, p2) + eps);
}

TEST_CASE("Categorical: the metric is the Fisher information, and the sphere's through the lift", "[categorical]") {
    const Space s;
    const auto a = tangent(p0, {1, -2, 0.5, 1, 0, -1}), b = tangent(p0, {0.3, 1, -1, 2, 1, 0});
    // sum a_i b_i / p_i, and the dot product of the pushed-forward vectors du = dp / sqrt(p) on the sphere
    double fisher = 0, dots = 0;
    for (std::size_t i = 0; i < V; ++i) fisher += a[i] * b[i] / p0[i], dots += (a[i] / std::sqrt(p0[i])) * (b[i] / std::sqrt(p0[i]));
    REQUIRE_THAT(s.metric_at(p0, a, b), WithinAbs(fisher, eps));
    REQUIRE_THAT(s.metric_at(p0, a, b), WithinAbs(dots, 1e-12));
}

TEST_CASE("Categorical: exp and log are inverse, and a geodesic has the metric's speed", "[categorical]") {
    const Space s;
    const P q = s.exp_map(p0, s.log_map(p0, p2), 1.0);
    for (std::size_t i = 0; i < V; ++i) REQUIRE_THAT(q[i], WithinAbs(p2[i], 1e-12));
    // log_p(q) has the length of the distance in the Fisher metric
    const auto v = s.log_map(p0, p1);
    REQUIRE_THAT(std::sqrt(s.metric_at(p0, v, v)), WithinAbs(s.distance(p0, p1), 1e-12));
    // exp stays on the simplex, and d(p, exp_p(t v)) = t |v| for t inside the geodesic
    const auto w = tangent(p0, {1, -2, 0.5, 1, 0, -1});
    const double t = 0.05;
    const P r = s.exp_map(p0, w, t);
    REQUIRE(s.contains(r));
    REQUIRE_THAT(s.distance(p0, r), WithinAbs(t * std::sqrt(s.metric_at(p0, w, w)), 1e-12));
}

TEST_CASE("Categorical: near a point the divergence is half the squared distance", "[categorical]") {
    const Space s;
    const auto v = tangent(p0, {1, -2, 0.5, 1, 0, -1});
    // KL(p || q) = d^2 / 2 + O(d^3): the ratio tends to 1 linearly in d
    double previous = 1;
    for (double t : {1e-1, 1e-2, 1e-3}) {
        const P q = s.exp_map(p0, v, t);
        const double d = s.distance(p0, q), err = std::abs(2.0 * kl(p0, q) / (d * d) - 1.0);
        REQUIRE(err < 2.0 * d);
        REQUIRE(err <= previous);
        previous = err;
    }
}

TEST_CASE("Categorical: contains and project", "[categorical]") {
    const Space s;
    REQUIRE(s.contains(p0));
    P bad = p0;
    bad[2] = 0.0;
    REQUIRE_FALSE(s.contains(bad));
    P loose{};
    for (std::size_t i = 0; i < V; ++i) loose[i] = double(i + 1);
    REQUIRE(s.contains(s.project(loose)));
}

// ── The forms over distributions sized at run time ───────────────
//
// A read-out p = softmax(W h) of V outcomes from d numbers. Its Fisher metric in h in closed form against spatium's own
// pullback of the sphere's metric through h -> 2 sqrt(softmax(W h)), whose partials a Dual computes: two routes that share
// no formula. The cases it must fail are the forms with one term wrong.
namespace {
constexpr std::size_t Vr = 7, Dr = 3;
const std::array<double, Vr * Dr> Wr = {0.3, -1.1, 0.4,  0.9, 0.2, -0.7,  -0.5, 0.8, 0.1,  1.2, -0.3, 0.6,
                                        -0.9, -0.4, 0.5,  0.2, 0.7, -1.0,  0.6, -0.2, 0.3};
const std::array<double, Dr> hr = {0.4, -0.8, 1.3};

template<class S>
Vec<S, Vr> lifted_readout(const Vec<S, Dr>& h) {
    std::array<S, Vr> z{}, p{};
    for (std::size_t i = 0; i < Vr; ++i)
        for (std::size_t k = 0; k < Dr; ++k) z[i] = z[i] + S(Wr[i * Dr + k]) * h[k];
    softmax<S>(std::span<const S>(z), std::span<S>(p));
    Vec<S, Vr> u{};
    using std::sqrt;
    for (std::size_t i = 0; i < Vr; ++i) u[i] = S(2) * sqrt(p[i]);
    return u;
}
}  // namespace

TEST_CASE("Fisher-Rao over spans: the read-out's metric is the sphere's pulled back, and is J^T J", "[categorical][fisher]") {
    std::array<double, Dr * Dr> G{};
    softmax_fisher<double>(Wr, Dr, hr, G);
    const auto pulled = spaces::pullback_metric<Dr, Vr>([](const auto& h) { return lifted_readout(h); });
    const auto g = pulled(Vec<double, Dr>{hr[0], hr[1], hr[2]});
    std::array<double, Vr * Dr> J{};
    softmax_fisher_jacobian<double>(Wr, Dr, hr, J);
    double worst_pull = 0, worst_jtj = 0, gmax = 0;
    for (std::size_t a = 0; a < Dr; ++a)
        for (std::size_t b = 0; b < Dr; ++b) {
            double jtj = 0;
            for (std::size_t i = 0; i < Vr; ++i) jtj += J[i * Dr + a] * J[i * Dr + b];
            gmax = std::max(gmax, std::abs(G[a * Dr + b]));
            worst_pull = std::max(worst_pull, std::abs(G[a * Dr + b] - g(a, b)));
            worst_jtj = std::max(worst_jtj, std::abs(G[a * Dr + b] - jtj));
            CHECK(G[a * Dr + b] == G[b * Dr + a]);
        }
    CHECK(worst_pull < 1e-14 * gmax);
    CHECK(worst_jtj < 1e-14 * gmax);
    // the case it must fail: G without -p p^T is another matrix
    std::array<double, Vr> z{}, p{};
    for (std::size_t i = 0; i < Vr; ++i)
        for (std::size_t k = 0; k < Dr; ++k) z[i] += Wr[i * Dr + k] * hr[k];
    softmax<double>(z, p);
    double off = 0;
    for (std::size_t a = 0; a < Dr; ++a)
        for (std::size_t b = 0; b < Dr; ++b) {
            double wrong = 0;
            for (std::size_t i = 0; i < Vr; ++i) wrong += p[i] * Wr[i * Dr + a] * Wr[i * Dr + b];
            off = std::max(off, std::abs(wrong - g(a, b)));
        }
    CHECK(off > 1e3 * worst_pull);
}

TEST_CASE("Fisher-Rao over spans: H^2 = 1 - BC, the chord is the space's distance, and an enclosure holds it", "[categorical][fisher]") {
    const std::span<const double> a(p0.data), b(p1.data);
    CHECK_THAT(hellinger2(a, b), WithinAbs(1.0 - bhattacharyya(a, b), eps));
    CHECK(fisher_rao_distance(a, b) == Space{}.distance(p0, p1));
    CHECK_THAT(fisher_rao_distance(a, b), WithinAbs(bhattacharyya_distance(p0, p1), 1e-12));
    // the case it must fail: the Hellinger form on p instead of sqrt p
    double wrong = 0;
    for (std::size_t i = 0; i < V; ++i) wrong += (p0[i] - p1[i]) * (p0[i] - p1[i]) / 2;
    CHECK(std::abs(wrong - hellinger2(a, b)) > 1e-3);
    // distributions known only to a relative 1e-9 each: the enclosure holds the distance and is about that wide
    using I = Interval<double>;
    std::array<I, V> pi, qi;
    for (std::size_t i = 0; i < V; ++i) pi[i] = I(p0[i] * (1 - 1e-9), p0[i] * (1 + 1e-9)), qi[i] = I(p1[i] * (1 - 1e-9), p1[i] * (1 + 1e-9));
    const I e = fisher_rao_enclosure<double>(pi, qi);
    const double d = fisher_rao_distance(a, b);
    CHECK((e.lo <= d && d <= e.hi));
    CHECK(e.width() < 1e-7);
    // and the same function over Interval scalars encloses it too, by plain interval arithmetic
    const I direct = fisher_rao_distance<I>(pi, qi);
    CHECK((direct.lo <= d && d <= direct.hi));
}
