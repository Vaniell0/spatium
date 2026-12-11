#include "../pair.hpp"

#include <spatium/algebra/calculus.hpp>
#include <spatium/algebra/dual.hpp>
#include <spatium/algebra/vector.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <type_traits>
#include <utility>
#include <vector>

namespace symmetry {
namespace {

using spatium::Vec;

// ── gradient: the exact derivative through Dual against central differences ──
//
// The bound is the central difference's own (spatium::central_difference): the two differences at
// h and h/2 say how far the second may be off, and the rounding of the evaluations is added; Dual's
// derivative is exact to rounding, so the difference's bound is the pair's.
template<class T>
T gradient_test_function(const Vec<T, 3>& x) {
    using std::sin; using std::exp;
    return sin(x[0] * x[1]) + exp(x[2]) * x[0];
}

// the gradient by central differences along each axis, and the norm of the axes' bounds
std::pair<Vec<double, 3>, double> differences(const Vec<double, 3>& x) {
    Vec<double, 3> g{}, b{};
    for (std::size_t k = 0; k < 3; ++k) {
        const double h = 1e-3 * std::max(1.0, std::abs(x[k]));
        const auto d = spatium::central_difference([&](double s) { Vec<double, 3> y = x; y[k] += s; return gradient_test_function(y); }, h);
        g[k] = d.value, b[k] = d.bound;
    }
    return {g, b.norm()};
}

inline Entry gradient_dual_against_differences(std::size_t n = 2000) {
    return {"gradient: Dual against central differences", n, [n] {
        return check<Vec<double, 3>>(
            "gradient: Dual against central differences", Kind::Function, n,
            [](std::size_t i) { return Vec<double, 3>{-2 + 4 * halton(i, 0), -2 + 4 * halton(i, 1), -2 + 4 * halton(i, 2)}; },
            [](const Vec<double, 3>& x) {
                return spatium::gradient([](const Vec<spatium::Dual<double>, 3>& v) { return gradient_test_function(v); }, x);
            },
            [](const Vec<double, 3>& x) { return differences(x).first; },
            [](const Vec<double, 3>& a, const Vec<double, 3>& b) { return (a - b).norm(); },
            [](const Vec<double, 3>& x) { return differences(x).second; });
    }};
}

}  // namespace

const Registrar registered_gradient_dual{"gradient_dual_against_differences", 2000, [](std::size_t n) { return gradient_dual_against_differences(n); }};

}  // namespace symmetry
