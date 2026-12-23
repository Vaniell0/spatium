// The finder over the typed graph of the library (rsc/spatium/graph.json): every route to a quantity on a type,
// turned into C++, run against a reference, and what came of each. It reads the graph through rsc/core and includes
// nothing of the library; the routes it writes are compiled by the build (rsc_find_emit.cpp writes them into the build
// directory, rsc_find.cpp runs them, classifies them and writes the report and the witness pairs).
//
// A route is an ordered list of edges of the graph, each after the edges that yield its needs. Every edge becomes one
// function `e<k>` that does what the edge names, calling the functions of the edges it needs; the last is the route.
// Nothing is written by hand per route.
//
//   member      `s.exp_map(p, v, t)`                       the form the type states itself
//   adl         `exp_map(s, p, v, t)`                       a free function found by argument-dependent lookup
//   derived     `sqrt(metric(s, p, log_map(s, p, q), ...))`  access.hpp's third step, from the needs of the edge
//   generic     geodesic = exp_p(t log_p q), midpoint = geodesic at 1/2
//   components  a product from its factors' functions (factor spaces `s.space1`, `s.space2`)
//   group       a Lie group manifold from its group (`s.group`)
//   lift:<S>    the same quantity computed on the space over scalar S, the sample converted up and the answer back to
//               double (tests/symmetry/rsc_pair_support.hpp: up_pt, up_tan, up_sc, down)
//
// An edge counts one call (rsc_pair::calls()) when it runs; a lift counts none, it only converts. That is the cost of a
// route: the operation calls one evaluation makes.
//
// The independence rule: two routes are independent when they share no node. A node is an edge seen without its
// scalar: (type before '@', operation, variant). Scalar lifts are conversions of arithmetic, which is trusted, so they
// are not nodes; what is computed on the lifted space is, under the type's own name. Arithmetic, sqrt, exp, acos and
// cos are the trusted base because every route ends in them. What the graph cannot see is what a node calls inside
// the library (a product's member distance calls its factors' distance); the rule is structural, not semantic.
//
// The reference of a (type, operation) is the route that is one member (or ADL) closed form the matrix verified at
// L3; where the type has none, the Real50 lift of its shortest route; failing that, the shortest of the most verified.
// Each route is held to a bound that is the sum of what the two paths promise. Outcomes, for a route that is not the
// reference: it disagrees (a finding: the worst input, the error and the bound), or it agrees -- the chain is the same
// as another route at another scalar (a lift), or it shares a node with the reference, or it is independent of it; an
// independent route that brings a node no earlier witness covered is written as a pair in
// tests/symmetry/pairs/rsc_<type>_<operation>.cpp. Any agreeing route that makes fewer calls than the reference is
// listed as well. A route that does not compile fails the build of rsc_find.
#pragma once

#include <rsc/core/graph.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace rsc_find {

using std::string;
using Route = rsc::Route;

inline constexpr std::size_t default_samples = 300;   // the rule of three then bounds the unmatched measure by 1 %
inline constexpr std::size_t depth = 9;               // a product of two derived factors, lifted, is 8 edges
inline constexpr const char* command = "rsc_find --all";

// the arguments of each quantity: (name, kind) with kind pt (a point), tan (a tangent), sc (a scalar); the order is the
// order operations are reported in
struct Signature {
    string op;
    std::vector<std::pair<string, string>> args;
    string harness;   // what a draw d (rsc_pair::Draw) is called with: points d.p, d.q, tangents d.u, d.v at p
    string tier;      // what each path promises: see rsc_pair_support.hpp (allowance)
};
inline const std::vector<Signature>& signatures() {
    static const std::vector<Signature> s{
        {"exp_map", {{"p", "pt"}, {"v", "tan"}, {"t", "sc"}}, "d.p, d.u, 1.0", "Smooth"},
        {"log_map", {{"p", "pt"}, {"q", "pt"}}, "d.p, d.q", "Inverse"},
        {"metric", {{"p", "pt"}, {"u", "tan"}, {"v", "tan"}}, "d.p, d.u, d.v", "Smooth"},
        {"distance", {{"p", "pt"}, {"q", "pt"}}, "d.p, d.q", "Inverse"},
        {"norm_at", {{"p", "pt"}, {"v", "tan"}}, "d.p, d.v", "Smooth"},
        {"project", {{"p", "pt"}}, "d.p", "Smooth"},
        {"normal", {{"p", "pt"}}, "d.p", "Smooth"},
        {"geodesic", {{"p", "pt"}, {"q", "pt"}, {"t", "sc"}}, "d.p, d.q, 0.25", "Inverse"},
        {"midpoint", {{"p", "pt"}, {"q", "pt"}}, "d.p, d.q", "Inverse"},
    };
    return s;
}
inline const Signature* signature(const string& op) {
    for (const auto& s : signatures())
        if (s.op == op) return &s;
    return nullptr;
}
inline std::size_t op_index(const string& op) {
    for (std::size_t i = 0; i < signatures().size(); ++i)
        if (signatures()[i].op == op) return i;
    return signatures().size();
}

