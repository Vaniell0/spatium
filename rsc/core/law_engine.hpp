// SPDX-License-Identifier: BUSL-1.1
// Laws found by enumeration: terms over a project's operations, evaluated on every space of a matrix, equal ones
// merged, and what is left read off as laws -- each with the spaces it holds on and is defined on. What a project
// supplies is a signature (its operations and sorts), its spaces (how a batch of terms is evaluated on one), and the
// enumeration of terms by size; the rest is here and knows nothing of what a term means.
//
// A signature `Sig` gives the term's two enumerations and says what the engine may assume of them:
//
//   using Op = ...; using Sort = ...;             enumerations of the operations and the sorts
//   static bool is_var(Op);                       a variable: matching binds it (with its base, when it has one)
//   static bool is_const(Op);                     a constant, its value in Term::k
//   static bool is_mul(Op), is_add(Op);           the product and sum of the ordered sort, for the order's pruning
//   static bool ordered(Sort);                    values of this sort are numbers, so <= is asked of them too
//   static bool interesting(const Term<Sig>&);    a law is reported only when one side is
//
// The steps: World::add evaluates a batch of terms on every space at once and keeps each term unless it equals,
// wherever both are defined, one already kept (the merge is a law of every space); report() then takes every pair of
// kept terms equal or ordered on some spaces, drops a law that is an instance of a smaller one or follows from
// smaller ones by equality, congruence or a constant factor, and prints the rest as JSON.
#pragma once

#include "graph.hpp"   // its JSON reader, for a recorded set of laws

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rsc::laws {

template<class Sig> struct Term {
    typename Sig::Op op;
    int a = -1, b = -1, c = -1;
    double k = 0;
    typename Sig::Sort sort;
    int base = -1;   // for a sort that lives at a point: the term it is at
    int size = 1;
    std::string text;
    int deg = 0;
    std::string sexp;   // the same term in prefix form, which `check` reads back
};

// A term's values on one space: its coordinates on each tuple, empty where it is undefined there.
struct Rows {
    std::vector<std::vector<double>> at;
    // Optional: the half-width of the enclosure each coordinate of `at` (its midpoint) lies in, tuple by tuple. A space
    // that computes in intervals fills it, and two of its terms are equal where their enclosures meet, with no
    // tolerance to choose; a space that does not leaves it empty and is judged by the tolerance.
    std::vector<std::vector<double>> rad;
    int count = 0;
    // Defined on a space: on at least half of its tuples.
    bool defined() const { return !at.empty() && count * 2 >= int(at.size()); }
};

// Two terms compared on the tuples where both are defined, a quarter of them at least.
template<class Cmp> bool all_common(const Rows& x, const Rows& y, Cmp cmp) {
    if (!x.defined() || !y.defined()) return false;
    const int n = int(x.at.size());
    int common = 0;
    for (int t = 0; t < n; ++t) {
        const auto &a = x.at[t], &b = y.at[t];
        if (a.empty() || b.empty()) continue;
        if (a.size() != b.size() || !cmp(a, b, t)) return false;
        ++common;
    }
    return common * 4 >= n;
}
inline bool rows_eq(const Rows& x, const Rows& y, double tol) {
    const bool enclosed = !x.rad.empty() && !y.rad.empty();
    return all_common(x, y, [&](const auto& a, const auto& b, int t) {
        for (std::size_t m = 0; m < a.size(); ++m) {
            // enclosures meet: midpoints within the sum of the half-widths (and the rounding of the midpoint itself)
            const double allow = enclosed ? x.rad[t][m] + y.rad[t][m] + std::numeric_limits<double>::epsilon() * (std::abs(a[m]) + std::abs(b[m]))
                                          : tol * (1 + std::abs(a[m]));
            if (std::abs(a[m] - b[m]) > allow) return false;
        }
        return true;
    });
}
// a <= b in the order of the coordinates, the first deciding unless equal within the tolerance: one coordinate for
// a number, and a value a space writes as several (an integer as its high and low halves) compared as a whole.
inline bool rows_le(const Rows& x, const Rows& y, double tol) {
    return all_common(x, y, [tol](const auto& a, const auto& b, int) {
        for (std::size_t m = 0; m < a.size(); ++m) {
            const double allow = tol * (1 + std::abs(b[m]));
            if (a[m] < b[m] - allow) return true;
            if (a[m] > b[m] + allow) return false;
        }
        return true;
    });
}
// The tuples where both terms have a value: what a law that holds on a space is judged on there.
inline int common_tuples(const Rows& x, const Rows& y) {
    int n = 0;
    for (std::size_t t = 0; t < x.at.size() && t < y.at.size(); ++t) n += !x.at[t].empty() && !y.at[t].empty();
    return n;
}
// What merge candidates share, read on the first two tuples.
inline double rows_key(const Rows& x) {
    if (!x.defined() || x.at[0].empty() || x.at[1].empty()) return std::numeric_limits<double>::quiet_NaN();
    double h = 0;
    for (int t = 0; t < 2; ++t)
        for (double y : x.at[t]) h = h * 1.618 + y;
    return h;
}

template<class Sig> struct Space {
    std::string name;
    std::vector<Rows> pool, staged;
    virtual ~Space() = default;
    // Evaluates a batch of terms whose arguments are in the pool, into `staged`.
    virtual void stage(const std::vector<Term<Sig>>& batch) = 0;
    // Moves one staged term to the end of the pool.
    virtual void accept(std::size_t i) = 0;
    virtual void clear_stage() = 0;
    // The operations this space lacks, reported beside the laws.
    virtual std::vector<std::string> missing() const { return {}; }
};

template<class Sig> struct World {
    using T = Term<Sig>;
    double tol = 1e-6;
    std::vector<std::unique_ptr<Space<Sig>>> spaces;
    std::vector<T> pool;
    std::vector<std::pair<T, int>> ghosts;   // each merged term and the kept term it equals
    std::vector<std::uint64_t> ghost_def;   // for each, the spaces where both it and that term are defined (the first 64)
    std::unordered_map<std::string, std::vector<int>> buckets;

    // Merge candidates share a key read on spaces whose operations are closed forms, where a
    // term is defined on every tuple or on none. A key within 1e-9 of zero is zero: rounding noise around it (1e-17,
    // -0, -1e-17) printed apart and kept terms rows_eq calls equal from ever being compared. Two values either side of
    // a rounding step of the third digit still fall apart; the bucket is a speed-up that can only miss a merge.
    std::vector<int> key_spaces;
    std::string key(const std::vector<const Rows*>& rows, const T& t) const {
        std::string k = std::to_string(int(t.sort)) + ":" + std::to_string(t.base);
        for (int i : key_spaces) {
            const double h = rows_key(*rows[i]);
            char buf[32];
            if (std::isnan(h)) std::snprintf(buf, sizeof buf, "|u");
            else if (std::abs(h) < 1e-9) std::snprintf(buf, sizeof buf, "|0");
            else std::snprintf(buf, sizeof buf, "|%.3g", h);
            k += buf;
        }
        return k;
    }

    // Adds a batch of terms built from the pool: evaluated on every space at once, then each kept
    // unless it equals, wherever both are defined, a term already kept that is defined wherever it is.
    void add(std::vector<T> batch, bool merge = true) {
        std::vector<std::thread> workers;
        std::atomic<std::size_t> next{0};
        const unsigned n = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), unsigned(spaces.size())));
        for (unsigned w = 0; w < n; ++w)
            workers.emplace_back([&] {
                for (std::size_t i; (i = next++) < spaces.size();) spaces[i]->stage(batch);
            });
        for (auto& w : workers) w.join();
        for (std::size_t i = 0; i < batch.size(); ++i) {
            std::vector<const Rows*> rows;
            bool any = false;
            for (auto& s : spaces) { rows.push_back(&s->staged[i]); any = any || s->staged[i].defined(); }
            if (!any && merge) continue;
            auto& bucket = buckets[key(rows, batch[i])];
            int same = -1;
            for (int o : bucket) {
                bool met = false, differ = false;
                for (std::size_t k = 0; k < spaces.size() && !differ; ++k) {
                    const Rows &a = spaces[k]->pool[o], &b = *rows[k];
                    // defined where the kept term is not: merging would drop its values there, so it stays a term
                    if (b.defined() && !a.defined()) { differ = true; break; }
                    if (!(a.defined() && b.defined())) continue;
                    if (!rows_eq(a, b, tol)) differ = true;
                    met = true;
                }
                if (met && !differ) { same = o; break; }
            }
            if (same >= 0 && merge) {
                std::uint64_t def = 0;
                for (std::size_t k = 0; k < spaces.size() && k < 64; ++k)
                    if (spaces[k]->pool[same].defined() && rows[k]->defined()) def |= std::uint64_t{1} << k;
                ghosts.emplace_back(batch[i], same);
                ghost_def.push_back(def);
                continue;
            }
            for (auto& s : spaces) s->accept(i);
            bucket.push_back(int(pool.size()));
            pool.push_back(std::move(batch[i]));
        }
        for (auto& s : spaces) s->clear_stage();
    }
};

