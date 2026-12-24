// Laws of the library's spaces, found by enumeration with no concept told.
//
// Terms are built over the operations of core/access.hpp and a little arithmetic, typed by sort:
//
//   R a number, P a point, V@x a tangent at the point term x
//   log(x, y): V@x   exp(x, v@x): P   g_x(u@x, w@x): R   d(x, y): R
//   2v, v/2, -v, u + w (one base)     a + b, a * b, the constants 0, 1/2, 2
//
// and by a number's degree in length (d and log 1, g the sum of its tangents', a constant 0):
// numbers of different degree are never added or compared, so "d <= 4", a fact about where a
// sampler puts its points, cannot be written.
//
// Every term is evaluated on every space of the connectivity matrix (tests/connectivity/probes.hpp)
// on the same tuples (p, q, r, u, w): drawn by the space's sampler, then moved by a breaker so that
// what holds only in general position or at one scale does not survive -- each subset of q, r, u, w
// drawn toward p, coincident and aligned inputs, and tangents made long enough to pass any cut
// locus here. Built bottom up by size, a term equal to an older one wherever both are defined is
// merged into it, and the merge is a law of every space; of the terms kept, a pair equal or
// ordered on some spaces is a law of those spaces. A law that is an instance of a smaller one, or
// follows from smaller ones by equality, congruence or a constant factor, is not reported.
//
// The enumeration and the merge, the laws and their pruning are rsc/core/law_engine.hpp; this file is what
// spatium gives it: the sorts and operations above, the spaces of the matrix, the breaker, the terms of each size.
//
// What it finds is JSON: the spaces, the laws with the spaces each holds on and is defined on, and the operations a
// space's types do not have. `discover` keeps it as the record, laws.json, with what reads it: laws-report.md (the
// classes of spaces the laws draw, each against the library's concepts in graph.json) and tasks.json (a space that
// breaks laws nearly all its neighbours keep, arithmetic a tangent lacks). The survey is dear and is run when a branch
// is grown; `hold` is the regression, a column per space, and `changed` names the columns a revision's change reaches.
//
//   rsc_laws [max size] [derivations.jsonl]   the second writes each law the closure derived, with its chain
#include "probes.hpp"

#include "../core/law_engine.hpp"
#include "../core/law_map.hpp"
#include "../core/coverage.hpp"
#include "../core/tree_search.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <cctype>
#include <chrono>
#include <set>
#include <filesystem>
#include <bit>
#include <cstdint>
#include <functional>
#include <typeinfo>
#include <iostream>
#include <stdexcept>
#include <map>
#include <memory>
#include <numeric>
#include <span>
#include <random>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

namespace laws {

using namespace connectivity;

enum class Op { VarP, VarV, Log, Exp, G, Dist, Scale, Neg, VAdd, RAdd, RMul, RConst };
enum class Sort { R, P, V };

bool space_ops(const std::string& t);

struct Sig {
    using Op = laws::Op;
    using Sort = laws::Sort;
    static bool is_var(Op o) { return o == Op::VarP || o == Op::VarV; }
    static bool is_const(Op o) { return o == Op::RConst; }
    static bool is_mul(Op o) { return o == Op::RMul; }
    static bool is_add(Op o) { return o == Op::RAdd; }
    static bool ordered(Sort s) { return s == Sort::R; }
    static bool interesting(const rsc::laws::Term<Sig>& t) { return space_ops(t.text); }
};
using Term = rsc::laws::Term<Sig>;
using Rows = rsc::laws::Rows;
using World = rsc::laws::World<Sig>;

constexpr int K_WIDE = 192;    // tuples (p, q, r, u, w) per space at the sampler's scale
constexpr int GROUP = 12;      // then the breaker's, a group of each kind:
constexpr int SHRINKS = 15;    //   each nonempty subset of {q, r, u, w} drawn toward p, to a fiftieth
constexpr int DEGENERATE = 5;  //   r = q, q = p, u = log(p, q), w = log(p, r), r = exp(p, u)
constexpr int ALIGNED = 22;    //   u or w along log(p, q) or log(p, r), at -2, -1, -1/2, 1/2, 1, 2 (less two above)
constexpr int LONG = 3;        //   u, w, or the way to q made 8 long in the space's own metric
constexpr int K = K_WIDE + GROUP * (SHRINKS + DEGENERATE + ALIGNED + LONG);
constexpr double TOL = 1e-6;

template<std::size_t N> void flat(const Vec<double, N>& v, std::vector<double>& out) {
    for (std::size_t i = 0; i < N; ++i) out.push_back(v[i]);
}
template<std::size_t R_, std::size_t C_> void flat(const Matrix<double, R_, C_>& m, std::vector<double>& out) {
    for (std::size_t i = 0; i < R_; ++i)
        for (std::size_t j = 0; j < C_; ++j) out.push_back(m(i, j));
}
template<class A, class B> void flat(const spatium::product_detail::Pair<A, B>& p, std::vector<double>& out) {
    flat(p.first, out);
    flat(p.second, out);
}

bool rows_eq(const Rows& x, const Rows& y) { return rsc::laws::rows_eq(x, y, TOL); }

// The breaker's moves, each one change of a tuple (p, q, r, u, w): what a group of the fixed breaker applies, and what
// the search composes.
constexpr int TOWARD = 0;      //   0, 1: q or r drawn toward p, to a fiftieth
constexpr int SHRINK_V = 2;    //   2, 3: u or w made a fiftieth
constexpr int COINCIDE = 4;    //   4..8: r = q, q = p, u = log(p, q), w = log(p, r), r = exp(p, u)
constexpr int ALIGN = 9;       //   9..30: u or w along log(p, q) or log(p, r), at -2, -1, -1/2, 1/2, 1, 2 (less two above)
constexpr int LENGTHEN = 31;   //   31..33: u, w, or the way to q made 8 long in the space's own metric
constexpr int MOVES = 34;

// Tuples the search broke a recorded law on, kept as inputs of the matrix after the fixed breaker's: a space, one of
// the sampler's tuples, and the moves (written by `rsc_laws break ... --emit`, shortest per space and law).
struct Found { const char* space; int start; std::vector<int> moves; };
const std::vector<Found> found = {
#include "breaks.inc"
};

// A space the search can break: the pool's terms evaluated on one tuple, a sampler's tuple moved by a sequence of moves.
struct Breakable : rsc::laws::Space<Sig> {
    virtual int starts() const = 0;   // the sampler's tuples, before the breaker's
    // the coordinates of each term of `pool` on that tuple; empty where a term is not defined there
    virtual std::vector<std::vector<double>> probe(const std::vector<Term>& pool, int start, const std::vector<int>& moves) const = 0;
};

template<class Spc>
struct Impl final : Breakable {
    using S = decltype(Spc::template make<double>());
    using PT = P<S>;
    using VT = V<S>;
    struct PW { PT x; };
    struct VW { VT x; };
    using Val = std::variant<std::monostate, PW, VW, double>;
    S s = Spc::template make<double>();
    std::vector<std::vector<Val>> vals, staged_vals;
    std::vector<std::array<PT, 3>> pts;
    std::vector<std::array<VT, 2>> tans;

    explicit Impl(std::string n) {
        name = std::move(n);
        Rand r;
        std::vector<std::decay_t<decltype(Spc::points(r)[0])>> pd;
        while (pd.size() < 3 * K) for (const auto& x : Spc::points(r)) pd.push_back(x);
        for (int t = 0; t < K; ++t) {
            std::array<PT, 3> P3{PT(pd[3 * t]), PT(pd[3 * t + 1]), PT(pd[3 * t + 2])};
            std::array<VT, 2> V2{VT(Spc::tangent(r, pd[3 * t])), VT(Spc::tangent(r, pd[3 * t]))};
            if (t >= K_WIDE) brake(P3, V2, (t - K_WIDE) / GROUP);
            pts.push_back(P3);
            tans.push_back(V2);
        }
        for (const auto& f : found)
            if (name == f.space) {
                std::array<PT, 3> P3 = pts[std::size_t(f.start)];
                std::array<VT, 2> V2 = tans[std::size_t(f.start)];
                for (int m : f.moves) move(P3, V2, m);
                pts.push_back(P3);
                tans.push_back(V2);
            }
    }