inline string member_name(const string& op) {
    static const std::map<string, string> m{{"exp_map", "exp_map"}, {"log_map", "log_map"}, {"metric", "metric_at"},
                                            {"distance", "distance"}, {"project", "project"}, {"normal", "normal"},
                                            {"compose", "compose"}, {"inverse", "inverse"}, {"lie_exp", "exp"}, {"lie_log", "log"}};
    const auto it = m.find(op);
    if (it == m.end()) throw std::invalid_argument("no member name for " + op);
    return it->second;
}

inline const char* pills = "void exp_map() = delete; void log_map() = delete; void metric_at() = delete; void distance() = delete; "
                           "void project() = delete; void normal() = delete;";

inline string strip_scalar(const string& id) { return id.substr(0, id.find('@')); }

// the type's name as an identifier: runs of other characters an underscore, none at either end
inline string file_stem(const string& id) {
    string out;
    bool gap = false;
    for (char c : id) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
            if (gap) out += '_';
            out += c;
            gap = false;
        } else gap = true;
    }
    if (gap) out += '_';
    const auto a = out.find_first_not_of('_');
    if (a == string::npos) return "";
    return out.substr(a, out.find_last_not_of('_') - a + 1);
}

inline string printf_string(const char* format, double x) {
    if (std::isnan(x)) return "nan";
    char b[64];
    std::snprintf(b, sizeof b, format, x);
    return b;
}
inline string fmt(double x) { return printf_string("%.2g", x); }

// ── The graph as the finder reads it ───────────────────────────
using NodeKey = std::tuple<string, string, string>;   // (type without its scalar, operation, variant)
using NodeSet = std::set<NodeKey>;

class View {
public:
    static View parse(std::string_view text) {
        auto doc = rsc::json::parse(text);
        if (!doc) throw std::runtime_error(doc.error());
        auto g = rsc::Graph::parse(text);
        if (!g) throw std::runtime_error(g.error());
        View v{std::move(*g), std::move(*doc)};
        for (const auto& n : v.doc_.get("nodes")->array()) {
            const string id = n.get("id")->string();
            v.order_.emplace(id, v.order_.size());
            v.node_.emplace(id, &n);
        }
        return v;
    }
    static View load(const string& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw std::runtime_error("cannot open " + path);
        std::ostringstream ss;
        ss << in.rdbuf();
        return parse(ss.str());
    }

    const rsc::Graph& core() const { return g_; }
    // the concepts a type satisfies that ask its objects for `member` themselves (a concept node's "members"): what the
    // type must keep declaring to stay what it is
    std::vector<string> concepts_needing(const string& type, const string& member) const {
        std::vector<string> out;
        for (const auto& e : doc_.get("edges")->array()) {
            if (e.get("kind")->string() != "satisfies" || e.get("from")->string() != type) continue;
            const auto it = node_.find(e.get("to")->string());
            const rsc::json::Value* m = it == node_.end() ? nullptr : it->second->get("members");
            if (m && m->is_array())
                for (const auto& x : m->array())
                    if (x.string() == member) out.push_back(e.get("to")->string());
        }
        return out;
    }
    // the C++ name of a type node (its "cpp"), empty where the graph gives none
    string cpp_of(const string& id) const {
        const auto it = node_.find(id);
        const rsc::json::Value* c = it == node_.end() ? nullptr : it->second->get("cpp");
        return c && c->is_string() ? c->string() : string();
    }
    const rsc::Edge& edge(std::size_t i) const { return g_.edges()[i]; }
    const string& subject(std::size_t i) const { return edge(i).inputs[0]; }
    bool is_lift(std::size_t i) const { return edge(i).variant.starts_with("lift"); }

    // the need k of edge i as (type, quantity)
    std::pair<string, string> want(std::size_t i, std::size_t k) const {
        const string& w = edge(i).needs[k];
        const auto hash = w.find('#');
        if (hash != string::npos) return {w.substr(0, hash), w.substr(hash + 1)};
        return {subject(i), w};
    }

    // the nodes of a route (the independence rule above): lifts are not nodes
    NodeSet nodes_of(const Route& route) const {
        NodeSet out;
        for (auto i : route)
            if (!is_lift(i)) out.emplace(strip_scalar(subject(i)), edge(i).op, edge(i).variant);
        return out;
    }

    // the route in one line, dependencies first: `log_map[member] > metric[member] > distance[derived]`
    string describe(const Route& route, const string& start) const {
        string out;
        for (auto i : route) {
            if (!out.empty()) out += " > ";
            out += edge(i).op + "[" + edge(i).variant + "]" + (subject(i) == start ? "" : " on " + subject(i));
        }
        return out;
    }

    // a name for a pair: the last edge's variant, and what it is built from when that is not obvious
    string short_name(const Route& route, const string& start) const {
        const auto last = route.back();
        if (is_lift(last)) {
            const Route inner(route.begin(), route.end() - 1);
            return edge(last).variant + " of " + short_name(inner, route.size() > 1 ? subject(route[route.size() - 2]) : start);
        }
        if (route.size() == 1) return edge(last).variant;
        string out = edge(last).variant + " (";
        for (std::size_t k = 0; k + 1 < route.size(); ++k) {
            const auto i = route[k];
            out += (k ? ", " : "") + edge(i).op + " " + edge(i).variant +
                   (subject(i) == subject(last) ? "" : " on " + strip_scalar(subject(i)));
        }
        return out + ")";
    }