inline std::string json_string(const std::string& s) {
    std::string out = "\"";
    for (char ch : s) {
        if (ch == '"' || ch == '\\') out += '\\';
        out += ch;
    }
    return out + "\"";
}

// Every pair of kept terms equal or ordered on some spaces: all that holds up to the enumeration's size, before the
// record keeps only what does not follow from the rest. `hold` is the spaces where the pair holds, `def` where both
// sides are defined.
struct Pair {
    int a, b;
    bool le;
    std::uint64_t hold, def;
    int size;
};

template<class Sig> std::vector<Pair> observed(const World<Sig>& w) {
    using Mask = std::uint64_t;
    const int ns = int(w.spaces.size()), n = int(w.pool.size());
    if (ns > 64) throw std::runtime_error("rsc::laws::observed: more than 64 spaces");
    auto is_zero = [&](int i) { return Sig::is_const(w.pool[i].op) && w.pool[i].k == 0; };
    std::vector<Pair> found;
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
            const auto &A = w.pool[i], &B = w.pool[j];
            if (A.sort != B.sort || A.base != B.base) continue;
            if (!Sig::interesting(A) && !Sig::interesting(B)) continue;
            const bool zero = is_zero(i) || is_zero(j);
            if (Sig::ordered(A.sort) && A.deg != B.deg && !zero) continue;
            Mask def = 0, eq = 0, l = 0, g = 0;
            for (int k = 0; k < ns; ++k) {
                const Rows &x = w.spaces[k]->pool[i], &y = w.spaces[k]->pool[j];
                if (!(x.defined() && y.defined())) continue;
                def |= Mask{1} << k;
                if (rows_eq(x, y, w.tol)) eq |= Mask{1} << k;
                if (Sig::ordered(A.sort)) {
                    if (rows_le(x, y, w.tol)) l |= Mask{1} << k;
                    if (rows_le(y, x, w.tol)) g |= Mask{1} << k;
                }
            }
            const int sz = A.size + B.size;
            if (eq) found.push_back({i, j, false, eq, def, sz});
            if (l & ~eq) found.push_back({i, j, true, l, def, sz});
            if (g & ~eq) found.push_back({j, i, true, g, def, sz});
        }
    std::stable_sort(found.begin(), found.end(), [](const Pair& x, const Pair& y) { return x.size < y.size; });
    return found;
}

