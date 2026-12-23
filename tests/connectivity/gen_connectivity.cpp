// The connectivity matrix: every (scalar, space, probe) cell of tests/connectivity/probes.hpp built alone, run, and
// graded.
//
//   L0  compiles       -- a cell is its own translation unit, so a body that does not compile is found, which a
//                         concept cannot do
//   L1  runs, finite
//   L2  its axiom or symmetry holds (the cell decides)
//   L3  its numbers agree with the same cell over the reference scalar: double against Real50, every other scalar
//       against double
//
// Writes docs/connectivity.md (the table) and tests/connectivity/expected.hpp (the cells that reached each level,
// which tests/test_connectivity.cpp holds them to). With --check, writes nothing and fails if either would change.
//
// The cells of one scalar and one space are compiled together, as one program that runs the probe named on its
// command line: the eight share what they instantiate, which makes the matrix's compile about five times cheaper
// (S2: 6.7 s for eight cells alone, 1.4 s together over double; 28.4 and 4.4 over Real50). Each probe still runs as
// its own process with its own timeout. Where the program does not compile, its cells are compiled one by one, so the
// cell that does not compile is found, as it was when every cell was its own translation unit.
//
// A cell's result is a function of the program it compiles to. With --cache DIR, each program's object file is hashed
// and its cells' results kept under that hash: a program whose object is unchanged since a run that kept it is not
// linked or run again, so a change pays for running the cells whose code it changed -- every program is still
// compiled, which is the compiler's own judgement of what the change reaches. The cache holds results only; delete it
// to run everything.
//
// Run inside `nix develop` from the repository root, the compiler as the cells are built (g++):
//   gen_connectivity ROOT [-j N] [--check] [--no-boost] [--times] [--only SUBSTR] [--cache DIR]
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include <sys/wait.h>

namespace fs = std::filesystem;