    string cell_of(const string& id) const {
        const auto it = node_.find(id);
        if (it == node_.end()) return "";
        const auto* c = it->second->get("cell");
        return c ? c->string() : "";
    }
    bool has_factors(const string& id) const { return node_.at(id)->get("factors") != nullptr; }
    std::size_t order(const string& id) const { return order_.at(id); }

private:
    View(rsc::Graph g, rsc::json::Value doc) : g_(std::move(g)), doc_(std::move(doc)) {}
    rsc::Graph g_;
    rsc::json::Value doc_;
    std::map<string, std::size_t> order_;
    std::map<string, const rsc::json::Value*> node_;
};

// ── One edge as a function ─────────────────────────────────────

inline string emit_edge(const View& g, const Route& route, std::size_t k, const std::map<std::pair<string, string>, std::size_t>& fn) {
    const auto i = route[k];
    const rsc::Edge& e = g.edge(i);
    const string &op = e.op, &variant = e.variant;
    const string name = "e" + std::to_string(k);
    std::vector<string> needs;
    for (std::size_t n = 0; n < e.needs.size(); ++n) needs.push_back("e" + std::to_string(fn.at(g.want(i, n))));
    const string count = "++rsc_pair::calls();";

    if (variant == "member" || variant == "adl") {
        const string call = variant == "member" ? "s." + member_name(op) + "(a...)" : member_name(op) + "(s, a...)";
        return "inline auto " + name + "(const auto& s, const auto&... a) { " + count + " return rsc_pair::val(" + call + "); }";
    }

    const Signature* sig = signature(op);
    string params;
    if (sig)
        for (const auto& [a, kind] : sig->args) params += (params.empty() ? "" : ", ") + string("const auto& ") + a;
    const string head = "inline auto " + name + "(const auto& s" + (params.empty() ? "" : ", " + params) + ")";

    if (variant == "derived" && op == "distance")
        return head + " { " + count + " using std::sqrt; const auto v = " + needs[0] + "(s, p, q); return rsc_pair::val(sqrt(" + needs[1] +
               "(s, p, v, v))); }";
    if (variant == "derived" && op == "norm_at")
        return head + " { " + count + " using std::sqrt; return rsc_pair::val(sqrt(" + needs[0] + "(s, p, v, v))); }";
    if (variant == "generic" && op == "geodesic")
        return head + " { " + count + " using Tv = spatium::spaces::tangent_t<std::remove_cvref_t<decltype(s)>>; return rsc_pair::val(" +
               needs[0] + "(s, p, Tv{" + needs[1] + "(s, p, q)}, t)); }";
    if (variant == "generic" && op == "midpoint")
        return head + " { " + count + " using T = spatium::spaces::scalar_t<std::remove_cvref_t<decltype(s)>>; return rsc_pair::val(" +
               needs[0] + "(s, p, q, T{1} / T{2})); }";

    if (variant == "components") {
        const string &a = needs.front(), &b = needs.back();   // one need when the two factors are the same type
        const string pre = "using S = std::remove_cvref_t<decltype(s)>; ";
        auto f1 = [](const string& part, const string& x) { return "S::template first_of<typename S::" + part + ">(" + x + ")"; };
        auto f2 = [](const string& part, const string& x) { return "S::template second_of<typename S::" + part + ">(" + x + ")"; };
        string body;
        if (op == "distance")
            body = "using std::sqrt; const auto d1 = " + a + "(s.space1, " + f1("P1", "p") + ", " + f1("P1", "q") + "); const auto d2 = " + b +
                   "(s.space2, " + f2("P2", "p") + ", " + f2("P2", "q") + "); return rsc_pair::val(sqrt(d1 * d1 + d2 * d2));";
        else if (op == "exp_map")
            body = "return S::template join_as<typename S::PointType>(typename S::P1(" + a + "(s.space1, " + f1("P1", "p") + ", " +
                   f1("V1", "v") + ", t)), typename S::P2(" + b + "(s.space2, " + f2("P2", "p") + ", " + f2("V2", "v") + ", t)));";
        else if (op == "log_map")
            body = "return S::template join_as<typename S::TangentVector>(typename S::V1(" + a + "(s.space1, " + f1("P1", "p") + ", " +
                   f1("P1", "q") + ")), typename S::V2(" + b + "(s.space2, " + f2("P2", "p") + ", " + f2("P2", "q") + ")));";
        else if (op == "metric")
            body = "return rsc_pair::val(" + a + "(s.space1, " + f1("P1", "p") + ", " + f1("V1", "u") + ", " + f1("V1", "v") + ") + " + b +
                   "(s.space2, " + f2("P2", "p") + ", " + f2("V2", "u") + ", " + f2("V2", "v") + "));";
        else throw std::invalid_argument("no components emission for " + op);
        return head + " { " + count + " " + pre + body + " }";
    }

    if (variant == "group") {
        const string pre = "using S = std::remove_cvref_t<decltype(s)>; ";
        string body;
        if (op == "exp_map")
            body = "return " + needs[0] + "(s.group, p, " + needs[1] + "(s.group, typename S::TangentVector{v * t}));";
        else if (op == "log_map")
            body = "return typename S::TangentVector{" + needs[2] + "(s.group, " + needs[0] + "(s.group, " + needs[1] + "(s.group, p), q))};";
        else throw std::invalid_argument("no group emission for " + op);
        return head + " { " + count + " " + pre + body + " }";
    }

    if (variant.starts_with("lift:") && sig) {
        const string suffix = variant.substr(5);
        const string ctype = suffix == "Real50" ? "spatium::Real50" : suffix == "Dual" ? "spatium::Dual<double>" : "";
        if (ctype.empty()) throw std::invalid_argument("no scalar for " + variant);
        string conv;
        for (const auto& [a, kind] : sig->args)
            conv += ", " + (kind == "pt" ? "rsc_pair::up_pt<R>(sl, " + a + ")" : kind == "tan" ? "rsc_pair::up_tan<R>(" + a + ")" : "rsc_pair::up_sc<R>(" + a + ")");
        return head + " { using R = " + ctype + "; static const auto sl = " + g.cell_of(g.want(i, 0).first) +
               "::make<R>(); return rsc_pair::down(" + needs[0] + "(sl" + conv + ")); }";
    }

    throw std::invalid_argument("no emission for " + op + " [" + variant + "]");
}

