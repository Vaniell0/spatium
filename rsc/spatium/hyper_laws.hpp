// Laws of the hypercomplex algebras (algebra/complex.hpp, quaternion.hpp, octonion.hpp), found by enumeration:
// terms over one signature (a sum, a product, a negation, a conjugation, the squared norm, a real part, the real
// scalar product, the imaginary unit), evaluated on each algebra, equal ones merged, the rest read off as laws by
// rsc/core/law_engine.hpp. What this file gives the engine is the signature, the spaces and the terms of each size.
//
//   Sorts   A an element of the algebra, R a real number
//   Ops     a+b  a*b  neg(a)  conj(a)  |a|^2 -> R  re(a) -> R  r*a  r+s  r*s   and the constants 0, 1, i
//   Spaces  complex, quaternion, octonion, in double: the same functions over each. A law one algebra breaks and its
//           neighbours keep is a domain (the product commutes on the complex numbers only, associates on the
//           quaternions too, and is flexible on all three); a law that breaks on one alone is a task. The dual
//           numbers (algebra/dual.hpp, eps squared is zero) are a fourth space without the conjugation and the
//           squared norm: a term with either is undefined there, and both are reported as missing.
//   Tuples  (a, b, c, d, r, s): drawn, then moved by a breaker (equal elements, zero, unit norm, large, small, pure
//           imaginary) so a law that holds only in general position does not survive.
#pragma once

#include "../core/law_engine.hpp"

#include <spatium/algebra/complex.hpp>
#include <spatium/algebra/dual.hpp>
#include <spatium/algebra/octonion.hpp>
#include <spatium/algebra/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace rsc::hyper {

enum class Op { VarA, VarR, Add, Mul, Neg, Conj, Nsq, Re, Scale, RAdd, RMul, ConstR, UnitI };
enum class Sort { A, R };

struct Sig {
    using Op = hyper::Op;
    using Sort = hyper::Sort;
    static bool is_var(Op o) { return o == Op::VarA || o == Op::VarR; }
    static bool is_const(Op o) { return o == Op::ConstR; }
    static bool is_mul(Op o) { return o == Op::RMul; }
    static bool is_add(Op o) { return o == Op::RAdd; }
    static bool ordered(Sort) { return false; }
    static bool interesting(const laws::Term<Sig>& t) {
        return t.text.find('*') != std::string::npos || t.text.find("conj(") != std::string::npos ||
               t.text.find("|") != std::string::npos;
    }
};
using Term = laws::Term<Sig>;
using Rows = laws::Rows;
using World = laws::World<Sig>;

inline constexpr int K_WIDE = 40, GROUP = 6, K = K_WIDE + 4 * GROUP;

// One space: the tuples in `in`, a value per term per tuple (the element's coordinates, one number for R).
template<class A>
struct Lane final : laws::Space<Sig> {
    using T = double;
    std::vector<std::array<A, 4>> el;
    std::vector<std::array<T, 2>> re;
    std::vector<std::vector<std::vector<T>>> vals, staged_vals;

