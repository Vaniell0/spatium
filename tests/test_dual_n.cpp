// N derivatives in one pass (algebra/dual_n.hpp) against N passes of Dual: the Jacobian of a dense layer with its
// nonlinearities -- f(x) = x - rho tanh(A x + b) + (log(1 + z^2) + sqrt(1 + z^2)) / 100 -- over double, where the two
// agree to the rounding of a pass, and over Interval, where each column of one is an enclosure meeting the other's of
// near the same width; each elementary function's rule against Dual's; a constant runs no tangent loop; and the
// lowered field's interpreter run in DualN, which is how Krawczyk's step reads a system's Jacobian in one pass. The
// case it must fail: a pass seeded in the wrong lane moves the column it reports.

#include <spatium/algebra/dual.hpp>
#include <spatium/algebra/dual_n.hpp>
#include <spatium/algebra/roots.hpp>
#include <spatium/core/interval.hpp>
#include <spatium/io/field_pod.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace spatium;
using I = Interval<double>;

namespace {

constexpr std::size_t n = 20, L = 8;

struct Layer {
    std::vector<double> A, b, x0;
    Layer() : A(n * n), b(n), x0(n) {
        std::mt19937_64 rng(5);
        std::normal_distribution<double> g(0, 1);
        for (auto& a : A) a = g(rng) / (std::sqrt(double(n)) * 1.5);
        for (auto& v : b) v = 0.5 * g(rng);
        for (auto& v : x0) v = 0.3 * g(rng);
    }
    template<class S> std::vector<S> operator()(const std::vector<S>& x) const {
        using std::log, std::sqrt, std::tanh;
        std::vector<S> y(n);
        for (std::size_t i = 0; i < n; ++i) {
            S z(b[i]);
            for (std::size_t j = 0; j < n; ++j) z = z + x[j] * A[i * n + j];
            y[i] = x[i] - 0.5 * tanh(z) + (log(1.0 + z * z) + sqrt(1.0 + z * z)) / 100.0;
        }
        return y;
    }
};

// the Jacobian by n passes of Dual<S> and by ceil(n / L) of DualN<S, L>, seeded at x (S of each input)
template<class S>
std::pair<std::vector<S>, std::vector<S>> jacobians(const Layer& f, const std::vector<S>& x, std::size_t shift = 0) {
    std::vector<S> one(n * n), many(n * n);
    for (std::size_t c = 0; c < n; ++c) {
        std::vector<Dual<S>> xd(n);
        for (std::size_t j = 0; j < n; ++j) xd[j] = j == c ? Dual<S>::variable(x[j]) : Dual<S>(x[j]);
        const auto y = f(xd);
        for (std::size_t i = 0; i < n; ++i) one[i * n + c] = y[i].deriv;
    }
    using DN = DualN<S, L>;
    for (std::size_t c0 = 0; c0 < n; c0 += L) {
        std::vector<DN> xd(n);
        for (std::size_t j = 0; j < n; ++j) xd[j] = j >= c0 && j < c0 + L ? DN::variable(x[j], (j - c0 + shift) % L) : DN(x[j]);
        const auto y = f(xd);
        for (std::size_t i = 0; i < n; ++i)
            for (std::size_t l = 0; l < L && c0 + l < n; ++l) many[i * n + c0 + l] = y[i].d[l];
    }
    return {one, many};
}

double worst_apart(const std::vector<double>& a, const std::vector<double>& b) {
    double w = 0;
    for (std::size_t k = 0; k < a.size(); ++k) w = std::max(w, std::abs(a[k] - b[k]));
    return w;
}

}  // namespace

TEST_CASE("DualN: a layer's Jacobian in passes of eight is the one of n passes of Dual", "[dual][dual_n]") {
    const Layer f;
    const auto [one, many] = jacobians<double>(f, f.x0);
    CHECK(worst_apart(one, many) <= 1e-14);

    // over intervals: each column an enclosure, meeting the other's, of near the same width
    std::vector<I> box(n);
    for (std::size_t j = 0; j < n; ++j) box[j] = I{f.x0[j] - 1e-4, f.x0[j] + 1e-4};
    const auto [a, b] = jacobians<I>(f, box);
    double ratio = 1;
    bool met = true, at_mid = true;
    for (std::size_t k = 0; k < a.size(); ++k) {
        met = met && !(a[k].hi < b[k].lo || b[k].hi < a[k].lo);
        at_mid = at_mid && b[k].lo <= one[k] && one[k] <= b[k].hi;   // the point's derivative is in the box's
        if (a[k].width() > 0 && b[k].width() > 0) ratio = std::max({ratio, a[k].width() / b[k].width(), b[k].width() / a[k].width()});
    }
    CHECK(met);
    CHECK(at_mid);
    CHECK(ratio < 1.0 + 1e-6);

    // the case it must fail: one pass seeded a lane over reports its columns moved
    const auto [same, moved] = jacobians<double>(f, f.x0, 1);
    CHECK(worst_apart(same, moved) > 1e-3);
}