namespace {

struct Scalar { std::string name, ctype; double eps; bool boost; };
const std::vector<Scalar> SCALARS = {
    {"double", "double", 2.220446049250313e-16, false},
    {"float", "float", 1.1920929e-07, false},
    {"long double", "long double", 1.0842021724855044e-19, false},
    {"Real50", "spatium::Real50", 1e-50, true},
    {"Dual", "spatium::Dual<double>", 2.220446049250313e-16, false},
    {"Dual2", "spatium::Dual<spatium::Dual<double>>", 2.220446049250313e-16, false},
};
const std::vector<std::string> SPACES = {
    "E3", "S2", "H2", "S2xE1", "SPDLogE", "SPDAff", "TorusChart", "SphereLevelSet", "CylinderADL",
    // products of spaces green on their own: green together by symmetry
    "S2xH2", "H2xE3", "S2xS2", "SPDLogExS2", "SPDAffxS2", "CylxE3",
    // spaces given by their metric alone: exp and log derived
    "S2Derived", "H2Derived", "H2DerivedxS2",
    // the three families at other dimensions (S2, H2, E3 are above)
    "E1", "E4", "E8", "S1", "S3", "S4", "S7", "H1", "H4", "H8",
    // a surface whose function is a type: exact partials, geodesic exp and log
    "TorusTyped", "SphereLevelSetTyped"};
// A dimension is a property of a space, not of a scalar: these run over a native, a reference and a
// derivative-carrying scalar, not all six. The typed torus's geodesic flow evaluates its function on nested Duals:
// over fifty digits a cell is minutes, so it rides on four, and double is held against long double.
const std::set<std::string> DIMENSION_SPACES = {"E1", "E4", "E8", "S1", "S3", "S4", "S7", "H1", "H4", "H8"};
const std::set<std::string> DIMENSION_SCALARS = {"double", "Real50", "Dual"};
const std::set<std::string> TYPED_SCALARS = {"double", "float", "long double", "Dual"};
const std::vector<std::string> PROBES = {"MetricAxioms", "DerivedDistance", "ExpLog", "Midpoint", "FrechetMean",
                                         "VerifyExpLog", "Derivative", "Infinity"};
// Cells a unit test would take minutes to run: held where the matrix is regenerated, not in test_connectivity.cpp.
const std::set<std::string> HEAVY_SPACES = {"S2Derived", "H2Derived", "H2DerivedxS2"};

const std::set<std::string>* space_scalars(const std::string& space) {
    if (DIMENSION_SPACES.count(space)) return &DIMENSION_SCALARS;
    if (space == "TorusTyped" || space == "SphereLevelSetTyped") return &TYPED_SCALARS;
    return nullptr;
}
std::string reference_of(const std::string& scalar, const std::string& space) {
    if (scalar == "double") return (space == "TorusTyped" || space == "SphereLevelSetTyped") ? "long double" : "Real50";
    return "double";
}
bool is_heavy(const std::string& scalar, const std::string& space) { return scalar == "Real50" && HEAVY_SPACES.count(space); }
double tolerance(double eps, double scale) { return std::sqrt(eps) * 64 * (scale + 1); }

struct Cell { std::string scalar, space, probe; int level = -1; std::vector<double> sig; std::string note; };

std::string quote(const std::string& s) {
    std::string q = "'";
    for (char c : s) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return q + "'";
}

// A command's exit, as Python's subprocess reports it: its code, or minus the signal that ended it; 124 a timeout.
struct Ran { int code; std::string out; };
Ran run(const std::string& cmd) {
    std::FILE* p = popen(cmd.c_str(), "r");
    if (!p) return {-1, {}};
    std::string out;
    char buf[4096];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    const int st = pclose(p);
    if (WIFSIGNALED(st)) return {-WTERMSIG(st), out};
    return {WIFEXITED(st) ? WEXITSTATUS(st) : -1, out};
}

std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

std::uint64_t fnv(const std::string& s) {
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}

// the first n characters of a UTF-8 text, as Python slices a str
std::string chars(const std::string& s, std::size_t n) {
    std::size_t i = 0, k = 0;
    while (i < s.size() && k < n) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        i += c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        ++k;
    }
    return s.substr(0, std::min(i, s.size()));
}
std::string strip(const std::string& s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::uint64_t fnv(const std::string& s);
struct Options {
    fs::path root;
    int jobs = 1;
    bool check = false, boost = true, times = false;
    std::string only;
    std::optional<fs::path> cache;
    std::uint64_t compiler = 0;   // the compiler's identity, part of a cached result's key
};

std::string flags(const Options& o, bool boost) {
    return "-std=c++23 -O1 -w -I" + quote((o.root / "include").string()) + " -I" +
           quote((o.root / "tests/connectivity").string()) + " -DSPATIUM_HAS_BOOST_MULTIPRECISION=" + (boost ? "1" : "0");
}

// probes.hpp is parsed by every cell and is most of what a cheap one costs: one precompiled header, with exactly the
// cells' flags, beside the sources, where the compiler looks for it first. If it cannot be built the cells compile
// as before.
void precompile(const Options& o, const fs::path& work, bool boost) {
    run("timeout 600 g++ " + flags(o, boost) + " -x c++-header " + quote((o.root / "tests/connectivity/probes.hpp").string()) +
        " -o " + quote((work / "probes.hpp.gch").string()) + " 2>/dev/null");
}

struct Times { double compile = 0, run = 0; std::size_t cached = 0; };

double since(std::chrono::steady_clock::time_point a) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
}

std::string stem_of(const Scalar& s, const std::string& space, const std::string& probe) {
    std::string stem = s.name;
    std::replace(stem.begin(), stem.end(), ' ', '_');
    return stem + "__" + space + (probe.empty() ? "" : "__" + probe);
}

// A program running the probes named, the one asked on its command line.
std::string program(const Scalar& s, const std::string& space, const std::vector<std::string>& probes) {
    std::string src = "#include \"probes.hpp\"\n#include <cstring>\nint main(int argc, char** argv) {\n"
                      "    std::vector<double> sig;\n    const char* p = argc > 1 ? argv[1] : \"\";\n";
    for (const auto& probe : probes)
        src += "    if (!std::strcmp(p, \"" + probe + "\")) {\n        const int level = connectivity::run_cell<" + s.ctype +
               ", connectivity::" + space + ", connectivity::" + probe + ">(sig);\n        connectivity::print_cell(\"" +
               s.name + "\", \"" + space + "\", \"" + probe + "\", level, sig);\n    }\n";
    return src + "}\n";
}

// Compiled where the sources are, by relative names, so the object names no directory of this run. The compiler's
// output when it fails.
std::optional<std::string> compile(const Options& o, const fs::path& work, const Scalar& s, const std::string& stem,
                                   const std::string& source, bool& timed_out) {
    std::ofstream(work / (stem + ".cpp")) << source;
    const Ran c = run("cd " + quote(work.string()) + " && timeout 600 g++ " + flags(o, s.boost) + " -c " + quote(stem + ".cpp") +
                      " -o " + quote(stem + ".o") + " 2>&1");
    timed_out = c.code == 124;
    if (c.code == 0) return std::nullopt;
    return c.out;
}