// the functions of a route, to be placed in a namespace of their own; the route is e<len-1>
inline string emit_route(const View& g, const Route& route) {
    std::map<std::pair<string, string>, std::size_t> fn;
    for (std::size_t k = 0; k < route.size(); ++k) fn[{g.subject(route[k]), g.edge(route[k]).output}] = k;
    string out = pills;
    for (std::size_t k = 0; k < route.size(); ++k) out += "\n" + emit_edge(g, route, k, fn);
    return out;
}

inline string entry_name(const Route& route) { return "e" + std::to_string(route.size() - 1); }

// the call of the route on a draw `d` in a context with the space `space`
inline string call(const string& ns, const Route& route, const string& op) {
    return ns + "::" + entry_name(route) + "(space, " + signature(op)->harness + ")";
}

// ── Routes and the reference ───────────────────────────────────

struct Listed {
    string type, op;
    std::vector<Route> routes;
};

// every (type, quantity) that has a route, types in the graph's order, quantities in the order their edges come
inline std::vector<Listed> listing(const View& g) {
    std::vector<Listed> out;
    for (const rsc::Node& n : g.core().nodes()) {
        if (n.kind != rsc::NodeKind::Type) continue;
        std::vector<string> ops;
        for (const rsc::Edge& e : g.core().edges())
            if (e.kind == rsc::EdgeKind::Operation && e.inputs[0] == n.id && std::ranges::find(ops, e.output) == ops.end()) ops.push_back(e.output);
        for (const string& op : ops)
            if (auto routes = g.core().routes(n.id, op, depth); !routes.empty()) out.push_back({n.id, op, std::move(routes)});
    }
    return out;
}

// (index, why): a closed form of the type's own at L3; else the shortest Real50 lift; else the most verified shortest
inline std::pair<std::size_t, string> choose_reference(const View& g, const std::vector<Route>& routes) {
    for (std::size_t k = 0; k < routes.size(); ++k) {
        const auto& e = g.edge(routes[k][0]);
        if (routes[k].size() == 1 && (e.variant == "member" || e.variant == "adl") && e.level == 3) return {k, e.variant + " closed form, L3"};
    }
    for (std::size_t k = 0; k < routes.size(); ++k)
        if (g.edge(routes[k].back()).variant == "lift:Real50") return {k, "Real50 lift"};
    auto key = [&](std::size_t k) {
        int lowest = 3;
        for (auto i : routes[k]) lowest = std::min(lowest, g.edge(i).level);
        return std::tuple{-lowest, routes[k].size(), k};
    };
    std::size_t best = 0;
    for (std::size_t k = 1; k < routes.size(); ++k)
        if (key(k) < key(best)) best = k;
    return {best, "shortest of the most verified (no L3 closed form, no Real50 lift)"};
}

inline int route_level(const View& g, const Route& r) {
    int lowest = 3;
    for (auto i : r) lowest = std::min(lowest, g.edge(i).level);
    return lowest;
}

// one route run against the reference (rsc_pair::Row, its numbers as the report reads them)
struct Row {
    std::size_t samples = 0, failures = 0, first = 0, index = 0, calls = 0, ref_calls = 0;
    double ratio = 0, dist = 0, bound = 0, ns = 0, ref_ns = 0;
    string input;
};

// what a shard of the build returns: one row of a route
struct Hit {
    string type, op;
    std::size_t route = 0;
    Row row;
};

// to nine digits, as the numbers were printed between the run and the report
inline double nine(double x) { return std::strtod(printf_string("%.9g", x).c_str(), nullptr); }

template<class R> Hit hit(const char* type, const char* op, std::size_t route, const R& r) {
    return {type, op, route,
            Row{r.samples, r.failures, r.first_failure, r.worst_index, r.calls, r.ref_calls, nine(r.worst_ratio), nine(r.worst_dist),
                nine(r.worst_bound), r.ns, r.ref_ns, r.worst_input}};
}

