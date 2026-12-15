// Laws of the vectors (algebra/vector.hpp), found by enumeration: terms over one signature (a sum, a difference, a
// negation, the scalar product, the dot product, the cross product, the squared norm, the distance, a reflection),
// evaluated on each space, equal ones merged, the rest read off as laws by rsc/core/law_engine.hpp.
//
//   Sorts   V a vector, R a real number
//   Ops     a+b  a-b  neg(a)  r*a  dot(a, b) -> R  a x b  |a|^2 -> R  d(a, b) -> R  refl(a, n)   r+s  r-s  r*s
//   Spaces  d2, d3, d4, f2, f3, f4: Vec<double, N> and Vec<float, N> for N of 2, 3 and 4. The cross product is
//           defined on the spaces of 3 only and reported missing elsewhere; the float spaces carry the SIMD paths
//           of Vec<float, 4>, so a law is seen to hold or break under rounding as well.
//   Tuples  (a, b, c, n, r, s): drawn, then moved by a breaker (equal, zero, parallel, opposite, perpendicular,
//           large, and n of unit norm) so a law that holds only in general position does not survive.
#pragma once

#include "../core/law_engine.hpp"

#include <spatium/algebra/vector.hpp>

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

namespace rsc::vector {

enum class Op { VarV, VarR, ConstR, VAdd, VSub, VNeg, Scale, Dot, Cross, Nsq, Dist, Refl, RAdd, RSub, RMul };
enum class Sort { V, R };

struct Sig {
    using Op = vector::Op;
    using Sort = vector::Sort;
    static bool is_var(Op o) { return o == Op::VarV || o == Op::VarR; }
    static bool is_const(Op o) { return o == Op::ConstR; }
    static bool is_mul(Op o) { return o == Op::RMul; }
    static bool is_add(Op o) { return o == Op::RAdd; }
    static bool ordered(Sort) { return false; }
    static bool interesting(const laws::Term<Sig>& t) {
        return t.text.find("dot(") != std::string::npos || t.text.find("x") != std::string::npos ||
               t.text.find("|") != std::string::npos || t.text.find("d(") != std::string::npos ||
               t.text.find("refl(") != std::string::npos;
    }
};
using Term = laws::Term<Sig>;
using Rows = laws::Rows;
using World = laws::World<Sig>;

inline constexpr int K_WIDE = 40, GROUP = 6, K = K_WIDE + 6 * GROUP;
inline constexpr int N_UNIT = 3;   // the pool index of n, the unit normal
using Reader = laws::FormReader<Sig>;
inline const Reader::Ops OPS = {
    {"+", {Op::VAdd, Sort::V, 2}},     {"-", {Op::VSub, Sort::V, 2}},    {"neg", {Op::VNeg, Sort::V, 1}},
    {"scale", {Op::Scale, Sort::V, 2}}, {"dot", {Op::Dot, Sort::R, 2}},  {"cross", {Op::Cross, Sort::V, 2}},
    {"nsq", {Op::Nsq, Sort::R, 1}},     {"dist", {Op::Dist, Sort::R, 2}}, {"refl", {Op::Refl, Sort::V, 2}},
    {"r+", {Op::RAdd, Sort::R, 2}},     {"r-", {Op::RSub, Sort::R, 2}},   {"r*", {Op::RMul, Sort::R, 2}}};

// One space: Vec<T, N> over the tuples in `in`, a value per term per tuple (the vector's coordinates, one number for R).
template<class T, std::size_t N>
struct Lane final : laws::Space<Sig> {
    using A = spatium::Vec<T, N>;
    using Val = std::vector<double>;   // a vector's coordinates as doubles, or one number for R
    std::vector<std::array<A, 4>> in;
    std::vector<std::array<T, 2>> re;
    std::vector<std::vector<Val>> vals, staged_vals;

    static Val coords(const A& a) { Val c; c.reserve(N); for (std::size_t i = 0; i < N; ++i) c.push_back(double(a[i])); return c; }
    static A of(const Val& c) { A a{}; for (std::size_t i = 0; i < N; ++i) a[i] = c[i]; return a; }

    explicit Lane(std::string n) {
        name = std::move(n);
        std::mt19937_64 rng(23);
        std::normal_distribution<double> g(0, 1);
        for (int t = 0; t < K; ++t) {
            std::array<A, 4> a;
            for (auto& e : a) for (std::size_t i = 0; i < N; ++i) e[i] = T(g(rng));
            std::array<T, 2> r{T(g(rng)), T(g(rng))};
            if (t >= K_WIDE)
                switch ((t - K_WIDE) / GROUP) {
                case 0: a[1] = a[0]; a[2] = a[0]; r[1] = r[0]; break;        // equal
                case 1: a[0] = A{}; a[2] = A{}; r[0] = T(0); break;             // zero
                case 2: a[1] = T(2) * a[0]; break;                                // parallel
                case 3: a[1] = a[0] * T(-1); break;                                // opposite
                case 4: a[1] = A{}; a[1][0] = a[0][1] * T(-1); a[1][1] = a[0][0]; break;   // perpendicular: (-a[1], a[0], 0, ...)
                case 5: for (auto& e : a) e = e * T(100); r[0] *= T(100); break;   // large
                default: break;
                }
            {   // n of unit norm (the reflection takes a unit normal)
                A u = a[3]; const T l = u.norm();
            if (l > T(0) && std::isfinite(l)) a[3] = (T(1) / l) * u;
            }
            in.push_back(a);
            re.push_back(r);
        }
    }

