// The library as a typed graph: rsc/spatium/graph.json.
//
//   gen_graph            write graph.json
//   gen_graph --check    write nothing; fail if graph.json would change (the ctest rsc_graph_up_to_date)
//
// Nodes
//   concept   every `concept` declared under include/spatium/ (graph_concepts.cpp, parsed from the headers)
//   type      the library's spaces (every space of the connectivity matrix, Minkowski), the geometry primitives,
//             SO3/SE3 and LieGroupManifold over them, FiniteSet
//   scalar    double, float, Real50, Dual<double>
//
// Edges
//   refines    concept -> concept   parsed: `A<S>` in the body of B means B is built from A
//   satisfies  type -> concept      COMPILED (gen_graph.hpp): `Concept<T>` for every concept that takes one type
//   operation  one way to get a quantity out of a type, by what the type provides
//                exp_map log_map metric project normal distance   member, ADL (a free function found by
//                                   argument-dependent lookup, access.hpp's second step)
//                distance, norm_at   derived: |log_p q|_g, sqrt(g(v, v))   (access.hpp's third step)
//                geodesic midpoint frechet_mean verify_exp_log   the generic algorithms, which ask for the
//                                   capabilities of core/access.hpp
//              The variants are separate edges; each carries the level the connectivity matrix
//              (tests/connectivity/expected.hpp) reached for it on the type: 0 declared and not exercised by any
//              cell, 1 runs and is finite, 2 its axiom or symmetry holds, 3 its numbers agree across scalars. An
//              edge is as verified as the least verified probe that exercises it.
//
// Edges between types (what lets a route cross them; each verified by compilation, or by the finder that compiles
// and runs it):
//   scalar lift   `T` -> `T@Real50`, `T@Dual`: the same space over another scalar is a node of its own, with its
//                 own satisfies and operation edges. An `entry` edge `lift:<scalar>` on T needs the quantity on the
//                 lifted node ("compute on Real50 and convert"); it may close a route, never be a step inside one.
//   components    a ProductSpace from its factors: `components` edges for exp_map, log_map, metric and distance
//                 need the factor's quantity on each factor node.
//   group         a LieGroupManifold from its group: `group` edges for exp_map and log_map need the group's
//                 compose / inverse / lie_exp / lie_log, which are operations of the group node (member, detected).
//   The matrix has no cell for these edges, so they sit at level 0 until a finder run witnesses them.
#include "gen_graph.hpp"

#include "expected.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {

using namespace rsc_graph;
using std::string;

// ── JSON as the graph writes it: one node or edge a line, `, ` and `: ` between ──────
struct Json {
    string text;
    static string str(const string& s) {
        string o = "\"";
        for (unsigned char c : s) {
            if (c == '"' || c == '\\') o += '\\', o += char(c);
            else if (c == '\n') o += "\\n";
            else if (c == '\t') o += "\\t";
            else if (c < 0x20) {
                char b[8];
                std::snprintf(b, sizeof b, "\\u%04x", c);
                o += b;
            } else o += char(c);
        }
        return o + "\"";
    }
    static string list(const std::vector<string>& xs) {
        string o = "[";
        for (std::size_t i = 0; i < xs.size(); ++i) o += (i ? ", " : "") + str(xs[i]);
        return o + "]";
    }
    Json& raw(const string& key, const string& value) {
        text += (text.empty() ? "{" : ", ") + str(key) + ": " + value;
        return *this;
    }
    Json& s(const string& key, const string& value) { return raw(key, str(value)); }
    Json& n(const string& key, long value) { return raw(key, std::to_string(value)); }
    string done() const { return text + "}"; }
};

// ── The matrix's levels ──────────────────────────────────────────
struct Cell { const char *scalar, *space, *probe; int level; };
constexpr Cell cells[] = {
#define RSC_CELL(type, name, space, probe, level) {name, #space, #probe, level},
    CONNECTIVITY_CELLS(RSC_CELL)
    CONNECTIVITY_CELLS_HEAVY(RSC_CELL)   // the Real50 cells of the derived spaces, minutes each to run, read all the same
#undef RSC_CELL
};

int cell_level(std::string_view scalar, std::string_view space, std::string_view probe) {
    for (const auto& c : cells)
        if (c.scalar == scalar && c.space == space && c.probe == probe) return c.level;
    return 0;
}