struct Target {
    string tid, op;
    std::vector<Route> routes;
    std::size_t ref = 0;
    string why;
    std::map<std::size_t, Row> rows;
    std::map<std::size_t, std::pair<string, string>> outcome;   // route -> (kind, text)
    std::set<std::size_t> cheaper;
};

struct Skipped {
    std::size_t not_emitted = 0, no_sampler = 0, single = 0;
};

inline std::pair<std::vector<Target>, Skipped> targets_of(const View& g, const std::vector<Listed>& listed, const string& only_type = "",
                                                          const string& only_op = "") {
    std::vector<Target> out;
    Skipped skipped;
    for (const auto& l : listed) {
        if (l.type.find('@') != string::npos) continue;
        if (!only_type.empty() && (l.type != only_type || l.op != only_op)) continue;
        if (!signature(l.op)) {
            if (l.routes.size() >= 2) ++skipped.not_emitted;
            continue;
        }
        if (l.routes.size() < 2) {
            ++skipped.single;
            continue;
        }
        if (g.cell_of(l.type).empty()) {
            ++skipped.no_sampler;
            continue;
        }
        auto [ref, why] = choose_reference(g, l.routes);
        out.push_back({l.type, l.op, l.routes, ref, why, {}, {}, {}});
    }
    // factors before products, so a product's factors are witnessed first
    std::ranges::stable_sort(out, {}, [&](const Target& t) { return std::tuple{g.has_factors(t.tid), g.order(t.tid), op_index(t.op)}; });
    return {out, skipped};
}

// ── The shards the build compiles ──────────────────────────────

// the types of the targets, each in one of `count` translation units, each unit a function that runs its types' routes
inline std::vector<string> shard_sources(const View& g, const std::vector<Target>& targets, std::size_t count) {
    std::vector<string> types;
    for (const auto& t : targets)
        if (std::ranges::find(types, t.tid) == types.end()) types.push_back(t.tid);
    std::vector<string> out(count);
    std::vector<string> dispatch(count);
    for (std::size_t s = 0; s < count; ++s)
        out[s] = "// Generated by rsc_find_emit from rsc/spatium/graph.json -- do not edit.\n#include \"rsc_pair_support.hpp\"\n"
                 "#include <rsc/spatium/find.hpp>\n\nnamespace {\n";
    for (std::size_t k = 0; k < types.size(); ++k) {
        const string& tid = types[k];
        string& o = out[k % count];
        const string ns = "t_" + file_stem(tid);
        o += "namespace " + ns + " {\nusing Cell = " + g.cell_of(tid) + ";\nconst auto space = Cell::make<double>();\n";
        string run = "void run(std::vector<rsc_find::Hit>& out, std::size_t n, std::string_view only_op) {\n";
        std::size_t oi = 0;
        for (const auto& t : targets) {
            if (t.tid != tid) continue;
            for (std::size_t j = 0; j < t.routes.size(); ++j)
                o += "namespace o" + std::to_string(oi) + "_r" + std::to_string(j) + " {\n" + emit_route(g, t.routes[j]) + "\n}\n";
            const string ref = "o" + std::to_string(oi) + "_r" + std::to_string(t.ref);
            run += "    if (only_op.empty() || only_op == \"" + t.op + "\") {\n";
            for (std::size_t j = 0; j < t.routes.size(); ++j) {
                const string r = "o" + std::to_string(oi) + "_r" + std::to_string(j);
                run += "        out.push_back(rsc_find::hit(\"" + tid + "\", \"" + t.op + "\", " + std::to_string(j) +
                       ", rsc_pair::compare<Cell>(n, [&](const auto& d) { return " + call(ref, t.routes[t.ref], t.op) +
                       "; }, [&](const auto& d) { return " + call(r, t.routes[j], t.op) +
                       "; }, [&](const auto& d) { return rsc_pair::bound<Cell>(rsc_pair::Tier::" + signature(t.op)->tier + ", d); })));\n";
            }
            run += "    }\n";
            ++oi;
        }
        o += run + "}\n}  // namespace " + ns + "\n";
        dispatch[k % count] += "    if (only_type.empty() || only_type == \"" + tid + "\") " + ns + "::run(out, n, only_op);\n";
    }
    for (std::size_t s = 0; s < count; ++s)
        out[s] += "}  // namespace\n\nvoid rsc_find_shard_" + std::to_string(s) +
                  "(std::vector<rsc_find::Hit>& out, std::size_t n, std::string_view only_type, std::string_view only_op) {\n" + dispatch[s] + "}\n";
    return out;
}

// ── Outcomes ───────────────────────────────────────────────────