    void evaluate(const Term& t, std::vector<Val>& out, Rows& rows) const {
        out.assign(K, {});
        rows.at.assign(K, {});
        rows.count = 0;
        auto v = [&](int i, int x) -> const Val& { return vals[std::size_t(i)][std::size_t(x)]; };
        auto undef = [&](int i, int x) { return i >= 0 && vals[std::size_t(i)][std::size_t(x)].empty(); };
        for (int x = 0; x < K; ++x) {
            if (undef(t.a, x) || undef(t.b, x) || undef(t.c, x)) continue;
            Val o;
            const auto A_ = [&] { return of(v(t.a, x)); };
            const auto B_ = [&] { return of(v(t.b, x)); };
            switch (t.op) {
            case Op::VarV: o = coords(in[std::size_t(x)][std::size_t(t.k)]); break;
            case Op::VarR: o = {re[std::size_t(x)][std::size_t(t.k - 4)]}; break;
            case Op::ConstR: o = {t.k}; break;
            case Op::VNeg: o = coords(A_() * T(-1)); break;
            case Op::VAdd: o = coords(A_() + B_()); break;
            case Op::VSub: o = coords(A_() - B_()); break;
            case Op::Scale: o = coords(T(v(t.a, x)[0]) * of(v(t.b, x))); break;
            case Op::Dot: o = {A_().dot(B_())}; break;
            case Op::Cross:
                if constexpr (N == 3) o = coords(A_().cross(B_()));
                break;
            case Op::Nsq: o = {A_().norm_squared()}; break;
            case Op::Dist: o = {A_().distance_to(B_())}; break;
            case Op::Refl: o = coords(A_().reflect(B_())); break;
            case Op::RAdd: o = {v(t.a, x)[0] + v(t.b, x)[0]}; break;
            case Op::RSub: o = {v(t.a, x)[0] - v(t.b, x)[0]}; break;
            case Op::RMul: o = {v(t.a, x)[0] * v(t.b, x)[0]}; break;
            }
            bool ok = !o.empty();
            for (T c : o) ok = ok && std::isfinite(c);
            if (!ok) continue;
            out[std::size_t(x)] = std::move(o);
            rows.at[std::size_t(x)] = out[std::size_t(x)];
            ++rows.count;
        }
    }
    void stage(const std::vector<Term>& batch) override {
        staged_vals.assign(batch.size(), {});
        staged.assign(batch.size(), {});
        for (std::size_t i = 0; i < batch.size(); ++i) evaluate(batch[i], staged_vals[i], staged[i]);
    }
    void accept(std::size_t i) override { vals.push_back(std::move(staged_vals[i])); pool.push_back(std::move(staged[i])); }
    void clear_stage() override { staged_vals.clear(); staged.clear(); }
    std::vector<std::string> missing() const override {
        if constexpr (N == 3) return {};
        else return {"cross"};
    }
};

// The same term in prefix form, the way a law is written and read back.
inline std::string sexp_of(const World& w, const Term& t) {
    auto a = [&](int i) { return " " + w.pool[std::size_t(i)].sexp; };
    switch (t.op) {
    case Op::VarV: case Op::VarR: return t.text;
    case Op::ConstR: return t.k == 0 ? "0" : t.k == 1 ? "1" : "2";
    case Op::VNeg: return "(neg" + a(t.a) + ")";
    case Op::VAdd: return "(+" + a(t.a) + a(t.b) + ")";
    case Op::VSub: return "(-" + a(t.a) + a(t.b) + ")";
    case Op::Scale: return "(scale" + a(t.a) + a(t.b) + ")";
    case Op::Dot: return "(dot" + a(t.a) + a(t.b) + ")";
    case Op::Cross: return "(cross" + a(t.a) + a(t.b) + ")";
    case Op::Nsq: return "(nsq" + a(t.a) + ")";
    case Op::Dist: return "(dist" + a(t.a) + a(t.b) + ")";
    case Op::Refl: return "(refl" + a(t.a) + a(t.b) + ")";
    case Op::RAdd: return "(r+" + a(t.a) + a(t.b) + ")";
    case Op::RSub: return "(r-" + a(t.a) + a(t.b) + ")";
    case Op::RMul: return "(r*" + a(t.a) + a(t.b) + ")";
    }
    return "?";
}

// The terms of one size, built from the kept terms of the sizes below. A sum, a dot product, a distance and a real
// product are taken once (they commute); a difference and a cross product in both orders.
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
    for (int a : of(Sort::V, size - 1)) push({Op::VNeg, a, -1, -1, 0, Sort::V, -1, size, "neg(" + txt(a) + ")", 0, ""});
    for (int a : of(Sort::V, size - 1)) push({Op::Nsq, a, -1, -1, 0, Sort::R, -1, size, "|" + txt(a) + "|^2", 0, ""});
    for (int a : of(Sort::V, size - 2)) push({Op::Refl, a, N_UNIT, -1, 0, Sort::V, -1, size, "refl(" + txt(a) + ",n)", 0, ""});
    for (int s1 = 1; s1 <= size - 2; ++s1) {
        const int s2 = size - 1 - s1;
        for (int a : of(Sort::V, s1))
            for (int b : of(Sort::V, s2)) {
                if (true) {   // both orders: that a sum, a dot product and a distance commute is a law, not a given
                    push({Op::VAdd, a, b, -1, 0, Sort::V, -1, size, "(" + txt(a) + "+" + txt(b) + ")", 0, ""});
                    push({Op::Dot, a, b, -1, 0, Sort::R, -1, size, "dot(" + txt(a) + "," + txt(b) + ")", 0, ""});
                    push({Op::Dist, a, b, -1, 0, Sort::R, -1, size, "d(" + txt(a) + "," + txt(b) + ")", 0, ""});
                }
                push({Op::VSub, a, b, -1, 0, Sort::V, -1, size, "(" + txt(a) + "-" + txt(b) + ")", 0, ""});
                push({Op::Cross, a, b, -1, 0, Sort::V, -1, size, txt(a) + "x" + txt(b), 0, ""});
            }
        for (int r : of(Sort::R, s1))
            for (int b : of(Sort::V, s2)) push({Op::Scale, r, b, -1, 0, Sort::V, -1, size, txt(r) + "*" + txt(b), 0, ""});
        for (int a : of(Sort::R, s1))
            for (int b : of(Sort::R, s2)) {
                if (a > b) continue;
                push({Op::RAdd, a, b, -1, 0, Sort::R, -1, size, "(" + txt(a) + "+" + txt(b) + ")", 0, ""});
                push({Op::RMul, a, b, -1, 0, Sort::R, -1, size, txt(a) + " . " + txt(b), 0, ""});
            }
        for (int a : of(Sort::R, s1))
            for (int b : of(Sort::R, s2))
                push({Op::RSub, a, b, -1, 0, Sort::R, -1, size, "(" + txt(a) + "-" + txt(b) + ")", 0, ""});
    }
    return out;
}

