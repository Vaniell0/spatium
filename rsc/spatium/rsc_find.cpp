// rsc_find: the routes of the typed graph, run against a reference, and what came of each (find.hpp).
//
//   rsc_find --all            write rsc/spatium/find-report.md and the witness pairs tests/symmetry/pairs/rsc_*.cpp
//   rsc_find --all --check    write nothing; fail if the report or a witness would change (the ctest rsc_find_up_to_date)
//   rsc_find TYPE OPERATION [--samples N]    one (type, operation), a table with the times
//   rsc_find --all --energy   the entropy S of what the routes hold (find.hpp `entropy`), as JSON; writes nothing
//   rsc_find --all --anneal LAWS.ll K [--seed N]   annealing over which member implementations the library keeps
//                             (rsc/core/anneal.hpp): dropping a member shortens the description by its body's bits in the
//                             law code's -O0 IR (LAWS.ll, rsc/core/ir_length.hpp) and loses the routes through it; K, the
//                             facts held, is taken as kept, and a drop that leaves an operation with no agreeing route is
//                             refused, as is one of a member a concept the type satisfies asks for (graph.json's concept
//                             "members"). Prints each single drop's dE, dS, t* and the law code's direct callers of the
//                             member (not through the access point), then what each temperature keeps.
//
// The routes are compiled into this program by the build (rsc_find_emit writes them); the report carries calls (the
// cost), not times, which differ between runs.
#include <rsc/core/anneal.hpp>
#include <rsc/core/ir_length.hpp>
#include <rsc/core/judge.hpp>
#include <rsc/spatium/find.hpp>

#include <cxxabi.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <tuple>
#include <sstream>
#include <thread>

#define RSC_FIND_SHARD(k) void rsc_find_shard_##k(std::vector<rsc_find::Hit>&, std::size_t, std::string_view, std::string_view);
RSC_FIND_SHARD(0) RSC_FIND_SHARD(1) RSC_FIND_SHARD(2) RSC_FIND_SHARD(3) RSC_FIND_SHARD(4) RSC_FIND_SHARD(5) RSC_FIND_SHARD(6)
RSC_FIND_SHARD(7)
#undef RSC_FIND_SHARD