// fills outcome and cheaper for every route; returns the witnesses, (target, route)
inline std::vector<std::pair<std::size_t, std::size_t>> classify(const View& g, std::vector<Target>& targets) {
    NodeSet covered;
    std::vector<std::pair<std::size_t, std::size_t>> witnesses;
    for (std::size_t ti = 0; ti < targets.size(); ++ti) {
        Target& t = targets[ti];
        const NodeSet ref_nodes = g.nodes_of(t.routes[t.ref]);
        std::map<NodeSet, std::size_t> chain{{ref_nodes, t.ref}};
        const Row* ref_row = t.rows.contains(t.ref) ? &t.rows.at(t.ref) : nullptr;
        for (std::size_t j = 0; j < t.routes.size(); ++j) {
            const NodeSet nodes = g.nodes_of(t.routes[j]);
            if (j == t.ref) {
                t.outcome[j] = {"reference", "reference: " + t.why};
                continue;
            }
            const Row& row = t.rows.at(j);
            if (row.failures) {
                t.outcome[j] = {"disagrees", "DISAGREES on " + std::to_string(row.failures) + " of " + std::to_string(row.samples) + " inputs"};
                chain.emplace(nodes, j);
                continue;
            }
            if (ref_row && row.calls < row.ref_calls) t.cheaper.insert(j);
            if (const auto it = chain.find(nodes); it != chain.end()) {
                t.outcome[j] = {"agrees", it->second == t.ref ? "agrees; the chain of the reference at another scalar"
                                                              : "agrees; the chain of route " + std::to_string(it->second + 1) + " at another scalar"};
                continue;
            }
            chain.emplace(nodes, j);
            std::vector<NodeKey> shared;
            std::ranges::set_intersection(ref_nodes, nodes, std::back_inserter(shared));
            if (!shared.empty()) {
                string text = "agrees; shares ";
                for (std::size_t k = 0; k < std::min<std::size_t>(3, shared.size()); ++k)
                    text += (k ? ", " : "") + std::get<0>(shared[k]) + "." + std::get<1>(shared[k]) + "[" + std::get<2>(shared[k]) + "]";
                t.outcome[j] = {"agrees", text + (shared.size() > 3 ? " ..." : "") + " with the reference"};
                continue;
            }
            bool brings = false;
            for (const auto& n : nodes) brings = brings || !covered.contains(n);
            if (brings) {
                t.outcome[j] = {"witness", "agrees and independent: witness"};
                witnesses.emplace_back(ti, j);
                covered.insert(nodes.begin(), nodes.end());
                covered.insert(ref_nodes.begin(), ref_nodes.end());
            } else t.outcome[j] = {"independent", "agrees and independent; every node already witnessed"};
        }
    }
    return witnesses;
}

// ── The entropy of what the routes hold ────────────────────────
//
// The S of the free energy (rsc/README.md, "What drives it"), over the finder's targets: for each (type, operation),
// the variety of the routes that agree with the reference -- distinct by the chain of nodes and the arithmetic they
// run in, so the same chain lifted to Real50 is another variant and a route seen twice is one -- in bits, log2 of
// their number; and the gain, log2 of the reference's calls over the cheapest agreeing route's, never below 0, so a
// slower route kept for precision costs nothing.
// With `dropped`, the routes through any of those nodes are gone (an implementation the library would no longer
// hold); a target left with no agreeing route is counted in `lost`: its operation would be gone.
struct Entropy {
    double variety = 0, gain = 0;
    std::size_t targets = 0, routes = 0, lost = 0;
    double total() const { return variety + gain; }
};

inline Entropy entropy(const View& g, const std::vector<Target>& targets, const NodeSet& dropped = {}) {
    Entropy e;
    for (const auto& t : targets) {
        bool had = false;
        std::set<std::pair<NodeSet, string>> distinct;
        std::size_t best = std::numeric_limits<std::size_t>::max();
        for (std::size_t j = 0; j < t.routes.size(); ++j) {
            const auto o = t.outcome.find(j);
            const auto row = t.rows.find(j);
            if (o == t.outcome.end() || row == t.rows.end()) continue;
            const string& kind = o->second.first;
            if (kind != "reference" && kind != "agrees" && kind != "witness" && kind != "independent") continue;
            const auto& r = t.routes[j];
            had = true;
            const NodeSet nodes = g.nodes_of(r);
            if (std::ranges::any_of(nodes, [&](const NodeKey& n) { return dropped.contains(n); })) continue;
            distinct.emplace(nodes, g.is_lift(r.back()) ? g.edge(r.back()).variant : string());
            best = std::min(best, row->second.calls);
        }
        if (distinct.empty()) {
            e.lost += had;
            continue;
        }
        ++e.targets;
        e.routes += distinct.size();
        e.variety += std::log2(double(distinct.size()));
        const auto ref = t.rows.find(t.ref);
        if (ref != t.rows.end() && best > 0 && ref->second.calls > best) e.gain += std::log2(double(ref->second.calls) / double(best));
    }
    return e;
}

// ── Witness files ──────────────────────────────────────────────