// What a world holds, cell by cell: every fact relating two of the terms enumerated (an equality, or of an ordered
// sort each of a <= b and b <= a) on each space it holds on. A law that follows from others is held all the same, so
// this is the capability on the closure of the laws, whatever the record keeps: the K of a project's energy. A merged
// term is counted as the term it equals, with all its pairs: a pair of kept terms stands for every pair of their
// classes, and a class of m terms holds m(m-1)/2 equalities on each space its kept term is defined on. So a change
// that makes two terms equal everywhere, and merges them, keeps what they held instead of losing their pairs with
// the rest. What it does not undo: the enumeration builds on kept terms only, so terms a defect keeps apart breed
// terms a merge would not, counted on every space; two states of a project are compared on a world enumerated with
// `add(batch, false)`, every spelling kept, a universe the values do not shape.
struct Held {
    std::vector<std::size_t> per_space;
    std::size_t total = 0;
};

template<class Sig> Held held(const World<Sig>& w) {
    Held h;
    h.per_space.assign(w.spaces.size(), 0);
    auto add = [&](std::uint64_t mask, std::size_t cells) {
        for (std::size_t k = 0; k < w.spaces.size(); ++k)
            if (mask >> k & 1) h.per_space[k] += cells, h.total += cells;
    };
    std::vector<std::size_t> m(w.pool.size(), 1);   // the class of each kept term: itself and the terms merged into it
    for (const auto& g : w.ghosts) ++m[g.second];
    // A cell is one fact on one space. Of an ordered sort the facts are a <= b and b <= a, so an equality is two and a
    // strict order one: an equality that becomes an order is a fact lost. Of another sort the fact is a = b. Each is
    // read per space: `observed` keeps a <= b with every space where it holds, those where a = b among them, only
    // when some space has it strict, so the facts are rebuilt from the masks -- else a space would hold more where
    // another space is wrong.
    struct Facts { std::uint64_t eq = 0, le = 0, ge = 0; };
    std::map<std::pair<int, int>, Facts> pairs;
    for (const auto& p : observed(w)) {
        auto& f = pairs[std::minmax(p.a, p.b)];
        if (!p.le) f.eq |= p.hold;
        else if (p.a < p.b) f.le |= p.hold;
        else f.ge |= p.hold;
    }
    for (const auto& [ab, f] : pairs) {
        const std::size_t cells = m[ab.first] * m[ab.second];
        if (Sig::ordered(w.pool[ab.first].sort)) add(f.le | f.eq, cells), add(f.ge | f.eq, cells);
        else add(f.eq, cells);
    }
    for (std::size_t o = 0; o < m.size(); ++o) {
        if (m[o] < 2) continue;
        std::uint64_t def = 0;
        for (std::size_t k = 0; k < w.spaces.size(); ++k)
            if (w.spaces[k]->pool[o].defined()) def |= std::uint64_t{1} << k;
        add(def, m[o] * (m[o] - 1) / 2 * (Sig::ordered(w.pool[o].sort) ? 2 : 1));
    }
    return h;
}

