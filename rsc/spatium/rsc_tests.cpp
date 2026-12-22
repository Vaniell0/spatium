// What a change asks of the tests, from the map of the lines each test case executes (rsc/core/coverage.hpp `TestMap`).
//
//   git diff -U0 BASE | rsc_tests select MAP.tsv [CASES.tsv]
//   git diff -U0 BASE | rsc_tests mutate ROOT MAP.tsv BUILD OUT_DIR [JOBS]
//
// MAP.tsv: unit<TAB>case<TAB>file<TAB>line, every library line a case executed, each case run alone on a --coverage
// build. CASES.tsv: unit<TAB>case<TAB>exit<TAB>milliseconds<TAB>..., the time each case took.
//
// select: the cases the change needs, one "unit<TAB>case" a line; on stderr the changed lines the map knows, how many a
// case executes, the cases and their time against the suite's, and every changed line no case executes -- what the
// change leaves to a search, not to the tests.
//
// mutate: what the tests are worth on the change. Every mutant of every changed line of ROOT/include (rsc/core/mutate.hpp)
// is put in an overlay ahead of include/, the units of the cases that execute that line are built against it (each
// unit's own command from BUILD/compile_commands.json, Catch2 from BUILD/build.ninja) and those cases run; a mutant is
// killed when one of them fails, survives when all pass, is stillborn when no unit builds, and is reached by nobody when
// no case executes its line. OUT_DIR/mutants.tsv: id, file, line, column, from, to, verdict, the cases that killed it,
// the cases that executed it; OUT_DIR/vacuous.tsv: a case and a line it executes where it killed none of the line's
// mutants that some other case or none killed. The score on stdout: killed / (killed + survived + reached by nobody).
// Each case a mutant would run is run first on the unmutated tree (OUT_DIR/baseline): one that fails there, times out
// or matches no test is left out, and a line only such cases execute is reached by nobody; a unit that does not
// build unmutated stops the measure (exit 2) rather than make every mutant stillborn.
#include <rsc/core/coverage.hpp>
#include <rsc/core/mutate.hpp>
#include <rsc/core/process.hpp>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <numeric>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace cov = rsc::coverage;

