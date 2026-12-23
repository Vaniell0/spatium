// rsc_find: the routes of the typed graph, run against a reference, and what came of each (find.hpp).
//
//   rsc_find --all            write rsc/spatium/find-report.md and the witness pairs tests/symmetry/pairs/rsc_*.cpp
//   rsc_find --all --check    write nothing; fail if the report or a witness would change (the ctest rsc_find_up_to_date)
//   rsc_find TYPE OPERATION [--samples N]    one (type, operation), a table with the times
//   rsc_find --all --energy   the entropy S of what the routes hold (find.hpp `entropy`), as JSON; writes nothing
//
// The routes are compiled into this program by the build (rsc_find_emit writes them); the report carries calls (the
// cost), not times, which differ between runs.
#include <rsc/spatium/find.hpp>

#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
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

}  // namespace

int main(int argc, char** argv) try {
    bool all = false, check = false, energy = false;
    std::size_t samples = rsc_find::default_samples;
    std::vector<string> positional;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--all")) all = true;
        else if (!std::strcmp(argv[i], "--check")) check = true;
        else if (!std::strcmp(argv[i], "--energy")) energy = true;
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