// the matrix probes that exercise an edge yielding a quantity, by variant (none: any); project and normal: no cell
// exercises them, so they stay at level 0
std::vector<string> probes_of(const string& q, const string& variant) {
    if (q == "distance" && (variant == "member" || variant == "adl")) return {"MetricAxioms"};
    if (q == "distance" && variant == "derived") return {"DerivedDistance"};
    if (q == "exp_map" || q == "log_map") return {"ExpLog"};
    if (q == "metric" || q == "norm_at") return {"DerivedDistance"};
    if (q == "geodesic" || q == "midpoint") return {"Midpoint"};
    if (q == "frechet_mean") return {"FrechetMean"};
    if (q == "verify_exp_log") return {"VerifyExpLog"};
    return {};
}

// the matrix's scalars a level is read on (its name, the scalar node)
constexpr std::pair<const char*, const char*> level_scalars[] = {{"double", "double"}, {"float", "float"}, {"Real50", "Real50"}, {"Dual", "Dual<double>"}};

// (level on double, {scalar node: level}) of an edge on a matrix space
std::pair<int, std::vector<std::pair<string, int>>> levels_for(const string& cell, const string& q, const string& variant) {
    const auto probes = probes_of(q, variant);
    if (probes.empty() || cell.empty()) return {0, {}};
    std::vector<std::pair<string, int>> per;
    for (auto [name, node] : level_scalars) {
        if (!ran(cell, name)) continue;
        int lowest = 3;
        for (const auto& p : probes) lowest = std::min(lowest, cell_level(name, cell, p));
        per.emplace_back(node, lowest);
    }
    return {per.empty() || per[0].first != "double" ? 0 : per[0].second, per};
}

// ── The graph ────────────────────────────────────────────────────
struct Type {
    string id, shown, cell, kind;   // cell: the matrix's name, empty for a type that is not a cell
    std::vector<string> aliases;
    std::vector<std::pair<string, string>> attrs;   // shown in this order; `factors` a list
    std::vector<string> factors;
    string group, lift_of, scalar;
};

struct Edge {
    string text;
    string op;
    int level = 0;
};

const std::vector<string> op_order{"exp_map", "log_map", "metric", "project", "normal", "distance", "norm_at", "geodesic",
                                   "midpoint", "frechet_mean", "verify_exp_log"};
const std::vector<string> variant_order{"member", "adl", "derived", "generic"};
const std::vector<string> emittable{"exp_map", "log_map", "metric", "project", "normal", "distance", "norm_at", "geodesic", "midpoint"};
const std::vector<std::pair<string, string>> component_ops{{"exp_map", "Exponential"}, {"log_map", "Logarithmic"}, {"metric", "Metrized"}, {"distance", "Distanced"}};

struct Built { string q, variant; std::vector<string> concepts, needs; };
const std::vector<Built> built{
    {"distance", "derived", {"Logarithmic", "Metrized"}, {"log_map", "metric"}},
    {"norm_at", "derived", {"Metrized"}, {"metric"}},
    {"geodesic", "generic", {"Exponential", "Logarithmic"}, {"exp_map", "log_map"}},
    {"midpoint", "generic", {"Exponential", "Logarithmic"}, {"geodesic"}},
    {"frechet_mean", "generic", {"Riemannian"}, {"exp_map", "log_map", "metric"}},
    {"verify_exp_log", "generic", {"Exponential", "Logarithmic"}, {"exp_map", "log_map"}},
};

std::size_t index_in(const std::vector<string>& xs, const string& x) { return std::size_t(std::ranges::find(xs, x) - xs.begin()); }