    static A zero() { return A{} * T(0); }
    // whether this algebra conjugates its elements (and so has a squared norm)
    static constexpr bool conjugates = requires(const A& a) { a.conjugate(); };
    static A unit_i() {
        if constexpr (std::is_same_v<A, spatium::Quaternion<double>>) return {T(0), T(1), T(0), T(0)};
        else if constexpr (std::is_same_v<A, spatium::Octonion<double>>) return {spatium::Quaternion<double>{T(0), T(1), T(0), T(0)}, spatium::Quaternion<double>{T(0), T(0), T(0), T(0)}};
        else return {T(0), T(1)};
    }
    static A conj(const A& a) { return a.conjugate(); }
    static T nsq(const A& a) {
        if constexpr (std::is_same_v<A, spatium::Complex<double>>) return a.magnitude_sq();
        else return a.norm_squared();
    }
    static T real(const A& a) {
        if constexpr (std::is_same_v<A, spatium::Dual<double>>) return a.value;
        else if constexpr (std::is_same_v<A, spatium::Complex<double>>) return a.re;
        else if constexpr (std::is_same_v<A, spatium::Quaternion<double>>) return a.w;
        else return a.real();
    }
    static std::vector<T> coords(const A& a) {
        if constexpr (std::is_same_v<A, spatium::Dual<double>>) return {a.value, a.deriv};
        else if constexpr (std::is_same_v<A, spatium::Complex<double>>) return {a.re, a.im};
        else if constexpr (std::is_same_v<A, spatium::Quaternion<double>>) return {a.w, a.x, a.y, a.z};
        else {
            auto v = a.to_vec8();
            return {v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]};
        }
    }
    static std::vector<T> imag(const A& a) { auto c = coords(a); c.erase(c.begin()); return c; }
    static A of_imag(const std::vector<T>& v) {
        if constexpr (std::is_same_v<A, spatium::Complex<double>> || std::is_same_v<A, spatium::Dual<double>>) return {T(0), v[0]};
        else if constexpr (std::is_same_v<A, spatium::Quaternion<double>>) return {T(0), v[0], v[1], v[2]};
        else return {spatium::Quaternion<double>{T(0), v[0], v[1], v[2]}, spatium::Quaternion<double>{v[3], v[4], v[5], v[6]}};
    }

    explicit Lane(std::string n) {
        name = std::move(n);
        std::mt19937_64 rng(11);
        std::normal_distribution<double> g(0, 1);
        for (int t = 0; t < K; ++t) {
            std::array<A, 4> a;
            // every coordinate drawn from the normal law: an element in general position
            const int dim = int(coords(A{}).size());
            auto draw = [&] {
                std::vector<T> c;
                c.resize(std::size_t(dim));
                for (auto& x : c) x = g(rng);
                return of(c);
            };
            for (auto& e : a) e = draw();
            std::array<T, 2> r{g(rng), g(rng)};
            if (t >= K_WIDE)
                switch ((t - K_WIDE) / GROUP) {
                case 0: a[1] = a[0]; a[3] = a[2]; r[1] = r[0]; break;                        // equal elements
                case 1: a[0] = zero(); a[2] = zero(); r[0] = 0; break;                        // zero
                case 2: if constexpr (conjugates) for (auto& e : a) e = e * T(1 / std::sqrt(nsq(e))); break;   // unit norm
                case 3: for (auto& e : a) e = e * T(30); r[0] *= 100; break;                   // large
                case 4: for (auto& e : a) e = e * T(1e-3); r[1] *= 1e-3; break;                // small
                default: for (auto& e : a) e = of_imag(imag(e)); break;                        // pure imaginary
                }
            el.push_back(a);
            re.push_back(r);
        }
    }

    // A value: an element's coordinates, or one number for R; empty where the term is undefined on the tuple.
    using Val = std::vector<T>;
    void evaluate(const Term& t, std::vector<Val>& out, Rows& rows) const {
        out.assign(K, {});
        rows.at.assign(K, {});
        rows.count = 0;
        auto v = [&](int i, int x) -> const Val& { return vals[std::size_t(i)][std::size_t(x)]; };
        auto undef = [&](int i, int x) { return i >= 0 && vals[std::size_t(i)][std::size_t(x)].empty(); };
        auto un = [](const A& a) { return a * T(-1); };
        for (int x = 0; x < K; ++x) {
            if (undef(t.a, x) || undef(t.b, x) || undef(t.c, x)) continue;
            Val o;
            bool ok = true;
            switch (t.op) {
            case Op::VarA: o = coords(el[std::size_t(x)][std::size_t(t.k)]); break;
            case Op::VarR: o = {re[std::size_t(x)][std::size_t(t.k - 4)]}; break;
            case Op::ConstR: o = {t.k}; break;
            case Op::UnitI: o = coords(unit_i()); break;
            case Op::Neg: o = coords(un(of(v(t.a, x)))); break;
            case Op::Conj:
                if constexpr (conjugates) o = coords(conj(of(v(t.a, x))));
                break;
            case Op::Nsq:
                if constexpr (conjugates) o = {nsq(of(v(t.a, x)))};
                break;
            case Op::Re: o = {real(of(v(t.a, x)))}; break;
            case Op::Add: o = coords(of(v(t.a, x)) + of(v(t.b, x))); break;
            case Op::Mul: o = coords(of(v(t.a, x)) * of(v(t.b, x))); break;
            case Op::Scale: o = coords(of(v(t.b, x)) * v(t.a, x)[0]); break;
            case Op::RAdd: o = {v(t.a, x)[0] + v(t.b, x)[0]}; break;
            case Op::RMul: o = {v(t.a, x)[0] * v(t.b, x)[0]}; break;
            }
            for (T c : o) ok = ok && std::isfinite(c);
            if (!ok) continue;
            out[std::size_t(x)] = std::move(o);
            rows.at[std::size_t(x)] = out[std::size_t(x)];
            ++rows.count;
        }
    }
    // The element a value spells.
    static A of(const Val& c) {
        if constexpr (std::is_same_v<A, spatium::Complex<double>> || std::is_same_v<A, spatium::Dual<double>>) return {c[0], c[1]};
        else if constexpr (std::is_same_v<A, spatium::Quaternion<double>>) return {c[0], c[1], c[2], c[3]};
        else return {spatium::Quaternion<double>{c[0], c[1], c[2], c[3]}, spatium::Quaternion<double>{c[4], c[5], c[6], c[7]}};
    }
    void stage(const std::vector<Term>& batch) override {
        staged_vals.assign(batch.size(), {});
        staged.assign(batch.size(), {});
        for (std::size_t i = 0; i < batch.size(); ++i) evaluate(batch[i], staged_vals[i], staged[i]);
    }
    void accept(std::size_t i) override { vals.push_back(std::move(staged_vals[i])); pool.push_back(std::move(staged[i])); }
    void clear_stage() override { staged_vals.clear(); staged.clear(); }
    std::vector<std::string> missing() const override {
        if constexpr (conjugates) return {};
        else return {"conj", "nsq"};
    }
};