    // One move of the breaker (MOVES above); a move the space cannot make leaves the tuple as it was.
    void move(std::array<PT, 3>& P3, std::array<VT, 2>& V2, int m) const {
        auto lengthen = [&](const VT& v) {
            if constexpr (requires { spaces::metric(s, P3[0], v, v); }) {
                const double n = std::sqrt(double(spaces::metric(s, P3[0], v, v)));
                return n > 0 ? VT(v * (8.0 / n)) : v;
            } else return v;
        };
        try {
            if (m < SHRINK_V) P3[m + 1] = PT(spaces::exp_map(s, P3[0], VT(spaces::log_map(s, P3[0], P3[m + 1])), 0.02));
            else if (m < COINCIDE) V2[m - SHRINK_V] = VT(V2[m - SHRINK_V] * 0.02);
            else if (m < ALIGN) {
                switch (m - COINCIDE) {
                case 0: P3[2] = P3[1]; break;
                case 1: P3[1] = P3[0]; break;
                case 2: V2[0] = VT(spaces::log_map(s, P3[0], P3[1])); break;
                case 3: V2[1] = VT(spaces::log_map(s, P3[0], P3[2])); break;
                default: P3[2] = PT(spaces::exp_map(s, P3[0], V2[0], 1.0)); break;
                }
            } else if (m < LENGTHEN) {
                static const double alphas[] = {-2, -1, -0.5, 0.5, 1, 2};
                std::vector<std::tuple<int, int, double>> kinds;   // (tangent, point, alpha)
                for (int tv = 0; tv < 2; ++tv)
                    for (int pt = 1; pt < 3; ++pt)
                        for (double al : alphas)
                            if (!(al == 1 && tv + 1 == pt)) kinds.emplace_back(tv, pt, al);
                const auto [tv, pt, al] = kinds[std::size_t(m - ALIGN)];
                V2[tv] = VT(VT(spaces::log_map(s, P3[0], P3[pt])) * al);
            } else {
                switch (m - LENGTHEN) {
                case 0: V2[0] = lengthen(V2[0]); break;
                case 1: V2[1] = lengthen(V2[1]); break;
                default: P3[1] = PT(spaces::exp_map(s, P3[0], lengthen(VT(spaces::log_map(s, P3[0], P3[1]))), 1.0)); break;
                }
            }
        } catch (...) {}
    }

    // The fixed breaker: group g of the tuples past the sampler's -- each nonempty subset of {q, r, u, w} shrunk, then
    // one move each of the others.
    void brake(std::array<PT, 3>& P3, std::array<VT, 2>& V2, int g) const {
        if (g < SHRINKS) {
            for (int bit = 0; bit < 4; ++bit)
                if ((g + 1) >> bit & 1) move(P3, V2, bit);
        } else move(P3, V2, COINCIDE + (g - SHRINKS));
    }

    const Val& arg(int a, int x) const { return vals[a][x]; }

    // One term on one tuple, its arguments read through `get`; undefined (monostate) where the space has no answer.
    template<class Get> Val apply(const Term& t, Get&& get, const std::array<PT, 3>& P3, const std::array<VT, 2>& V2) const {
        if ((t.a >= 0 && get(t.a).index() == 0) || (t.b >= 0 && get(t.b).index() == 0) || (t.c >= 0 && get(t.c).index() == 0))
            return Val{};
        const auto p = [&](int a) -> const PT& { return std::get<PW>(get(a)).x; };
        const auto v = [&](int a) -> const VT& { return std::get<VW>(get(a)).x; };
        const auto rv = [&](int a) { return std::get<double>(get(a)); };
        try {
            switch (t.op) {
            case Op::VarP: return PW{P3[std::size_t(t.k)]};
            case Op::VarV: return VW{V2[std::size_t(t.k)]};
            case Op::Log: return VW{VT(spaces::log_map(s, p(t.a), p(t.b)))};
            case Op::Exp: return PW{PT(spaces::exp_map(s, p(t.a), v(t.b), 1.0))};
            case Op::G:
                if constexpr (requires { spaces::metric(s, p(t.a), v(t.b), v(t.c)); })
                    return double(spaces::metric(s, p(t.a), v(t.b), v(t.c)));
                return Val{};
            case Op::Dist:
                if constexpr (requires { spaces::distance(s, p(t.a), p(t.b)); })
                    return double(spaces::distance(s, p(t.a), p(t.b)));
                return Val{};
            case Op::Scale: return VW{VT(v(t.a) * t.k)};
            // -v as v * -1: a matrix tangent has no unary minus, which missing() reports
            case Op::Neg: return VW{VT(v(t.a) * -1.0)};
            case Op::VAdd: return VW{VT(v(t.a) + v(t.b))};
            case Op::RAdd: return rv(t.a) + rv(t.b);
            case Op::RMul: return rv(t.a) * rv(t.b);
            case Op::RConst: return t.k;
            }
        } catch (...) {}
        return Val{};
    }
    // A value's coordinates; false (and the value dropped) where one is not finite.
    static bool coords(Val& x, std::vector<double>& c) {
        c.clear();
        if (x.index() == 0) return false;
        std::visit([&](const auto& z) {
            using Z = std::decay_t<decltype(z)>;
            if constexpr (std::is_same_v<Z, double>) c.push_back(z);
            else if constexpr (!std::is_same_v<Z, std::monostate>) flat(z.x, c);
        }, x);
        if (std::all_of(c.begin(), c.end(), [](double y) { return std::isfinite(y); })) return true;
        x = Val{};
        c.clear();
        return false;
    }

    void evaluate(const Term& t, std::vector<Val>& out, Rows& rows) const {
        const int n = int(pts.size());
        out.assign(std::size_t(n), Val{});
        rows.at.assign(std::size_t(n), {});
        rows.count = 0;
        for (int x = 0; x < n; ++x) {
            out[x] = apply(t, [&](int a) -> const Val& { return arg(a, x); }, pts[x], tans[x]);
            if (coords(out[x], rows.at[x])) ++rows.count;
        }
    }

    int starts() const override { return K_WIDE; }
    std::vector<std::vector<double>> probe(const std::vector<Term>& pool, int start, const std::vector<int>& moves) const override {
        std::array<PT, 3> P3 = pts[std::size_t(start)];
        std::array<VT, 2> V2 = tans[std::size_t(start)];
        for (int m : moves) move(P3, V2, m);
        std::vector<Val> got(pool.size());
        std::vector<std::vector<double>> out(pool.size());
        for (std::size_t i = 0; i < pool.size(); ++i) {
            got[i] = apply(pool[i], [&](int a) -> const Val& { return got[std::size_t(a)]; }, P3, V2);
            coords(got[i], out[i]);
        }
        return out;
    }

    void stage(const std::vector<Term>& batch) override {
        staged_vals.assign(batch.size(), {});
        staged.assign(batch.size(), {});
        for (std::size_t i = 0; i < batch.size(); ++i) evaluate(batch[i], staged_vals[i], staged[i]);
    }
    void accept(std::size_t i) override {
        vals.push_back(std::move(staged_vals[i]));
        pool.push_back(std::move(staged[i]));
    }
    void clear_stage() override { staged_vals.clear(); staged.clear(); }

