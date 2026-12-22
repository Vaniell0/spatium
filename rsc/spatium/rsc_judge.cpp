// rsc_judge: whether a branch does a task, nothing else changes for the worse, and where it moves the free energy.
//
//   rsc_judge BRANCH --task N [--base main] [--out FILE] [--ledger FILE] [--proposer WHO] [--interventions JSON]
//             [--no-energy]
//   rsc_judge --from-verdict FILE --ledger FILE [--state SHA] [--at DATE] [--proposer WHO] [--interventions JSON]
//   rsc_judge --energy REV        the energy of one state (L, K, S, E) as JSON, kept by its commit like a verdict's
//   rsc_judge --rate LEDGER       judged moves per hour, read off the game's ledger
//
// L is read off clang's IR: RSC_IR_CXX names the clang++ that writes it (the build's own compiler may be gcc).
//
// A task is an entry of rsc/spatium/tasks.json on the base: what `rsc_laws discover` found wrong -- a space breaking laws
// its neighbours keep, or arithmetic a tangent lacks. Whoever proposes a fix, a person or an agent, hands in a branch;
// the judge decides on it in this order and stops at the first check that fails:
//
//   size        the change against its merge base: files, lines added and removed, S = lines touched / (net growth
//               + 1) -- reported, never a reason to refuse
//   no weaker   every TEST_CASE of the base still there by name, no fewer cases or assertions under tests/
//   builds      the test binary, the docs check and the law tool build
//   tests       every test case passes but the connectivity matrix's (which has its own job)
//   the task    against the base's snapshot of the laws: the task's law now holds on its space and none there stops
//               holding (`rsc_laws hold`), or the operation is no longer missing (`rsc_laws missing`)
//   no regress  no law stops holding on a space the change reached: the spaces by functions when the IR can be made
//               (`rsc_laws changed --ir`, 3 s), else by the include closure (20 s)
//   generated   the checks CI runs on what is generated from the tree: roadmap, docs, capabilities, consumers
//
// A branch that passes them all is accepted, and then measured: L (the law code's -O0 IR in bits, rsc_energy), K (the
// facts the spaces hold, rsc_laws held) and S (the entropy of the routes, rsc_find --all --energy) on the merge base and
// on the branch, and the move between them -- dE, dS and the temperature t* at which it lowers F = E - t S
// (rsc/core/judge.hpp `Move`). The energy orders accepted branches; it never refuses one. A state's energy is kept by
// its commit in ~/tmp/judge/energy, so a base is measured once.
//
// The steps are data (rsc/core/judge.hpp `Step`): each says its name, whether it can refuse, and what it does; the loop
// runs them in this order and reports the seconds of each, which is where judged moves per hour comes from.
//
// The branch is judged in a work tree of its own, ~/tmp/judge/tree, with a build directory that stays between verdicts;
// nothing in the checkout this runs from is touched. The verdict is JSON on stdout (and in --out); with --ledger it is
// also one row of the game's ledger. Run inside `nix develop` from the repository root.
#include <rsc/core/judge.hpp>
#include <rsc/core/process.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace json = rsc::json;
using rsc::judge::Energy;
using rsc::judge::Result;

const fs::path HOME = std::getenv("HOME") ? std::getenv("HOME") : ".";
const fs::path JUDGE = HOME / "tmp" / "judge", TREE = JUDGE / "tree", BUILD = JUDGE / "build", CACHE = JUDGE / "energy";
const std::string CPUS = "4-11";   // the E-cores: a verdict is long analysis, not a measured benchmark
const std::string JOBS = "4";

// A step's deadline: a build or a measurement of a state is long, the rest is not, and none may hold the judge.
constexpr double BUILD_S = 3600, TEST_S = 1800, LAW_S = 900, GEN_S = 600, IR_S = 900;

std::string q(const fs::path& p) { return "'" + p.string() + "'"; }

struct Ran { int code; std::string out; bool timed_out = false; };