// file name -> source, a file a (type, operation) with its witnesses
inline std::map<string, string> witness_files(const View& g, const std::vector<Target>& targets,
                                              const std::vector<std::pair<std::size_t, std::size_t>>& witnesses, std::size_t samples) {
    std::vector<std::pair<std::size_t, std::vector<std::size_t>>> groups;   // target, its witness routes, in the order found
    for (auto [ti, j] : witnesses) {
        auto it = std::ranges::find(groups, ti, &std::pair<std::size_t, std::vector<std::size_t>>::first);
        if (it == groups.end()) groups.push_back({ti, {j}});
        else it->second.push_back(j);
    }
    std::map<string, string> files;
    for (const auto& [ti, routes] : groups) {
        const Target& t = targets[ti];
        const string stem = file_stem(t.tid) + "_" + t.op, ns = "rsc_" + stem;
        const Route& ref = t.routes[t.ref];
        string o = "// generated by rsc_find, do not edit; regenerate: " + string(command) + "\n// " + t.tid + " " + t.op + ". The reference is " +
                   g.describe(ref, t.tid) + " (" + t.why + ").\n// Each pair is a route that agreed with it on " + std::to_string(samples) +
                   " inputs of the matrix's sampler and shares no node of\n"
                   "// the typed graph with it; the bound is the sum of what the two paths promise (rsc_pair_support.hpp).\n"
                   "#include \"../pair.hpp\"\n#include \"../rsc_pair_support.hpp\"\n\nnamespace symmetry {\nnamespace {\nnamespace " +
                   ns + " {\n\nusing Cell = " + g.cell_of(t.tid) + ";\nconst auto space = Cell::make<double>();\n\nnamespace ref {\n" + emit_route(g, ref) +
                   "\n}  // namespace ref";
        string regs;
        for (auto j : routes) {
            const Route& r = t.routes[j];
            const string rj = "r" + std::to_string(j + 1);
            const string label = "rsc: " + t.tid + " " + t.op + ": " + g.short_name(r, t.tid) + " vs " + g.short_name(ref, t.tid);
            o += "\nnamespace " + rj + " {\n" + emit_route(g, r) + "\n}  // namespace " + rj;
            o += "\ninline Entry entry_" + rj + "(std::size_t n) {\n    const std::string name = \"" + label +
                 "\";\n    return {name, n, [n, name] {\n        return check<rsc_pair::Draw<Cell>>(\n            name, Kind::Function, n,\n"
                 "            [](std::size_t i) { return rsc_pair::draw<Cell>(i); },\n"
                 "            [](const rsc_pair::Draw<Cell>& d) { return " + call("ref", ref, t.op) + "; },\n"
                 "            [](const rsc_pair::Draw<Cell>& d) { return " + call(rj, r, t.op) + "; },\n"
                 "            [](const auto& a, const auto& b) { return rsc_pair::dist(a, b); },\n"
                 "            [](const rsc_pair::Draw<Cell>& d) { return rsc_pair::bound<Cell>(rsc_pair::Tier::" + signature(t.op)->tier +
                 ", d); });\n    }};\n}";
            regs += "const Registrar registered_" + ns + "_" + rj + "{\"" + ns + "_" + rj + "\", " + std::to_string(samples) +
                    ", [](std::size_t n) { return " + ns + "::entry_" + rj + "(n); }};\n";
        }
        o += "\n\n}  // namespace " + ns + "\n}  // namespace\n\n" + regs + "\n}  // namespace symmetry\n";
        files["rsc_" + stem + ".cpp"] = o;
    }
    return files;
}

// ── The report ─────────────────────────────────────────────────

