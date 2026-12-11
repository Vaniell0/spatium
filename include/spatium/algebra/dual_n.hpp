#pragma once

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/core/concepts.hpp>
#  include <array>
#  include <cmath>
#  include <compare>
#  include <cstddef>
#  include <limits>
#  include <type_traits>
#endif

SPATIUM_EXPORT namespace spatium {
inline namespace algebra {

// N derivatives in one pass: a value and an array of N tangents, the forward mode of `Dual` with N seeds at once.
// Each operation computes its value once and the N tangents in a loop over a fixed array, where N passes of
// `Dual<T>` compute every value -- every exp and sine among them -- N times; a Jacobian of n inputs is ceil(n / N)
// passes. A constant carries no tangents (`live` false), so an operation on constants runs no loop and a product by
// one is N multiplications, not 2N and N additions.
//
// The rule of each operation is `Dual`'s, applied to each tangent: over an `Interval<T>` a column encloses the
// derivative `Dual<Interval<T>>` encloses for that seed (a quotient by f' taken as a product by 1 / f', one rounding
// apart), and code written with ADL math (`using std::exp; exp(x)`) takes it unchanged, a lowered field's interpreter
// among it. Ordering compares the value only, as `Dual`'s does.
template<Scalar T, std::size_t N>
struct DualN {
    using value_type = T;
    static constexpr std::size_t lanes = N;

    T value{};
    std::array<T, N> d{};   // zero while !live
    bool live = false;      // some tangent may be non-zero

    constexpr DualN() = default;
    constexpr DualN(T v) : value(v) {}
    template<class U> requires (std::is_arithmetic_v<U> && !std::is_same_v<U, T>)
    constexpr DualN(U v) : value(T(v)) {}

    // input `lane` of this pass: tangent 1 in its own lane, 0 in the others
    static constexpr DualN variable(T v, std::size_t lane) {
        DualN r(v);
        r.d[lane] = T{1};
        r.live = true;
        return r;
    }
    static constexpr DualN constant(T v) { return DualN(v); }

    // f(a) given f(a.value) and f'(a.value): the chain rule on each tangent
    static constexpr DualN chain(const DualN& a, T fv, T dv) {
        DualN r(fv);
        r.live = a.live;
        if (a.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = a.d[i] * dv;
        return r;
    }

    constexpr DualN operator-() const {
        DualN r(-value);
        r.live = live;
        if (live) for (std::size_t i = 0; i < N; ++i) r.d[i] = -d[i];
        return r;
    }
    friend constexpr DualN operator+(const DualN& a, const DualN& b) {
        DualN r(a.value + b.value);
        r.live = a.live || b.live;
        if (a.live && b.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = a.d[i] + b.d[i];
        else if (a.live) r.d = a.d;
        else if (b.live) r.d = b.d;
        return r;
    }
    friend constexpr DualN operator-(const DualN& a, const DualN& b) {
        DualN r(a.value - b.value);
        r.live = a.live || b.live;
        if (a.live && b.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = a.d[i] - b.d[i];
        else if (a.live) r.d = a.d;
        else if (b.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = -b.d[i];
        return r;
    }
    friend constexpr DualN operator*(const DualN& a, const DualN& b) {
        DualN r(a.value * b.value);
        r.live = a.live || b.live;
        if (a.live && b.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = a.d[i] * b.value + a.value * b.d[i];
        else if (a.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = a.d[i] * b.value;
        else if (b.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = a.value * b.d[i];
        return r;
    }
    friend constexpr DualN operator/(const DualN& a, const DualN& b) {
        DualN r(a.value / b.value);
        r.live = a.live || b.live;
        if (!r.live) return r;
        const T bb = b.value * b.value;
        if (a.live && b.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = (a.d[i] * b.value - a.value * b.d[i]) / bb;
        else if (a.live) for (std::size_t i = 0; i < N; ++i) r.d[i] = a.d[i] / b.value;
        else for (std::size_t i = 0; i < N; ++i) r.d[i] = -(a.value * b.d[i]) / bb;
        return r;
    }

    // a number on either side, T or a built-in one: a constant, so the operation above runs on one live side
    template<class U> requires (std::is_arithmetic_v<U> || std::is_same_v<U, T>)
    friend constexpr DualN operator+(const DualN& a, const U& c) { return a + DualN(T(c)); }
    template<class U> requires (std::is_arithmetic_v<U> || std::is_same_v<U, T>)
    friend constexpr DualN operator+(const U& c, const DualN& a) { return DualN(T(c)) + a; }
    template<class U> requires (std::is_arithmetic_v<U> || std::is_same_v<U, T>)
    friend constexpr DualN operator-(const DualN& a, const U& c) { return a - DualN(T(c)); }
    template<class U> requires (std::is_arithmetic_v<U> || std::is_same_v<U, T>)
    friend constexpr DualN operator-(const U& c, const DualN& a) { return DualN(T(c)) - a; }
    template<class U> requires (std::is_arithmetic_v<U> || std::is_same_v<U, T>)
    friend constexpr DualN operator*(const DualN& a, const U& c) { return a * DualN(T(c)); }
    template<class U> requires (std::is_arithmetic_v<U> || std::is_same_v<U, T>)
    friend constexpr DualN operator*(const U& c, const DualN& a) { return DualN(T(c)) * a; }
    template<class U> requires (std::is_arithmetic_v<U> || std::is_same_v<U, T>)
    friend constexpr DualN operator/(const DualN& a, const U& c) { return a / DualN(T(c)); }
    template<class U> requires (std::is_arithmetic_v<U> || std::is_same_v<U, T>)
    friend constexpr DualN operator/(const U& c, const DualN& a) { return DualN(T(c)) / a; }

    constexpr DualN& operator+=(const DualN& o) { return *this = *this + o; }
    constexpr DualN& operator-=(const DualN& o) { return *this = *this - o; }
    constexpr DualN& operator*=(const DualN& o) { return *this = *this * o; }
    constexpr DualN& operator/=(const DualN& o) { return *this = *this / o; }

    constexpr bool operator==(const DualN& o) const { return value == o.value; }
    constexpr std::partial_ordering operator<=>(const DualN& o) const {
        if (value < o.value) return std::partial_ordering::less;
        if (o.value < value) return std::partial_ordering::greater;
        if (value == o.value) return std::partial_ordering::equivalent;
        return std::partial_ordering::unordered;
    }
};

// ── The elementary functions, by Dual's rules ─────────────────

template<Scalar T, std::size_t N> DualN<T, N> sqrt(const DualN<T, N>& x) {
    using std::sqrt;
    const T r = sqrt(x.value);
    return DualN<T, N>::chain(x, r, T{1} / (T{2} * r));
}
template<Scalar T, std::size_t N> DualN<T, N> exp(const DualN<T, N>& x) {
    using std::exp;
    const T e = exp(x.value);
    return DualN<T, N>::chain(x, e, e);
}
template<Scalar T, std::size_t N> DualN<T, N> log(const DualN<T, N>& x) {
    using std::log;
    return DualN<T, N>::chain(x, log(x.value), T{1} / x.value);
}
template<Scalar T, std::size_t N> DualN<T, N> sin(const DualN<T, N>& x) {
    using std::sin, std::cos;
    return DualN<T, N>::chain(x, sin(x.value), cos(x.value));
}
template<Scalar T, std::size_t N> DualN<T, N> cos(const DualN<T, N>& x) {
    using std::sin, std::cos;
    return DualN<T, N>::chain(x, cos(x.value), -sin(x.value));
}
template<Scalar T, std::size_t N> DualN<T, N> tan(const DualN<T, N>& x) {
    using std::tan, std::cos;
    const T c = cos(x.value);
    return DualN<T, N>::chain(x, tan(x.value), T{1} / (c * c));
}
template<Scalar T, std::size_t N> DualN<T, N> abs(const DualN<T, N>& x) {
    using std::abs;
    return DualN<T, N>::chain(x, abs(x.value), x.value >= T{0} ? T{1} : T{-1});
}
template<Scalar T, std::size_t N> DualN<T, N> sinh(const DualN<T, N>& x) {
    using std::sinh, std::cosh;
    return DualN<T, N>::chain(x, sinh(x.value), cosh(x.value));
}
template<Scalar T, std::size_t N> DualN<T, N> cosh(const DualN<T, N>& x) {
    using std::sinh, std::cosh;
    return DualN<T, N>::chain(x, cosh(x.value), sinh(x.value));
}
// through the value, exact where cosh would overflow
template<Scalar T, std::size_t N> DualN<T, N> tanh(const DualN<T, N>& x) {
    using std::tanh;
    const T t = tanh(x.value);
    return DualN<T, N>::chain(x, t, T{1} - t * t);
}
template<Scalar T, std::size_t N> DualN<T, N> asin(const DualN<T, N>& x) {
    using std::asin, std::sqrt;
    return DualN<T, N>::chain(x, asin(x.value), T{1} / sqrt(T{1} - x.value * x.value));
}
template<Scalar T, std::size_t N> DualN<T, N> acos(const DualN<T, N>& x) {
    using std::acos, std::sqrt;
    return DualN<T, N>::chain(x, acos(x.value), -(T{1} / sqrt(T{1} - x.value * x.value)));
}
template<Scalar T, std::size_t N> DualN<T, N> atan(const DualN<T, N>& x) {
    using std::atan;
    return DualN<T, N>::chain(x, atan(x.value), T{1} / (T{1} + x.value * x.value));
}
template<Scalar T, std::size_t N> DualN<T, N> asinh(const DualN<T, N>& x) {
    using std::asinh, std::sqrt;
    return DualN<T, N>::chain(x, asinh(x.value), T{1} / sqrt(x.value * x.value + T{1}));
}
template<Scalar T, std::size_t N> DualN<T, N> acosh(const DualN<T, N>& x) {
    using std::acosh, std::sqrt;
    return DualN<T, N>::chain(x, acosh(x.value), T{1} / sqrt(x.value * x.value - T{1}));
}
template<Scalar T, std::size_t N> DualN<T, N> atanh(const DualN<T, N>& x) {
    using std::atanh;
    return DualN<T, N>::chain(x, atanh(x.value), T{1} / (T{1} - x.value * x.value));
}
template<Scalar T, std::size_t N> DualN<T, N> floor(const DualN<T, N>& x) {
    using std::floor;
    return DualN<T, N>(floor(x.value));
}
template<Scalar T, std::size_t N> DualN<T, N> trunc(const DualN<T, N>& x) {
    using std::trunc;
    return DualN<T, N>(trunc(x.value));
}
// a constant exponent
template<Scalar T, std::size_t N> DualN<T, N> pow(const DualN<T, N>& x, T n) {
    using std::pow;
    return DualN<T, N>::chain(x, pow(x.value, n), n * pow(x.value, n - T{1}));
}
// base and exponent both moving, each term only where its part moves (as Dual's)
template<Scalar T, std::size_t N> DualN<T, N> pow(const DualN<T, N>& x, const DualN<T, N>& y) {
    using std::pow, std::log;
    const T p = pow(x.value, y.value);
    DualN<T, N> r = x.live ? DualN<T, N>::chain(x, p, y.value * pow(x.value, y.value - T{1})) : DualN<T, N>(p);
    if (y.live) r = r + DualN<T, N>::chain(y, T{0}, log(x.value) * p);
    return r;
}
template<Scalar T, std::size_t N> DualN<T, N> atan2(const DualN<T, N>& y, const DualN<T, N>& x) {
    using std::atan2;
    const T r2 = x.value * x.value + y.value * y.value;
    return DualN<T, N>::chain(y, atan2(y.value, x.value), x.value / r2) - DualN<T, N>::chain(x, T{0}, y.value / r2);
}
// x - y trunc(x / y): the quotient is piecewise constant
template<Scalar T, std::size_t N> DualN<T, N> fmod(const DualN<T, N>& x, const DualN<T, N>& y) {
    using std::fmod, std::trunc;
    const T q = trunc(x.value / y.value);
    return DualN<T, N>::chain(x, fmod(x.value, y.value), T{1}) - DualN<T, N>::chain(y, T{0}, q);
}

} // namespace algebra
} // namespace spatium

// numeric_limits of a DualN are its value type's, as Dual's are
template<class T, std::size_t N>
struct std::numeric_limits<spatium::DualN<T, N>> : std::numeric_limits<T> {
    using D = spatium::DualN<T, N>;
    static constexpr D min() noexcept { return D(std::numeric_limits<T>::min()); }
    static constexpr D max() noexcept { return D(std::numeric_limits<T>::max()); }
    static constexpr D lowest() noexcept { return D(std::numeric_limits<T>::lowest()); }
    static constexpr D epsilon() noexcept { return D(std::numeric_limits<T>::epsilon()); }
    static constexpr D round_error() noexcept { return D(std::numeric_limits<T>::round_error()); }
    static constexpr D infinity() noexcept { return D(std::numeric_limits<T>::infinity()); }
    static constexpr D quiet_NaN() noexcept { return D(std::numeric_limits<T>::quiet_NaN()); }
    static constexpr D signaling_NaN() noexcept { return D(std::numeric_limits<T>::signaling_NaN()); }
    static constexpr D denorm_min() noexcept { return D(std::numeric_limits<T>::denorm_min()); }
};