// The laws of an enumerated world, printed as JSON on stdout: the spaces, the operations they lack, and every law
// kept with the spaces it holds and is defined on. `tuples` and `max_size` are what the enumeration used. With
// `derivations`, each law the closure already held is written there as a question with its chain.
template<class Sig> int report(World<Sig>& w, int tuples, int max_size, const char* derivations = nullptr, std::FILE* sink = stdout) {
    using Mask = std::uint64_t;
    const int ns = int(w.spaces.size());
    if (ns > 64) throw std::runtime_error("rsc::laws::report: more than 64 spaces");
    const int n = int(w.pool.size());
    const double tol = w.tol;
    auto is_zero = [&](int i) { return Sig::is_const(w.pool[i].op) && w.pool[i].k == 0; };

    using Law = Pair;
    const std::vector<Law> found = observed(w);

    // A kept law matched onto a candidate: its variables bound to terms, a variable's base with it.
    std::function<bool(int, int, std::map<int, int>&)> match = [&](int pat, int tgt, std::map<int, int>& sub) -> bool {
        const auto &Pt = w.pool[pat], &Tt = w.pool[tgt];
        if (Pt.sort != Tt.sort) return false;
        if (Sig::is_var(Pt.op)) {
            if (Pt.base >= 0) {
                auto it = sub.find(Pt.base);
                if (it == sub.end()) sub[Pt.base] = Tt.base;
                else if (it->second != Tt.base) return false;
            }
            auto it = sub.find(pat);
            if (it == sub.end()) { sub[pat] = tgt; return true; }
            return it->second == tgt;
        }
        if (Pt.op != Tt.op || Pt.k != Tt.k) return false;
        if (Sig::is_const(Pt.op)) return pat == tgt;
        for (auto [x, y] : {std::pair{Pt.a, Tt.a}, std::pair{Pt.b, Tt.b}, std::pair{Pt.c, Tt.c}}) {
            if ((x < 0) != (y < 0)) return false;
            if (x >= 0 && !match(x, y, sub)) return false;
        }
        return true;
    };
    auto instance_of = [&](const Law& k, const Law& l) {
        for (int swap = 0; swap < (k.le ? 1 : 2); ++swap) {
            std::map<int, int> sub;
            if (match(swap ? k.b : k.a, l.a, sub) && match(swap ? k.a : k.b, l.b, sub)) return true;
        }
        return false;
    };
    // why two terms were joined: a kept law (its index), or congruence (-1): the same operation on
    // arguments already equal
    struct Edge { int x, y, why; int ax = -1, ay = -1; };   // congruence: the arguments already equal
    struct Closure {
        std::vector<int> up;
        std::vector<Edge> edges;
        int find(int x) { while (up[x] != x) x = up[x] = up[up[x]]; return x; }
        void join(int x, int y, int why = -1, int ax = -1, int ay = -1) {
            const int rx = find(x), ry = find(y);
            if (rx == ry) return;
            edges.push_back({x, y, why, ax, ay});
            up[std::max(rx, ry)] = std::min(rx, ry);
        }
    };
    std::map<Mask, Closure> closures;
    auto close = [&](Closure& c) {
        for (bool changed = true; changed;) {
            changed = false;
            std::map<std::tuple<int, double, int, int, int>, int> seen;
            for (int t = 0; t < n; ++t) {
                const auto& T = w.pool[t];
                if (T.a < 0) continue;
                const auto k = std::tuple{int(T.op), T.k, c.find(T.a), T.b < 0 ? -1 : c.find(T.b), T.c < 0 ? -1 : c.find(T.c)};
                auto [it, fresh] = seen.emplace(k, t);
                if (!fresh && c.find(it->second) != c.find(t)) {
                    // the first argument the two differ in, already equal: what makes them equal
                    const auto& S = w.pool[it->second];
                    int ax = -1, ay = -1;
                    for (auto [x, y] : {std::pair{S.a, T.a}, std::pair{S.b, T.b}, std::pair{S.c, T.c}})
                        if (x >= 0 && x != y) { ax = x, ay = y; break; }
                    c.join(it->second, t, -1, ax, ay);
                    changed = true;
                }
            }
        }
    };

    // A law the closure already holds, with the chain that shows it: each hop an equality, by a kept
    // law or by congruence. `instance` is the kept law it is an instance of, in one hop.
    // The chain is the path through the joins in the order they were made, not the shortest proof, and a congruence
    // hop names only the first argument the two terms differ in: its depth is an upper bound.
    struct Derived { Law law; std::vector<Edge> chain; int instance; };
    std::vector<Derived> derived;
    // the hops from a to b through the joins that made them one: a breadth-first search over the
    // recorded edges, each taken in the direction walked
    auto path = [&](const Closure& c, int a, int b) {
        std::map<int, std::vector<std::pair<int, int>>> adj;   // term -> (other term, edge index)
        for (int e = 0; e < int(c.edges.size()); ++e) {
            adj[c.edges[e].x].push_back({c.edges[e].y, e});
            adj[c.edges[e].y].push_back({c.edges[e].x, e});
        }
        std::map<int, std::pair<int, int>> from;   // term -> (previous term, edge)
        std::vector<int> todo{a};
        from[a] = {-1, -1};
        for (std::size_t i = 0; i < todo.size() && !from.count(b); ++i)
            for (auto [y, e] : adj[todo[i]])
                if (!from.count(y)) from[y] = {todo[i], e}, todo.push_back(y);
        std::vector<Edge> hops;
        if (!from.count(b)) return hops;
        for (int t = b; t != a; t = from[t].first) {
            const Edge& e = c.edges[from[t].second];
            const bool forward = e.x == from[t].first;
            hops.push_back({from[t].first, t, e.why, forward ? e.ax : e.ay, forward ? e.ay : e.ax});
        }
        std::reverse(hops.begin(), hops.end());
        return hops;
    };
    std::vector<Law> kept;
    // The merges are laws of every space: their instances are no news either, and a merge that is an instance of one
    // kept before it (0 + f(a) = f(a) after 0 + a = a, or 0 + b = b, the same law with its variable renamed) is not
    // kept itself. An instance is of no greater size: a renaming is of the same.
    // Inside the search a merge joins its terms on every space; in the record it holds and is defined where both its
    // terms are, so a space that can no longer ask it is a change, not silence.
    std::vector<Mask> seeded_def;
    for (std::size_t g = 0; g < w.ghosts.size(); ++g) {
        const auto& [t, o] = w.ghosts[g];
        w.pool.push_back(t);
        const Law G{int(w.pool.size()) - 1, o, false, ~Mask{0}, ~Mask{0}, t.size + w.pool[o].size};
        bool instance = false;
        for (std::size_t q = 0; q < kept.size() && !instance; ++q) instance = kept[q].size <= G.size && instance_of(kept[q], G);
        if (!instance) kept.push_back(G), seeded_def.push_back(g < w.ghost_def.size() ? w.ghost_def[g] : ~Mask{0});
    }
    const std::size_t seeded = kept.size();
    std::vector<std::pair<Law, int>> instances;   // equalities found as instances of a kept law, with that law
    for (const auto& L : found) {
        int instance = -1;
        for (std::size_t q = 0; q < kept.size(); ++q) {
            const auto& K_ = kept[q];
            if (K_.size <= L.size && (K_.hold & L.hold) == L.hold && K_.le == L.le && instance_of(K_, L)) { instance = int(q); break; }
        }
        if (instance >= 0) {
            // an instance is not kept, but it holds: its two terms are one in every closure it holds on, now and later,
            // so what follows from it is not kept either (joined by the kept law it instantiates)
            if (!L.le) {
                derived.push_back({L, {{L.a, L.b, instance}}, instance});
                instances.push_back({L, instance});
                for (auto& [m, cl] : closures)
                    if ((L.hold & m) == m) cl.join(L.a, L.b, instance);
            }
            continue;
        }
        auto [it, fresh] = closures.try_emplace(L.hold);
        auto& c = it->second;
        if (fresh) {
            c.up.resize(n);
            for (int t = 0; t < n; ++t) c.up[t] = t;
            for (std::size_t q = 0; q < kept.size(); ++q) {
                const auto& K_ = kept[q];
                if (!K_.le && K_.a < n && K_.b < n && (K_.hold & L.hold) == L.hold) c.join(K_.a, K_.b, int(q));
            }
            for (const auto& [I, q] : instances)
                if (I.a < n && I.b < n && (I.hold & L.hold) == L.hold) c.join(I.a, I.b, q);
        }
        close(c);
        if (c.find(L.a) == c.find(L.b)) {
            if (!L.le && derivations) derived.push_back({L, path(c, L.a, L.b), -1});
            continue;
        }
        if (L.le) {
            // the same pair up to the equalities, one term on both sides up to a constant factor,
            // or 0 below what is known not to be negative
            auto strip = [&](int t) {
                for (;;) {
                    const auto& T = w.pool[t];
                    if (!Sig::is_mul(T.op) || T.a == T.b) break;
                    if (Sig::is_const(w.pool[T.a].op)) t = T.b;
                    else if (Sig::is_const(w.pool[T.b].op)) t = T.a;
                    else break;
                }
                return c.find(t);
            };
            std::function<bool(int)> nonneg = [&](int t) -> bool {
                const auto& T = w.pool[t];
                if (Sig::is_const(T.op)) return T.k >= 0;
                if (Sig::is_mul(T.op) && c.find(T.a) == c.find(T.b)) return true;
                if (Sig::is_mul(T.op) && Sig::is_const(w.pool[T.a].op)) return w.pool[T.a].k >= 0 && nonneg(T.b);
                if (Sig::is_mul(T.op) && Sig::is_const(w.pool[T.b].op)) return w.pool[T.b].k >= 0 && nonneg(T.a);
                if (Sig::is_add(T.op)) return nonneg(T.a) && nonneg(T.b);
                for (const auto& K_ : kept)
                    if (K_.le && (K_.hold & L.hold) == L.hold && is_zero(K_.a) && K_.b < n && c.find(K_.b) == c.find(t))
                        return true;
                return false;
            };
            bool follows = strip(L.a) == strip(L.b);
            if (!follows && is_zero(L.a)) follows = nonneg(L.b);
            for (const auto& K_ : kept)
                if (!follows && K_.le && K_.a < n && K_.b < n && (K_.hold & L.hold) == L.hold &&
                    c.find(K_.a) == c.find(L.a) && c.find(K_.b) == c.find(L.b))
                    follows = true;
            if (follows) continue;
        }
        kept.push_back(L);
        if (!L.le)
            for (auto& [m, cl] : closures) if ((L.hold & m) == m) cl.join(L.a, L.b, int(kept.size()) - 1);
    }

    auto bits = [&](Mask m) {
        std::string s;
        for (int k = 0; k < ns; ++k) s += (m >> k & 1) ? '1' : '0';
        return s;
    };
    // Each law the closure already held, as a question with its derivation: the premises its chain
    // uses and a few others true on the same spaces, the equality asked, the chain an equality a hop,
    // its depth, what a one-hop rule would answer, and near misses -- terms of the right side's form
    // that a tuple of these spaces shows unequal to the left side.
    if (derivations) {
        std::FILE* out = std::fopen(derivations, "w");
        if (!out) throw std::runtime_error(std::string("cannot write ") + derivations);
        auto eq_text = [&](int x, int y) { return w.pool[x].text + " = " + w.pool[y].text; };
        auto unequal_somewhere = [&](int x, int y, Mask m) {
            for (int k = 0; k < ns; ++k) {
                if (!(m >> k & 1)) continue;
                const Rows &rx = w.spaces[k]->pool[x], &ry = w.spaces[k]->pool[y];
                if (rx.defined() && ry.defined() && !rows_eq(rx, ry, tol)) return true;
            }
            return false;
        };
        std::mt19937 rng(7);
        std::map<int, int> histogram;
        int id = 0;
        for (const auto& D : derived) {
            const auto& L = D.law;
            const int depth = int(D.chain.size());
            if (depth == 0 || L.a >= n || L.b >= n) continue;
            if (!Sig::interesting(w.pool[L.a]) && !Sig::interesting(w.pool[L.b])) continue;
            ++histogram[depth];
            std::vector<int> used;
            for (const auto& h : D.chain)
                if (h.why >= 0 && std::find(used.begin(), used.end(), h.why) == used.end()) used.push_back(h.why);
            std::vector<int> others;
            for (int q = 0; q < int(kept.size()); ++q)
                if (!kept[q].le && kept[q].a < n && kept[q].b < n && (kept[q].hold & L.hold) == L.hold &&
                    std::find(used.begin(), used.end(), q) == used.end() &&
                    (Sig::interesting(w.pool[kept[q].a]) || Sig::interesting(w.pool[kept[q].b])))
                    others.push_back(q);
            std::shuffle(others.begin(), others.end(), rng);
            others.resize(std::min<std::size_t>(others.size(), 4));
            std::vector<int> premises = used;
            premises.insert(premises.end(), others.begin(), others.end());
            std::shuffle(premises.begin(), premises.end(), rng);
            std::vector<int> misses;
            for (int t = 0; t < n && misses.size() < 2; ++t) {
                const auto &T = w.pool[t], &B = w.pool[L.b];
                if (t == L.b || t == L.a || T.sort != B.sort || T.base != B.base || T.op != B.op || std::abs(T.size - B.size) > 1) continue;
                if (unequal_somewhere(L.a, t, L.hold)) misses.push_back(t);
            }
            std::string spaces, prem, chain, miss;
            for (int k = 0; k < ns; ++k)
                if (L.hold >> k & 1) spaces += (spaces.empty() ? "" : ", ") + json_string(w.spaces[k]->name);
            for (int q : premises) prem += (prem.empty() ? "" : ", ") + json_string(eq_text(kept[q].a, kept[q].b));
            for (const auto& h : D.chain)
                chain += std::string(chain.empty() ? "" : ", ") + "{\"from\": " + json_string(w.pool[h.x].text) + ", \"to\": " +
                         json_string(w.pool[h.y].text) + ", \"by\": " +
                         json_string(h.why >= 0 ? eq_text(kept[h.why].a, kept[h.why].b) : std::string("congruence")) +
                         (h.why < 0 && h.ax >= 0 ? ", \"because\": " + json_string(eq_text(h.ax, h.ay)) : std::string()) + "}";
            for (int t : misses) miss += (miss.empty() ? "" : ", ") + json_string(eq_text(L.a, t));
            std::fprintf(out,
                         "{\"id\": %d, \"spaces\": [%s], \"premises\": [%s], \"question\": %s, \"answer\": true, \"depth\": %d, "
                         "\"chain\": [%s], \"shallow\": %s, \"false_candidates\": [%s]}\n",
                         id++, spaces.c_str(), prem.c_str(), json_string(eq_text(L.a, L.b)).c_str(), depth, chain.c_str(),
                         depth == 1 ? "true" : "false", miss.c_str());
        }
        std::fclose(out);
        std::fprintf(stderr, "derivations: %d;", id);
        for (auto [d, c] : histogram) std::fprintf(stderr, " depth %d: %d", d, c);
        std::fprintf(stderr, "\n");
    }
    std::fprintf(sink, "{\"tuples\": %d, \"max_size\": %d, \"terms\": %d, \"merged\": %zu,\n \"spaces\": [", tuples, max_size, n,
                w.ghosts.size());
    for (int k = 0; k < ns; ++k) std::fprintf(sink, "%s%s", k ? ", " : "", json_string(w.spaces[k]->name).c_str());
    std::fprintf(sink, "],\n \"missing\": [");
    bool first_missing = true;
    for (auto& s : w.spaces)
        for (auto& m : s->missing()) {
            std::fprintf(sink, "%s\n  {\"space\": %s, \"operation\": %s}", first_missing ? "" : ",", json_string(s->name).c_str(),
                        json_string(m).c_str());
            first_missing = false;
        }
    std::fprintf(sink, "],\n \"laws\": [");
    // A merge holds where its terms are defined, which may be fewer spaces than all: byteswap(f(a)) = f(a) where f
    // is defined on bytes alone, an instance of byteswap(a) = a, a law of bytes found after the merges were seeded.
    std::vector<bool> shadowed(seeded, false);
    for (std::size_t i = 0; i < seeded; ++i) {
        Mask def = 0;
        for (int k = 0; k < ns; ++k)
            if (w.spaces[std::size_t(k)]->pool[std::size_t(kept[i].b)].defined()) def |= Mask{1} << k;
        for (std::size_t q = seeded; q < kept.size() && !shadowed[i]; ++q)
            shadowed[i] = kept[q].size <= kept[i].size && !kept[q].le && (kept[q].hold & def) == def && instance_of(kept[q], kept[i]);
    }
    bool printed = false;
    for (std::size_t i = 0; i < kept.size(); ++i) {
        const auto& L = kept[i];
        const bool everywhere = i < seeded;
        if (everywhere && shadowed[i]) continue;
        if (everywhere && !Sig::interesting(w.pool[L.a]) && !Sig::interesting(w.pool[L.b])) continue;
        // a found law: the tuples both its sides have a value on, a space a number (a merge holds wherever its terms are)
        std::string common;
        if (!everywhere) {
            for (int k = 0; k < ns; ++k)
                common += (k ? "," : "") + std::to_string(L.def >> k & 1 ? common_tuples(w.spaces[std::size_t(k)]->pool[std::size_t(L.a)], w.spaces[std::size_t(k)]->pool[std::size_t(L.b)]) : 0);
            common = ", \"common\": \"" + common + "\"";
        }
        std::fprintf(sink, "%s\n  {\"lhs\": %s, \"rel\": \"%s\", \"rhs\": %s, \"size\": %d, \"hold\": \"%s\", \"defined\": \"%s\",\n"
                    "   \"lhs_form\": %s, \"rhs_form\": %s%s}",
                    printed ? "," : "", json_string(w.pool[L.a].text).c_str(), L.le ? "<=" : "=", json_string(w.pool[L.b].text).c_str(),
                    L.size, bits(everywhere ? seeded_def[i] : L.hold).c_str(), bits(everywhere ? seeded_def[i] : L.def).c_str(),
                    json_string(w.pool[L.a].sexp).c_str(), json_string(w.pool[L.b].sexp).c_str(), common.c_str());
        printed = true;
    }
    std::fprintf(sink, "\n]}\n");
    return 0;
}

