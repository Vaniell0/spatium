// What a change asks of the tests, from the map of the lines each test case executes (rsc/core/coverage.hpp `TestMap`).
//
//   git diff -U0 BASE | rsc_tests select MAP.tsv [CASES.tsv]
//   git diff -U0 BASE | rsc_tests mutate ROOT MAP.tsv BUILD OUT_DIR [JOBS]
//   rsc_tests pr ROOT MAP.tsv BUILD BASE OUT_DIR [JOBS]     one change through the judge's loop (see `pr` below)
//   rsc_tests map BUILD OUT_DIR PREFIX [UNIT_REGEX] [JOBS]  the map the others read (see `build_map` below)
//
// MAP.tsv: unit<TAB>case<TAB>file<TAB>line, every library line a case executed, each case run alone on a --coverage
// build. A file `rev` beside it names the commit it was built on, and its lines are read by that commit's numbers whatever
// was added since; without one it is read as the base's. CASES.tsv: unit<TAB>case<TAB>exit<TAB>milliseconds<TAB>..., the time each case took.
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
#include <rsc/core/judge.hpp>
#include <rsc/core/mutate.hpp>
#include <rsc/core/process.hpp>

#include <algorithm>
#include <cmath>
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
#include <regex>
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

// The map, and the hunks from the tree its lines are numbered by to the one at ROOT. That tree is the commit in `rev`
// beside the map; a map that does not name one is read as built on the base of `diff`.
struct Mapped {
    cov::TestMap map;
    std::string rev;
    std::map<std::string, std::vector<cov::Hunk>> since;
};

Mapped mapped(const fs::path& root, const std::string& path, const std::string& diff) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot read the map " + path);
    Mapped m{cov::TestMap::read(in), {}, {}};
    std::ifstream(fs::path(path).parent_path() / "rev") >> m.rev;
    if (m.rev.empty()) {
        m.since = cov::hunks(diff);
        return m;
    }
    const auto r = rsc::process::run("git diff -U0 --no-renames " + ::quoted(m.rev), root.string());
    if (r.code) throw std::runtime_error("the map's commit " + m.rev + " is not here: " + r.text.substr(0, 200));
    m.since = cov::hunks(r.text);
    return m;
}

