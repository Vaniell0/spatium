// The parts of the finder (rsc/spatium/find.hpp) that need no compiler: what a route becomes, which is the reference,
// what is independent -- on a graph small enough to read. The run itself (compile, execute, compare) is held by the
// ctest rsc_find_up_to_date. A type with a closed-form distance, a derivation and the same over Real50; a product of two.

#include <rsc/spatium/find.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

const std::string graph_text = R"({"version": 1,
  "nodes": [
    {"id": "S", "kind": "type", "cell": "connectivity::S2"},
    {"id": "S@Real50", "kind": "type", "cell": "connectivity::S2", "lift_of": "S", "scalar": "Real50"},
    {"id": "E", "kind": "type", "cell": "connectivity::E3"},
    {"id": "P", "kind": "type", "cell": "connectivity::S2xE1", "factors": ["S", "E"]}],
  "edges": [
    {"kind": "operation", "op": "distance", "variant": "member", "output": "distance", "inputs": ["S"], "needs": [], "level": 3},
    {"kind": "operation", "op": "log_map", "variant": "member", "output": "log_map", "inputs": ["S"], "needs": [], "level": 3},
    {"kind": "operation", "op": "metric", "variant": "member", "output": "metric", "inputs": ["S"], "needs": [], "level": 3},
    {"kind": "operation", "op": "distance", "variant": "derived", "output": "distance", "inputs": ["S"], "needs": ["log_map", "metric"], "level": 3},
    {"kind": "operation", "op": "distance", "variant": "member", "output": "distance", "inputs": ["S@Real50"], "needs": [], "level": 3},
    {"kind": "operation", "op": "distance", "variant": "lift:Real50", "output": "distance", "inputs": ["S"], "needs": ["S@Real50#distance"], "level": 3, "entry": true},
    {"kind": "operation", "op": "distance", "variant": "member", "output": "distance", "inputs": ["E"], "needs": [], "level": 3},
    {"kind": "operation", "op": "distance", "variant": "member", "output": "distance", "inputs": ["P"], "needs": [], "level": 3},
    {"kind": "operation", "op": "distance", "variant": "components", "output": "distance", "inputs": ["P"], "needs": ["S#distance", "E#distance"], "level": 0},
    {"kind": "operation", "op": "distance", "variant": "teleport", "output": "distance", "inputs": ["S"], "needs": [], "level": 0}]})";

const rsc_find::View& graph() {
    static const rsc_find::View g = rsc_find::View::parse(graph_text);
    return g;
}

std::string line_starting(const std::string& code, const std::string& head) {
    std::istringstream in(code);
    for (std::string l; std::getline(in, l);)
        if (l.starts_with(head)) return l;
    return "";
}

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST_CASE("rsc_find: a derived route calls its needs in order", "[rsc][find]") {
    const auto code = rsc_find::emit_route(graph(), {1, 2, 3});
    CHECK(has(code, "inline auto e0(const auto& s, const auto&... a) { ++rsc_pair::calls(); return rsc_pair::val(s.log_map(a...)); }"));
    CHECK(has(code, "e2(const auto& s, const auto& p, const auto& q)"));
    CHECK(has(code, "const auto v = e0(s, p, q); return rsc_pair::val(sqrt(e1(s, p, v, v)));"));
    CHECK(rsc_find::entry_name({1, 2, 3}) == "e2");
}

TEST_CASE("rsc_find: a lift converts up and back and counts no call", "[rsc][find]") {
    const auto lift = line_starting(rsc_find::emit_route(graph(), {4, 5}), "inline auto e1");
    CHECK_FALSE(has(lift, "calls()"));
    CHECK(has(lift, "using R = spatium::Real50;"));
    CHECK(has(lift, "connectivity::S2::make<R>()"));
    CHECK(has(lift, "rsc_pair::down(e0(sl, rsc_pair::up_pt<R>(sl, p), rsc_pair::up_pt<R>(sl, q)))"));
}

TEST_CASE("rsc_find: a product calls its factors on their own spaces", "[rsc][find]") {
    const auto comp = line_starting(rsc_find::emit_route(graph(), {0, 6, 8}), "inline auto e2");
    CHECK(has(comp, "e0(s.space1,"));
    CHECK(has(comp, "e1(s.space2,"));
    CHECK(has(comp, "sqrt(d1 * d1 + d2 * d2)"));
}

