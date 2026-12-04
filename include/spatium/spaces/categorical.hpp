#pragma once

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/core/concepts.hpp>
#  include <spatium/core/epsilon.hpp>
#  include <spatium/algebra/vector.hpp>
#  include <spatium/spaces/sphere.hpp>
#  include <cmath>
#endif

SPATIUM_EXPORT namespace spatium {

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
        using std::asin;
        using std::sqrt;
        T s2{};
        for (std::size_t i = 0; i < V; ++i) {
            const T d = sqrt(p[i]) - sqrt(q[i]);
            s2 = s2 + d * d;
        }
        const T half = sqrt(s2) / T{2};
        return T{4} * asin(half < T{1} ? half : T{1});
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