std::vector<Type> types_of() {
    std::vector<Type> types;
    std::map<string, string> id_of_cell;
#define RSC_M(ID, CELL, ...) id_of_cell[#CELL] = ID;
    RSC_GRAPH_MATRIX(RSC_M)
#undef RSC_M
    std::map<string, std::pair<string, string>> factors;
    for (const auto& f : factor_rows) factors[string(f.product)] = {id_of_cell[string(f.first)], id_of_cell[string(f.second)]};
    std::vector<std::pair<string, string>> matrix;   // (cell, spelling)
#define RSC_M(ID, CELL, ...) \
    { \
        Type t{ID, #__VA_ARGS__, #CELL, "type"}; \
        matrix.emplace_back(#CELL, t.shown); \
        if (t.shown.empty()) t.shown = "the matrix cell " #CELL; \
        if (t.id != #CELL) t.aliases = {#CELL}; \
        t.attrs.emplace_back("cell", Json::str("connectivity::" #CELL)); \
        if (factors.contains(#CELL)) t.factors = {factors[#CELL].first, factors[#CELL].second}; \
        types.push_back(t); \
    }
    RSC_GRAPH_MATRIX(RSC_M)
#undef RSC_M
    std::map<string, string> group_of;
#define RSC_G(manifold, group, ...) group_of[manifold] = group;
    RSC_GRAPH_GROUPS(RSC_G)
#undef RSC_G
    // the samplers of the types that are not cells of the matrix (tests/symmetry/rsc_pair_support.hpp)
    const std::map<string, string> other_cells{{"LieGroupManifold<SO3>", "rsc_pair::LieSO3"}, {"LieGroupManifold<SE3>", "rsc_pair::LieSE3"}};
#define RSC_O(ID, ...) \
    { \
        Type t{ID, #__VA_ARGS__, "", "type"}; \
        if (other_cells.contains(t.id)) t.attrs.emplace_back("cell", Json::str(other_cells.at(t.id))); \
        if (group_of.contains(t.id)) t.group = group_of[t.id], t.attrs.emplace_back("group", Json::str(t.group)); \
        types.push_back(t); \
    }
    RSC_GRAPH_OTHER(RSC_O)
#undef RSC_O
#define RSC_S(ID, ...) types.push_back(Type{ID, #__VA_ARGS__, "", "scalar"});
    RSC_GRAPH_SCALARS(RSC_S)
#undef RSC_S
    // the same spaces over another scalar
    const std::vector<std::pair<string, string>> lifts{
#define RSC_L(suffix, ctype, node) {suffix, #ctype},
        RSC_GRAPH_LIFTS(RSC_L)
#undef RSC_L
    };
    for (std::size_t i = 0; i < matrix.size(); ++i) {
        const auto& [cell, spelling] = matrix[i];
        const string id = types[i].id;
        for (const auto& [suffix, ctype] : lifts) {
            if (!lifted(cell, suffix)) continue;
            Type t{id + "@" + suffix, (spelling.empty() ? "the matrix cell " + cell : spelling) + " over " + ctype, cell, "type"};
            t.lift_of = id, t.scalar = suffix;
            t.attrs = {{"cell", Json::str("connectivity::" + cell)}, {"lift_of", Json::str(id)}, {"scalar", Json::str(suffix)}};
            if (factors.contains(cell)) t.factors = {factors[cell].first + "@" + suffix, factors[cell].second + "@" + suffix};
            types.push_back(t);
        }
    }
    for (auto& t : types)
        if (!t.factors.empty()) t.attrs.emplace_back("factors", Json::list(t.factors));
    return types;
}

string node_of(const Type& t, const std::string& spelled) {
    Json j;
    j.s("id", t.id).s("kind", t.kind).s("cpp", t.shown);
    if (!spelled.empty()) j.s("spelled", spelled);   // the compiler's own spelling, which the build's IR can be read against
    if (!t.aliases.empty()) j.raw("aliases", Json::list(t.aliases));
    for (const auto& [k, v] : t.attrs) j.raw(k, v);
    return j.done();
}

string operation(const string& op, const string& variant, const std::vector<string>& inputs, const std::vector<string>& needs, int level,
                 const std::vector<std::pair<string, int>>& per = {}, bool entry = false) {
    Json j;
    j.s("kind", "operation").s("op", op).s("variant", variant).s("output", op).raw("inputs", Json::list(inputs)).raw("needs", Json::list(needs)).n("level", level);
    if (!per.empty()) {
        string o = "{";
        for (std::size_t i = 0; i < per.size(); ++i) o += (i ? ", " : "") + Json::str(per[i].first) + ": " + std::to_string(per[i].second);
        j.raw("levels", o + "}");
    }
    if (entry) j.raw("entry", "true");
    return j.done();
}

string fail(const string& why) { throw std::runtime_error(why); }

string render() {
    // the matrix this graph reads is the one the tables name, and ran where `ran` says
    std::set<string> spaces, named;
    for (const auto& c : cells) {
        spaces.insert(c.space);
        if (!ran(c.space, c.scalar)) fail(string("the matrix ran ") + c.space + " over " + c.scalar + ", which `ran` says it does not");
    }
#define RSC_M(ID, CELL, ...) named.insert(#CELL);
    RSC_GRAPH_MATRIX(RSC_M)
#undef RSC_M
    if (spaces != named) fail("the matrix has spaces the type table does not know, or the table spaces the matrix does not have");

    FactsById facts;
    facts_matrix(facts);
    facts_other(facts);
    facts_real50(facts);
    facts_dual(facts);
    std::map<string, std::size_t> unary;
    for (std::size_t i = 0; i < unary_count; ++i) unary[unary_ids[i]] = i;
    const auto types = types_of();

    std::vector<string> nodes, edges;
    for (const auto& c : concept_rows) {
        Json j;
        j.s("id", c.id).s("kind", "concept").s("cpp", c.cpp).s("header", c.header).n("arity", c.arity);
        if (!c.unary) j.raw("unary", "false");
        if (*c.members) {   // what a type must declare itself to satisfy it
            string list, m;
            std::istringstream words(c.members);
            while (words >> m) list += (list.empty() ? "" : ", ") + Json::str(m);
            j.raw("members", "[" + list + "]");
        }
        nodes.push_back(j.done());
    }
    for (const auto& t : types) {
        const auto it = facts.find(t.id);
        nodes.push_back(node_of(t, it == facts.end() ? std::string{} : it->second.spelled));
    }
    for (const auto& r : refine_rows) edges.push_back(Json().s("kind", "refines").s("from", r.from).s("to", r.to).done());

    std::map<string, std::map<string, std::vector<int>>> ops_of;   // type id -> quantity -> the levels of its edges
    for (const auto& t : types) {
        const Facts& f = facts.at(t.id);
        auto sat = [&](const string& c) { return unary.contains(c) && f.sat[unary.at(c)]; };
        auto has = [&](const string& q, bool member) {
            const std::size_t i = index_in(std::vector<string>(provided.begin(), provided.end()), q);
            return member ? f.member[i] : f.adl[i];
        };
        // the same fact two ways: the customization-point concepts of access.hpp against the member / ADL detection
        for (auto [q, c] : {std::pair{"exp_map", "Exponential"}, {"log_map", "Logarithmic"}, {"metric", "Metrized"}})
            if (sat(c) != (has(q, true) || has(q, false)))
                fail(t.id + ": " + c + " says " + (sat(c) ? "True" : "False") + " but member/ADL detection of " + q + " disagrees");
        // core/access.hpp withholds the derived distance from a Lorentzian space and from an erased surface
        const string base = t.id.substr(0, t.id.find('@'));
        const bool withheld = sat("HasInterval") || base == "TorusChart" || base == "SphereLevelSet";
        const bool derived_ok = sat("Logarithmic") && sat("Metrized") && !withheld;
        if (sat("Distanced") != (has("distance", true) || has("distance", false) || derived_ok))
            fail(t.id + ": Distanced disagrees with member/ADL/derived detection of distance");
        for (std::size_t i = 0; i < unary_count; ++i)
            if (f.sat[i]) edges.push_back(Json().s("kind", "satisfies").s("from", t.id).s("to", unary_ids[i]).done());

        struct Op { string q, variant; std::vector<string> inputs, needs; };
        std::vector<Op> ops;
        for (const string q : provided)
            for (bool member : {true, false})
                if (has(q, member)) ops.push_back({q, member ? "member" : "adl", {t.id}, {}});
        for (const auto& b : built) {
            if (b.q == "distance" && b.variant == "derived" && withheld) continue;
            if (std::ranges::all_of(b.concepts, sat)) {
                std::vector<string> inputs{t.id};
                inputs.insert(inputs.end(), b.concepts.begin(), b.concepts.end());
                ops.push_back({b.q, b.variant, inputs, b.needs});
            }
        }
        if (t.kind == "type" && (t.id == "SO3" || t.id == "SE3"))   // a group's own operations (members compose, inverse, exp, log)
            for (std::size_t i = 0; i < group_ops.size(); ++i)
                if (f.group[i]) ops.push_back({group_ops[i], "member", {t.id}, {}});
        const std::vector<string> group_list(group_ops.begin(), group_ops.end());
        std::ranges::stable_sort(ops, {}, [&](const Op& o) {
            const std::size_t at = index_in(op_order, o.q);
            return std::pair{at < op_order.size() ? at : op_order.size() + index_in(group_list, o.q), index_in(variant_order, o.variant)};
        });
        string scalar_node;
        if (!t.scalar.empty()) scalar_node = t.scalar == "Dual" ? "Dual<double>" : t.scalar;
        for (const auto& o : ops) {
            auto [level, per] = levels_for(t.cell, o.q, o.variant);
            if (!t.lift_of.empty()) {   // the level the matrix reached on this scalar
                const auto it = std::ranges::find(per, scalar_node, &std::pair<string, int>::first);
                level = it == per.end() ? 0 : it->second;
                per = it == per.end() ? decltype(per){} : decltype(per){{scalar_node, level}};
            }
            edges.push_back(operation(o.q, o.variant, o.inputs, o.needs, level, per));
            ops_of[t.id][o.q].push_back(level);
        }
    }

    // edges between types
    for (const auto& t : types) {
        const Facts& f = facts.at(t.id);
        auto sat = [&](const string& c) { return unary.contains(c) && f.sat[unary.at(c)]; };
        auto has_op = [&](const string& id, const string& q) { return ops_of.contains(id) && ops_of[id].contains(q); };
        // a space over another scalar: closes a route that is computed there and converted back
        for (const string suffix : {"Real50", "Dual"}) {
            const string lid = t.id + "@" + suffix;
            for (const auto& q : emittable)
                if (has_op(lid, q) && has_op(t.id, q))
                    edges.push_back(operation(q, "lift:" + suffix, {t.id}, {lid + "#" + q}, std::ranges::max(ops_of[lid][q]), {}, true));
        }
        // a product from its factors
        if (!t.factors.empty()) {
            const auto& f1 = t.factors[0];
            const auto& f2 = t.factors[1];
            for (const auto& [q, c] : component_ops)
                if (sat(c) && has_op(f1, q) && has_op(f2, q)) {
                    std::vector<string> needs{f1 + "#" + q};
                    if (f2 != f1) needs.push_back(f2 + "#" + q);
                    edges.push_back(operation(q, "components", {t.id}, needs, 0));
                }
        }
        // a Lie group manifold from its group
        if (!t.group.empty()) {
            const string& g = t.group;
            if (has_op(g, "compose") && has_op(g, "lie_exp"))
                edges.push_back(operation("exp_map", "group", {t.id}, {g + "#compose", g + "#lie_exp"}, 0));
            if (has_op(g, "compose") && has_op(g, "inverse") && has_op(g, "lie_log"))
                edges.push_back(operation("log_map", "group", {t.id}, {g + "#compose", g + "#inverse", g + "#lie_log"}, 0));
        }
    }

    auto block = [](const string& name, const std::vector<string>& items) {
        string o = "  \"" + name + "\": [\n";
        for (std::size_t i = 0; i < items.size(); ++i) o += "    " + items[i] + (i + 1 < items.size() ? ",\n" : "\n");
        return o + "  ]";
    };
    return "{\n  \"version\": 1,\n  \"generator\": \"rsc/spatium/gen_graph.cpp\",\n" + block("nodes", nodes) + ",\n" + block("edges", edges) + "\n}\n";
}

}  // namespace

int main(int argc, char** argv) try {
    const bool check = argc > 1 && !std::strcmp(argv[1], "--check");
    const string text = render();
    std::ifstream in(RSC_GRAPH_JSON);
    std::stringstream was;
    was << in.rdbuf();
    if (!check) {
        if (was.str() != text) std::ofstream(RSC_GRAPH_JSON) << text;
        return 0;
    }
    if (was.str() == text) return 0;
    // the lines that went and the lines that came, so a red test says what moved
    auto lines = [](const string& t) {
        std::multiset<string> out;
        std::istringstream in(t);
        for (string l; std::getline(in, l);) out.insert(l);
        return out;
    };
    const auto old = lines(was.str()), now = lines(text);
    std::vector<string> gone, came;
    std::ranges::set_difference(old, now, std::back_inserter(gone));
    std::ranges::set_difference(now, old, std::back_inserter(came));
    for (std::size_t i = 0; i < std::min<std::size_t>(gone.size(), 20); ++i) std::fprintf(stderr, "- %s\n", gone[i].c_str());
    for (std::size_t i = 0; i < std::min<std::size_t>(came.size(), 20); ++i) std::fprintf(stderr, "+ %s\n", came[i].c_str());
    std::fprintf(stderr, "%zu lines gone, %zu came\n", gone.size(), came.size());
    std::fprintf(stderr, "stale: rsc/spatium/graph.json -- rebuild and run gen_graph\n");
    return 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "gen_graph: %s\n", e.what());
    return 2;
}