namespace {

std::string slurp(const std::string& path) {
    std::ifstream in(path);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string quoted(const std::string& s) {
    std::string q = "'";
    for (char c : s) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return q + "'";
}

// A Catch2 filter naming one test case: commas, brackets and backslashes escaped.
std::string filter_of(const std::string& name) {
    std::string f;
    for (char c : name) {
        if (c == '\\' || c == ',' || c == '[') f += '\\';
        f += c;
    }
    return f;
}

int select(int argc, char** argv) {
    std::ifstream map_in(argv[2]);
    if (!map_in) {
        std::fprintf(stderr, "rsc_tests: cannot read %s\n", argv[2]);
        return 2;
    }
    const auto map = cov::TestMap::read(map_in);
    const std::string diff{std::istreambuf_iterator<char>(std::cin), {}};
    const auto s = map.select(cov::changed_lines(diff));
    std::map<std::pair<std::string, std::string>, double> ms;
    double all = 0;
    if (argc > 3) {
        std::ifstream in(argv[3]);
        for (std::string row; std::getline(in, row);) {
            std::size_t a = row.find('\t'), b = row.find('\t', a + 1), c = row.find('\t', b + 1), d = row.find('\t', c + 1);
            if (d == std::string::npos) continue;
            const double t = std::atof(row.substr(c + 1, d - c - 1).c_str());
            ms[{row.substr(0, a), row.substr(a + 1, b - a - 1)}] = t;
            all += t;
        }
    }
    double picked = 0;
    for (auto i : s.cases) {
        const auto& c = map.cases[i];
        std::printf("%s\t%s\n", c.unit.c_str(), c.name.c_str());
        if (const auto it = ms.find({c.unit, c.name}); it != ms.end()) picked += it->second;
    }
    std::fprintf(stderr, "changed lines %zu, executed by a case %zu, cases %zu of %zu", s.changed, s.executed, s.cases.size(),
                 map.cases.size());
    if (all > 0) std::fprintf(stderr, ", time %.1f s of %.1f s", picked / 1000, all / 1000);
    std::fprintf(stderr, "\n");
    for (const auto& [file, line] : s.to_nobody) std::fprintf(stderr, "to nobody\t%s:%d\n", file.c_str(), line);
    for (const auto& file : s.unmapped) std::fprintf(stderr, "not in the map\t%s\n", file.c_str());
    return 0;
}

// The command a test unit is compiled with, as the build compiles it, without its output, its coverage, its modules and
// its dependency files; the unit's source path last.
std::map<std::string, std::string> unit_commands(const std::string& build) {
    std::map<std::string, std::string> out;
    const auto doc = rsc::json::parse(slurp(build + "/compile_commands.json"));
    if (!doc || !doc->is_array()) return out;
    for (const auto& e : doc->array()) {
        const std::string file = e.get("file")->string();
        if (file.find("/tests/") == std::string::npos || !file.ends_with(".cpp")) continue;
        std::istringstream words(e.get("command")->string());
        std::string cmd, w;
        words >> w;   // the compiler
        while (words >> w) {
            if (w == "-o" || w == "-c" || w == "-x" || w == "-MF" || w == "-MT" || w == "-MQ") { words >> w; continue; }
            if (w == "--coverage" || w == "-fmodules-ts" || w == "-MD" || w == "-MMD" || w.starts_with("-fmodule-mapper=") ||
                w.starts_with("-fdeps-format=") || w == file)
                continue;
            cmd += w + " ";
        }
        out[fs::path(file).stem().string()] = cmd + quoted(file);
    }
    return out;
}

std::string catch2_libraries(const std::string& build) {
    std::istringstream in(slurp(build + "/build.ninja"));
    for (std::string l; std::getline(in, l);)
        if (l.find("LINK_LIBRARIES") != std::string::npos && l.find("Catch2") != std::string::npos) {
            std::istringstream w(l.substr(l.find('=') + 1));
            std::string lib, libs;
            while (w >> lib)
                if (lib.find("Catch2") != std::string::npos) libs += lib + " ";
            return libs;
        }
    return {};
}

struct Verdict {
    std::string kind;                    // killed, survived, stillborn, reached by nobody
    std::set<std::string> killers, ran;  // "unit/case"
};

int mutate(int argc, char** argv) {
    const fs::path root = fs::canonical(argv[2]);
    std::ifstream map_in(argv[3]);
    if (!map_in) {
        std::fprintf(stderr, "rsc_tests: cannot read %s\n", argv[3]);
        return 2;
    }
    const auto map = cov::TestMap::read(map_in);
    const std::string build = fs::canonical(argv[4]).string();
    const fs::path out = fs::absolute(argv[5]);
    const unsigned jobs = argc > 6 ? unsigned(std::atoi(argv[6])) : 4;
    fs::create_directories(out);
    const auto commands = unit_commands(build);
    const std::string catch2 = catch2_libraries(build);
    const std::string diff{std::istreambuf_iterator<char>(std::cin), {}};

    // the mutants of the changed lines of the library's headers, each with the cases that execute its line
    struct Job { std::string file; rsc::mutate::Mutant m; std::vector<std::size_t> cases; };
    std::vector<Job> work;
    for (const auto& [rel, lines] : cov::changed_lines(diff)) {
        if (!rel.starts_with("include/")) continue;
        const fs::path abs = root / rel;
        if (!fs::exists(abs)) continue;
        const std::map<int, std::vector<std::size_t>>* by = nullptr;
        for (const auto& [name, L] : map.by_line)
            if (name == abs.string()) by = &L;
        for (auto& m : rsc::mutate::of_lines(slurp(abs), lines)) {
            std::vector<std::size_t> cs;
            if (by)
                if (const auto it = by->find(m.line); it != by->end()) cs = it->second;
            work.push_back({rel, std::move(m), std::move(cs)});
        }
    }
    // a unit that compiles each header (one of the units whose cases execute some line of it)
    std::map<std::string, std::string> unit_of_file;
    for (const auto& [name, L] : map.by_line)
        if (name.starts_with(root.string() + "/") && !L.empty() && !L.begin()->second.empty())
            unit_of_file.emplace(name.substr(root.string().size() + 1), map.cases[L.begin()->second.front()].unit);
    std::mutex print;
    // The baseline: each case a mutant would run, run on the unmutated header first. A case that fails there, times
    // out, or whose filter matches no test (--warn UnmatchedTestSpec makes that a failure) would kill every mutant it runs; it
    // is left out of the verdicts and counted.
    std::set<std::size_t> bad;
    std::vector<std::string> unbuilt;   // a unit the unmutated tree does not build in: the measure cannot ask, so it stops
    {
        std::map<std::string, std::set<std::size_t>> need;
        for (const auto& j : work)
            for (auto c : j.cases) need[map.cases[c].unit].insert(c);
        std::vector<std::pair<std::string, std::set<std::size_t>>> units(need.begin(), need.end());
        std::atomic<std::size_t> at{0};
        const fs::path base = out / "baseline";
        fs::create_directories(base);
        const auto run_base = [&] {
            for (std::size_t k; (k = at++) < units.size();) {
                const auto& [unit, cs] = units[k];
                const auto cmd = commands.find(unit);
                const std::string exe = (base / unit).string();
                const bool built = cmd != commands.end() &&
                                   rsc::process::run("g++ " + cmd->second + " -O0 -w -o " + quoted(exe) + " " + catch2,
                                                     build, 900).code == 0;
                std::set<std::size_t> failed;
                std::map<std::size_t, std::string> why;
                if (!built) {
                    std::lock_guard lock(print);
                    unbuilt.push_back(unit);
                    continue;
                }
                for (auto c : cs) {
                    const auto r = rsc::process::run(quoted(exe) + " --warn UnmatchedTestSpec " + quoted(filter_of(map.cases[c].name)), base.string(), 300);
                    if (r.code != 0 || r.timed_out) {
                        failed.insert(c);
                        const auto tail = r.text.size() > 400 ? r.text.substr(r.text.size() - 400) : r.text;
                        why[c] = (r.timed_out ? "timed out; " : "exit " + std::to_string(r.code) + "; ") + tail;
                    }
                }
                fs::remove(exe);
                std::lock_guard lock(print);
                bad.insert(failed.begin(), failed.end());
                for (auto c : failed)
                    std::fprintf(stderr, "baseline fails, left out: %s/%s (%s)\n", unit.c_str(), map.cases[c].name.c_str(), why[c].c_str());
            }
        };
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < std::max(1u, jobs); ++t) pool.emplace_back(run_base);
        for (auto& t : pool) t.join();
        if (!unbuilt.empty()) {
            for (const auto& u : unbuilt) std::fprintf(stderr, "rsc_tests: unit %s does not build unmutated (its compiler and headers as BUILD compiled it?)\n", u.c_str());
            return 2;
        }
        for (auto& j : work) std::erase_if(j.cases, [&](std::size_t c) { return bad.count(c) > 0; });
        std::fprintf(stderr, "baseline: %zu cases in %zu units, %zu left out\n",
                     std::accumulate(need.begin(), need.end(), std::size_t(0), [](std::size_t a, const auto& u) { return a + u.second.size(); }),
                     need.size(), bad.size());
    }
    std::vector<Verdict> verdicts(work.size());
    std::atomic<std::size_t> next{0};
    const auto worker = [&] {
        for (std::size_t k; (k = next++) < work.size();) {
            const Job& j = work[k];
            Verdict& v = verdicts[k];
            const fs::path dir = out / ("m" + std::to_string(k));
            fs::create_directories(dir / "overlay" / fs::path(j.file).parent_path());
            std::ofstream(dir / "overlay" / j.file) << j.m.text;   // overlay/include/... : the header under its own path
            if (j.cases.empty()) {
                // no case executes the line: a declaration or code the tests never reach. A mutant that does not even
                // compile in a unit including the file is stillborn, not a gap of the tests.
                v.kind = "reached by nobody";
                if (const auto u = unit_of_file.find(j.file); u != unit_of_file.end())
                    if (const auto cmd = commands.find(u->second); cmd != commands.end())
                        if (rsc::process::run("g++ -I" + quoted((dir / "overlay" / "include").string()) + " " + cmd->second +
                                                  " -O0 -w -fsyntax-only",
                                              build, 900).code != 0)
                            v.kind = "stillborn";
                std::lock_guard lock(print);
                std::fprintf(stderr, "%zu/%zu %s:%d %s->%s %s\n", k + 1, work.size(), j.file.c_str(), j.m.line, j.m.from.c_str(),
                             j.m.to.c_str(), v.kind.c_str());
                continue;
            }
            std::map<std::string, std::vector<std::size_t>> by_unit;
            for (auto c : j.cases) by_unit[map.cases[c].unit].push_back(c);
            bool built = false;
            for (const auto& [unit, cs] : by_unit) {
                const auto cmd = commands.find(unit);
                if (cmd == commands.end()) continue;
                const std::string exe = (dir / unit).string();
                const auto b = rsc::process::run("g++ -I" + quoted((dir / "overlay" / "include").string()) + " " + cmd->second +
                                                     " -O0 -w -o " + quoted(exe) + " " + catch2,
                                                 build, 900);
                if (b.code != 0) continue;
                built = true;
                for (auto c : cs) {
                    const std::string who = unit + "/" + map.cases[c].name;
                    v.ran.insert(who);
                    const auto r = rsc::process::run(quoted(exe) + " " + quoted(filter_of(map.cases[c].name)), dir.string(), 300);
                    if (r.code != 0 || r.timed_out) v.killers.insert(who);
                }
                fs::remove(exe);
            }
            v.kind = !built ? "stillborn" : v.killers.empty() ? "survived" : "killed";
            std::lock_guard lock(print);
            std::fprintf(stderr, "%zu/%zu %s:%d %s->%s %s\n", k + 1, work.size(), j.file.c_str(), j.m.line, j.m.from.c_str(),
                         j.m.to.c_str(), v.kind.c_str());
        }
    };
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < std::max(1u, jobs); ++t) pool.emplace_back(worker);
    for (auto& t : pool) t.join();