TEST_CASE("rsc_find: a lift is not a node, but what it computes is", "[rsc][find]") {
    const auto& g = graph();
    CHECK(g.nodes_of({4, 5}) == rsc_find::NodeSet{{"S", "distance", "member"}});   // the same chain as the closed form
    CHECK(g.nodes_of({4, 5}) == g.nodes_of({0}));
}

TEST_CASE("rsc_find: independent means no shared node", "[rsc][find]") {
    const auto& g = graph();
    const auto derived = g.nodes_of({1, 2, 3}), comps = g.nodes_of({0, 6, 8}), member = g.nodes_of({7});
    auto meet = [](const rsc_find::NodeSet& a, const rsc_find::NodeSet& b) {
        for (const auto& n : a)
            if (b.contains(n)) return true;
        return false;
    };
    CHECK_FALSE(meet(derived, member));
    CHECK_FALSE(meet(comps, member));
    CHECK(meet(comps, g.nodes_of({0})));   // the product from its factors uses S's closed form
}

TEST_CASE("rsc_find: the reference is a closed form at L3, else the Real50 lift", "[rsc][find]") {
    const auto& g = graph();
    auto [k, why] = rsc_find::choose_reference(g, {{3}, {0}, {4, 5}});
    CHECK(k == 1);
    CHECK(has(why, "closed form"));
    std::tie(k, why) = rsc_find::choose_reference(g, {{1, 2, 3}, {4, 5}});
    CHECK(k == 1);
    CHECK(why == "Real50 lift");
    std::tie(k, why) = rsc_find::choose_reference(g, {{1, 2, 3}, {1, 2, 3, 0}});
    CHECK(k == 0);
    CHECK(has(why, "shortest"));
}

TEST_CASE("rsc_find: an edge with no emission is refused", "[rsc][find]") {
    CHECK_THROWS_AS(rsc_find::emit_route(graph(), {9}), std::invalid_argument);
}

TEST_CASE("rsc_find: the entropy of the routes counts distinct agreeing ones and the gain in calls", "[rsc][find][energy]") {
    const auto& g = graph();
    rsc_find::Target t{"S", "distance", {{0}, {4, 5}, {1, 2, 3}}, 0, "member closed form, L3", {}, {}, {}};
    t.rows[0].calls = 2, t.rows[1].calls = 2, t.rows[2].calls = 1;
    t.outcome[0] = {"reference", ""}, t.outcome[1] = {"agrees", ""}, t.outcome[2] = {"witness", ""};
    // the closed form, its chain lifted to Real50 (another arithmetic: another variant), and the derivation
    auto e = rsc_find::entropy(g, {t});
    CHECK(e.routes == 3);
    CHECK(std::abs(e.variety - std::log2(3.0)) < 1e-12);
    CHECK(std::abs(e.gain - 1.0) < 1e-12);   // the derivation makes half the reference's calls
    // the case it must fail: a route that disagrees adds no variety, and a slower best gives no negative gain
    t.outcome[2] = {"disagrees", ""};
    t.rows[0].calls = 1;
    e = rsc_find::entropy(g, {t});
    CHECK(e.routes == 2);
    CHECK(e.gain == 0);
}

TEST_CASE("rsc_find: a member a satisfied concept asks for is named, one it does not is free", "[rsc][find][anneal]") {
    const auto g = rsc_find::View::parse(R"({"version": 1,
      "nodes": [
        {"id": "MetricSpace", "kind": "concept", "cpp": "spatium::MetricSpace", "header": "core/concepts.hpp", "arity": 1, "members": ["distance"]},
        {"id": "Distanced", "kind": "concept", "cpp": "spatium::spaces::Distanced", "header": "core/access.hpp", "arity": 1},
        {"id": "S", "kind": "type", "cell": "connectivity::S2", "cpp": "spatium::Sphere<2>"},
        {"id": "T", "kind": "type", "cell": "connectivity::S2", "cpp": "spatium::Torus"}],
      "edges": [
        {"kind": "satisfies", "from": "S", "to": "MetricSpace"}, {"kind": "satisfies", "from": "S", "to": "Distanced"},
        {"kind": "satisfies", "from": "T", "to": "Distanced"}]})");
    CHECK(g.concepts_needing("S", "distance") == std::vector<std::string>{"MetricSpace"});
    CHECK(g.cpp_of("S") == "spatium::Sphere<2>");
    // the case it must fail: a type that is only Distanced may lose its member; a member no concept names is free
    CHECK(g.concepts_needing("T", "distance").empty());
    CHECK(g.concepts_needing("S", "log_map").empty());
}