// One law of two kept terms, `rel` "=" or "<=": on which spaces it holds and on which it is defined, a character a
// space ('1' or '0') in the world's order.
struct Verdict { std::string hold, defined; std::vector<int> common; };
template<class Sig> Verdict verdict(const World<Sig>& w, int a, const std::string& rel, int b) {
    Verdict v;
    for (auto& s : w.spaces) {
        const Rows &x = s->pool[a], &y = s->pool[b];
        const bool d = x.defined() && y.defined();
        const bool h = d && (rel == "=" ? (a == b || rows_eq(x, y, w.tol)) : rows_le(x, y, w.tol));
        v.hold += h ? '1' : '0';
        v.defined += d ? '1' : '0';
        v.common.push_back(d ? common_tuples(x, y) : 0);
    }
    return v;
}

// Laws read back, one a line on stdin -- an id, the left side, the relation, the right side, in prefix form,
// tab-separated -- and evaluated on the world's spaces: for each, an id and on which spaces it holds and is defined.
// `parse` reads one side into the world's pool (the project's own syntax) and returns its index.
template<class Sig> int check(World<Sig>& w, const std::function<int(const std::string&)>& parse) {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::vector<std::string> f;
        std::size_t from = 0;
        for (std::size_t tab; (tab = line.find('\t', from)) != std::string::npos; from = tab + 1) f.push_back(line.substr(from, tab - from));
        f.push_back(line.substr(from));
        if (f.size() != 4) continue;
        const int a = parse(f[1]);
        const int b = parse(f[3]);
        const Verdict v = verdict(w, a, f[2], b);
        std::printf("%s\t%s\t%s\n", f[0].c_str(), v.hold.c_str(), v.defined.c_str());
    }
    return 0;
}