std::string compile_note(const std::string& out, bool timed_out) {
    if (timed_out) return "compile timeout";
    std::string first = "compile error";
    std::istringstream lines(out);
    for (std::string l; std::getline(lines, l);)
        if (l.find("error") != std::string::npos) { first = l; break; }
    const auto at = first.rfind("error:");
    return chars(strip(at == std::string::npos ? first : first.substr(at + 6)), 140);
}

// One probe of a linked program, run as its own process.
Cell run_probe(const fs::path& work, const std::string& exe, const Scalar& s, const std::string& space, const std::string& probe) {
    Cell c{s.name, space, probe, 0, {}, {}};
    const Ran r = run("cd " + quote(work.string()) + " && timeout 600 ./" + quote(exe) + " " + probe + " 2>/dev/null");
    if (r.code == 124) { c.note = "run timeout"; return c; }
    if (r.code != 0 || r.out.find('|') == std::string::npos) { c.note = "run failed (" + std::to_string(r.code) + ")"; return c; }
    std::vector<std::string> parts;
    const std::string out = strip(r.out);
    std::size_t from = 0;
    for (std::size_t bar; (bar = out.find('|', from)) != std::string::npos; from = bar + 1) parts.push_back(out.substr(from, bar - from));
    parts.push_back(out.substr(from));
    c.level = std::stoi(parts[3]);
    if (parts.size() > 4) {
        std::istringstream in(parts[4]);
        for (std::string w; in >> w;) c.sig.push_back(std::strtod(w.c_str(), nullptr));
    }
    return c;
}

// A program built: its stem, the probes it runs, where its cells' results are kept, and whether it linked.
struct Built { std::string stem; std::vector<std::string> probes; std::optional<fs::path> kept; };

// The cells of one scalar and one space, compiled together, or one by one where together they do not compile, and
// linked. A cell that does not compile is graded here, and so is every cell the cache holds for its program's object;
// the programs left to run are returned.
std::vector<Built> build(const Options& o, const fs::path& work, const Scalar& s, const std::string& space,
                         const std::vector<std::string>& probes, std::vector<Cell>& graded, Times& t) {
    std::vector<Built> built, out;
    auto t0 = std::chrono::steady_clock::now();
    bool timed_out = false;
    const std::string whole = stem_of(s, space, "");
    if (!compile(o, work, s, whole, program(s, space, probes), timed_out)) built.push_back({whole, probes, {}});
    else
        for (const auto& probe : probes) {
            const std::string one = stem_of(s, space, probe);
            if (const auto err = compile(o, work, s, one, program(s, space, {probe}), timed_out))
                graded.push_back({s.name, space, probe, -1, {}, compile_note(*err, timed_out)});
            else built.push_back({one, {probe}, {}});
        }
    for (auto& b : built) {
        if (o.cache) {
            char key[17];
            std::snprintf(key, sizeof key, "%016llx",
                          static_cast<unsigned long long>(fnv(read(work / (b.stem + ".o"))) ^ o.compiler));
            b.kept = *o.cache / (b.stem + "." + key);
            if (fs::exists(*b.kept)) {   // a line a cell: probe, level, signature
                std::istringstream in(read(*b.kept));
                for (std::string line; std::getline(in, line);) {
                    std::istringstream l(line);
                    Cell c{s.name, space, {}, 0, {}, {}};
                    l >> c.probe >> c.level;
                    for (double x; l >> x;) c.sig.push_back(x);
                    graded.push_back(std::move(c));
                }
                t.cached += b.probes.size();
                continue;
            }
        }
        const Ran link = run("cd " + quote(work.string()) + " && timeout 600 g++ " + quote(b.stem + ".o") + " -o " + quote(b.stem) + " 2>&1");
        if (link.code != 0) {
            for (const auto& probe : b.probes) graded.push_back({s.name, space, probe, -1, {}, compile_note(link.out, link.code == 124)});
            continue;
        }
        out.push_back(std::move(b));
    }
    t.compile = since(t0);
    return out;
}