int select(int argc, char** argv) {
    const std::string diff{std::istreambuf_iterator<char>(std::cin), {}};
    const auto m = mapped(".", argv[2], diff);
    const auto& map = m.map;
    const auto s = map.select(cov::changed_lines(diff), m.since);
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

// One compilation of the build: its source, its object as the build names it, and its command without the compiler, the
// source, the output, the coverage, the modules and the dependency files.
struct Compiled { std::string file, object, flags; };

std::vector<Compiled> compiled(const std::string& build) {
    std::vector<Compiled> out;
    const auto doc = rsc::json::parse(slurp(build + "/compile_commands.json"));
    if (!doc || !doc->is_array()) return out;
    for (const auto& e : doc->array()) {
        Compiled c{e.get("file")->string(), {}, {}};
        std::istringstream words(e.get("command")->string());
        std::string w;
        words >> w;   // the compiler
        while (words >> w) {
            if (w == "-o") { words >> c.object; continue; }
            if (w == "-c" || w == "-x" || w == "-MF" || w == "-MT" || w == "-MQ") { words >> w; continue; }
            if (w == "--coverage" || w == "-fmodules-ts" || w == "-MD" || w == "-MMD" || w.starts_with("-fmodule-mapper=") ||
                w.starts_with("-fdeps-format=") || w == c.file)
                continue;
            c.flags += w + " ";
        }
        out.push_back(std::move(c));
    }
    return out;
}

// The test units, by name, each with its command, its source last: the sources of the build's test program, and no other
// program kept under tests/.
std::map<std::string, std::string> unit_commands(const std::string& build) {
    std::map<std::string, std::string> out;
    for (const auto& c : compiled(build))
        if (c.object.find("spatium_tests.dir/") != std::string::npos) out[fs::path(c.file).stem().string()] = c.flags + ::quoted(c.file);
    return out;
}

// What a test unit built alone is linked with: Catch2, and the library's compiled part where the build has made it.
std::string test_libraries(const std::string& build) {
    std::istringstream in(slurp(build + "/build.ninja"));
    for (std::string l; std::getline(in, l);)
        if (l.find("LINK_LIBRARIES") != std::string::npos && l.find("Catch2") != std::string::npos) {
            std::istringstream w(l.substr(l.find('=') + 1));
            std::string lib, libs;
            while (w >> lib)
                if (lib.find("Catch2") != std::string::npos || lib.starts_with("-Wl,-rpath,") || fs::is_regular_file(fs::path(build) / lib)) libs += lib + " ";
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
    const std::string build = fs::canonical(argv[4]).string();
    const fs::path out = fs::absolute(argv[5]);
    const unsigned jobs = argc > 6 ? unsigned(std::atoi(argv[6])) : 4;
    fs::create_directories(out);
    const auto commands = unit_commands(build);
    const std::string catch2 = test_libraries(build);
    const std::string diff{std::istreambuf_iterator<char>(std::cin), {}};
    const auto at_map = mapped(root, argv[3], diff);
    const auto& map = at_map.map;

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
        const auto since = at_map.since.find(rel);
        for (auto& m : rsc::mutate::of_lines(slurp(abs), lines)) {
            std::set<std::size_t> cs;
            if (by)
                for (int l : since == at_map.since.end() ? std::set<int>{m.line} : cov::before(since->second, m.line))
                    if (const auto it = by->find(l); it != by->end()) cs.insert(it->second.begin(), it->second.end());
            work.push_back({rel, std::move(m), {cs.begin(), cs.end()}});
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
                                   rsc::process::run("g++ " + cmd->second + " -O0 -w -o " + ::quoted(exe) + " " + catch2,
                                                     build, 900).code == 0;
                std::set<std::size_t> failed;
                std::map<std::size_t, std::string> why;
                if (!built) {
                    std::lock_guard lock(print);
                    unbuilt.push_back(unit);
                    continue;
                }
                for (auto c : cs) {
                    const auto r = rsc::process::run(::quoted(exe) + " --warn UnmatchedTestSpec " + ::quoted(filter_of(map.cases[c].name)), base.string(), 300);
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
                        if (rsc::process::run("g++ -I" + ::quoted((dir / "overlay" / "include").string()) + " " + cmd->second +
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
                const auto b = rsc::process::run("g++ -I" + ::quoted((dir / "overlay" / "include").string()) + " " + cmd->second +
                                                     " -O0 -w -o " + ::quoted(exe) + " " + catch2,
                                                 build, 900);
                if (b.code != 0) continue;
                built = true;
                for (auto c : cs) {
                    const std::string who = unit + "/" + map.cases[c].name;
                    v.ran.insert(who);
                    const auto r = rsc::process::run(::quoted(exe) + " " + ::quoted(filter_of(map.cases[c].name)), dir.string(), 300);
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

// map: the map `select`, `mutate` and `pr` read, built from a CMake build -- every test unit compiled once on its own
// at -O0 --coverage with its own command, each of its Catch2 cases run alone with the counters cleared before it, and
// the unit's counters read by gcov (`GCOV`, else gcov on the PATH; it must be the compiler's own). A header-only
// library lands whole in the unit that instantiates it, so one counter file a case is all of it. Units in parallel,
// the cases of a unit in turn. OUT_DIR/map.tsv: unit, case, file, line, for executed lines under PREFIX;
// OUT_DIR/cases.tsv: unit, case, exit, milliseconds, lines. A unit that does not build is named and stops nothing.
int build_map(int argc, char** argv) {
    const std::string build = fs::canonical(argv[2]).string();
    const fs::path out = fs::absolute(argv[3]);
    const std::string prefix = fs::canonical(argv[4]).string() + "/";
    const std::regex match(argc > 5 ? argv[5] : ".");
    const unsigned jobs = argc > 6 ? unsigned(std::atoi(argv[6])) : 4;
    const char* gcov_env = std::getenv("GCOV");
    const std::string gcov = gcov_env && *gcov_env ? gcov_env : "gcov";
    const auto commands = unit_commands(build);
    const std::string catch2 = test_libraries(build);
    std::vector<std::pair<std::string, std::string>> units;
    for (const auto& [name, cmd] : commands)
        if (std::regex_search(name, match)) units.push_back({name, cmd});
    fs::create_directories(out / "units");
    std::atomic<std::size_t> next{0};
    std::mutex print;
    std::size_t failed_builds = 0;
    const auto worker = [&] {
        for (std::size_t k; (k = next++) < units.size();) {
            const auto& [name, cmd] = units[k];
            const fs::path dir = out / "units" / name;
            fs::create_directories(dir);
            const auto b = rsc::process::run("g++ " + cmd + " -O0 --coverage -w -o " + ::quoted((dir / "cov").string()) + " " + catch2, build, 1800);
            if (b.code) {
                std::lock_guard lock(print);
                ++failed_builds;
                std::fprintf(stderr, "%s: does not build: %s\n", name.c_str(), b.text.substr(0, 300).c_str());
                continue;
            }
            const auto list = rsc::process::run("./cov --list-tests --verbosity quiet", dir.string(), 60);
            std::ofstream map_out(dir / "map.tsv"), cases_out(dir / "cases.tsv");
            std::istringstream names(list.text);
            for (std::string c; std::getline(names, c);) {
                if (c.empty()) continue;
                for (const auto& e : fs::directory_iterator(dir))
                    if (e.path().extension() == ".gcda") fs::remove(e.path());
                const auto r = rsc::process::run("./cov " + ::quoted(filter_of(c)), dir.string(), 300);
                std::string gcda;
                for (const auto& e : fs::directory_iterator(dir))
                    if (e.path().extension() == ".gcda") gcda += " " + ::quoted(e.path().filename().string());
                std::size_t lines = 0;
                if (!gcda.empty()) {
                    const auto g = rsc::process::run(gcov + " --json-format --stdout -o ." + gcda, dir.string(), 300);
                    for (const auto& [file, L] : cov::read_gcov(g.text))
                        if (file.starts_with(prefix))
                            for (int l : L.executed) map_out << name << '\t' << c << '\t' << file << '\t' << l << '\n', ++lines;
                }
                cases_out << name << '\t' << c << '\t' << (r.timed_out ? 124 : r.code) << '\t' << long(r.seconds * 1000) << '\t' << lines << '\n';
            }
            std::lock_guard lock(print);
            std::fprintf(stderr, "%zu/%zu %s\n", k + 1, units.size(), name.c_str());
        }
    };
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < std::max(1u, jobs); ++t) pool.emplace_back(worker);
    for (auto& t : pool) t.join();
    if (const auto r = rsc::process::run("git rev-parse HEAD", prefix); r.code == 0) std::ofstream(out / "rev") << r.text;
    std::ofstream all_map(out / "map.tsv"), all_cases(out / "cases.tsv");
    std::size_t cases = 0, failing = 0, rows = 0;
    for (const auto& [name, cmd] : units) {
        std::ifstream m(out / "units" / name / "map.tsv"), c(out / "units" / name / "cases.tsv");
        for (std::string l; std::getline(m, l);) all_map << l << '\n', ++rows;
        for (std::string l; std::getline(c, l);) {
            all_cases << l << '\n', ++cases;
            const auto a = l.find('\t', l.find('\t') + 1);
            failing += std::atoi(l.c_str() + a + 1) != 0;
        }
    }
    std::printf("units %zu (%zu did not build), cases %zu (%zu failing), map rows %zu\n", units.size(), failed_builds, cases, failing, rows);
    return failed_builds == units.size() && !units.empty() ? 2 : 0;
}

// pr: one change against its base, as a CI job or a local hook runs it -- the judge's loop (rsc/core/judge.hpp) over
// the steps that exist: its size and whether rsc/ (the oracle) changed, reported; the tests no weaker by name and count;
// the cases the map selects pass, and every case of a changed test source; every other changed source compiles; the base's recorded laws on the spaces the change reaches, where a check that did not
// answer fails; the mutants of the changed lines, their score and survivors reported. OUT_DIR/pr.json holds the verdict.
int pr(int argc, char** argv) {
    namespace jd = rsc::judge;
    namespace json = rsc::json;
    const fs::path root = fs::canonical(argv[2]);
    const std::string map_path = fs::absolute(argv[3]).string(), build = fs::canonical(argv[4]).string(), base = argv[5];
    const fs::path out = fs::absolute(argv[6]);
    const std::string jobs = argc > 7 ? argv[7] : "4";
    fs::create_directories(out);
    const auto sh = [&](const std::string& cmd, double timeout = 0) { return rsc::process::run(cmd, root.string(), timeout); };
    const auto git = [&](const std::string& args) {
        const auto r = sh("git " + args);
        if (r.code) throw std::runtime_error("git " + args + ": " + r.text.substr(0, 300));
        return r.text;
    };
    const auto text = [](const std::string& s) { return json::Value{s}; };
    const auto number = [](double x) { return json::Value{x}; };
    const std::string diff = git("diff -U0 " + base), head = git("rev-parse --short HEAD");
    std::ofstream(out / "diff.patch") << diff;
    const auto tests_at = [&](const std::string& rev) {
        std::vector<std::string> sources;
        std::istringstream names(rev.empty() ? git("ls-files tests") : git("ls-tree -r --name-only " + rev + " tests"));
        for (std::string n; std::getline(names, n);)
            if (n.ends_with(".cpp")) sources.push_back(rev.empty() ? slurp((root / n).string()) : git("show " + rev + ":" + n));
        return sources;
    };

    std::vector<jd::Step> steps;
    steps.push_back({"size", false, [&] {
        const auto s = jd::size_of(git("diff --numstat " + base));
        return jd::Result{true, {json::Object{{"files", number(double(s.files))}, {"added", number(double(s.added))},
                                              {"removed", number(double(s.removed))}, {"S", number(std::round(s.S() * 1e4) / 1e4)}}}};
    }});
    steps.push_back({"oracle", false, [&] {
        const std::string touched = git("diff --name-only " + base + " -- rsc/");
        return jd::Result{true, text(touched.empty() ? "rsc/ as at the base" : "rsc/ changed; the laws below are checked by the changed tools: " +
                                                                               touched.substr(0, 300))};
    }});
    steps.push_back({"no weaker", true, [&] {
        const auto w = jd::weaker(tests_at(base), tests_at(""));
        std::string seen = std::to_string(w.before.test_cases) + " -> " + std::to_string(w.after.test_cases) + " cases, " +
                           std::to_string(w.before.assertions) + " -> " + std::to_string(w.after.assertions) + " assertions";
        for (const auto& g : w.gone) seen += "; gone: " + g;
        return jd::Result{!w.weaker(), text(seen)};
    }});
    const auto names = [&](const std::string& args) {
        std::set<std::string> out;
        std::istringstream in(git("diff --name-only --no-renames " + args));
        for (std::string n; std::getline(in, n);) out.insert(n);
        return out;
    };
    const auto test_source = [](const std::string& f) { return f.starts_with("tests/") && f.ends_with(".cpp"); };
    // A pair of paths (tests/symmetry/pairs/) holds no case: it registers itself, and the program beside it runs what is
    // registered. A changed pair is built with the sweep, which then runs it alone; the registry's own test with every pair.
    const fs::path symmetry = root / "tests/symmetry";
    const auto beside = [&](const std::string& unit) {
        if (fs::exists(symmetry / "pairs" / (unit + ".cpp"))) return " -I" + ::quoted((root / "tests").string()) + " " + ::quoted((symmetry / "sweep.cpp").string());
        std::string all;
        if (unit == "test_symmetry")
            for (const auto& e : fs::directory_iterator(symmetry / "pairs")) all += " " + ::quoted(e.path().string());
        return all;
    };
    const auto errors = [](const std::string& output) {   // the first lines of a build's output that name one
        std::string seen;
        std::istringstream lines(output);
        int n = 0;
        for (std::string l; n < 3 && std::getline(lines, l);)
            if (l.find("error:") != std::string::npos || l.find("undefined reference") != std::string::npos) seen += "; " + l.substr(0, 200), ++n;
        return seen;
    };
    const auto programs = compiled(build);
    const auto units = unit_commands(build);
    const std::string libraries = test_libraries(build);
    const auto touched = names(base);
    std::set<std::string> built;   // the units the next step built, in whole
    // The cases that ran a changed line, and every case of a unit whose own source changed: a new or rewritten case is in
    // no map. Only the units holding them are built, each alone with its own command, in parallel: at -O0 for a few cases,
    // at -O2 for a whole unit, where the run outweighs the build (test_position: 33 s against more than 420).
    steps.push_back({"selected cases", true, [&] {
        const auto m = mapped(root, map_path, diff);
        auto lines = cov::changed_lines(diff);
        for (const auto& f : names("--diff-filter=D " + base))   // a deleted file: whatever ran it
            for (const auto& [name, L] : m.map.by_line)
                if (name.ends_with("/" + f))
                    for (const auto& [l, cs] : L) lines[f].insert(l);
        const auto s = m.map.select(lines, m.since);
        std::map<std::string, std::string> run;   // unit -> the filter of its cases, empty for all
        std::set<std::string> other;              // units whose source is not the one the map ran: their names may be gone
        for (const auto& f : m.rev.empty() ? touched : names(m.rev))
            if (test_source(f)) other.insert(fs::path(f).stem().string());
        for (auto i : s.cases) {
            const auto& [unit, name] = m.map.cases[i];
            if (!other.count(unit)) run[unit] += (run[unit].empty() ? "" : ",") + filter_of(name);
            else if (units.count(unit)) run[unit];
        }
        for (const auto& f : touched)
            if (const auto u = fs::path(f).stem().string(); test_source(f) && units.count(u) && fs::exists(root / f)) run[u].clear();
        const std::string summary = std::to_string(s.cases.size()) + " of " + std::to_string(m.map.cases.size()) + " cases for " +
                                    std::to_string(s.changed) + " changed lines (" + std::to_string(s.executed) + " executed by a case, " +
                                    std::to_string(s.to_nobody.size()) + " by none, " + std::to_string(s.unmapped.size()) + " files not in the map" +
                                    (m.rev.empty() ? "; the map names no commit, read as the base's" : "") + "); " + std::to_string(run.size()) + " units built alone";
        const std::vector<std::pair<std::string, std::string>> todo(run.begin(), run.end());
        const fs::path udir = out / "units";
        fs::create_directories(udir);
        std::atomic<std::size_t> at{0};
        std::mutex lock;
        std::string failed;
        const auto worker = [&] {
            for (std::size_t k; (k = at++) < todo.size();) {
                const auto& [unit, filter] = todo[k];
                const auto cmd = units.find(unit);
                const std::string exe = (udir / unit).string(), with = beside(unit);
                const bool sweep = with.ends_with("sweep.cpp'");
                const auto b = cmd == units.end() ? rsc::process::Output{127, false, 0, "error: no compile command"}
                                                  : rsc::process::run("g++ " + cmd->second + with + (filter.empty() && with.empty() ? " -O2" : " -O0") + " -w -o " + ::quoted(exe) + " " + libraries, build, 900);
                const auto r = b.code ? b : rsc::process::run(::quoted(exe) + (sweep ? " 5000" : filter.empty() ? "" : " --warn UnmatchedTestSpec " + ::quoted(filter)), root.string(), 600);
                fs::remove(exe);
                std::string last;   // Catch2's summary: the last line that is not empty
                std::istringstream said(r.text);
                for (std::string l; std::getline(said, l);)
                    if (l.find_first_not_of(" =") != std::string::npos) last = l;
                std::lock_guard hold(lock);
                if (!b.code) built.insert(unit);
                if (r.code || r.timed_out)
                    failed += "; failed: " + unit + (b.code ? " (does not build)" + errors(b.text) : r.timed_out ? " (timed out)" : " (" + last.substr(0, 200) + ")");
            }
        };
        std::vector<std::thread> pool;
        for (int k = 0; k < std::max(1, std::atoi(jobs.c_str())); ++k) pool.emplace_back(worker);
        for (auto& w : pool) w.join();
        return jd::Result{failed.empty(), text(summary + failed)};
    }});
    // What no case ran is compiled at least: a changed source as the build compiles it, a changed header in one program
    // that includes it. A test source no CMakeLists names is built by nobody, and refused.
    steps.push_back({"compiles", true, [&] {
        std::set<std::string> objects;
        std::string seen, orphans;
        const auto object = [&](const Compiled& c) {
            if (!built.count(fs::path(c.file).stem().string())) objects.insert(fs::path(c.object).is_absolute() ? fs::relative(c.object, build).string() : c.object);
        };
        std::vector<std::pair<const Compiled*, std::string>> texts;
        for (const auto& f : touched) {
            const bool header = f.ends_with(".hpp") || f.ends_with(".h");
            if ((!header && !f.ends_with(".cpp")) || !fs::exists(root / f)) continue;
            const Compiled* by = nullptr;
            if (header && texts.empty())
                for (const auto& c : programs) texts.push_back({&c, slurp(c.file)});
            if (header) {
                const std::string name = "/" + fs::path(f).filename().string();
                for (const auto& [c, body] : texts)
                    if (body.find(name + ">") != std::string::npos || body.find(name + "\"") != std::string::npos || body.find("\"" + name.substr(1) + "\"") != std::string::npos)
                        if (!by || built.count(fs::path(c->file).stem().string())) by = c;
            } else
                for (const auto& c : programs)
                    if (!by && c.file == (root / f).string()) by = &c;
            if (by) object(*by);
            else if (test_source(f) && slurp((root / "tests/CMakeLists.txt").string()).find(fs::path(f).filename().string()) == std::string::npos) orphans += "; no CMakeLists names " + f;
            else seen += (seen.empty() ? "; compiled by nothing here: " : ", ") + f;
        }
        std::string wanted;
        for (const auto& o : objects) wanted += " " + ::quoted(o);
        const auto r = objects.empty() ? rsc::process::Output{0, false, 0, {}} : rsc::process::run("cmake --build . -j " + jobs + " --target" + wanted + " -- -k 0", build, 1800);
        return jd::Result{r.code == 0 && !r.timed_out && orphans.empty(),
                          text(std::to_string(objects.size()) + " objects built" + seen + orphans + (r.code ? "; failed" + errors(r.text) : r.timed_out ? "; timed out" : ""))};
    }});
    steps.push_back({"no regress", true, [&] {
        const auto ch = sh(::quoted(build + "/rsc/rsc_laws") + " changed . " + base, 600);
        if (ch.code || ch.timed_out) return jd::Result{false, text("rsc_laws changed: " + ch.text.substr(0, 400))};
        std::string reached;
        std::istringstream names(ch.text);
        for (std::string s; std::getline(names, s);)
            if (!s.empty()) reached += " " + ::quoted(s);
        // a change of the oracle (the law engine, rsc_laws, the probes) is asked of every space: no include closure of a
        // space's headers names it
        const bool oracle = !git("diff --name-only " + base + " -- rsc/ tests/connectivity/probes.hpp").empty();
        if (oracle) reached.clear();
        if (reached.empty() && !oracle) return jd::Result{true, text("no space's code changed")};
        std::ofstream(out / "laws.base.json") << git("show " + base + ":rsc/spatium/laws.json");
        const auto h = sh(::quoted(build + "/rsc/rsc_laws") + " hold " + ::quoted((out / "laws.base.json").string()) + reached, 1800);
        if (const auto why = jd::hold_answered(h.code, h.timed_out, h.text); !why.empty()) return jd::Result{false, text(why)};
        const auto lost = jd::regressions(jd::law_changes(h.text));
        std::string seen = h.text.substr(0, h.text.find('\n'));
        for (const auto& l : lost) seen += "; " + l;
        return jd::Result{lost.empty(), text(seen)};
    }});
    steps.push_back({"mutants", false, [&] {
        const auto m = rsc::process::run(::quoted(fs::canonical("/proc/self/exe").string()) + " mutate " + ::quoted(root.string()) + " " +
                                             ::quoted(map_path) + " " + ::quoted(build) + " " + ::quoted((out / "mutants").string()) + " " + jobs +
                                             " < " + ::quoted((out / "diff.patch").string()),
                                         root.string(), 3600);
        const std::size_t at = m.text.rfind("mutants ");
        return jd::Result{true, text(m.code ? "the measure did not run: " + m.text.substr(0, 300)
                                            : (at == std::string::npos ? m.text.substr(0, 300) : m.text.substr(at, m.text.find('\n', at) - at)) +
                                                  "; survivors in mutants/mutants.tsv")};
    }});

    const auto loop = jd::run_steps(steps);
    const json::Value verdict{json::Object{{"base", text(base)}, {"head", text(head.substr(0, head.find('\n')))},
                                           {"accept", json::Value{loop.accept()}}, {"reason", text(loop.reason())}, {"steps", loop.steps()}}};
    std::ofstream(out / "pr.json") << json::dump(verdict, 1) << "\n";
    for (const auto& r : loop.ran)
        std::printf("%-15s %s %s\n", r.name.c_str(), r.ok ? "ok  " : (r.mandatory ? "FAIL" : "note"),
                    r.seen.is_string() ? r.seen.string().c_str() : json::dump(r.seen, -1).c_str());
    std::printf("%s: %s\n", loop.accept() ? "accept" : "refuse", loop.reason().c_str());
    return loop.accept() ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) try {
    if (argc >= 3 && !std::strcmp(argv[1], "select")) return select(argc, argv);
    if (argc >= 6 && !std::strcmp(argv[1], "mutate")) return mutate(argc, argv);
    if (argc >= 5 && !std::strcmp(argv[1], "map")) return build_map(argc, argv);
    if (argc >= 7 && !std::strcmp(argv[1], "pr")) return pr(argc, argv);
    std::fprintf(stderr, "usage: git diff -U0 BASE | rsc_tests select MAP.tsv [CASES.tsv]\n"
                         "       git diff -U0 BASE | rsc_tests mutate ROOT MAP.tsv BUILD OUT_DIR [JOBS]\n"
                         "       rsc_tests pr ROOT MAP.tsv BUILD BASE OUT_DIR [JOBS]\n"
                         "       rsc_tests map BUILD OUT_DIR PREFIX [UNIT_REGEX] [JOBS]\n");
    return 2;
} catch (const std::exception& e) {
    std::fprintf(stderr, "rsc_tests: %s\n", e.what());
    return 2;
}