inline string report(const View& g, const std::vector<Target>& targets, const Skipped& skipped,
                     const std::vector<std::pair<std::size_t, std::size_t>>& witnesses, std::size_t samples) {
    std::size_t total_routes = 0, agreed = 0, pairs = 0, clean = 0;
    std::vector<std::pair<const Target*, std::size_t>> findings, cheaper;
    for (const auto& t : targets) {
        total_routes += t.routes.size();
        for (const auto& [j, o] : t.outcome) {
            if (o.first == "disagrees") findings.emplace_back(&t, j);
            if (o.first == "agrees" || o.first == "witness" || o.first == "independent") ++agreed;
        }
        for (auto j : t.cheaper) cheaper.emplace_back(&t, j);
        for (const auto& [j, r] : t.rows) ++pairs, clean += r.failures == 0;
    }
    std::set<std::pair<string, string>> witnessed;
    for (auto [ti, j] : witnesses) witnessed.emplace(targets[ti].tid, targets[ti].op);
    const string n = std::to_string(samples);
    std::vector<string> L{
        "# rsc_find: routes, run against a reference, and what came of each", "",
        "Generated by `" + string(command) + "`; do not edit. The ctest `rsc_find_up_to_date` (`--all --check`) regenerates this file and the",
        "witness pairs and fails if either changes.", "",
        "A route of the typed graph (`rsc/spatium/graph.json`) is turned into C++ by `rsc/spatium/find.hpp`, compiled by the build (a route",
        "that does not compile fails the build of `rsc_find`), and run against a reference on " + n + " inputs drawn from the connectivity",
        "matrix's sampler for the type (seeded from the Halton sequence). The bound of a pair is the sum of what its two paths promise",
        "(`tests/symmetry/rsc_pair_support.hpp`). The cost of a route is the number of operation calls one evaluation makes (a scalar lift",
        "counts none: it converts). Times are not in this file, they differ from run to run; `rsc_find <type> <operation>` prints them.", "",
        "The reference is the type's own closed form (member or ADL) that the matrix verified at L3; where there is none, the Real50 lift",
        "of its shortest route. Two routes are independent when they share no node, a node being (type, operation, variant) with the",
        "scalar of a lift ignored; arithmetic, sqrt, exp, acos and cos are the trusted base (`find.hpp` states the rule and what it cannot see).", "",
        "## Totals", "", "| | |", "|---|---|",
        "| (type, operation) pairs with at least two routes | " + std::to_string(targets.size()) + " |",
        "| routes found in them | " + std::to_string(total_routes) + " |",
        "| routes run against a reference | " + std::to_string(pairs) + " |",
        "| agree (including the references' own chains at another scalar) | " + std::to_string(agreed) + " |",
        "| witnesses added (pairs in `tests/symmetry/pairs/`) | " + std::to_string(witnesses.size()) + " in " + std::to_string(witnessed.size()) + " files |",
        "| agree and cheaper than the reference | " + std::to_string(cheaper.size()) + " |",
        "| disagreements (findings) | " + std::to_string(findings.size()) + " |",
        "| unmatched measure | " + std::to_string(clean) + " pairs with no failure: below 3/" + n + " = " + printf_string("%.3f", 3.0 / double(samples)) +
            " each (95 %); " + std::to_string(pairs - clean) + " with failures |",
        "| not run: operations with no emitter (`frechet_mean`, `verify_exp_log`: algorithms over a set of points) | " +
            std::to_string(skipped.not_emitted) + " pairs |",
        "| not run: no sampler for the type | " + std::to_string(skipped.no_sampler) + " pairs |",
        "| operations with one route (nothing to compare) | " + std::to_string(skipped.single) + " |", ""};
    L.insert(L.end(), {"## Disagreements", ""});
    if (!findings.empty()) {
        L.insert(L.end(), {"| type | operation | route | worst error | bound | ratio | inputs failed | worst input |", "|---|---|---|---|---|---|---|---|"});
        for (auto [t, j] : findings) {
            const Row& r = t->rows.at(j);
            L.push_back("| " + t->tid + " | " + t->op + " | " + g.describe(t->routes[j], t->tid) + " | " + printf_string("%.3g", r.dist) + " | " +
                        printf_string("%.3g", r.bound) + " | " + fmt(r.ratio) + " | " + std::to_string(r.failures) + " of " + std::to_string(r.samples) +
                        " | input " + std::to_string(r.index) + ": `" + r.input + "` |");
        }
    } else L.push_back("None.");
    L.insert(L.end(), {"", "## Cheaper than the reference", ""});
    if (!cheaper.empty()) {
        L.insert(L.end(), {"| type | operation | route | calls | reference calls |", "|---|---|---|---|---|"});
        for (auto [t, j] : cheaper) {
            const Row& r = t->rows.at(j);
            L.push_back("| " + t->tid + " | " + t->op + " | " + g.describe(t->routes[j], t->tid) + " | " + std::to_string(r.calls) + " | " +
                        std::to_string(r.ref_calls) + " |");
        }
    } else L.push_back("None.");
    L.insert(L.end(), {"", "## Witnesses added", ""});
    if (!witnesses.empty()) {
        L.insert(L.end(), {"| file | route | against |", "|---|---|---|"});
        for (auto [ti, j] : witnesses) {
            const Target& t = targets[ti];
            L.push_back("| `tests/symmetry/pairs/rsc_" + file_stem(t.tid) + "_" + t.op + ".cpp` | " + g.describe(t.routes[j], t.tid) + " | " +
                        g.describe(t.routes[t.ref], t.tid) + " |");
        }
    } else L.push_back("None.");
    L.insert(L.end(), {"", "## By type", ""});
    std::vector<const Target*> by_type;
    for (const auto& t : targets) by_type.push_back(&t);
    std::ranges::stable_sort(by_type, {}, [&](const Target* t) { return g.order(t->tid) * 100 + op_index(t->op); });
    string current;
    for (const Target* t : by_type) {
        if (t->tid != current) {
            current = t->tid;
            L.insert(L.end(), {"### " + t->tid, ""});
        }
        L.insert(L.end(), {"#### " + t->op + "  (reference: route " + std::to_string(t->ref + 1) + ", " + t->why + ")", "",
                           "| # | route | level | calls | worst ratio | outcome |", "|---|---|---|---|---|---|"});
        for (std::size_t j = 0; j < t->routes.size(); ++j) {
            const auto it = t->rows.find(j);
            string text = t->outcome.at(j).second;
            if (t->cheaper.contains(j)) text += "; cheaper";
            L.push_back("| " + std::to_string(j + 1) + " | " + g.describe(t->routes[j], t->tid) + " | L" + std::to_string(route_level(g, t->routes[j])) +
                        " | " + (it != t->rows.end() ? std::to_string(it->second.calls) : "-") + " | " +
                        (it != t->rows.end() ? fmt(it->second.ratio) : "-") + " | " + text + " |");
        }
        L.push_back("");
    }
    while (!L.empty() && L.back().empty()) L.pop_back();
    string out;
    for (const auto& l : L) out += l + "\n";
    return out;
}

}  // namespace rsc_find