// A command in a directory, its output and error together, killed at its deadline (`rsc/core/process.hpp`).
Ran run(const std::string& cmd, const fs::path& cwd, double timeout_s = 0) {
    const auto o = rsc::process::run(cmd, cwd.string(), timeout_s);
    std::string out = std::move(o.text);
    if (o.timed_out) out += "\n[timed out after " + std::to_string(int(timeout_s)) + " s]";
    return {o.code, std::move(out), o.timed_out};
}

// Whether `rsc_laws hold` answered: empty when it did, else why its silence is no verdict. It exits 0 with no change
// and 1 with changes, its first line "N laws checked on M spaces (...): K changes" and K lines after it; a timeout, a
// crash, another exit or a first line that does not say so is "could not ask", never "nothing changed".
std::string hold_asked(const Ran& c) {
    if (c.timed_out) return "rsc_laws hold timed out";
    if (c.code != 0 && c.code != 1) return "rsc_laws hold exited " + std::to_string(c.code) + ": " + c.out.substr(0, 400);
    static const std::regex first(R"(^\d+ laws checked on [1-9]\d* spaces \(.*\): (\d+) changes)");
    std::smatch m;
    const std::string line = c.out.substr(0, c.out.find('\n'));
    if (!std::regex_search(line, m, first)) return "rsc_laws hold said no verdict: " + line.substr(0, 200);
    const std::size_t k = std::stoul(m[1]);
    if ((k == 0) != (c.code == 0) || rsc::judge::law_changes(c.out).size() != k)
        return "rsc_laws hold: exit " + std::to_string(c.code) + " with " + std::to_string(k) + " changes announced, " +
               std::to_string(rsc::judge::law_changes(c.out).size()) + " read";
    return {};
}

fs::path root;   // the checkout this runs from

