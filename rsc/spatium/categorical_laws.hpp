// Laws of the distributions sized at run time (spaces/categorical.hpp), found by enumeration: terms over the
// closed forms, evaluated in three arithmetics, equal ones merged, the rest read off as laws by
// rsc/core/law_engine.hpp. What this file gives the engine is the signature, the lanes and the terms of each size.
//
//   Sorts   V a vector (a score vector, a distribution, the ones), S a number
//   Ops     softmax(v)  vadd(u, w)  dot(u, w)  bc(p, q)  h2(p, q)  sadd(a, b)  smul(a, b)   and the constants 0, 1
//   Lanes   double, float, and Interval<double>: the same functions over each scalar. The interval lane carries the
//           half-width of every value, so two terms are equal there where their enclosures meet (no tolerance);
//           the other lanes are judged by the engine's tolerance. `enclosure = false` judges the interval lane by it too.
//   Tuples  (x, y, p, q) of length 6: drawn, then moved by a breaker (equal inputs, zeros, long scores, one-hot
//           distributions, a large common offset) so a law that holds only in general position does not survive.
#pragma once

#include "../core/law_engine.hpp"

#include <spatium/core/interval.hpp>
#include <spatium/spaces/categorical.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

namespace rsc::categorical {

enum class Op { VarV, OnesV, Softmax, VAdd, Dot, Bc, H2, SAdd, SMul, SConst };
enum class Sort { V, S };

struct Sig {
    using Op = categorical::Op;
    using Sort = categorical::Sort;
    static bool is_var(Op o) { return o == Op::VarV; }
    static bool is_const(Op o) { return o == Op::SConst; }
    static bool is_mul(Op o) { return o == Op::SMul; }
    static bool is_add(Op o) { return o == Op::SAdd; }
    static bool ordered(Sort) { return false; }
    static bool interesting(const laws::Term<Sig>& t) {
        return t.text.find("softmax") != std::string::npos || t.text.find("bc(") != std::string::npos ||
               t.text.find("h2(") != std::string::npos;
    }
};
using Term = laws::Term<Sig>;
using Rows = laws::Rows;
using World = laws::World<Sig>;

inline constexpr int N = 6, K_WIDE = 48, GROUP = 6, GROUPS = 6, K = K_WIDE + GROUP * GROUPS;
using I = spatium::Interval<double>;

// One lane: the tuples in T, a value per term per tuple, its coordinates (midpoints, and half-widths for I).
template<class T>
struct Lane final : laws::Space<Sig> {
    using Vec = std::vector<T>;
    using Val = std::variant<std::monostate, Vec, T>;
    bool enclosure = true;
    std::vector<std::array<Vec, 4>> in;   // x, y, p, q
    std::vector<std::vector<Val>> vals, staged_vals;

    Lane(std::string n, bool enclosed) : enclosure(enclosed) {
        name = std::move(n);
        using D = std::vector<double>;
        std::mt19937_64 rng(5);
        std::normal_distribution<double> g(0, 1);
        auto draw = [&](double s) { D v(N); for (auto& e : v) e = s * g(rng); return v; };
        auto dist = [](const D& z) { D p(z.size()); spatium::softmax<double>(z, p); return p; };
        auto scaled = [](D v, double s) { for (auto& e : v) e *= s; return v; };
        for (int t = 0; t < K; ++t) {
            D x = draw(1), y = draw(1), p = dist(draw(1)), q = dist(draw(1));
            if (t >= K_WIDE)
                switch ((t - K_WIDE) / GROUP) {
                case 0: y = x; q = p; break;                                                       // equal inputs
                case 1: x.assign(N, 0); y.assign(N, 0); break;                                     // zeros: the uniform distribution
                case 2: x = scaled(x, 10); y = scaled(y, 10); break;                               // long scores
                case 3: x = scaled(x, 30); y = scaled(y, 30); p = dist(scaled(draw(1), 30)); q = dist(scaled(draw(1), 30)); break;
                case 4: { D e(N, 0); e[std::size_t(t % N)] = 40; p = dist(e); q = dist(scaled(e, 0.5)); break; }   // one-hot
                default: for (auto& e : x) e += 500; for (auto& e : y) e += 500; break;           // a large common offset
                }
            auto lift = [](const D& v) { Vec o; for (double e : v) o.push_back(T(e)); return o; };
            in.push_back({lift(x), lift(y), lift(p), lift(q)});
        }
    }

    static bool coord(const T& v, double& mid, double& rad) {
        if constexpr (std::is_same_v<T, I>) {
            if (!std::isfinite(v.lo) || !std::isfinite(v.hi)) return false;
            mid = v.mid(), rad = v.width() / 2;
        } else {
            if (!std::isfinite(v)) return false;
            mid = double(v), rad = 0;
        }
        return true;
    }