// A law as `report` recorded it: its sides as text and in prefix form, and on which of the record's spaces it held
// and was defined ("all", or a character a space).
// `common`, when recorded: on each space, the tuples both sides had a value on -- a law that now holds there on fewer
// (its terms made undefined where it failed) is a change, not a pass or a gain.
struct Recorded { std::string lhs, rel, rhs, lhs_form, rhs_form, hold, defined; int size = 0; std::vector<int> common; };
struct Missing { std::string space, operation; };
struct Record { std::vector<std::string> spaces; std::vector<Recorded> laws; std::vector<Missing> missing; };

inline Record read_record(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot read " + path);
    std::stringstream text;
    text << in.rdbuf();
    const auto doc = json::parse(text.str());
    if (!doc) throw std::runtime_error(path + ": " + doc.error());
    const auto str = [&](const json::Value& o, const char* k) {
        const json::Value* v = o.get(k);
        if (!v || !v->is_string()) throw std::runtime_error(path + ": a law without \"" + std::string(k) + "\"");
        return v->string();
    };
    Record r;
    const json::Value *spaces = doc->get("spaces"), *laws = doc->get("laws");
    if (!spaces || !spaces->is_array() || !laws || !laws->is_array()) throw std::runtime_error(path + ": no spaces or laws");
    for (const auto& s : spaces->array()) r.spaces.push_back(s.string());
    for (const auto& l : laws->array()) {
        const json::Value* size = l.get("size");
        r.laws.push_back({str(l, "lhs"), str(l, "rel"), str(l, "rhs"), str(l, "lhs_form"), str(l, "rhs_form"), str(l, "hold"),
                          str(l, "defined"), size && size->is_number() ? int(size->number()) : 0});
        if (const json::Value* c = l.get("common"); c && c->is_string()) {
            std::istringstream in(c->string());
            for (std::string n; std::getline(in, n, ',');) r.laws.back().common.push_back(std::atoi(n.c_str()));
        }
    }
    if (const json::Value* m = doc->get("missing"); m && m->is_array())
        for (const auto& x : m->array()) r.missing.push_back({str(x, "space"), str(x, "operation")});
    return r;
}