std::string git(const std::string& args, const fs::path& cwd = root) {
    auto r = run("git " + args, cwd, 300);
    if (r.code) throw std::runtime_error("git " + args + ": " + r.out);
    return r.out;
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

std::string tail(const std::string& s, std::size_t n) { return s.size() > n ? s.substr(s.size() - n) : s; }

json::Value str(std::string s) { return {std::move(s)}; }
json::Value num(double x) { return {x}; }

json::Value parse_or_throw(const std::string& text, const std::string& what) {
    auto v = json::parse(text);
    if (!v) throw std::runtime_error(what + ": " + v.error());
    return std::move(*v);
}

void prepare(const std::string& rev) {
    fs::create_directories(JUDGE);
    if (!fs::exists(TREE)) git("worktree add --detach " + q(TREE) + " " + rev);
    else {
        git("checkout --detach --force " + rev, TREE);
        git("clean -fdq", TREE);
    }
    if (!fs::exists(BUILD / "build.ninja")) {
        auto r = run("cmake -S " + q(TREE) + " -B " + q(BUILD) + " -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPATIUM_BOOST=ON "
                     "-DSPATIUM_BUILD_VIEWER=OFF -DSPATIUM_BUILD_EXAMPLES=OFF", TREE, BUILD_S);
        if (r.code) throw std::runtime_error("cmake: " + tail(r.out, 2000));
    }
}

std::vector<std::string> test_sources(const std::string& rev) {
    std::vector<std::string> out;
    std::istringstream names(git("ls-tree -r --name-only " + rev + " tests/"));
    for (std::string n; std::getline(names, n);)
        if (n.ends_with(".cpp") || n.ends_with(".hpp")) out.push_back(git("show " + rev + ":" + q(n)));
    return out;
}

// ── the energy of a state ──────────────────────────────────────────────────

// The command that compiles the law tool in this build, made to write its -O0 IR with debug information instead, by
// clang (RSC_IR_CXX): another compiler has no IR to write, and gcc reads -emit-llvm as an entry point and writes assembly.
std::string ir_command(const fs::path& out) {
    const char* clang = std::getenv("RSC_IR_CXX");
    if (!clang || !*clang) throw std::runtime_error("the IR needs clang: set RSC_IR_CXX to a clang++");
    std::ifstream in(BUILD / "compile_commands.json");
    std::stringstream text;
    text << in.rdbuf();
    const auto db = parse_or_throw(text.str(), "compile_commands.json");
    for (const auto& e : db.array()) {
        if (!e.get("file")->string().ends_with("rsc/spatium/rsc_laws.cpp")) continue;
        std::istringstream words(e.get("command")->string());
        std::string cmd, w;
        words >> w;   // the build's compiler, replaced by clang
        for (bool skip = false; words >> w;) {
            if (skip) { skip = false; continue; }
            if (w == "-o") { skip = true; continue; }
            if (w == "-c" || w == "-fmodules-ts" || w.starts_with("-fmodule-mapper") || w.starts_with("-fdeps-") ||
                (w.starts_with("-O") && w.size() <= 3) || w == "-g")
                continue;
            cmd += (cmd.empty() ? "" : " ") + w;
        }
        return "cd " + q(e.get("directory")->string()) + " && " + clang + " " + cmd + " -w -O0 -g -S -emit-llvm -o " + q(out);
    }
    throw std::runtime_error("the build has no compile command for rsc_laws.cpp");
}

// The -O0 IR of the law tool at a state, made in its work tree and removed by the caller: 89 MB, a cache of it would
// grow by a state a move.
fs::path make_ir(const std::string& rev) {
    const fs::path ll = CACHE / (trim(git("rev-parse " + rev)) + ".ll");
    fs::create_directories(CACHE);
    auto c = run(ir_command(ll), TREE, IR_S);
    if (c.code) {
        fs::remove(ll);
        return {};
    }
    return ll;
}

double field(const std::string& text, const char* key, const std::string& what) {
    const auto v = parse_or_throw(text.substr(text.find('{')), what);
    const json::Value* x = v.get(key);
    if (!x || !x->is_number()) throw std::runtime_error(what + " gave no \"" + key + "\": " + tail(text, 400));
    return x->number();
}

Energy energy_of(const std::string& rev) {
    const std::string sha = trim(git("rev-parse " + rev));
    const fs::path cached = CACHE / (sha + ".json");
    fs::create_directories(CACHE);
    if (fs::exists(cached)) {
        std::ifstream in(cached);
        std::stringstream t;
        t << in.rdbuf();
        const auto v = parse_or_throw(t.str(), cached.string());
        return {v.get("L_bits")->number(), std::size_t(v.get("K")->number()), v.get("S_bits")->number()};
    }
    prepare(sha);
    auto b = run("taskset -c " + CPUS + " ninja -C " + q(BUILD) + " -j " + JOBS + " rsc_laws rsc_find rsc_energy", TREE, BUILD_S);
    if (b.code) throw std::runtime_error("the energy's tools do not build at " + sha + ": " + tail(b.out, 1500));
    Energy e;
    auto k = run("taskset -c " + CPUS + " " + q(BUILD / "rsc" / "rsc_laws") + " held 7", TREE, LAW_S);
    if (k.code) throw std::runtime_error("rsc_laws held: " + tail(k.out, 800));
    e.K = std::size_t(field(k.out, "held", "rsc_laws held"));
    const fs::path ll = make_ir(sha);
    if (ll.empty()) throw std::runtime_error("the law code's IR: no clang++ in RSC_IR_CXX");
    auto l = run(q(BUILD / "rsc" / "rsc_energy") + " length include/spatium/ " + q(ll), TREE, LAW_S);
    fs::remove(ll);
    if (l.code) throw std::runtime_error("rsc_energy length: " + tail(l.out, 800));
    e.L = field(l.out, "bits", "rsc_energy length");
    if (field(l.out, "functions", "rsc_energy length") == 0) throw std::runtime_error("the law code's IR has no function of the library");
    auto s = run("taskset -c " + CPUS + " " + q(BUILD / "rsc" / "rsc_find") + " --all --energy", TREE, TEST_S);
    if (s.code) throw std::runtime_error("rsc_find --energy: " + tail(s.out, 800));
    e.S = field(s.out, "S", "rsc_find --energy");
    std::ofstream(cached) << json::dump(rsc::judge::energy_json(e), 1) << "\n";
    return e;
}

// ── the verdict ────────────────────────────────────────────────────────────

rsc::judge::Loop judge(const std::string& branch, const std::string& base, const json::Value& task, bool with_energy) {
    const std::string kind = task.get("kind")->string(), space = task.get("space")->string(), claim = task.get("claim")->string();
    const std::string merge_base = trim(git("merge-base " + base + " " + branch));
    const std::string laws_tool = q(BUILD / "rsc" / "rsc_laws");
    const fs::path snapshot = TREE / "rsc" / "spatium" / "laws.json";

    std::vector<rsc::judge::Step> steps;

    // the size of the move: reported for every move, a reason to refuse none
    steps.push_back({"size", false, [&] {
        const auto size = rsc::judge::size_of(git("diff --numstat " + merge_base + " " + branch));
        return Result{true, {json::Object{{"files", num(double(size.files))}, {"added", num(double(size.added))},
                                          {"removed", num(double(size.removed))}, {"touched", num(double(size.touched()))},
                                          {"S", num(std::round(size.S() * 1e4) / 1e4)}}}};
    }});

    // The judge's oracle -- rsc_laws, the law engine, its tolerance, the probes, the recorded laws -- is built from the
    // tree it judges, so a branch that changes rsc/ could loosen what judges it. Such a branch is refused here; a change
    // of the oracle itself is judged against the oracle of its merge base, not by this loop.
    steps.push_back({"oracle untouched", true, [&] {
        const std::string touched = trim(git("diff --name-only " + merge_base + " " + branch + " -- rsc/"));
        return Result{touched.empty(), str(touched.empty() ? "rsc/ as at the merge base" : "the branch changes rsc/: " + touched.substr(0, 400))};
    }});

    steps.push_back({"no weaker", true, [&] {
        const auto w = rsc::judge::weaker(test_sources(merge_base), test_sources(branch));
        const auto counts = [](const rsc::judge::Strength& s) {
            return json::Value{json::Object{{"test_cases", num(double(s.test_cases))}, {"assertions", num(double(s.assertions))}}};
        };
        json::Object seen{{"before", counts(w.before)}, {"after", counts(w.after)}};
        if (!w.gone.empty()) {
            json::Array g;
            for (std::size_t i = 0; i < w.gone.size() && i < 10; ++i) g.push_back(str(w.gone[i]));
            seen.emplace_back("test cases gone", json::Value{std::move(g)});
        }
        return Result{!w.weaker(), {std::move(seen)}};
    }});

    steps.push_back({"builds", true, [&] {
        prepare(branch);
        auto b = run("taskset -c " + CPUS + " ninja -C " + q(BUILD) + " -j " + JOBS + " spatium_tests docs_check rsc_laws", TREE, BUILD_S);
        return Result{b.code == 0, str(b.code ? tail(b.out, 1500) : "spatium_tests, docs_check, rsc_laws")};
    }});

    steps.push_back({"tests", true, [&] {
        auto r = run("taskset -c " + CPUS + " " + q(BUILD / "tests" / "spatium_tests") + " '~[connectivity]'", TREE, TEST_S);
        std::string last;
        std::istringstream lines(r.out);
        for (std::string l; std::getline(lines, l);)
            if (l.find("passed") != std::string::npos || l.find("failed") != std::string::npos) last = l;
        return Result{r.code == 0, str(r.code ? tail(r.out, 2500) : last)};
    }});

    // Both law checks compare with the base's snapshot: a branch that does a task also takes its gain by discovering
    // again, and against its own snapshot the gain would be no change at all.
    if (kind == "breaks a law of its neighbours" || kind == "missing operation")
        steps.push_back({"the task", true, [&] {
            std::ofstream(snapshot) << git("show " + merge_base + ":rsc/spatium/laws.json");
            if (kind == "breaks a law of its neighbours") {
                auto c = run("taskset -c " + CPUS + " " + laws_tool + " hold " + q(snapshot) + " " + q(space), TREE, LAW_S);
                if (const auto asked = hold_asked(c); !asked.empty()) return Result{false, str(asked)};
                const auto done = rsc::judge::task_done(space, claim, rsc::judge::law_changes(c.out));
                return Result{done.ok, str(done.why)};
            }
            auto c = run(laws_tool + " missing", TREE, LAW_S);
            const bool still = c.out.find(space + "\t" + claim + "\n") != std::string::npos;
            return Result{c.code == 0 && !still,
                          str(c.code ? tail(c.out, 400) : still ? space + " still lacks " + claim : space + " has " + claim)};
        }});

    // The laws stage on what the change reaches: the spaces by functions off the branch's -O0 IR when clang can write
    // it (3 s of law check instead of 20), by the include closure when it cannot (no clang, or a change outside every
    // function's lines, which the IR does not name).
    steps.push_back({"no regress", true, [&] {
        std::string cmd = laws_tool + " changed " + q(TREE) + " " + merge_base;
        std::string by = "the include closure";
        fs::path ll;
        if (const char* clang = std::getenv("RSC_IR_CXX"); clang && *clang) {
            ll = CACHE / (trim(git("rev-parse " + branch)) + ".ll");
            fs::create_directories(CACHE);
            auto c = run(ir_command(ll), TREE, IR_S);
            if (c.code) fs::remove(ll);
            else if (!ll.empty()) {
                cmd += " --ir " + q(ll);
                by = "functions";
            }
        }
        auto ch = run(cmd, TREE, LAW_S);
        if (!ll.empty()) fs::remove(ll);
        if (ch.code) return Result{false, str(tail(ch.out, 800))};
        std::string reached;
        std::istringstream names(ch.out);
        for (std::string s; std::getline(names, s);) reached += " " + q(s);
        std::vector<std::string> lost;
        std::string first_line = "no space's headers changed";
        if (!reached.empty()) {
            auto c = run("taskset -c " + CPUS + " " + laws_tool + " hold " + q(snapshot) + reached, TREE, LAW_S);
            if (const auto asked = hold_asked(c); !asked.empty()) return Result{false, str(asked)};
            lost = rsc::judge::regressions(rsc::judge::law_changes(c.out), kind == "breaks a law of its neighbours" ? space : "");
            first_line = c.out.substr(0, c.out.find('\n'));
        }
        json::Array lost_json;
        for (const auto& l : lost) lost_json.push_back(str(l));
        return Result{lost.empty(), lost.empty() ? str("by " + by + ": " + first_line) : json::Value{std::move(lost_json)}};
    }});

    steps.push_back({"generated", true, [&] {
        std::vector<std::string> failed;
        for (const std::string& cmd : std::vector<std::string>{"python3 scripts/gen_roadmap.py --check", q(BUILD / "tests" / "docs_check") + " " + q(TREE),
                                                               "python3 scripts/gen_capabilities.py --check", "python3 scripts/gen_consumers.py --check"}) {
            auto c = run(cmd, TREE, GEN_S);
            if (c.code) failed.push_back(cmd.substr(0, cmd.find(' ', 8)) + ": " + tail(trim(c.out), 400));
        }
        json::Array f;
        for (const auto& x : failed) f.push_back(str(x));
        return Result{failed.empty(), failed.empty() ? str("roadmap, docs, capabilities, consumers") : json::Value{std::move(f)}};
    }});

    // the energy orders accepted moves and never refuses one: a measurement that fails is a step that saw the failure
    if (with_energy)
        steps.push_back({"energy", false, [&] {
            try {
                const Energy after = energy_of(branch), before = energy_of(merge_base);
                return Result{true, {json::Object{{"before", rsc::judge::energy_json(before)}, {"after", rsc::judge::energy_json(after)},
                                                  {"move", rsc::judge::move_json(rsc::judge::move_of(before, after))}}}};
            } catch (const std::exception& e) {
                return Result{true, str(std::string("not measured: ") + e.what())};
            }
        }});

    auto loop = rsc::judge::run_steps(steps);
    if (fs::exists(snapshot)) git("checkout -- rsc/spatium/laws.json", TREE);   // the branch's own snapshot back, if it was overwritten
    return loop;
}

std::string now() {
    std::time_t t = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", std::localtime(&t));
    return buf;
}

}  // namespace