// A program's cells run: kept in the cache only when every one ran to its end.
void keep(const Built& b, const std::vector<const Cell*>& cells) {
    if (!b.kept) return;
    std::string record;
    char buf[40];
    for (const auto* c : cells) {
        if (!c->note.empty()) return;
        record += c->probe + " " + std::to_string(c->level);
        for (double x : c->sig) std::snprintf(buf, sizeof buf, " %.17g", x), record += buf;
        record += "\n";
    }
    std::ofstream(*b.kept) << record;
}

using Key = std::tuple<std::string, std::string, std::string>;

std::map<Key, std::pair<int, std::string>> grade_l3(const std::vector<Cell>& cells) {
    std::map<std::string, double> eps;
    for (const auto& s : SCALARS) eps[s.name] = s.eps;
    std::map<Key, const Cell*> by;
    for (const auto& c : cells) by[{c.scalar, c.space, c.probe}] = &c;
    std::map<Key, std::pair<int, std::string>> graded;
    for (const auto& [key, c] : by) {
        int lvl = c->level;
        const std::string ref_name = reference_of(c->scalar, c->space);
        const auto it = by.find({ref_name, c->space, c->probe});
        if (c->level == 2 && c->scalar != ref_name && it != by.end() && it->second->level >= 1 &&
            it->second->sig.size() == c->sig.size() && !c->sig.empty()) {
            const double worse = std::max(eps[c->scalar], eps[ref_name]);
            bool agree = true;
            for (std::size_t i = 0; i < c->sig.size(); ++i)
                agree = agree && std::abs(c->sig[i] - it->second->sig[i]) <= tolerance(worse, std::abs(it->second->sig[i]));
            if (agree) lvl = 3;
        }
        graded[key] = {lvl, c->note};
    }
    return graded;
}

std::string symbol(int l) { return l == -1 ? "✗ L0" : "L" + std::to_string(l); }

std::string render_md(const std::map<Key, std::pair<int, std::string>>& graded, bool boost) {
    std::vector<std::string> names;
    for (const auto& s : SCALARS)
        if (boost || !s.boost) names.push_back(s.name);
    std::string out =
        "# Connectivity matrix\n\n"
        "Generated by `tests/connectivity/gen_connectivity.cpp` -- do not edit. Every cell is one\n"
        "generic algorithm (probe) of the library instantiated on one space over one\n"
        "scalar, in its own translation unit, and graded:\n\n"
        "- **✗ L0** does not compile; **L0** compiles but fails or crashes when run\n"
        "- **L1** runs, results finite\n"
        "- **L2** its axiom or symmetry holds within the scalar's tolerance\n"
        "- **L3** its numbers agree with the same cell over the reference scalar\n"
        "  (double against Real50, every other scalar against double)\n"
        "- **·** not run: the spaces at other dimensions (E1, E4, E8, S1, S3, S4, S7,\n"
        "  H1, H4, H8) ride on double, Real50 and Dual -- a dimension belongs to the\n"
        "  space, not to the scalar; what depends on it by theorem is held by `tests/test_dimension_theorems.cpp`.\n"
        "  The typed torus and the typed level-set sphere ride on double, float, long double and Dual\n"
        "  (a geodesic flow of nested Duals over fifty digits is minutes a cell), double held against long double.\n\n"
        "Probes are in `tests/connectivity/probes.hpp`; `tests/test_connectivity.cpp`\n"
        "holds every cell to the level recorded here.\n\n";
    std::size_t total = 0, green = 0;
    for (const auto& [k, v] : graded)
        if (std::find(names.begin(), names.end(), std::get<0>(k)) != names.end()) ++total, green += v.first >= 2;
    out += "**" + std::to_string(green) + " of " + std::to_string(total) + " cells at L2 or above.**\n\n";
    out += "| space | probe |";
    for (const auto& n : names) out += " " + n + " |";
    out += "\n|---|---|";
    for (std::size_t i = 0; i < names.size(); ++i) out += "---|";
    out += "\n";
    std::vector<std::string> notes;
    for (const auto& space : SPACES)
        for (const auto& probe : PROBES) {
            out += "| " + space + " | " + probe + " |";
            for (const auto& n : names) {
                const auto* only = space_scalars(space);
                if (only && !only->count(n)) { out += " · |"; continue; }
                const auto it = graded.find({n, space, probe});
                const int lvl = it == graded.end() ? -1 : it->second.first;
                const std::string note = it == graded.end() ? "missing" : it->second.second;
                std::string cell = symbol(lvl);
                if (!note.empty()) {
                    notes.push_back(space + " / " + probe + " / " + n + ": " + note);
                    cell += " [" + std::to_string(notes.size()) + "]";
                }
                out += " " + cell + " |";
            }
            out += "\n";
        }
    if (!notes.empty()) {
        out += "\n## Notes\n\n";
        for (std::size_t i = 0; i < notes.size(); ++i) out += std::to_string(i + 1) + ". " + notes[i] + "\n";
    }
    return out;
}