    std::vector<std::string> missing() const override {
        std::vector<std::string> m;
        if constexpr (!requires(const VT& a) { -a; }) m.push_back("unary minus on a tangent");
        if constexpr (!requires(const VT& a, const VT& b) { a - b; }) m.push_back("difference of two tangents");
        if constexpr (!requires(const VT& a, const VT& b) { a + b; }) m.push_back("sum of two tangents");
        if constexpr (!requires(const VT& a) { a * 2.0; }) m.push_back("a tangent times a number");
        if constexpr (!requires(const VT& a) { 2.0 * a; }) m.push_back("a number times a tangent");
        return m;
    }
};

std::string number(double k) { return k == 0.5 ? "1/2" : k == 2 ? "2" : k == -1 ? "-1" : "0"; }

// Prefix form: a variable or a constant itself, else (op args...).
std::string sexp_of(const World& w, const Term& t) {
    auto arg = [&](int i) { return " " + w.pool[i].sexp; };
    switch (t.op) {
    case Op::VarP: case Op::VarV: return t.text;
    case Op::RConst: return number(t.k);
    case Op::Log: return "(log" + arg(t.a) + arg(t.b) + ")";
    case Op::Exp: return "(exp" + arg(t.a) + arg(t.b) + ")";
    case Op::Dist: return "(d" + arg(t.a) + arg(t.b) + ")";
    case Op::G: return "(g" + arg(t.a) + arg(t.b) + arg(t.c) + ")";
    case Op::Scale: return "(scale " + number(t.k) + arg(t.a) + ")";
    case Op::Neg: return "(neg" + arg(t.a) + ")";
    case Op::VAdd: return "(vadd" + arg(t.a) + arg(t.b) + ")";
    case Op::RAdd: return "(add" + arg(t.a) + arg(t.b) + ")";
    case Op::RMul: return "(mul" + arg(t.a) + arg(t.b) + ")";
    }
    return "?";
}

// A term whose degree checks; nullopt where a sum or a comparison would mix degrees.
std::optional<Term> typed(const World& w, Term t) {
    auto D = [&](int i) { return w.pool[i].deg; };
    switch (t.op) {
    case Op::VarV: case Op::Log: case Op::Dist: t.deg = 1; break;
    case Op::Scale: case Op::Neg: t.deg = D(t.a); break;
    case Op::VAdd: if (D(t.a) != D(t.b)) return std::nullopt; t.deg = D(t.a); break;
    case Op::G: t.deg = D(t.b) + D(t.c); break;
    case Op::RAdd: if (D(t.a) != D(t.b)) return std::nullopt; t.deg = D(t.a); break;
    case Op::RMul: t.deg = D(t.a) + D(t.b); break;
    default: t.deg = 0;
    }
    t.sexp = sexp_of(w, t);
    return t;
}

// The terms of one size, from the pool's smaller ones.
std::vector<Term> level(const World& w, int size) {
    std::vector<Term> out;
    const int n = int(w.pool.size());
    auto of = [&](Sort s, int sz) {
        std::vector<int> r;
        for (int i = 0; i < n; ++i)
            if (w.pool[i].sort == s && w.pool[i].size == sz) r.push_back(i);
        return r;
    };
    auto txt = [&](int i) { return w.pool[i].text; };
    auto push = [&](Term t) { if (auto u = typed(w, std::move(t))) out.push_back(std::move(*u)); };
    for (int a : of(Sort::V, size - 1)) {
        const auto& A = w.pool[a];
        if (A.op == Op::Scale || A.op == Op::Neg) continue;   // one layer of scaling
        push({Op::Scale, a, -1, -1, 2.0, Sort::V, A.base, size, "2" + txt(a)});
        push({Op::Scale, a, -1, -1, 0.5, Sort::V, A.base, size, txt(a) + "/2"});
        push({Op::Neg, a, -1, -1, 0, Sort::V, A.base, size, "-" + txt(a)});
    }
    for (int s1 = 1; s1 <= size - 2; ++s1) {
        const int s2 = size - 1 - s1;
        for (int a : of(Sort::P, s1))
            for (int b : of(Sort::P, s2)) {
                push({Op::Dist, a, b, -1, 0, Sort::R, -1, size, "d(" + txt(a) + "," + txt(b) + ")"});
                if (a != b) push({Op::Log, a, b, -1, 0, Sort::V, a, size, "log(" + txt(a) + "," + txt(b) + ")"});
            }
        for (int a : of(Sort::P, s1))
            for (int v : of(Sort::V, s2))
                if (w.pool[v].base == a) push({Op::Exp, a, v, -1, 0, Sort::P, -1, size, "exp(" + txt(a) + "," + txt(v) + ")"});
        for (int a : of(Sort::V, s1))
            for (int b : of(Sort::V, s2))
                if (a < b && w.pool[a].base == w.pool[b].base)
                    push({Op::VAdd, a, b, -1, 0, Sort::V, w.pool[a].base, size, "(" + txt(a) + "+" + txt(b) + ")"});
        for (int a : of(Sort::R, s1))
            for (int b : of(Sort::R, s2))
                if (a <= b) {
                    const bool ca = w.pool[a].op == Op::RConst, cb = w.pool[b].op == Op::RConst;
                    const bool zero = (ca && w.pool[a].k == 0) || (cb && w.pool[b].k == 0);
                    if (!ca && !cb) push({Op::RAdd, a, b, -1, 0, Sort::R, -1, size, "(" + txt(a) + "+" + txt(b) + ")"});
                    if (((ca != cb) || a == b) && !zero) push({Op::RMul, a, b, -1, 0, Sort::R, -1, size, txt(a) + "*" + txt(b)});
                }
    }
    for (int s1 = 1; s1 <= size - 3; ++s1)
        for (int s2 = 1; s1 + s2 <= size - 2; ++s2) {
            const int s3 = size - 1 - s1 - s2;
            for (int x : of(Sort::P, s1))
                for (int u : of(Sort::V, s2))
                    for (int v : of(Sort::V, s3))
                        if (u <= v && w.pool[u].base == x && w.pool[v].base == x)
                            push({Op::G, x, u, v, 0, Sort::R, -1, size, "g_" + txt(x) + "(" + txt(u) + "," + txt(v) + ")"});
        }
    return out;
}

bool space_ops(const std::string& t) {
    return t.find("log") != std::string::npos || t.find("exp") != std::string::npos ||
           t.find("d(") != std::string::npos || t.find("g_") != std::string::npos;
}

// The matrix's spaces, named once by their types: `laws::Impl<the type>` is what the -O0 IR spells, so a function
// reached from a changed line is a space's when its demangled name carries that (see functions_reach). The world is
// built from the same list.
const std::vector<std::string> space_names = {"E1", "E3", "E4", "S1", "S2", "S3", "S7", "H1", "H2", "H4", "S2xE1", "SPD2-logE",
    "SPD2-affine", "Torus-chart", "Torus-typed", "Sphere-implicit", "Sphere-implicit-typed", "S2-derived", "H2-derived",
    "Cylinder-ADL", "S2xH2", "H2xE3", "S2xS2", "SPD2-affinexS2", "CylinderxE3"};
std::map<std::string, std::string> space_type;
template<class... Spcs> struct Spaces {
    static void name() {
        std::size_t i = 0;
        ((space_type[space_names[i++]] = typeid(Spcs).name()), ...);
    }
    static void add(World& w) {
        std::size_t i = 0;
        (w.spaces.push_back(std::make_unique<Impl<Spcs>>(space_names[i++])), ...);
    }
};
using AllSpaces = Spaces<connectivity::E1, connectivity::E3, connectivity::E4, connectivity::S1, connectivity::S2,
                         connectivity::S3, connectivity::S7, connectivity::H1, connectivity::H2, connectivity::H4,
                         connectivity::S2xE1, connectivity::SPDLogE, connectivity::SPDAff, connectivity::TorusChart,
                         connectivity::TorusTyped, connectivity::SphereLevelSet, connectivity::SphereLevelSetTyped,
                         connectivity::S2Derived, connectivity::H2Derived, connectivity::CylinderADL, connectivity::S2xH2,
                         connectivity::H2xE3, connectivity::S2xS2, connectivity::SPDAffxS2, connectivity::CylxE3>;

void all_spaces(World& w) {
    AllSpaces::name();
    AllSpaces::add(w);
    w.key_spaces = {1, 4, 8, 12, 20};   // E3, S2, H2, SPD2-affine, S2xH2: closed forms
}

// Size 1: the variables and constants. p is term 0, where the tangents live.
void atoms(World& w, bool merge) {
    std::vector<Term> first;
    const char* pn[] = {"p", "q", "r"};
    for (int i = 0; i < 3; ++i) first.push_back({Op::VarP, -1, -1, -1, double(i), Sort::P, -1, 1, pn[i]});
    first.push_back({Op::RConst, -1, -1, -1, 0.0, Sort::R, -1, 1, "0"});
    first.push_back({Op::RConst, -1, -1, -1, 0.5, Sort::R, -1, 1, "1/2"});
    first.push_back({Op::RConst, -1, -1, -1, 2.0, Sort::R, -1, 1, "2"});
    for (auto& t : first) t.sexp = t.op == Op::RConst ? number(t.k) : t.text;
    w.add(first, merge);
    w.add({{Op::VarV, -1, -1, -1, 0.0, Sort::V, 0, 1, "u", 1, "u"}, {Op::VarV, -1, -1, -1, 1.0, Sort::V, 0, 1, "w", 1, "w"}}, merge);
}

int run(int max_size, const char* derivations = nullptr) {
    World w;
    w.tol = TOL;
    all_spaces(w);
    atoms(w, true);
    for (int size = 2; size <= max_size; ++size) {
        w.add(level(w, size));
        std::fprintf(stderr, "size %d: %zu terms kept, %zu merged\n", size, w.pool.size(), w.ghosts.size());
    }
    return rsc::laws::report(w, K, max_size, derivations);
}

// What the spaces hold up to a size, cell by cell (law_engine `held`): every fact relating two terms on each space it
// holds on, the laws a record keeps and the ones that follow from them alike -- the capability of an energy. Every
// spelling is enumerated, nothing merged: which terms a merged enumeration builds depends on the values (a defect that
// keeps two terms apart on one space breeds terms that count on all), so only this universe compares two states.
int held(int max_size) {
    World w;
    w.tol = TOL;
    all_spaces(w);
    atoms(w, false);
    for (int size = 2; size <= max_size; ++size) w.add(level(w, size), false);
    const auto h = rsc::laws::held(w);
    std::printf("{\"max_size\": %d, \"terms\": %zu, \"merged\": %zu, \"held\": %zu, \"per_space\": {", max_size, w.pool.size(),
                w.ghosts.size(), h.total);
    for (std::size_t k = 0; k < w.spaces.size(); ++k)
        std::printf("%s\"%s\": %zu", k ? ", " : "", w.spaces[k]->name.c_str(), h.per_space[k]);
    std::printf("}}\n");
    return 0;
}

// Laws read back, one a line on stdin -- an id, the left side, the relation, the right side, in
// prefix form, tab-separated -- and evaluated on the named spaces alone: for each, an id and on
// which of those spaces it holds and is defined. What `discover` found once is checked again column
// by column, so a change pays for the spaces it touches, not for the whole enumeration.
// With `record`, the laws are read from that file instead and compared with where it says they held (`hold`), on
// every space when none is named.
std::function<int(const std::string&)> reader(World& w);

int check(const std::vector<std::string>& only, const char* record = nullptr) {
    World w;
    w.tol = TOL;
    all_spaces(w);
    if (!(record && only.empty()))
        std::erase_if(w.spaces, [&](const auto& s) { return std::find(only.begin(), only.end(), s->name) == only.end(); });
    if (!(record && only.empty()) && w.spaces.size() != only.size()) {
        std::fprintf(stderr, "rsc_laws check: a space named is not one of the matrix's\n");
        return 2;
    }
    w.key_spaces.clear();
    atoms(w, false);
    const auto read = reader(w);
    return record ? rsc::laws::hold(w, record, read) : rsc::laws::check(w, read);
}

// A law's side in prefix form read into the world's pool, each subterm once; the pool starts with the atoms.
std::function<int(const std::string&)> reader(World& w) {
    auto known = std::make_shared<std::map<std::string, int>>();
    for (int i = 0; i < int(w.pool.size()); ++i) (*known)[w.pool[i].sexp] = i;
    auto parse = std::make_shared<std::function<int(const std::string&, std::size_t&)>>();
    *parse = [&w, known, p = parse.get()](const std::string& src, std::size_t& at) -> int {
        auto& parse = *p;
        while (at < src.size() && src[at] == ' ') ++at;
        std::size_t start = at;
        if (src[at] != '(') {
            while (at < src.size() && src[at] != ' ' && src[at] != ')') ++at;
            const auto it = known->find(src.substr(start, at - start));
            if (it == known->end()) throw std::runtime_error("unknown atom " + src.substr(start, at - start));
            return it->second;
        }
        ++at;
        std::size_t e = at;
        while (src[e] != ' ') ++e;
        const std::string op = src.substr(at, e - at);
        at = e;
        double k = 0;
        if (op == "scale") {
            while (src[at] == ' ') ++at;
            std::size_t f = at;
            while (src[f] != ' ') ++f;
            const std::string num = src.substr(at, f - at);
            k = num == "1/2" ? 0.5 : std::stod(num);
            at = f;
        }
        std::vector<int> args;
        for (;;) {
            while (src[at] == ' ') ++at;
            if (src[at] == ')') { ++at; break; }
            args.push_back(parse(src, at));
        }
        const std::string form = src.substr(start, at - start);
        if (auto it = known->find(form); it != known->end()) return it->second;
        Term t{};
        t.k = k;
        t.text = form;
        t.sexp = form;
        auto A = [&](int i) { return i < int(args.size()) ? args[i] : -1; };
        t.a = A(0); t.b = A(1); t.c = A(2);
        if (op == "log") { t.op = Op::Log; t.sort = Sort::V; t.base = t.a; }
        else if (op == "exp") { t.op = Op::Exp; t.sort = Sort::P; }
        else if (op == "d") { t.op = Op::Dist; t.sort = Sort::R; }
        else if (op == "g") { t.op = Op::G; t.sort = Sort::R; }
        else if (op == "scale") { t.op = Op::Scale; t.sort = Sort::V; t.base = w.pool[t.a].base; }
        else if (op == "neg") { t.op = Op::Neg; t.sort = Sort::V; t.base = w.pool[t.a].base; }
        else if (op == "vadd") { t.op = Op::VAdd; t.sort = Sort::V; t.base = w.pool[t.a].base; }
        else if (op == "add") { t.op = Op::RAdd; t.sort = Sort::R; }
        else if (op == "mul") { t.op = Op::RMul; t.sort = Sort::R; }
        else throw std::runtime_error("unknown operation " + op);
        w.add({t}, false);
        (*known)[form] = int(w.pool.size()) - 1;
        return int(w.pool.size()) - 1;
    };
    return [parse](const std::string& side) {
        std::size_t at = 0;
        return (*parse)(side, at);
    };
}

// ── The record: laws.json and what reads it ─────────────────────────────────

// The headers each space of the matrix lives in; their #include closure is what a change must touch for the space's
// column to be asked again. tests/connectivity/probes.hpp and this file are in every column.
const std::vector<std::pair<std::string, std::vector<std::string>>> space_headers = {
    {"E1", {"spaces/euclidean.hpp"}}, {"E3", {"spaces/euclidean.hpp"}}, {"E4", {"spaces/euclidean.hpp"}},
    {"S1", {"spaces/sphere.hpp"}}, {"S2", {"spaces/sphere.hpp"}}, {"S3", {"spaces/sphere.hpp"}}, {"S7", {"spaces/sphere.hpp"}},
    {"H1", {"spaces/hyperbolic.hpp"}}, {"H2", {"spaces/hyperbolic.hpp"}}, {"H4", {"spaces/hyperbolic.hpp"}},
    {"S2xE1", {"spaces/product.hpp", "spaces/sphere.hpp", "spaces/euclidean.hpp"}},
    {"SPD2-logE", {"spaces/spd.hpp"}}, {"SPD2-affine", {"spaces/spd.hpp"}},
    {"Torus-chart", {"spaces/parametric.hpp"}}, {"Torus-typed", {"spaces/parametric.hpp"}},
    {"Sphere-implicit", {"spaces/implicit.hpp"}}, {"Sphere-implicit-typed", {"spaces/implicit.hpp"}},
    {"S2-derived", {"spaces/metric_chart.hpp"}}, {"H2-derived", {"spaces/metric_chart.hpp"}},
    {"Cylinder-ADL", {"core/access.hpp"}},
    {"S2xH2", {"spaces/product.hpp", "spaces/sphere.hpp", "spaces/hyperbolic.hpp"}},
    {"H2xE3", {"spaces/product.hpp", "spaces/hyperbolic.hpp", "spaces/euclidean.hpp"}},
    {"S2xS2", {"spaces/product.hpp", "spaces/sphere.hpp"}},
    {"SPD2-affinexS2", {"spaces/product.hpp", "spaces/spd.hpp", "spaces/sphere.hpp"}},
    {"CylinderxE3", {"spaces/product.hpp", "spaces/euclidean.hpp"}},
};
// The matrix's spaces that are nodes of graph.json, where the library's concepts can be read.
const std::vector<std::pair<std::string, std::string>> graph_types = {
    {"E1", "Euclidean<1>"}, {"E3", "Euclidean<3>"}, {"E4", "Euclidean<4>"}, {"S1", "Sphere<1>"}, {"S2", "Sphere<2>"},
    {"S3", "Sphere<3>"}, {"S7", "Sphere<7>"}, {"H1", "Hyperbolic<1>"}, {"H2", "Hyperbolic<2>"}, {"H4", "Hyperbolic<4>"},
    {"SPD2-logE", "SPD<2>"}, {"SPD2-affine", "SPDAffineInvariant<2>"}, {"Sphere-implicit", "SphereLevelSet"},
    {"Sphere-implicit-typed", "SphereLevelSetTyped"}, {"SPD2-affinexS2", "SPDAffxS2"},
};
// A space breaking a law is a task when the law holds on at least this share of where it is defined.
constexpr double NEIGHBOURS = 0.8;

std::string read_file(const std::filesystem::path& p) {
    std::ifstream in(p);
    if (!in) throw std::runtime_error("cannot read " + p.string());
    std::stringstream t;
    t << in.rdbuf();
    return t.str();
}

rsc::json::Value parse_file(const std::filesystem::path& p) {
    auto v = rsc::json::parse(read_file(p));
    if (!v) throw std::runtime_error(p.string() + ": " + v.error());
    return std::move(*v);
}

std::string check_command(const std::string& space) { return "rsc_laws hold rsc/spatium/laws.json " + space; }

std::vector<rsc::laws::Task> tasks_of(const rsc::laws::Record& rec, const std::filesystem::path& root) {
    std::vector<rsc::laws::Triaged> triaged;
    const auto path = root / "rsc/spatium/laws-triaged.json";
    if (std::filesystem::exists(path))
        for (const auto& t : parse_file(path).array())
            triaged.push_back({t.get("space")->string(), t.get("claim")->string(), t.get("reason")->string()});
    return rsc::laws::tasks_of(rec, triaged, NEIGHBOURS, check_command, "rsc_laws discover .");
}

// laws-report.md: the classes of spaces the laws draw, each against the library's concepts, and the tasks.
std::string report_md(const rsc::json::Value& data, const rsc::laws::Record& rec, const std::vector<rsc::laws::Task>& tasks,
                      const std::filesystem::path& root) {
    const auto& spaces = rec.spaces;
    std::map<std::string, std::set<std::string>> sat;
    for (const auto& e : parse_file(root / "rsc/spatium/graph.json").get("edges")->array())
        if (e.get("kind")->string() == "satisfies") sat[e.get("from")->string()].insert(e.get("to")->string());
    std::map<std::string, std::set<std::string>> concepts;
    for (const auto& [s, t] : graph_types) concepts[s] = sat[t];
    std::vector<std::string> mapped;
    for (const auto& s : spaces)
        if (concepts.contains(s)) mapped.push_back(s);
    std::set<std::string> named;
    for (const auto& [s, c] : concepts) named.insert(c.begin(), c.end());

    // the laws grouped by the spaces they hold on, largest class first
    const std::string every(spaces.size(), '1');
    std::vector<std::pair<std::string, std::vector<const rsc::laws::Recorded*>>> classes;
    for (const auto& L : rec.laws) {
        const std::string key = L.hold == every ? "all" : L.hold;
        auto it = std::find_if(classes.begin(), classes.end(), [&](const auto& c) { return c.first == key; });
        if (it == classes.end()) classes.push_back({key, {&L}});
        else it->second.push_back(&L);
    }
    const auto size = [&](const std::string& h) { return h == "all" ? spaces.size() : std::size_t(std::ranges::count(h, '1')); };
    std::stable_sort(classes.begin(), classes.end(), [&](const auto& x, const auto& y) {
        return std::make_tuple(-long(size(x.first)), -long(x.second.size()), x.first) <
               std::make_tuple(-long(size(y.first)), -long(y.second.size()), y.first);
    });
    const auto join = [](const auto& xs) {
        std::string s;
        for (const auto& x : xs) s += (s.empty() ? "" : ", ") + x;
        return s;
    };
    const auto num = [&](const char* k) { return std::to_string(int(data.get(k)->number())); };
    std::string out = "# Laws of the spaces\n\nWritten by `rsc_laws discover`; checked by ctest (`rsc_laws_<space>`, `rsc_laws hold`). "
                      "Terms up to size " + num("max_size") + " over log, exp, the metric and the distance, " + num("terms") +
                      " kept and " + num("merged") + " merged, on " + std::to_string(spaces.size()) +
                      " spaces of the connectivity matrix, " + num("tuples") + " inputs each.\n\n" +
                      std::to_string(rec.laws.size()) + " laws in " + std::to_string(classes.size()) +
                      " classes. A class is the set of spaces a law holds on; it is set against the library's concepts on the "
                      "spaces that are nodes of graph.json (" + join(mapped) + ").\n\n"
                      "| spaces | laws | the library's concept on those spaces | shortest law |\n|---|---|---|---|\n";
    for (const auto& [hold, laws] : classes) {
        std::vector<std::string> held;
        for (std::size_t k = 0; k < spaces.size(); ++k)
            if (hold == "all" || hold[k] == '1') held.push_back(spaces[k]);
        std::set<std::string> on_mapped;
        for (const auto& s : held)
            if (concepts.contains(s)) on_mapped.insert(s);
        std::vector<std::string> same;
        if (hold != "all")
            for (const auto& c : named) {
                std::set<std::string> with;
                for (const auto& s : mapped)
                    if (concepts[s].contains(c)) with.insert(s);
                if (with == on_mapped) same.push_back(c);
            }
        const auto first = *std::min_element(laws.begin(), laws.end(), [](const auto* x, const auto* y) {
            return std::tie(x->size, x->lhs) < std::tie(y->size, y->lhs);
        });
        out += "| " + (hold == "all" ? std::string("every space") : join(held)) + " | " + std::to_string(laws.size()) + " | " +
               (same.empty() ? std::string("--") : join(same)) + " | `" + first->lhs + " " + first->rel + " " + first->rhs + "` |\n";
    }
    std::size_t open = 0;
    for (const auto& t : tasks) open += t.triaged.empty();
    out += "\n## Tasks (" + std::to_string(open) + " open, " + std::to_string(tasks.size() - open) + " triaged)\n\n";
    for (const auto& t : tasks)
        if (t.triaged.empty())
            out += "- " + t.space + ": " + t.kind + (t.kind == "missing operation" ? "" : " (" + std::to_string(t.laws) + " laws)") +
                   ": `" + t.claim + "`\n";
    if (open < tasks.size()) {
        out += "\nTriaged, no defect:\n\n";
        for (const auto& t : tasks)
            if (!t.triaged.empty()) out += "- " + t.space + ": `" + t.claim + "` -- " + t.triaged + "\n";
    }
    return out;
}

// laws.json, tasks.json and laws-report.md under ROOT from the laws as JSON; with `check`, compared with what is there
// instead, and a file that would change named and failed.
int write_record(const rsc::json::Value& data, const std::filesystem::path& root, bool check) {
    const auto dir = root / "rsc/spatium";
    const std::string laws_text = rsc::json::dump(data, 1) + "\n";
    {   // read back through the same reader the regression uses
        std::ofstream tmp(dir / ".laws.json.tmp");
        tmp << laws_text;
    }
    const auto rec = rsc::laws::read_record((dir / ".laws.json.tmp").string());
    std::filesystem::remove(dir / ".laws.json.tmp");
    const auto tasks = tasks_of(rec, root);
    const std::vector<std::pair<std::string, std::string>> files = {
        {"laws.json", laws_text}, {"tasks.json", rsc::json::dump(rsc::laws::tasks_json(tasks), 1) + "\n"},
        {"laws-report.md", report_md(data, rec, tasks, root)}};
    int stale = 0;
    for (const auto& [name, text] : files) {
        if (!check) {
            std::ofstream(dir / name) << text;
            continue;
        }
        if (!std::filesystem::exists(dir / name) || read_file(dir / name) != text) {
            std::fprintf(stderr, "rsc/spatium/%s is not what the record gives: run `rsc_laws write .`\n", name.c_str());
            stale = 1;
        }
    }
    if (!check) {
        std::size_t open = 0;
        for (const auto& t : tasks) open += t.triaged.empty();
        std::fprintf(stderr, "%zu laws, %zu open tasks\n", rec.laws.size(), open);
    }
    return stale;
}

// The enumeration, written as the record.
int discover(const std::filesystem::path& root, int max_size) {
    World w;
    w.tol = TOL;
    all_spaces(w);
    atoms(w, true);
    for (int size = 2; size <= max_size; ++size) {
        w.add(level(w, size));
        std::fprintf(stderr, "size %d: %zu terms kept, %zu merged\n", size, w.pool.size(), w.ghosts.size());
    }
    std::FILE* sink = std::tmpfile();
    rsc::laws::report(w, K, max_size, nullptr, sink);
    std::rewind(sink);
    std::string text;
    for (int c; (c = std::fgetc(sink)) != EOF;) text += char(c);
    std::fclose(sink);
    auto data = rsc::json::parse(text);
    if (!data) throw std::runtime_error("the enumeration's JSON: " + data.error());
    return write_record(*data, root, false);
}

std::string run_out(const std::string& cmd, int& code) {
    std::FILE* p = popen(cmd.c_str(), "r");
    if (!p) throw std::runtime_error("cannot run: " + cmd);
    std::string out;
    char buf[4096];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    code = pclose(p);
    return out;
}

// The spaces whose headers' #include closure holds a file changed since REV (in the work tree at ROOT): the columns a
// change must ask again. The closure is the compiler's (`-MM`), so it is the one the build sees.
std::vector<std::string> changed_spaces(const std::filesystem::path& root, const std::string& rev) {
    int code = 0;
    const std::string q = "'" + root.string() + "'";
    std::istringstream diff(run_out("git -C " + q + " diff --name-only " + rev, code));
    if (code) throw std::runtime_error("git diff " + rev + " failed");
    std::set<std::string> files;
    for (std::string f; std::getline(diff, f);) files.insert(f);
    std::vector<std::string> hit;
    if (files.contains("tests/connectivity/probes.hpp") || files.contains("rsc/spatium/rsc_laws.cpp")) {
        for (const auto& [s, h] : space_headers) hit.push_back(s);
        return hit;
    }
    const char* env = std::getenv("CXX");
    const std::string cxx = env && *env ? env : "g++";
    std::map<std::string, std::set<std::string>> closures;
    const auto closure = [&](const std::string& header) -> const std::set<std::string>& {
        if (auto it = closures.find(header); it != closures.end()) return it->second;
        int c = 0;
        std::string deps = run_out(cxx + " -std=c++23 -MM -I" + q + "/include " + q + "/include/spatium/" + header, c);
        if (c) throw std::runtime_error("cannot read the includes of " + header);
        std::set<std::string> rel;
        std::istringstream words(deps.substr(deps.find(':') + 1));
        for (std::string w; words >> w;) {
            if (w == "\\") continue;
            const auto r = std::filesystem::relative(std::filesystem::weakly_canonical(w), std::filesystem::weakly_canonical(root));
            rel.insert(r.generic_string());
        }
        return closures[header] = std::move(rel);
    };
    for (const auto& [s, headers] : space_headers)
        for (const auto& h : headers) {
            const auto& c = closure(h);
            if (std::ranges::any_of(files, [&](const std::string& f) { return c.contains(f); })) { hit.push_back(s); break; }
        }
    return hit;
}


// ── The breaker as a search ────────────────────────────────────────────────
//
// The fixed breaker applies each of its moves once, to a few of the sampler's tuples. Here a tuple is moved by a
// sequence of them, at most `depth` long, and the sequence is chosen by a tree search (rsc/core/tree_search.hpp, one
// player, no learned prior: a uniform prior and a state's value read from the laws themselves). A state's value is
// how near its tuple comes to breaking one of the laws the record says hold on the space: the worst ratio of a law's
// residual to the tolerance `hold` judges it by, read through tanh of its log, so 0 at the edge and above it broken.
// A tuple on which a law fails, both sides defined, is a break; it is printed as its start and moves, which give the
// tuple again on any build, since the sampler is seeded.

struct Law { int lhs, rhs; bool eq; std::string text; };

struct Hunt {
    const Breakable* space;
    const std::vector<Term>* pool;
    std::vector<Law> laws;
    double tol = TOL;
    int depth = 4;
    std::size_t evaluations = 0;
    std::map<std::pair<int, std::vector<int>>, double> seen;   // the value of each tuple asked, asked once
    struct Break { int start; std::vector<int> moves; std::string law; double ratio; };
    std::vector<Break> breaks;