int main(int argc, char** argv) try {
    std::map<std::string, std::string> opt;
    std::vector<std::string> pos;
    bool with_energy = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--no-energy") with_energy = false;
        else if (a.starts_with("--") && i + 1 < argc) opt[a.substr(2)] = argv[++i];
        else pos.push_back(a);
    }
    root = fs::current_path();
    const auto get = [&](const char* k, std::string d = "") { return opt.contains(k) ? opt[k] : d; };
    const auto interventions = parse_or_throw(get("interventions", "[]"), "--interventions");
    const auto append = [&](const json::Value& row) { std::ofstream(get("ledger"), std::ios::app) << json::dump(row, -1) << "\n"; };
    if (opt.contains("rate")) {   // the one number a game is read by: judged moves per hour, off its own rows
        std::ifstream in(opt["rate"]);
        std::size_t rows = 0, accepted = 0;
        double sum = 0;
        for (std::string l; std::getline(in, l);) {
            if (l.empty()) continue;
            auto v = json::parse(l);
            if (!v) continue;
            ++rows;
            const json::Value* a = v->get("accept");
            accepted += a && std::holds_alternative<bool>(a->v) && std::get<bool>(a->v);
            const json::Value* s = v->get("judge_seconds");
            if (s && s->is_number()) sum += s->number();
        }
        json::Object o{{"rows", num(double(rows))}, {"accepted", num(double(accepted))}};
        if (rows) o.emplace_back("mean_seconds", num(sum / double(rows)));
        o.emplace_back("moves_per_hour", num(sum > 0 ? 3600.0 * double(rows) / sum : 0));
        std::printf("%s\n", json::dump(json::Value{std::move(o)}, 1).c_str());
        return 0;
    }
    if (opt.contains("energy")) {
        std::printf("%s\n", json::dump(rsc::judge::energy_json(energy_of(opt["energy"])), 1).c_str());
        return 0;
    }
    if (opt.contains("from-verdict")) {
        std::ifstream in(opt["from-verdict"]);
        std::stringstream t;
        t << in.rdbuf();
        const auto row = rsc::judge::ledger_row(parse_or_throw(t.str(), "the verdict"), "spatium", get("state"), get("proposer"),
                                                interventions, get("at"));
        append(row);
        std::printf("%s\n", json::dump(row, -1).c_str());
        return 0;
    }
    if (pos.size() != 1 || !opt.contains("task")) {
        std::fprintf(stderr, "usage: rsc_judge BRANCH --task N [--base main] [--out FILE] [--ledger FILE] [--no-energy]\n"
                             "       rsc_judge --rate LEDGER | --energy REV | --from-verdict FILE --ledger FILE\n");
        return 2;
    }
    const std::string branch = pos[0], base = get("base", "main");
    const auto tasks = parse_or_throw(git("show " + base + ":rsc/spatium/tasks.json"), "tasks.json");
    const json::Value task = tasks.array().at(std::stoul(opt["task"]));
    const auto loop = judge(branch, base, task, with_energy);
    const bool accept = loop.accept();
    // One number, one source: the ledger keeps the rounded seconds, so `moves_per_hour` here and `--rate` over the
    // ledger must divide by the same value, or a short verdict reads two rates.
    const double total = std::round(loop.seconds() * 10) / 10;
    const json::Value verdict{json::Object{{"branch", str(branch)}, {"base", str(base)}, {"task", task}, {"accept", {accept}},
                                           {"reason", str(loop.reason())}, {"steps", loop.steps()},
                                           {"judge_seconds", num(total)},
                                           {"moves_per_hour", num(std::round(3600.0 / std::max(total, 0.1)))}}};
    const std::string text = json::dump(verdict, 1);
    if (opt.contains("out")) std::ofstream(opt["out"]) << text << "\n";
    if (opt.contains("ledger"))
        append(rsc::judge::ledger_row(verdict, "spatium", trim(git("merge-base " + base + " " + branch)), get("proposer"),
                                      interventions, now()));
    std::printf("%s\n", text.c_str());
    return accept ? 0 : 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "rsc_judge: %s\n", e.what());
    return 2;
}