std::string render_hpp(const std::map<Key, std::pair<int, std::string>>& graded) {
    std::map<std::string, const Scalar*> by;
    for (const auto& s : SCALARS) by[s.name] = &s;
    std::string out =
        "#pragma once\n"
        "// Generated by tests/connectivity/gen_connectivity.cpp -- do not edit; rerun it.\n"
        "// The cells that compile, and the level each reached, for\n"
        "// tests/test_connectivity.cpp. X(scalar type, scalar name, space, probe, level).\n"
        "#define CONNECTIVITY_CELLS(X) \\\n";
    std::vector<std::pair<bool, std::string>> body, heavy;
    for (const auto& [k, v] : graded) {   // std::map: sorted as Python sorts the tuples
        const auto& [sname, space, probe] = k;
        if (v.first < 1) continue;
        const std::string line = "    X(" + by[sname]->ctype + ", \"" + sname + "\", " + space + ", " + probe + ", " +
                                 std::to_string(v.first) + ")";
        (is_heavy(sname, space) ? heavy : body).push_back({by[sname]->boost, line});
    }
    for (const auto& [nb, b] : body) if (!nb) out += b + " \\\n";
    out += "    CONNECTIVITY_CELLS_BOOST(X)\n\n#if SPATIUM_HAS_BOOST_MULTIPRECISION\n#define CONNECTIVITY_CELLS_BOOST(X) \\\n";
    for (const auto& [nb, b] : body) if (nb) out += b + " \\\n";
    out += "\n#else\n#define CONNECTIVITY_CELLS_BOOST(X)\n#endif\n\n"
           "// Minutes each; run only with SPATIUM_CONNECTIVITY_HEAVY (the CI job regenerates them).\n"
           "#if SPATIUM_HAS_BOOST_MULTIPRECISION\n#define CONNECTIVITY_CELLS_HEAVY(X) \\\n";
    for (const auto& [nb, b] : heavy) out += b + " \\\n";
    out += "\n#else\n#define CONNECTIVITY_CELLS_HEAVY(X)\n#endif\n";
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    o.jobs = std::max(1u, std::thread::hardware_concurrency() / 2);
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "-j" && i + 1 < argc) o.jobs = std::atoi(argv[++i]);
        else if (a == "--check") o.check = true;
        else if (a == "--no-boost") o.boost = false;
        else if (a == "--times") o.times = true;
        else if (a == "--only" && i + 1 < argc) o.only = argv[++i];
        else if (a == "--cache" && i + 1 < argc) o.cache = fs::absolute(argv[++i]);
        else if (o.root.empty()) o.root = fs::absolute(a);
        else { std::fprintf(stderr, "gen_connectivity: unknown argument %s\n", a.c_str()); return 2; }
    }
    if (o.root.empty()) { std::fprintf(stderr, "gen_connectivity ROOT [-j N] [--check] [--no-boost] [--times] [--only S] [--cache DIR]\n"); return 2; }
    if (o.cache) fs::create_directories(*o.cache), o.compiler = fnv(run("g++ --version 2>&1; command -v g++").out);

    struct Job { const Scalar* s; std::string space; };
    std::vector<Job> jobs;
    for (const auto& s : SCALARS) {
        if (!o.boost && s.boost) continue;
        for (const auto& sp : SPACES) {
            if (!o.only.empty() && sp.find(o.only) == std::string::npos) continue;
            const auto* only = space_scalars(sp);
            if (only && !only->count(s.name)) continue;
            jobs.push_back({&s, sp});
        }
    }
    // longest first: the programs that cost minutes start at once instead of last
    std::stable_sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) {
        const auto key = [](const Job& j) {
            return std::make_pair(is_heavy(j.s->name, j.space), j.s->name == "Real50" || j.s->name == "Dual2" || j.s->name == "Dual");
        };
        return key(a) > key(b);
    });

    char tmpl[] = "/tmp/gen_connectivity-XXXXXX";
    const fs::path work = mkdtemp(tmpl) ? fs::path(tmpl) : fs::temp_directory_path();
    precompile(o, work, o.boost);
    // first every program compiled and linked, then every probe of them run: a slow program's probes run side by side
    std::vector<std::vector<Cell>> per(jobs.size());
    std::vector<std::vector<Built>> built(jobs.size());
    std::vector<Times> times(jobs.size());
    const auto parallel = [&](std::size_t n, const auto& f) {
        std::atomic<std::size_t> next{0};
        std::vector<std::jthread> pool;
        for (int k = 0; k < o.jobs; ++k)
            pool.emplace_back([&] { for (std::size_t i; (i = next++) < n;) f(i); });
    };
    parallel(jobs.size(), [&](std::size_t i) { built[i] = build(o, work, *jobs[i].s, jobs[i].space, PROBES, per[i], times[i]); });
    struct Task { std::size_t job, program; std::string probe; };
    std::vector<Task> tasks;   // in the order of the jobs: longest first
    for (std::size_t i = 0; i < jobs.size(); ++i)
        for (std::size_t k = 0; k < built[i].size(); ++k)
            for (const auto& probe : built[i][k].probes) tasks.push_back({i, k, probe});
    std::vector<Cell> ran(tasks.size());
    std::vector<double> took(tasks.size());
    parallel(tasks.size(), [&](std::size_t i) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto& t = tasks[i];
        ran[i] = run_probe(work, built[t.job][t.program].stem, *jobs[t.job].s, jobs[t.job].space, t.probe);
        took[i] = since(t0);
    });
    for (std::size_t i = 0; i < jobs.size(); ++i)
        for (std::size_t k = 0; k < built[i].size(); ++k) {
            std::vector<const Cell*> cells;
            for (std::size_t j = 0; j < tasks.size(); ++j)
                if (tasks[j].job == i && tasks[j].program == k) cells.push_back(&ran[j]), times[i].run += took[j];
            keep(built[i][k], cells);
        }
    fs::remove_all(work);
    std::vector<Cell> cells;
    for (auto& v : per) cells.insert(cells.end(), v.begin(), v.end());
    cells.insert(cells.end(), ran.begin(), ran.end());

    if (o.times) {
        double comp = 0, ran = 0;
        std::size_t cached = 0;
        std::vector<std::pair<double, std::size_t>> slow;
        for (std::size_t i = 0; i < times.size(); ++i) {
            comp += times[i].compile, ran += times[i].run, cached += times[i].cached;
            slow.push_back({times[i].compile + times[i].run, i});
        }
        std::sort(slow.rbegin(), slow.rend());
        std::fprintf(stderr, "%zu cells in %zu programs (%zu cells from the cache): %.0f s compiling, %.0f s linking and running\n",
                     cells.size(), jobs.size(), cached, comp, ran);
        for (std::size_t k = 0; k < std::min<std::size_t>(12, slow.size()); ++k)
            std::fprintf(stderr, "  %7.1f s  %s %s\n", slow[k].first, jobs[slow[k].second].s->name.c_str(),
                         jobs[slow[k].second].space.c_str());
    }
    const auto graded = grade_l3(cells);
    if (!o.only.empty()) {
        std::map<Key, std::pair<int, std::string>> by_space;   // printed by space, probe, scalar
        for (const auto& [k, v] : graded) by_space[{std::get<1>(k), std::get<2>(k), std::get<0>(k)}] = v;
        for (const auto& [k2, v] : by_space) {
            const Key k{std::get<2>(k2), std::get<0>(k2), std::get<1>(k2)};
            std::printf("%-14s %-16s %-12s %-5s %s\n", std::get<1>(k).c_str(), std::get<2>(k).c_str(), std::get<0>(k).c_str(),
                        symbol(v.first).c_str(), v.second.c_str());
        }
        return 0;
    }
    const std::string md = render_md(graded, o.boost), hpp = render_hpp(graded);
    const fs::path md_path = o.root / "docs/connectivity.md", hpp_path = o.root / "tests/connectivity/expected.hpp";
    if (o.check) {
        int stale = 0;
        for (const auto& [p, text] : {std::pair{md_path, md}, std::pair{hpp_path, hpp}})
            if (!fs::exists(p) || read(p) != text) {
                std::fprintf(stderr, "stale: %s -- rerun gen_connectivity\n", fs::relative(p, o.root).c_str());
                stale = 1;
            }
        return stale;
    }
    std::ofstream(md_path) << md;
    std::ofstream(hpp_path) << hpp;
    std::printf("**%zu cells graded.**\n", graded.size());
    return 0;
}