// Which spaces of a record a mask names: "all", or a character a space.
inline bool on(const std::string& mask, std::size_t k) { return mask == "all" || (k < mask.size() && mask[k] == '1'); }

// What the laws say is wrong. A space that breaks laws its neighbours keep -- a law that holds on at least `neighbours`
// of the spaces it is defined on and not on this one -- is a task, its first law (smallest, then by text) the claim;
// arithmetic a space's tangent lacks is one too. A task someone looked at and found no defect (`triaged`, by space
// and claim) keeps its reason. `check` says how to ask a space again.
struct Task {
    std::string kind, space, claim;
    int laws = 0;
    std::vector<std::string> examples;
    std::string check, triaged;
};
struct Triaged { std::string space, claim, reason; };

inline std::vector<Task> tasks_of(const Record& r, const std::vector<Triaged>& triaged, double neighbours,
                                  const std::function<std::string(const std::string&)>& check_space,
                                  const std::string& check_missing) {
    std::map<std::string, std::vector<const Recorded*>> by_space;
    for (const auto& L : r.laws) {
        if (L.hold == "all") continue;
        std::size_t defined = 0, held = 0;
        for (std::size_t k = 0; k < r.spaces.size(); ++k) defined += on(L.defined, k), held += on(L.defined, k) && on(L.hold, k);
        if (!defined || double(held) < neighbours * double(defined)) continue;
        for (std::size_t k = 0; k < r.spaces.size(); ++k)
            if (on(L.defined, k) && !on(L.hold, k)) by_space[r.spaces[k]].push_back(&L);
    }
    std::vector<Task> out;
    const auto text = [](const Recorded* l) { return l->lhs + " " + l->rel + " " + l->rhs; };
    for (auto& [space, laws] : by_space) {
        std::stable_sort(laws.begin(), laws.end(), [](const Recorded* x, const Recorded* y) {
            return std::tie(x->size, x->lhs, x->rhs) < std::tie(y->size, y->lhs, y->rhs);
        });
        Task t{"breaks a law of its neighbours", space, text(laws[0]), int(laws.size()), {}, check_space(space), {}};
        for (std::size_t i = 0; i < laws.size() && i < 5; ++i) t.examples.push_back(text(laws[i]));
        for (const auto& x : triaged)
            if (x.space == space && x.claim == t.claim) { t.triaged = x.reason; break; }
        out.push_back(std::move(t));
    }
    for (const auto& m : r.missing) out.push_back({"missing operation", m.space, m.operation, 0, {}, check_missing, {}});
    return out;
}