// The spaces, a column of the record each; `only` keeps the named ones (none: all six).
inline void spaces(World& w, const std::vector<std::string>& only = {}) {
    w.spaces.push_back(std::make_unique<Lane<double, 2>>("d2"));
    w.spaces.push_back(std::make_unique<Lane<double, 3>>("d3"));
    w.spaces.push_back(std::make_unique<Lane<double, 4>>("d4"));
    w.spaces.push_back(std::make_unique<Lane<float, 2>>("f2"));
    w.spaces.push_back(std::make_unique<Lane<float, 3>>("f3"));
    w.spaces.push_back(std::make_unique<Lane<float, 4>>("f4"));
    w.key_spaces = {0};
    if (only.empty()) return;
    std::erase_if(w.spaces, [&](const auto& s) { return std::find(only.begin(), only.end(), s->name) == only.end(); });
    if (w.spaces.size() != only.size()) throw std::invalid_argument("a space named is not one of d2, d3, d4, f2, f3, f4");
    w.key_spaces.clear();
}

// Size 1: the variables (a, b, c, n of the vectors; r, s of the reals) and the constants 0, 1, 2.
inline void atoms(World& w, bool merge) {
    std::vector<Term> first;
    const char* vn[] = {"a", "b", "c", "n"};
    for (int i = 0; i < 4; ++i) first.push_back({Op::VarV, -1, -1, -1, double(i), Sort::V, -1, 1, vn[i], 0, ""});
    first.push_back({Op::VarR, -1, -1, -1, 4, Sort::R, -1, 1, "r", 0, ""});
    first.push_back({Op::VarR, -1, -1, -1, 5, Sort::R, -1, 1, "s", 0, ""});
    for (double k : {0.0, 1.0, 2.0}) first.push_back({Op::ConstR, -1, -1, -1, k, Sort::R, -1, 1, k == 0 ? "0" : k == 1 ? "1" : "2", 0, ""});
    for (auto& t : first) t.sexp = sexp_of(w, t);
    w.add(first, merge);
}

}  // namespace rsc::vector