namespace {

namespace fs = std::filesystem;
using std::string;

constexpr void (*shards[])(std::vector<rsc_find::Hit>&, std::size_t, std::string_view, std::string_view) = {
    rsc_find_shard_0, rsc_find_shard_1, rsc_find_shard_2, rsc_find_shard_3,
    rsc_find_shard_4, rsc_find_shard_5, rsc_find_shard_6, rsc_find_shard_7};
static_assert(std::size(shards) == RSC_FIND_SHARDS, "the shards the build writes are the shards declared here");

string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// every shard at once, four at a time; the rows by target
void run(std::vector<rsc_find::Target>& targets, std::size_t n, const string& only_type = "", const string& only_op = "") {
    std::vector<std::vector<rsc_find::Hit>> hits(std::size(shards));
    for (std::size_t first = 0; first < std::size(shards); first += 4) {
        std::vector<std::jthread> pool;
        for (std::size_t k = first; k < std::min(first + 4, std::size(shards)); ++k)
            pool.emplace_back([&, k] { shards[k](hits[k], n, only_type, only_op); });
    }
    for (const auto& shard : hits)
        for (const auto& h : shard)
            for (auto& t : targets)
                if (t.tid == h.type && t.op == h.op) t.rows[h.route] = h.row;
}

void table(const rsc_find::View& g, const rsc_find::Target& t) {
    std::printf("%s %s: %zu routes, reference route %zu (%s)\n", t.tid.c_str(), t.op.c_str(), t.routes.size(), t.ref + 1, t.why.c_str());
    std::printf("%3s %5s %5s %9s %9s %9s  outcome / route\n", "#", "level", "calls", "ns/eval", "ref ns", "worst");
    for (std::size_t j = 0; j < t.routes.size(); ++j) {
        const auto& row = t.rows.at(j);
        const auto& [kind, text] = t.outcome.at(j);
        const string level = "L" + std::to_string(rsc_find::route_level(g, t.routes[j]));
        std::printf("%3zu %5s %5zu %9.0f %9.0f %9s  %s%s\n", j + 1, level.c_str(), row.calls, row.ns, row.ref_ns, rsc_find::fmt(row.ratio).c_str(),
                    text.c_str(), t.cheaper.contains(j) ? "; cheaper" : "");
        std::printf("%45s%s\n", "", g.describe(t.routes[j], t.tid).c_str());
        if (kind == "disagrees")
            std::printf("%45sworst error %.3g against bound %.3g at input %zu: %s\n", "", row.dist, row.bound, row.index, row.input.c_str());
    }
}

// A demangled name in the graph's spelling: template arguments without their unsigned suffix, the default scalar
// dropped, no space before a closing bracket -- `spatium::Hyperbolic<2ul, double>::distance(` is `spatium::Hyperbolic<2>::distance(`.
string graph_spelling(string name) {
    static const std::regex suffix(R"((\d+)ul\b)"), scalar(R"(, double>)"), space(R"( >)");
    name = std::regex_replace(name, suffix, "$1");
    for (string before; before != name;) before = name, name = std::regex_replace(name, scalar, ">");
    return std::regex_replace(name, space, ">");
}

int anneal_members(const rsc_find::View& g, const std::vector<rsc_find::Target>& targets, const string& ll, double K, std::uint64_t seed) {
    rsc::ir::Length L;
    {
        std::ifstream in(ll);
        if (!in) throw std::runtime_error("cannot read " + ll);
        std::set<string> seen;
        rsc::ir::add_module(in, "include/spatium/", L, seen);
    }
    const double per_instruction = rsc::ir::bits(L) / double(L.instructions);
    std::map<string, std::size_t> by_name;   // graph spelling of `Class::op(` -> instructions
    std::map<string, std::set<string>> symbols_of;   // the same -> its symbols
    std::map<string, string> spelled;   // symbol -> its graph spelling
    for (const auto& [symbol, n] : L.per_function) {
        int status = 0;
        char* d = abi::__cxa_demangle(symbol.c_str(), nullptr, nullptr, &status);
        if (status != 0 || !d) continue;
        string name = graph_spelling(d);
        std::free(d);
        spelled[symbol] = name;
        const auto paren = name.find('(');
        if (paren != string::npos) by_name[name.substr(0, paren + 1)] += n, symbols_of[name.substr(0, paren + 1)].insert(symbol);
    }
    // who calls a member by name, not through the access point that would derive it if the member were gone
    const auto direct_callers = [&](const std::set<string>& targets) {
        std::set<string> out;
        for (const auto& [caller, callees] : L.calls)
            for (const auto& c : callees)
                if (targets.contains(c) && spelled[caller].find("access_detail::") == string::npos) out.insert(caller);
        return out;
    };
    // the moves: a member a route agrees through, whose body the law code holds
    std::set<rsc_find::NodeKey> seen_nodes;
    for (const auto& t : targets)
        for (const auto& [j, o] : t.outcome)
            if (o.first == "reference" || o.first == "agrees" || o.first == "witness" || o.first == "independent")
                for (const auto& n : g.nodes_of(t.routes[j]))
                    if (std::get<2>(n) == "member") seen_nodes.insert(n);
    // A move is one member of a class template, whatever its arguments: `Hyperbolic<N>::distance` is one function of the
    // source for every N, so dropping it drops every instantiation and every route through any of them.
    struct Part { string name; rsc_find::NodeSet nodes; double bits = 0; std::set<string> symbols, needed_by; std::size_t callers = 0; };
    std::map<string, Part> grouped;
    for (const auto& n : seen_nodes) {
        const string cpp = g.cpp_of(std::get<0>(n));
        const auto it = cpp.empty() ? by_name.end() : by_name.find(cpp + "::" + std::get<1>(n) + "(");
        if (it == by_name.end()) continue;
        const string name = cpp.substr(0, cpp.find('<')) + "::" + std::get<1>(n);
        auto& p = grouped[name];
        p.name = name;
        p.nodes.insert(n);
        p.bits += double(it->second) * per_instruction;
        p.symbols.insert(symbols_of[it->first].begin(), symbols_of[it->first].end());
        for (const auto& c : g.concepts_needing(std::get<0>(n), std::get<1>(n))) p.needed_by.insert(c);
    }
    std::vector<Part> parts;
    for (auto& [name, p] : grouped) {
        p.callers = direct_callers(p.symbols).size();
        parts.push_back(std::move(p));
    }
    // a member a concept the type satisfies asks for is not a small move: dropping it changes what the type is
    const auto blocked = [&](std::size_t i) { return !parts[i].needed_by.empty(); };
    if (parts.empty()) throw std::runtime_error("no member of a route was found in " + ll);
    const double L0 = rsc::ir::bits(L);
    const auto dropped_of = [&](const rsc::anneal::State& x) {
        rsc_find::NodeSet d;
        for (std::size_t i = 0; i < x.size(); ++i)
            if (x[i]) d.insert(parts[i].nodes.begin(), parts[i].nodes.end());
        return d;
    };
    const auto energy = [&](const rsc::anneal::State& x) {
        double l = L0;
        for (std::size_t i = 0; i < x.size(); ++i)
            if (x[i]) l -= parts[i].bits;
        const auto e = rsc_find::entropy(g, targets, dropped_of(x));
        return std::tuple{rsc::judge::Energy{l, std::size_t(K), e.total()}, e.lost};
    };
    const rsc::anneal::State none(parts.size(), false);
    const auto [e0, lost0] = energy(none);
    std::printf("law code %.0f bits, %zu functions; K %.0f; S %.3f bits; %zu members of class templates on agreeing routes\n\n", L0,
                L.functions, K, e0.S, parts.size());
    std::printf("%-44s %8s %8s %10s %8s %10s  %s\n", "drop alone", "bits", "callers", "dE", "dS", "t*", "");
    std::vector<double> tau;
    std::vector<std::pair<double, string>> rows;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        rsc::anneal::State x = none;
        x[i] = true;
        const auto [e, lost] = energy(x);
        const rsc::judge::Move m = rsc::judge::move_of(e0, e);
        if (!lost && !blocked(i)) tau.push_back(m.tau_star());
        string why = lost ? "refused: an operation left with no route" : m.when();
        if (!lost && blocked(i)) {
            why = "blocked: asked for by";
            for (const auto& c : parts[i].needed_by) why += " " + c;
        }
        char line[512];
        std::snprintf(line, sizeof line, "%-44s %8.0f %8zu %10.6f %8.3f %10.6f  %s", parts[i].name.c_str(), parts[i].bits,
                      parts[i].callers, m.dE, m.dS, m.tau_star(), why.c_str());
        rows.push_back({lost || blocked(i) ? 1e300 : m.tau_star(), line});
    }
    std::sort(rows.begin(), rows.end());
    for (const auto& [t, line] : rows) std::printf("%s\n", line.c_str());
    auto schedule = rsc::anneal::span_of(tau);
    schedule.seed = seed;
    const auto run = rsc::anneal::anneal(parts.size(), none, [&](const auto& x, double t) {
        const auto [e, lost] = energy(x);
        return e.E() - t * e.S;
    }, [&](const auto& x) {
        for (std::size_t i = 0; i < x.size(); ++i)
            if (x[i] && blocked(i)) return false;
        return std::get<1>(energy(x)) == 0;
    }, schedule);
    std::printf("\n%12s %5s %10s %8s %12s %7s\n", "t", "kept", "E", "S", "F", "taken");
    std::size_t prev = parts.size();
    for (const auto& level : run) {
        const auto [e, lost] = energy(level.state);
        const std::size_t kept = std::size_t(std::ranges::count(level.state, false));
        std::printf("%12.6g %5zu %10.6f %8.3f %12.6f %6.1f%%", level.t, kept, e.E(), e.S, level.F,
                    100.0 * double(level.taken) / double(std::max<std::size_t>(1, level.proposed - level.refused)));
        if (kept != prev) {
            std::printf("   dropped:");
            for (std::size_t i = 0; i < parts.size(); ++i)
                if (level.state[i]) std::printf(" %s", parts[i].name.c_str());
        }
        std::printf("\n");
        prev = kept;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) try {
    bool all = false, check = false, energy = false;
    string anneal_ll;
    double anneal_k = 0;
    std::uint64_t seed = 1;
    std::size_t samples = rsc_find::default_samples;
    std::vector<string> positional;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--all")) all = true;
        else if (!std::strcmp(argv[i], "--check")) check = true;
        else if (!std::strcmp(argv[i], "--energy")) energy = true;
        else if (!std::strcmp(argv[i], "--anneal") && i + 2 < argc) anneal_ll = argv[++i], anneal_k = std::stod(argv[++i]);
        else if (!std::strcmp(argv[i], "--seed") && i + 1 < argc) seed = std::stoull(argv[++i]);
        else if (!std::strcmp(argv[i], "--samples") && i + 1 < argc) samples = std::stoul(argv[++i]);
        else positional.emplace_back(argv[i]);
    }
    if (all == (positional.size() == 2) || (check && !all) || (all && samples != rsc_find::default_samples)) {
        std::fprintf(stderr, "usage: rsc_find --all [--check] | rsc_find TYPE OPERATION [--samples N]\n"
                             "  --all uses the default number of samples, which the witness files record\n");
        return 2;
    }
    const auto g = rsc_find::View::load(RSC_GRAPH_JSON);
    const auto listed = rsc_find::listing(g);
    if (!all) {
        const rsc::Node* node = g.core().find(positional[0]);
        if (!node || node->kind != rsc::NodeKind::Type) throw std::runtime_error("no type named '" + positional[0] + "' in the graph");
        auto [targets, skipped] = rsc_find::targets_of(g, listed, node->id, positional[1]);
        if (targets.empty()) throw std::runtime_error(node->id + " " + positional[1] + " has fewer than two routes, or cannot be emitted");
        run(targets, samples, node->id, positional[1]);
        rsc_find::classify(g, targets);
        table(g, targets[0]);
        return 0;
    }
    auto [targets, skipped] = rsc_find::targets_of(g, listed);
    run(targets, samples);
    const auto witnesses = rsc_find::classify(g, targets);
    if (!anneal_ll.empty()) return anneal_members(g, targets, anneal_ll, anneal_k, seed);
    if (energy) {
        const auto e = rsc_find::entropy(g, targets);
        std::printf("{\"S\": %.6f, \"variety\": %.6f, \"gain\": %.6f, \"targets\": %zu, \"routes\": %zu}\n", e.total(), e.variety, e.gain,
                    e.targets, e.routes);
        return 0;
    }
    const auto files = rsc_find::witness_files(g, targets, witnesses, samples);
    const string text = rsc_find::report(g, targets, skipped, witnesses, samples);
    const fs::path report = RSC_FIND_REPORT, pairs = RSC_FIND_PAIRS;
    std::vector<fs::path> existing;
    for (const auto& e : fs::directory_iterator(pairs))
        if (e.path().filename().string().starts_with("rsc_") && e.path().extension() == ".cpp") existing.push_back(e.path());
    if (check) {
        std::vector<string> stale;
        if (read(report) != text) stale.push_back(report.filename().string());
        for (const auto& [name, src] : files)
            if (read(pairs / name) != src) stale.push_back("tests/symmetry/pairs/" + name);
        for (const auto& p : existing)
            if (!files.contains(p.filename().string())) stale.push_back("tests/symmetry/pairs/" + p.filename().string() + " (no longer generated)");
        for (const auto& s : stale) std::fprintf(stderr, "stale: %s -- rerun %s\n", s.c_str(), rsc_find::command);
        return stale.empty() ? 0 : 1;
    }
    std::ofstream(report, std::ios::binary) << text;
    for (const auto& [name, src] : files) std::ofstream(pairs / name, std::ios::binary) << src;
    for (const auto& p : existing)
        if (!files.contains(p.filename().string())) fs::remove(p);
    std::size_t routes = 0, disagree = 0;
    for (const auto& t : targets) {
        routes += t.routes.size();
        for (const auto& [j, o] : t.outcome) disagree += o.first == "disagrees";
    }
    std::fprintf(stderr, "%zu (type, operation) pairs, %zu routes, %zu witnesses in %zu files, %zu disagreements\n", targets.size(), routes,
                 witnesses.size(), files.size(), disagree);
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "rsc_find: %s\n", e.what());
    return 2;
}