    // the worst ratio over the laws on the tuple, and the law it is of
    std::pair<double, int> worst(int start, const std::vector<int>& moves) {
        ++evaluations;
        const auto at = space->probe(*pool, start, moves);
        double w = 0;
        int which = -1;
        for (std::size_t i = 0; i < laws.size(); ++i)
            if (const double r = ratio(at, laws[i]); r > w) w = r, which = int(i);
        return {w, which};
    }
    // the moves of a break with each one dropped that the law still breaks without (not counted as evaluations)
    std::vector<int> shrunk(int start, std::vector<int> moves, int which) {
        for (std::size_t i = 0; i < moves.size();) {
            auto fewer = moves;
            fewer.erase(fewer.begin() + long(i));
            const auto at = space->probe(*pool, start, fewer);
            if (ratio(at, laws[std::size_t(which)]) > 1) moves = std::move(fewer);
            else ++i;
        }
        return moves;
    }
    double ratio(const std::vector<std::vector<double>>& at, const Law& L) const {
        const auto &a = at[std::size_t(L.lhs)], &b = at[std::size_t(L.rhs)];
        if (a.empty() || b.empty() || a.size() != b.size()) return 0;
        double r = 0;
        if (L.eq)
            for (std::size_t m = 0; m < a.size(); ++m) r = std::max(r, std::abs(a[m] - b[m]) / (tol * (1 + std::abs(a[m]))));
        else r = std::max(0.0, (a[0] - b[0]) / (tol * (1 + std::abs(b[0]))));
        return r;
    }
    double value(int start, const std::vector<int>& moves) {
        const auto key = std::make_pair(start, moves);
        if (const auto it = seen.find(key); it != seen.end()) return it->second;
        const auto [w, which] = worst(start, moves);
        if (w > 1) breaks.push_back({start, shrunk(start, moves, which), laws[std::size_t(which)].text, w});
        return seen[key] = std::tanh(std::log10(std::max(w, 1e-12)) / 3);
    }
};

struct BreakGame {
    struct State { Hunt* hunt; int start; std::vector<int> moves; bool stopped = false; };
    using Move = int;
    using Row = int;
    using Features = State;
    static constexpr int STOP = MOVES;
    static std::vector<int> moves(const State& s) {
        if (s.stopped || int(s.moves.size()) >= s.hunt->depth) return {};
        std::vector<int> m(MOVES + 1);
        std::iota(m.begin(), m.end(), 0);
        return m;
    }
    static State after(const State& s, int m) {
        State n = s;
        if (m == STOP) n.stopped = true;
        else n.moves.push_back(m);
        return n;
    }
    static std::optional<double> outcome(const State& s, bool no_moves) {
        if (!no_moves) return std::nullopt;
        return s.hunt->value(s.start, s.moves);
    }
    static std::vector<int> rows(const State&, std::span<const int> m) { return {m.begin(), m.end()}; }
    static Features features(const State& s) { return s; }
    static bool keeps_side(const State&, int) { return true; }
};

struct Uniform {
    void prior(std::span<const int> rows, std::span<double> out) const {
        for (auto& x : out) x = 1.0 / double(rows.size());
    }
    double value(const BreakGame::State& s) const { return s.hunt->value(s.start, s.moves); }
};

// rsc_laws break laws.json SPACE [budget] [arm] [depth]: the recorded laws that hold on SPACE, hunted with `budget`
// tuples evaluated. arm "search" (the tree search, from budget / 45 of the sampler's tuples), "random" (a random start
// and a random sequence of moves each), or "fixed" (the fixed breaker's own tuples, what `hold` sees). Prints each
// break and a JSON line of the totals; fails when a law broke.
int hunt(const std::string& record, const std::string& name, int budget, const std::string& arm, int depth, bool emit) {
    World w;
    w.tol = TOL;
    all_spaces(w);
    std::erase_if(w.spaces, [&](const auto& s) { return s->name != name; });
    if (w.spaces.size() != 1) throw std::runtime_error("no space " + name + " in the matrix");
    w.key_spaces.clear();
    atoms(w, false);
    const auto read = reader(w);
    const auto rec = rsc::laws::read_record(record);
    const auto col = std::size_t(std::find(rec.spaces.begin(), rec.spaces.end(), name) - rec.spaces.begin());
    Hunt h{dynamic_cast<const Breakable*>(w.spaces[0].get()), &w.pool, {}, TOL, depth};
    for (const auto& L : rec.laws)
        if (L.hold == "all" || (col < L.hold.size() && L.hold[col] == '1'))
            h.laws.push_back({read(L.lhs_form), read(L.rhs_form), L.rel == "=", L.lhs + " " + L.rel + " " + L.rhs});
    // the pool grew while the laws were read; the probe walks all of it
    std::vector<Term> pool(w.pool.begin(), w.pool.end());
    h.pool = &pool;
    std::mt19937_64 rng(1);
    const int starts = h.space->starts();
    if (arm == "fixed") {
        // the breaker's tuples as the matrix holds them: a group of each kind on GROUP tuples past the sampler's
        for (int t = 0; t < GROUP * (SHRINKS + DEGENERATE + ALIGNED + LONG) && int(h.evaluations) < budget; ++t) {
            const int g = t / GROUP;
            std::vector<int> m;
            if (g < SHRINKS) { for (int bit = 0; bit < 4; ++bit) if ((g + 1) >> bit & 1) m.push_back(bit); }
            else m.push_back(COINCIDE + (g - SHRINKS));
            h.value(t % starts, m);
        }
    } else if (arm == "random") {
        while (int(h.evaluations) < budget) {
            std::vector<int> m(1 + rng() % std::size_t(depth));
            for (auto& x : m) x = int(rng() % MOVES);
            h.value(int(rng() % std::size_t(starts)), m);
        }
    } else {
        rsc::SearchOptions opt;
        opt.simulations = 45;
        for (int k = 0; int(h.evaluations) < budget && k < starts; ++k) {
            BreakGame::State root{&h, int(rng() % std::size_t(starts)), {}};
            // the line the visits choose, searched again from each state on it
            for (BreakGame::State s = root; !BreakGame::moves(s).empty() && int(h.evaluations) < budget;) {
                const auto r = rsc::search<BreakGame>(s, Uniform{}, opt, rng);
                s = BreakGame::after(s, r.moves[r.pick(0, rng)]);
                h.value(s.start, s.moves);
            }
        }
    }
    for (const auto& b : h.breaks) {
        std::printf("break %s start %d moves", name.c_str(), b.start);
        for (int m : b.moves) std::printf(" %d", m);
        std::printf(" ratio %.3g: %s\n", b.ratio, b.law.c_str());
        if (emit) {   // a line of breaks.inc
            std::printf("inc {\"%s\", %d, {", name.c_str(), b.start);
            for (std::size_t i = 0; i < b.moves.size(); ++i) std::printf("%s%d", i ? ", " : "", b.moves[i]);
            std::printf("}},   // %s\n", b.law.c_str());
        }
    }
    std::printf("{\"space\": \"%s\", \"arm\": \"%s\", \"laws\": %zu, \"evaluations\": %zu, \"breaks\": %zu}\n", name.c_str(),
                arm.c_str(), h.laws.size(), h.evaluations, h.breaks.size());
    return h.breaks.empty() ? 0 : 1;
}

// The spaces a change reaches by functions: the -O0 IR of this program (with debug lines) says which functions a
// changed line is in, the call graph says which functions reach them, and a function named for a space's
// implementation is that space's. Where the reach by functions cannot be trusted the caller is told (`fallback`):
// a changed line of code that is in no function (a constant at namespace scope, a template parameter, a class's
// layout), or a removal, which the diff names by no line of the new side. A space is a reached function's when that
// function belongs to the space's `Impl`, compared by demangled names: the mangled spelling of a compound type carries
// the substitutions its enclosing symbol made, so the type's own `typeid` name is not a substring of it.
std::set<std::string> functions_reach(const std::string& ir, const std::filesystem::path& root, const std::string& rev,
                                      bool& fallback) {
    std::ifstream in(ir);
    if (!in) throw std::runtime_error("cannot read the IR " + ir);
    const rsc::law_map::CallGraph g = rsc::law_map::CallGraph::read(in);
    int code = 0;
    const std::string diff = run_out("git -C '" + root.string() + "' diff -U0 " + rev, code);
    if (code) throw std::runtime_error("git diff " + rev + " failed");
    const auto changed = rsc::coverage::changed_lines(diff);
    std::size_t added = 0, removed = 0;
    for (std::size_t at = 0; (at = diff.find('\n', at)) != std::string::npos; ++at) {
        const char c = at + 1 < diff.size() ? diff[at + 1] : 0, n = at + 2 < diff.size() ? diff[at + 2] : 0;
        if (c == '+' && n != '+') ++added;
        if (c == '-' && n != '-') ++removed;
    }
    fallback = removed > added;
    std::set<std::string> hit;
    // the tool itself and the probes' support are every space's: a change there is asked of all
    for (const std::string& own : {"rsc/spatium/rsc_laws.cpp", "tests/connectivity/probes.hpp"})
        if (changed.count(own)) fallback = true;
    for (const auto& [file, lines] : changed) {
        std::set<int> claimed;
        for (const auto& [name, f] : g.fns) {
            if (!f.file.empty() && f.file.size() >= file.size() && f.file.compare(f.file.size() - file.size(), file.size(), file) == 0)
                for (int l : lines)
                    // a function's signature line is its own too: no instruction names it
                    if (f.lines.count(l) || l == f.line) { hit.insert(name); claimed.insert(l); }
        }
        if (claimed.size() == lines.size()) continue;
        std::ifstream src(root / file);
        if (!src) { fallback = true; continue; }
        std::string text;
        for (int n = 1; std::getline(src, text); ++n) {
            if (!lines.count(n) || claimed.count(n)) continue;
            const auto a = text.find_first_not_of(" \t");
            const std::string t = a == std::string::npos ? "" : text.substr(a);
            if (t.empty() || t.rfind("//", 0) == 0 || t.rfind("/*", 0) == 0 || t[0] == '*') continue;   // a comment or a blank line
            fallback = true;
        }
    }
    const std::set<std::string> reach = g.reaching(hit);
    if (space_type.empty()) AllSpaces::name();
    // `laws::Impl<the space's type>` is how the IR spells a space's own functions; spaces are dropped, since the
    // demangler's `> >` and `, ` spellings differ from the type's own
    const auto squeeze = [](std::string s) {
        std::erase(s, ' ');
        return s;
    };
    std::vector<std::pair<std::string, std::string>> needles;
    for (const auto& [space, type] : space_type)
        needles.emplace_back(space, "laws::Impl<" + squeeze(rsc::law_map::demangled(type)) + ">");
    std::set<std::string> out;
    for (const auto& name : reach) {
        const std::string d = squeeze(rsc::law_map::demangled(name));
        for (const auto& [space, needle] : needles)
            if (d.rfind(needle, 0) == 0) out.insert(space);
    }
    return out;
}

// The changes of the recorded laws on the spaces named, as data: a line a change (`space: lhs = rhs what`), none
// when the record still holds there. The columns a change reaches, asked again.
std::vector<std::string> changes_in(const std::vector<std::string>& only, const char* record) {
    laws::World w;
    w.tol = TOL;
    laws::all_spaces(w);
    if (!only.empty())
        std::erase_if(w.spaces, [&](const auto& s) { return std::find(only.begin(), only.end(), s->name) == only.end(); });
    if (!only.empty() && w.spaces.size() != only.size())
        throw std::runtime_error("rsc_laws delta: a space named is not one of the matrix's");
    w.key_spaces.clear();
    laws::atoms(w, false);
    const auto read = laws::reader(w);
    return rsc::laws::changes(w, rsc::laws::read_record(record), read);
}

// rsc_laws delta laws.json ROOT REV [--verify]
//   The laws changed since REV, asked only of the spaces the change reaches (the include closure of their headers, as
//   `changed` names them): the delta of one change, as JSON. With --verify the same laws are asked of every space too,
//   and the two are compared: a space the change does not reach whose laws moved means the reach is wrong. Prints
//   the seconds of each, and fails on a difference.
int laws_delta(const char* record, const char* root, const char* rev, bool verify, const char* ir) {
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    std::vector<std::string> reached = laws::changed_spaces(root, rev);
    std::string by = "include closure";
    bool fallback = false;
    if (ir) {
        bool fb = false;
        const std::set<std::string> f = functions_reach(ir, root, rev, fb);
        if (fb) by = "include closure (the change is outside the functions' lines)";
        else { reached.assign(f.begin(), f.end()); by = "functions"; }
        fallback = fb;
    }
    // a change that reaches no space is asked of none: an empty list would mean every space
    const std::vector<std::string> d = reached.empty() ? std::vector<std::string>{} : changes_in(reached, record);
    const double d_s = std::chrono::duration<double>(clock::now() - t0).count();
    int code = 0;
    double f_s = 0;
    std::size_t n_all = 0;
    const std::size_t n_spaces = rsc::laws::read_record(record).spaces.size();
    std::vector<std::string> missed;
    if (verify) {
        const auto t1 = clock::now();
        const std::vector<std::string> all = changes_in({}, record);
        f_s = std::chrono::duration<double>(clock::now() - t1).count();
        n_all = all.size();
        const std::set<std::string> dd(d.begin(), d.end());
        for (const auto& c : all)
            if (!dd.contains(c)) missed.push_back(c);
        code = d.size() != all.size() || !missed.empty();
    }
    const auto str = [](const std::string& x) { return rsc::laws::json_string(x); };
    std::printf("{\"rev\": %s, \"by\": %s, \"spaces\": %zu, \"reached\": [", str(rev).c_str(), str(by).c_str(), n_spaces);
    for (std::size_t i = 0; i < reached.size(); ++i) std::printf("%s%s", i ? ", " : "", str(reached[i]).c_str());
    std::printf("], \"changes\": [");
    for (std::size_t i = 0; i < d.size(); ++i) std::printf("%s%s", i ? ", " : "", str(d[i]).c_str());
    std::printf("]");
    if (verify) {
        std::sort(missed.begin(), missed.end());
        std::printf(", \"seconds\": {\"delta\": %.2f, \"full\": %.2f}, \"full_changes\": %zu, \"reach_missed\": [", d_s, f_s, n_all);
        for (std::size_t i = 0; i < missed.size(); ++i) std::printf("%s%s", i ? ", " : "", str(missed[i]).c_str());
        std::printf("]");
    }
    std::printf("}\n");
    if (verify)
        std::fprintf(stderr, "delta: %zu of %zu spaces reached, %zu changes in %.1f s; every space: %zu changes in %.1f s; %zu where the reach does not go\n",
                     reached.size(), n_spaces, d.size(), d_s, n_all, f_s, missed.size());
    return code;
}

}  // namespace laws