    void evaluate(const Term& t, std::vector<Val>& out, Rows& rows) const {
        out.assign(K, Val{});
        rows.at.assign(K, {});
        if (enclosure && std::is_same_v<T, I>) rows.rad.assign(K, {});
        rows.count = 0;
        auto vec = [&](int a, int x) -> const Vec& { return std::get<Vec>(vals[std::size_t(a)][std::size_t(x)]); };
        auto num = [&](int a, int x) -> const T& { return std::get<T>(vals[std::size_t(a)][std::size_t(x)]); };
        auto undef = [&](int a, int x) { return a >= 0 && vals[std::size_t(a)][std::size_t(x)].index() == 0; };
        for (int x = 0; x < K; ++x) {
            if (undef(t.a, x) || undef(t.b, x)) continue;
            auto& o = out[std::size_t(x)];
            switch (t.op) {
            case Op::VarV: o = in[std::size_t(x)][std::size_t(t.k)]; break;
            case Op::OnesV: o = Vec(N, T(1)); break;
            case Op::Softmax: { Vec p(vec(t.a, x).size()); spatium::softmax<T>(vec(t.a, x), p); o = std::move(p); break; }
            case Op::VAdd: { Vec s = vec(t.a, x); for (std::size_t i = 0; i < s.size(); ++i) s[i] = s[i] + vec(t.b, x)[i]; o = std::move(s); break; }
            case Op::Dot: { T s{}; for (std::size_t i = 0; i < vec(t.a, x).size(); ++i) s = s + vec(t.a, x)[i] * vec(t.b, x)[i]; o = s; break; }
            case Op::Bc: o = spatium::bhattacharyya<T>(vec(t.a, x), vec(t.b, x)); break;
            case Op::H2: o = spatium::hellinger2<T>(vec(t.a, x), vec(t.b, x)); break;
            case Op::SAdd: o = T(num(t.a, x) + num(t.b, x)); break;
            case Op::SMul: o = T(num(t.a, x) * num(t.b, x)); break;
            case Op::SConst: o = T(t.k); break;
            }
            std::vector<double> mid, rad;
            bool ok = true;
            auto add = [&](const T& v) { double m = 0, r = 0; ok = ok && coord(v, m, r); mid.push_back(m), rad.push_back(r); };
            if (o.index() == 2) add(std::get<T>(o));
            else if (o.index() == 1) for (const T& v : std::get<Vec>(o)) add(v);
            if (!ok) { o = Val{}; continue; }
            rows.at[std::size_t(x)] = std::move(mid);
            if (!rows.rad.empty()) rows.rad[std::size_t(x)] = std::move(rad);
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
};

// The same term in prefix form, the way a law is written and read back.
inline std::string sexp_of(const World& w, const Term& t) {
    auto a = [&](int i) { return " " + w.pool[std::size_t(i)].sexp; };
    switch (t.op) {
    case Op::VarV: case Op::OnesV: return t.text;
    case Op::SConst: return t.k == 0 ? "0" : "1";
    case Op::Softmax: return "(softmax" + a(t.a) + ")";
    case Op::VAdd: return "(vadd" + a(t.a) + a(t.b) + ")";
    case Op::Dot: return "(dot" + a(t.a) + a(t.b) + ")";
    case Op::Bc: return "(bc" + a(t.a) + a(t.b) + ")";
    case Op::H2: return "(h2" + a(t.a) + a(t.b) + ")";
    case Op::SAdd: return "(sadd" + a(t.a) + a(t.b) + ")";
    case Op::SMul: return "(smul" + a(t.a) + a(t.b) + ")";
    }
    return "?";
}

// The terms of one size, built from the kept terms of the sizes below.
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
    for (int a : of(Sort::V, size - 1)) push({Op::Softmax, a, -1, -1, 0, Sort::V, -1, size, "softmax(" + txt(a) + ")", 0, ""});
    for (int s1 = 1; s1 <= size - 2; ++s1) {
        const int s2 = size - 1 - s1;
        for (int a : of(Sort::V, s1))
            for (int b : of(Sort::V, s2)) {
                push({Op::Dot, a, b, -1, 0, Sort::S, -1, size, "dot(" + txt(a) + "," + txt(b) + ")", 0, ""});
                push({Op::Bc, a, b, -1, 0, Sort::S, -1, size, "bc(" + txt(a) + "," + txt(b) + ")", 0, ""});
                push({Op::H2, a, b, -1, 0, Sort::S, -1, size, "h2(" + txt(a) + "," + txt(b) + ")", 0, ""});
                if (a < b) push({Op::VAdd, a, b, -1, 0, Sort::V, -1, size, "(" + txt(a) + "+" + txt(b) + ")", 0, ""});
            }
        for (int a : of(Sort::S, s1))
            for (int b : of(Sort::S, s2))
                if (a <= b && !(w.pool[std::size_t(a)].op == Op::SConst && w.pool[std::size_t(b)].op == Op::SConst)) {
                    push({Op::SAdd, a, b, -1, 0, Sort::S, -1, size, "(" + txt(a) + "+" + txt(b) + ")", 0, ""});
                    push({Op::SMul, a, b, -1, 0, Sort::S, -1, size, txt(a) + "*" + txt(b), 0, ""});
                }
    }
    return out;
}

// The lanes, a column of the matrix each; `only` keeps the named ones (none: all three).
inline void lanes(World& w, bool enclosure = true, const std::vector<std::string>& only = {}) {
    w.spaces.push_back(std::make_unique<Lane<double>>("double", enclosure));
    w.spaces.push_back(std::make_unique<Lane<float>>("float", enclosure));
    w.spaces.push_back(std::make_unique<Lane<I>>("interval", enclosure));
    w.key_spaces = {0};
    if (only.empty()) return;
    std::erase_if(w.spaces, [&](const auto& s) { return std::find(only.begin(), only.end(), s->name) == only.end(); });
    if (w.spaces.size() != only.size()) throw std::invalid_argument("a lane named is not one of double, float, interval");
    w.key_spaces.clear();
}

// Size 1: the variables and the constants.
inline void atoms(World& w, bool merge) {
    std::vector<Term> first;
    const char* vn[] = {"x", "y", "p", "q"};
    for (int i = 0; i < 4; ++i) first.push_back({Op::VarV, -1, -1, -1, double(i), Sort::V, -1, 1, vn[i], 0, ""});
    first.push_back({Op::OnesV, -1, -1, -1, 0, Sort::V, -1, 1, "1v", 0, ""});
    first.push_back({Op::SConst, -1, -1, -1, 0.0, Sort::S, -1, 1, "0", 0, ""});
    first.push_back({Op::SConst, -1, -1, -1, 1.0, Sort::S, -1, 1, "1", 0, ""});
    for (auto& t : first) t.sexp = sexp_of(w, t);
    w.add(first, merge);
}

// Every term up to `max_size`, merged; `report(w, K, max_size)` prints the laws.
inline void discover(World& w, int max_size, bool enclosure = true) {
    lanes(w, enclosure);
    atoms(w, true);
    for (int size = 2; size <= max_size; ++size) w.add(level(w, size));
}

// A side of a law in prefix form, read into the world's pool (once per form) and its index returned.
class Reader {
public:
    explicit Reader(World& w) : w_(w) {
        for (int i = 0; i < int(w.pool.size()); ++i) known_[w.pool[std::size_t(i)].sexp] = i;
    }
    int operator()(const std::string& side) { std::size_t at = 0; return read(side, at); }

private:
    World& w_;
    std::map<std::string, int> known_;