// The operations with their sort and arity, for reading a law back.
inline const laws::FormReader<Sig>::Ops OPS = {
    {"+", {Op::Add, Sort::A, 2}},      {"*", {Op::Mul, Sort::A, 2}},       {"neg", {Op::Neg, Sort::A, 1}},
    {"conj", {Op::Conj, Sort::A, 1}},  {"nsq", {Op::Nsq, Sort::R, 1}},     {"re", {Op::Re, Sort::R, 1}},
    {"scale", {Op::Scale, Sort::A, 2}}, {"r+", {Op::RAdd, Sort::R, 2}},    {"r*", {Op::RMul, Sort::R, 2}}};

// The same term in prefix form, the way a law is written and read back.
inline std::string sexp_of(const World& w, const Term& t) {
    auto a = [&](int i) { return " " + w.pool[std::size_t(i)].sexp; };
    switch (t.op) {
    case Op::VarA: case Op::VarR: case Op::UnitI: return t.text;
    case Op::ConstR: return t.k == 0 ? "0" : "1";
    case Op::Neg: return "(neg" + a(t.a) + ")";
    case Op::Conj: return "(conj" + a(t.a) + ")";
    case Op::Nsq: return "(nsq" + a(t.a) + ")";
    case Op::Re: return "(re" + a(t.a) + ")";
    case Op::Add: return "(+" + a(t.a) + a(t.b) + ")";
    case Op::Mul: return "(*" + a(t.a) + a(t.b) + ")";
    case Op::Scale: return "(scale" + a(t.a) + a(t.b) + ")";
    case Op::RAdd: return "(r+" + a(t.a) + a(t.b) + ")";
    case Op::RMul: return "(r*" + a(t.a) + a(t.b) + ")";
    }
    return "?";
}