// The tasks as the record keeps them (tasks.json).
inline json::Value tasks_json(const std::vector<Task>& tasks) {
    json::Array a;
    for (const auto& t : tasks) {
        json::Object o{{"kind", {t.kind}}, {"space", {t.space}}, {"claim", {t.claim}}};
        if (t.kind != "missing operation") {
            json::Array ex;
            for (const auto& e : t.examples) ex.push_back({e});
            o.emplace_back("laws", json::Value{double(t.laws)});
            o.emplace_back("examples", json::Value{std::move(ex)});
        }
        o.emplace_back("check", json::Value{t.check});
        if (!t.triaged.empty()) o.emplace_back("triaged", json::Value{t.triaged});
        a.push_back({std::move(o)});
    }
    return {std::move(a)};
}

// Where the recorded laws now hold or are defined otherwise than recorded, on the world's spaces (each one of the
// record's): a line a change. A law recorded as "all" (an older record's merges) that a space cannot now ask is
// "no longer defined" there: silence is not a pass.
template<class Sig> std::vector<std::string> changes(World<Sig>& w, const Record& rec, const std::function<int(const std::string&)>& parse) {
    std::vector<std::size_t> column;
    for (const auto& s : w.spaces) {
        const auto at = std::find(rec.spaces.begin(), rec.spaces.end(), s->name);
        if (at == rec.spaces.end()) throw std::runtime_error("a space the record does not have: " + s->name);
        column.push_back(std::size_t(at - rec.spaces.begin()));
    }
    std::vector<std::string> out;
    for (const auto& L : rec.laws) {
        const Verdict v = verdict(w, parse(L.lhs_form), L.rel, parse(L.rhs_form));
        for (std::size_t k = 0; k < w.spaces.size(); ++k) {
            const bool all = L.hold == "all";
            bool was_h = all || L.hold[column[k]] == '1', was_d = L.defined == "all" || L.defined[column[k]] == '1';
            const bool now_h = v.hold[k] == '1', now_d = v.defined[k] == '1';
            if (now_h && column[k] < L.common.size() && v.common[k] < L.common[column[k]]) {
                out.push_back(w.spaces[k]->name + ": " + L.lhs + " " + L.rel + " " + L.rhs + " holds on fewer tuples");
                continue;
            }
            if (was_h == now_h && was_d == now_d) continue;
            const char* what = was_d && !now_d ? "is no longer defined" : was_h && !now_h ? "held, now fails"
                             : now_h && !was_h ? "failed, now holds" : now_d ? "is now defined" : "is no longer defined";
            out.push_back(w.spaces[k]->name + ": " + L.lhs + " " + L.rel + " " + L.rhs + " " + what);
        }
    }
    return out;
}

// The recorded laws at `path` evaluated again on the world's spaces; any change printed and failed. A law that now
// fails is a regression; one that now holds is a gain, taken by discovering again.
template<class Sig> int hold(World<Sig>& w, const std::string& path, const std::function<int(const std::string&)>& parse) {
    const Record rec = read_record(path);
    const auto ch = changes(w, rec, parse);
    std::string names;
    for (const auto& s : w.spaces) names += (names.empty() ? "" : ", ") + s->name;
    std::printf("%zu laws checked on %zu spaces (%s): %zu changes\n", rec.laws.size(), w.spaces.size(), names.c_str(), ch.size());
    for (const auto& c : ch) std::printf("  %s\n", c.c_str());
    return ch.empty() ? 0 : 1;
}

// A side of a law in prefix form, read into the world's pool (once per form) and its index returned. `ops` names
// the signature's operations with their sort and arity; an atom is a term the pool already has, by its prefix form.
template<class Sig> class FormReader {
public:
    using Op = typename Sig::Op;
    using Sort = typename Sig::Sort;
    using Ops = std::map<std::string, std::tuple<Op, Sort, std::size_t>>;
    FormReader(World<Sig>& w, const Ops& ops) : w_(w), ops_(ops) {
        for (int i = 0; i < int(w.pool.size()); ++i) known_[w.pool[std::size_t(i)].sexp] = i;
    }
    int operator()(const std::string& side) { std::size_t at = 0; return read(side, at); }

private:
    World<Sig>& w_;
    const Ops& ops_;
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
        const auto it = ops_.find(op);
        if (it == ops_.end()) throw std::runtime_error("unknown operation " + op);
        const auto [o, sort, arity] = it->second;
        if (args.size() != arity) throw std::runtime_error(op + " takes " + std::to_string(arity) + " arguments: " + form);
        Term<Sig> t{};
        t.op = o, t.sort = sort;
        t.text = t.sexp = form;
        t.a = args[0], t.b = arity > 1 ? args[1] : -1;
        w_.add({t}, false);
        return known_[form] = int(w_.pool.size()) - 1;
    }
};

}  // namespace rsc::laws