// rsc_laws discover ROOT [max size]   enumerate (7 by default), write laws.json, tasks.json, laws-report.md under ROOT
// rsc_laws write ROOT [--check]       the last two again from laws.json (a triage changed); --check fails where any differs
// rsc_laws changed ROOT REV [--ir FILE]   the spaces a change since REV reaches, a line each; with --ir, by functions
// rsc_laws delta laws.json ROOT REV [--verify] [--ir FILE]
//                                the changes since REV asked of the reached spaces only, as JSON; --verify asks every space
//                                too and fails where the two differ; --ir is this program's -O0 -g IR, with which the reach is by
//                                functions (what a changed line is in, and what reaches it) instead of by the include closure
// rsc_laws [max size]            discover: enumerate, print the laws as JSON
// rsc_laws check space...        check: laws on stdin, evaluated on those spaces alone
// rsc_laws hold laws.json [space...]   the recorded laws again, on those spaces (all if none); fails on any change
// rsc_laws missing               the arithmetic each space's tangent lacks, a line each, no enumeration
// rsc_laws held [max size]       what the spaces hold, cell by cell, as JSON: the capability, whatever the record keeps
// rsc_laws break laws.json SPACE [budget] [search|random|fixed] [depth] [--emit]   the breaker as a search over
//                                sequences of moves; --emit prints each break as a line of breaks.inc
int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "check") return laws::check(std::vector<std::string>(argv + 2, argv + argc));
    if (argc > 2 && std::string(argv[1]) == "hold") return laws::check(std::vector<std::string>(argv + 3, argv + argc), argv[2]);
    if (argc > 1 && std::string(argv[1]) == "held") return laws::held(argc > 2 ? std::atoi(argv[2]) : 7);
    try {
        if (argc > 3 && std::string(argv[1]) == "break")
            return laws::hunt(argv[2], argv[3], argc > 4 ? std::atoi(argv[4]) : 540, argc > 5 ? argv[5] : "search",
                              argc > 6 ? std::atoi(argv[6]) : 4, argc > 7 && std::string(argv[7]) == "--emit");
        if (argc > 2 && std::string(argv[1]) == "discover") return laws::discover(argv[2], argc > 3 ? std::atoi(argv[3]) : 7);
        if (argc > 2 && std::string(argv[1]) == "write")
            return laws::write_record(laws::parse_file(std::filesystem::path(argv[2]) / "rsc/spatium/laws.json"), argv[2],
                                      argc > 3 && std::string(argv[3]) == "--check");
        if (argc > 4 && std::string(argv[1]) == "delta")
            return laws::laws_delta(argv[2], argv[3], argv[4],
                                     std::find(argv + 5, argv + argc, std::string("--verify")) != argv + argc,
                                     [&] { auto it = std::find(argv + 5, argv + argc, std::string("--ir")); return it != argv + argc && ++it != argv + argc ? *it : nullptr; }());
        if (argc > 3 && std::string(argv[1]) == "changed") {
            auto it = std::find(argv + 4, argv + argc, std::string("--ir"));
            std::vector<std::string> spaces;
            bool by_functions = false;
            if (it != argv + argc && ++it != argv + argc) {
                bool fb = false;
                const std::set<std::string> f = laws::functions_reach(*it, argv[2], argv[3], fb);
                if (fb) std::fprintf(stderr, "changed: the change is outside the functions' lines, by the include closure\n");
                else {
                    by_functions = true;
                    spaces.assign(f.begin(), f.end());
                }
            }
            if (!by_functions) spaces = laws::changed_spaces(argv[2], argv[3]);
            for (const auto& s : spaces) std::printf("%s\n", s.c_str());
            return 0;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "rsc_laws: %s\n", e.what());
        return 2;
    }
    if (argc > 1 && std::string(argv[1]) == "missing") {
        laws::World w;
        laws::all_spaces(w);
        for (auto& s : w.spaces)
            for (auto& m : s->missing()) std::printf("%s\t%s\n", s->name.c_str(), m.c_str());
        return 0;
    }
    // The bare form is `rsc_laws [max size] [derivations.jsonl]`: a size, or a number at least. Any other word was
    // taken for a size of 0 and its argument for the derivations file, which it then wrote over (laws.json, once).
    if (argc > 1 && !std::isdigit(static_cast<unsigned char>(argv[1][0]))) {
        std::fprintf(stderr, "rsc_laws: unknown command %s; the bare form is a size\n", argv[1]);
        return 2;
    }
    return laws::run(argc > 1 ? std::atoi(argv[1]) : 6, argc > 2 ? argv[2] : nullptr);
}