    std::ofstream tsv(out / "mutants.tsv");
    std::map<std::string, std::size_t> count;
    // a case is vacuous on a line where it ran mutants of that line, some killed by nobody or by another case, and it
    // killed none of them
    std::map<std::pair<std::string, int>, std::map<std::string, bool>> on_line;   // (file, line) -> case -> killed one
    for (std::size_t k = 0; k < work.size(); ++k) {
        const auto& j = work[k];
        const auto& v = verdicts[k];
        ++count[v.kind];
        const auto join = [](const std::set<std::string>& s) {
            std::string t;
            for (const auto& x : s) t += (t.empty() ? "" : "; ") + x;
            return t;
        };
        tsv << k << '\t' << j.file << '\t' << j.m.line << '\t' << j.m.col << '\t' << j.m.from << '\t' << j.m.to << '\t' << v.kind
            << '\t' << join(v.killers) << '\t' << join(v.ran) << '\n';
        if (v.kind != "killed" && v.kind != "survived") continue;
        const std::pair<std::string, int> at{j.file, j.m.line};
        for (const auto& who : v.ran) on_line[at][who] |= v.killers.count(who) > 0;
    }
    std::ofstream vac(out / "vacuous.tsv");
    std::size_t vacuous = 0;
    for (const auto& [at, cases] : on_line)
        for (const auto& [who, killed] : cases)
            if (!killed) vac << who << '\t' << at.first << ':' << at.second << '\n', ++vacuous;
    const std::size_t scored = count["killed"] + count["survived"] + count["reached by nobody"];
    std::printf("mutants %zu: killed %zu, survived %zu, reached by nobody %zu, stillborn %zu; score %.3f; vacuous (case, line) %zu\n",
                work.size(), count["killed"], count["survived"], count["reached by nobody"], count["stillborn"],
                scored ? double(count["killed"]) / double(scored) : 0.0, vacuous);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && !std::strcmp(argv[1], "select")) return select(argc, argv);
    if (argc >= 6 && !std::strcmp(argv[1], "mutate")) return mutate(argc, argv);
    std::fprintf(stderr, "usage: git diff -U0 BASE | rsc_tests select MAP.tsv [CASES.tsv]\n"
                         "       git diff -U0 BASE | rsc_tests mutate ROOT MAP.tsv BUILD OUT_DIR [JOBS]\n");
    return 2;
}