TEST_CASE("DualN: every elementary function by Dual's rule, in each lane", "[dual][dual_n]") {
    using D = Dual<double>;
    using DN = DualN<double, 3>;
    const auto same = [](const char* name, auto f) {
        for (double v : {0.1, 0.3, 0.7, 0.95}) {
            const D one = f(D::variable(v));
            DN x = DN::variable(v, 1);
            x.d[1] = 2;   // lane 1 seeded with 2: twice the derivative there, none elsewhere
            const DN many = f(x);
            INFO(name << " at " << v << ": " << many.value << " " << many.d[1] << " against " << one.value << " " << 2 * one.deriv);
            CHECK(std::abs(many.value - one.value) <= 1e-15 * (1 + std::abs(one.value)));
            CHECK(std::abs(many.d[1] - 2 * one.deriv) <= 1e-14 * (1 + std::abs(one.deriv)));
            CHECK((many.d[0] == 0 && many.d[2] == 0));
        }
    };
    using std::sqrt, std::exp, std::log, std::sin, std::cos, std::tan, std::abs, std::sinh, std::cosh, std::tanh;
    using std::asin, std::acos, std::atan, std::asinh, std::atanh, std::pow;
    same("sqrt", [](auto x) { return sqrt(x); });
    same("exp", [](auto x) { return exp(x); });
    same("log", [](auto x) { return log(x); });
    same("sin", [](auto x) { return sin(x); });
    same("cos", [](auto x) { return cos(x); });
    same("tan", [](auto x) { return tan(x); });
    same("abs", [](auto x) { return abs(x - 0.5); });
    same("sinh", [](auto x) { return sinh(x); });
    same("cosh", [](auto x) { return cosh(x); });
    same("tanh", [](auto x) { return tanh(x); });
    same("asin", [](auto x) { return asin(x); });
    same("acos", [](auto x) { return acos(x); });
    same("atan", [](auto x) { return atan(x); });
    same("asinh", [](auto x) { return asinh(x); });
    same("atanh", [](auto x) { return atanh(x); });
    same("pow", [](auto x) { return pow(x, 2.5); });
    same("pow both", [](auto x) { return pow(x, x); });
    same("quotients", [](auto x) { return 3.0 / x - x / 4.0; });
    // atan2 and acosh, which need their own points
    const DN y = DN::variable(0.6, 0), x = DN::variable(-0.8, 2);
    const auto t = atan2(y, x);
    CHECK(std::abs(t.d[0] - (-0.8)) < 1e-15);   // x / r^2, r = 1
    CHECK(std::abs(t.d[2] - (-0.6)) < 1e-15);   // -y / r^2
    CHECK(std::abs(acosh(DN::variable(2.0, 0)).d[0] - 1 / std::sqrt(3.0)) < 1e-15);
}

TEST_CASE("DualN: a constant carries no tangents and an operation on constants runs none", "[dual][dual_n]") {
    using DN = DualN<double, 4>;
    const DN c(3.0), x = DN::variable(2.0, 3);
    CHECK_FALSE((c * c + exp(c)).live);
    const DN y = x * c + 1;
    CHECK(y.live);
    CHECK(y.d == std::array<double, 4>{0, 0, 0, 3});
    CHECK((x < c) == (2.0 < 3.0));
}

TEST_CASE("DualN: a lowered field run in DualN gives the Jacobian two Dual passes give", "[dual][dual_n][field]") {
    namespace bd = io::build;
    using F = io::build::Field<double>;
    const F x = F::symbol("x"), y = F::symbol("y");
    const auto pod = bd::lower(x * x + sin(y) * x - exp(y / F(2.0)));
    REQUIRE(pod.has_value());
    const auto slot = [&](const char* s) { return std::size_t(std::ranges::find(pod->symbols, s) - pod->symbols.begin()); };
    const auto run = [&]<class S>(std::vector<S> slots) { return bd::interpret(bd::converted<S>(*pod), S(0), S(0), slots); };
    const I X{0.5, 0.6}, Y{-1, -0.9};
    using DN = DualN<I, 2>;
    std::vector<DN> s(2);
    s[slot("x")] = DN::variable(X, 0), s[slot("y")] = DN::variable(Y, 1);
    const DN both = run(s);
    for (std::size_t lane = 0; lane < 2; ++lane) {
        std::vector<Dual<I>> d(2);
        d[slot("x")] = lane == 0 ? Dual<I>::variable(X) : Dual<I>(X);
        d[slot("y")] = lane == 1 ? Dual<I>::variable(Y) : Dual<I>(Y);
        const Dual<I> one = run(d);
        CHECK_FALSE((both.d[lane].hi < one.deriv.lo || one.deriv.hi < both.d[lane].lo));
        CHECK(both.d[lane].width() <= one.deriv.width() * (1 + 1e-9) + 1e-15);
    }
    // an op an interval has no rule for reads any number, in every lane, as Dual<I> does
    CHECK(io::build::detail::unbounded<DN>().d[1].lo == -std::numeric_limits<double>::infinity());

    // Krawczyk's step reads the Jacobian so: the circle and the line meet twice, both proved
    const auto found = roots_on([]<class S>(const std::array<S, 2>& v) {
        return std::array<S, 2>{v[0] * v[0] + v[1] * v[1] - S(4.0), v[0] - v[1] - S(1.0)};
    }, Box<double, 2>{I{-3, 3}, I{-3, 3}});
    REQUIRE(found.roots.size() == 2);
    CHECK(found.complete());
    for (const auto& r : found.roots) CHECK(std::abs(r[1].mid() - (r[0].mid() - 1)) < 1e-12);
}