    int read(const std::string& src, std::size_t& at) {
        while (at < src.size() && src[at] == ' ') ++at;
        const std::size_t start = at;
        if (at >= src.size()) throw std::runtime_error("a side ends early: " + src);
        if (src[at] != '(') {
            while (at < src.size() && src[at] != ' ' && src[at] != ')') ++at;
            const auto it = known_.find(src.substr(start, at - start));
            if (it == known_.end()) throw std::runtime_error("unknown atom " + src.substr(start, at - start));
            return it->second;
        }
        std::size_t e = ++at;
        while (e < src.size() && src[e] != ' ' && src[e] != ')') ++e;
        const std::string op = src.substr(at, e - at);
        at = e;
        std::vector<int> args;
        for (;;) {
            while (at < src.size() && src[at] == ' ') ++at;
            if (at >= src.size()) throw std::runtime_error("unclosed form in " + src);
            if (src[at] == ')') { ++at; break; }
            args.push_back(read(src, at));
        }
        const std::string form = src.substr(start, at - start);
        if (const auto it = known_.find(form); it != known_.end()) return it->second;
        static const std::map<std::string, std::tuple<Op, Sort, std::size_t>> ops = {
            {"softmax", {Op::Softmax, Sort::V, 1}}, {"vadd", {Op::VAdd, Sort::V, 2}}, {"dot", {Op::Dot, Sort::S, 2}},
            {"bc", {Op::Bc, Sort::S, 2}},           {"h2", {Op::H2, Sort::S, 2}},     {"sadd", {Op::SAdd, Sort::S, 2}},
            {"smul", {Op::SMul, Sort::S, 2}}};
        const auto it = ops.find(op);
        if (it == ops.end()) throw std::runtime_error("unknown operation " + op);
        const auto [o, sort, arity] = it->second;
        if (args.size() != arity) throw std::runtime_error(op + " takes " + std::to_string(arity) + " arguments: " + form);
        Term t{};
        t.op = o, t.sort = sort;
        t.text = t.sexp = form;
        t.a = args[0], t.b = arity > 1 ? args[1] : -1;
        w_.add({t}, false);
        return known_[form] = int(w_.pool.size()) - 1;
    }
};

}  // namespace rsc::categorical