// The terms of one size, built from the kept terms of the sizes below. A product is taken in both orders, since
// the spaces disagree on whether it commutes; a sum and a real product once.
inline std::vector<Term> level(const World& w, int size) {
    std::vector<Term> out;
    const int n = int(w.pool.size());
    auto of = [&](Sort s, int sz) {
        std::vector<int> r;
        for (int i = 0; i < n; ++i) if (w.pool[std::size_t(i)].sort == s && w.pool[std::size_t(i)].size == sz) r.push_back(i);
        return r;
    };
    auto txt = [&](int i) { return w.pool[std::size_t(i)].text; };
    auto push = [&](Term t) { t.sexp = sexp_of(w, t); out.push_back(std::move(t)); };
    auto unary = [&](Op op, Sort s, const char* pre, const char* post) {
        for (int a : of(Sort::A, size - 1)) push({op, a, -1, -1, 0, s, -1, size, std::string(pre) + txt(a) + post, 0, ""});
    };
    unary(Op::Neg, Sort::A, "neg(", ")");
    unary(Op::Conj, Sort::A, "conj(", ")");
    unary(Op::Nsq, Sort::R, "|", "|^2");
    unary(Op::Re, Sort::R, "re(", ")");
    for (int s1 = 1; s1 <= size - 2; ++s1) {
        const int s2 = size - 1 - s1;
        for (int a : of(Sort::A, s1))
            for (int b : of(Sort::A, s2)) {
                if (a <= b) push({Op::Add, a, b, -1, 0, Sort::A, -1, size, "(" + txt(a) + "+" + txt(b) + ")", 0, ""});
                push({Op::Mul, a, b, -1, 0, Sort::A, -1, size, txt(a) + "*" + txt(b), 0, ""});
            }
        for (int r : of(Sort::R, s1)) {
            for (int b : of(Sort::A, s2)) push({Op::Scale, r, b, -1, 0, Sort::A, -1, size, txt(r) + "*" + txt(b), 0, ""});
        }
        for (int a : of(Sort::R, s1))
            for (int b : of(Sort::R, s2)) {
                if (a > b) continue;
                push({Op::RAdd, a, b, -1, 0, Sort::R, -1, size, "(" + txt(a) + "+" + txt(b) + ")", 0, ""});
                push({Op::RMul, a, b, -1, 0, Sort::R, -1, size, txt(a) + " . " + txt(b), 0, ""});
            }
    }
    return out;
}

// The spaces, a column of the record each; `only` keeps the named ones (none: all four).
inline void spaces(World& w, const std::vector<std::string>& only = {}) {
    w.spaces.push_back(std::make_unique<Lane<spatium::Complex<double>>>("complex"));
    w.spaces.push_back(std::make_unique<Lane<spatium::Quaternion<double>>>("quaternion"));
    w.spaces.push_back(std::make_unique<Lane<spatium::Octonion<double>>>("octonion"));
    w.spaces.push_back(std::make_unique<Lane<spatium::Dual<double>>>("dual"));
    w.key_spaces = {0};
    if (only.empty()) return;
    std::erase_if(w.spaces, [&](const auto& s) { return std::find(only.begin(), only.end(), s->name) == only.end(); });
    if (w.spaces.size() != only.size()) throw std::invalid_argument("a space named is not one of complex, quaternion, octonion, dual");
    w.key_spaces.clear();
}

// Size 1: the variables, the constants and the imaginary unit.
inline void atoms(World& w, bool merge) {
    std::vector<Term> first;
    const char* an[] = {"a", "b", "c", "d"};
    for (int i = 0; i < 4; ++i) first.push_back({Op::VarA, -1, -1, -1, double(i), Sort::A, -1, 1, an[i], 0, ""});
    first.push_back({Op::UnitI, -1, -1, -1, 0, Sort::A, -1, 1, "i", 0, ""});
    first.push_back({Op::VarR, -1, -1, -1, 4, Sort::R, -1, 1, "r", 0, ""});
    first.push_back({Op::VarR, -1, -1, -1, 5, Sort::R, -1, 1, "s", 0, ""});
    first.push_back({Op::ConstR, -1, -1, -1, 0.0, Sort::R, -1, 1, "0", 0, ""});
    first.push_back({Op::ConstR, -1, -1, -1, 1.0, Sort::R, -1, 1, "1", 0, ""});
    for (auto& t : first) t.sexp = sexp_of(w, t);
    w.add(first, merge);
}

using Reader = laws::FormReader<Sig>;

}  // namespace rsc::hyper
