// rsc_judge: whether a branch does a task, nothing else changes for the worse, and where it moves the free energy.
//
//   rsc_judge BRANCH --task N [--base main] [--out FILE] [--ledger FILE] [--proposer WHO] [--interventions JSON]
//             [--no-energy]
//   rsc_judge --from-verdict FILE --ledger FILE [--state SHA] [--at DATE] [--proposer WHO] [--interventions JSON]
//   rsc_judge --energy REV        the energy of one state (L, K, S, E) as JSON, kept by its commit like a verdict's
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
//   no regress  no law stops holding on a space whose headers the change reached (`rsc_laws changed`, then `hold`)
//   generated   the checks CI runs on what is generated from the tree: roadmap, docs, capabilities, consumers
//
// A branch that passes them all is accepted, and then measured: L (the law code's -O0 IR in bits, rsc_energy), K (the
// facts the spaces hold, rsc_laws held) and S (the entropy of the routes, rsc_find --all --energy) on the merge base and
// on the branch, and the move between them -- dE, dS and the temperature t* at which it lowers F = E - t S
// (rsc/core/judge.hpp `Move`). The energy orders accepted branches; it never refuses one. A state's energy is kept by
// its commit in ~/tmp/judge/energy, so a base is measured once.
//
// The branch is judged in a work tree of its own, ~/tmp/judge/tree, with a build directory that stays between verdicts;
// nothing in the checkout this runs from is touched. The verdict is JSON on stdout (and in --out); with --ledger it is
// also one row of the game's ledger. Run inside `nix develop` from the repository root.
#include <rsc/core/judge.hpp>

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

const fs::path HOME = std::getenv("HOME") ? std::getenv("HOME") : ".";
const fs::path JUDGE = HOME / "tmp" / "judge", TREE = JUDGE / "tree", BUILD = JUDGE / "build", CACHE = JUDGE / "energy";
const std::string CPUS = "4-11";   // the E-cores: a verdict is long analysis, not a measured benchmark
const std::string JOBS = "4";

std::string q(const fs::path& p) { return "'" + p.string() + "'"; }

struct Ran { int code; std::string out; };

// A shell command in a directory, its output and error together.
Ran run(const std::string& cmd, const fs::path& cwd) {
    std::FILE* p = popen(("cd " + q(cwd) + " && " + cmd + " 2>&1").c_str(), "r");
    if (!p) throw std::runtime_error("cannot run: " + cmd);
    std::string out;
    char buf[8192];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    const int status = pclose(p);
    return {WIFEXITED(status) ? WEXITSTATUS(status) : 128, out};
}

fs::path root;   // the checkout this runs from

std::string git(const std::string& args, const fs::path& cwd = root) {
    auto r = run("git " + args, cwd);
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

std::string compact(const json::Value& v) { return v.is_string() ? v.string() : json::dump(v, -1); }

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
                     "-DSPATIUM_BUILD_VIEWER=OFF -DSPATIUM_BUILD_EXAMPLES=OFF", TREE);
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
    if (!clang || !*clang) throw std::runtime_error("L needs clang's IR: set RSC_IR_CXX to a clang++");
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
    auto b = run("taskset -c " + CPUS + " ninja -C " + q(BUILD) + " -j " + JOBS + " rsc_laws rsc_find rsc_energy", TREE);
    if (b.code) throw std::runtime_error("the energy's tools do not build at " + sha + ": " + tail(b.out, 1500));
    Energy e;
    auto k = run("taskset -c " + CPUS + " " + q(BUILD / "rsc" / "rsc_laws") + " held 7", TREE);
    if (k.code) throw std::runtime_error("rsc_laws held: " + tail(k.out, 800));
    e.K = std::size_t(field(k.out, "held", "rsc_laws held"));
    const fs::path ll = CACHE / (sha + ".ll");
    auto c = run(ir_command(ll), TREE);
    if (c.code) throw std::runtime_error("the law code's IR: " + tail(c.out, 1500));
    auto l = run(q(BUILD / "rsc" / "rsc_energy") + " length include/spatium/ " + q(ll), TREE);
    fs::remove(ll);
    if (l.code) throw std::runtime_error("rsc_energy length: " + tail(l.out, 800));
    e.L = field(l.out, "bits", "rsc_energy length");
    if (field(l.out, "functions", "rsc_energy length") == 0) throw std::runtime_error("the law code's IR has no function of the library");
    auto s = run("taskset -c " + CPUS + " " + q(BUILD / "rsc" / "rsc_find") + " --all --energy", TREE);
    if (s.code) throw std::runtime_error("rsc_find --energy: " + tail(s.out, 800));
    e.S = field(s.out, "S", "rsc_find --energy");
    std::ofstream(cached) << json::dump(rsc::judge::energy_json(e), 1) << "\n";
    return e;
}

// ── the verdict ────────────────────────────────────────────────────────────

struct Step { std::string name; bool ok; json::Value seen; double seconds; };

json::Value judge(const std::string& branch, const std::string& base, const json::Value& task, bool with_energy) {
    std::vector<Step> steps;
    using clock = std::chrono::steady_clock;
    auto t = clock::now();
    const auto step = [&](const std::string& name, bool ok, json::Value seen) {
        steps.push_back({name, ok, std::move(seen), std::chrono::duration<double>(clock::now() - t).count()});
        t = clock::now();
        return ok;
    };
    const auto verdict = [&] {
        json::Array a;
        for (auto& s : steps)
            a.push_back({json::Object{{"step", str(s.name)}, {"ok", {s.ok}}, {"seen", s.seen},
                                      {"seconds", num(std::round(s.seconds * 10) / 10)}}});
        return json::Value{std::move(a)};
    };
    const std::string kind = task.get("kind")->string(), space = task.get("space")->string(), claim = task.get("claim")->string();

    const std::string merge_base = trim(git("merge-base " + base + " " + branch));
    const auto size = rsc::judge::size_of(git("diff --numstat " + merge_base + " " + branch));
    step("size", true, {json::Object{{"files", num(double(size.files))}, {"added", num(double(size.added))},
                                     {"removed", num(double(size.removed))}, {"touched", num(double(size.touched()))},
                                     {"S", num(std::round(size.S() * 1e4) / 1e4)}}});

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
    if (!step("no weaker", !w.weaker(), {std::move(seen)})) return verdict();

    prepare(branch);
    const std::string laws_tool = q(BUILD / "rsc" / "rsc_laws");
    auto b = run("taskset -c " + CPUS + " ninja -C " + q(BUILD) + " -j " + JOBS + " spatium_tests docs_check rsc_laws", TREE);
    if (!step("builds", b.code == 0, str(b.code ? tail(b.out, 1500) : "spatium_tests, docs_check, rsc_laws"))) return verdict();

    auto r = run("taskset -c " + CPUS + " " + q(BUILD / "tests" / "spatium_tests") + " '~[connectivity]'", TREE);
    std::string last;
    std::istringstream lines(r.out);
    for (std::string l; std::getline(lines, l);)
        if (l.find("passed") != std::string::npos || l.find("failed") != std::string::npos) last = l;
    if (!step("tests", r.code == 0, str(r.code ? tail(r.out, 2500) : last))) return verdict();

    // Both law checks compare with the base's snapshot: a branch that does a task also takes its gain by discovering
    // again, and against its own snapshot the gain would be no change at all.
    const fs::path snapshot = TREE / "rsc" / "spatium" / "laws.json";
    std::ofstream(snapshot) << git("show " + merge_base + ":rsc/spatium/laws.json");
    const std::string hold = "taskset -c " + CPUS + " " + laws_tool + " hold " + q(snapshot);
    if (kind == "breaks a law of its neighbours") {
        auto c = run(hold + " " + q(space), TREE);
        const auto done = rsc::judge::task_done(space, claim, rsc::judge::law_changes(c.out));
        if (!step("the task", done.ok, str(done.why))) return verdict();
    } else if (kind == "missing operation") {
        auto c = run(laws_tool + " missing", TREE);
        const bool still = c.out.find(space + "\t" + claim + "\n") != std::string::npos;
        if (!step("the task", c.code == 0 && !still,
                  str(c.code ? tail(c.out, 400) : still ? space + " still lacks " + claim : space + " has " + claim)))
            return verdict();
    }

    auto ch = run(laws_tool + " changed " + q(TREE) + " " + merge_base, TREE);
    if (ch.code) {
        step("no regress", false, str(tail(ch.out, 800)));
        return verdict();
    }
    std::string reached;
    std::istringstream names(ch.out);
    for (std::string s; std::getline(names, s);) reached += " " + q(s);
    std::vector<std::string> lost;
    std::string first_line = "no space's headers changed";
    if (!reached.empty()) {
        auto c = run(hold + reached, TREE);
        lost = rsc::judge::regressions(rsc::judge::law_changes(c.out), kind == "breaks a law of its neighbours" ? space : "");
        first_line = c.out.substr(0, c.out.find('\n'));
    }
    json::Array lost_json;
    for (const auto& l : lost) lost_json.push_back(str(l));
    if (!step("no regress", lost.empty(), lost.empty() ? str(first_line) : json::Value{std::move(lost_json)})) return verdict();
    git("checkout -- rsc/spatium/laws.json", TREE);   // the branch's own snapshot back

    std::vector<std::string> failed;
    for (const std::string& cmd : std::vector<std::string>{"python3 scripts/gen_roadmap.py --check", q(BUILD / "tests" / "docs_check") + " " + q(TREE),
                                                           "python3 scripts/gen_capabilities.py --check", "python3 scripts/gen_consumers.py --check"}) {
        auto c = run(cmd, TREE);
        if (c.code) failed.push_back(cmd.substr(0, cmd.find(' ', 8)) + ": " + tail(trim(c.out), 400));
    }
    json::Array f;
    for (const auto& x : failed) f.push_back(str(x));
    if (!step("generated", failed.empty(), failed.empty() ? str("roadmap, docs, capabilities, consumers") : json::Value{std::move(f)}))
        return verdict();

    if (with_energy) {
        try {
            const Energy after = energy_of(branch), before = energy_of(merge_base);
            step("energy", true, {json::Object{{"before", rsc::judge::energy_json(before)}, {"after", rsc::judge::energy_json(after)},
                                               {"move", rsc::judge::move_json(rsc::judge::move_of(before, after))}}});
        } catch (const std::exception& e) {
            step("energy", true, str(std::string("not measured: ") + e.what()));   // orders, never refuses
        }
    }
    return verdict();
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
        std::fprintf(stderr, "usage: rsc_judge BRANCH --task N [--base main] [--out FILE] [--ledger FILE] [--no-energy]\n");
        return 2;
    }
    const std::string branch = pos[0], base = get("base", "main");
    const auto tasks = parse_or_throw(git("show " + base + ":rsc/spatium/tasks.json"), "tasks.json");
    const json::Value task = tasks.array().at(std::stoul(opt["task"]));
    const json::Value steps = judge(branch, base, task, with_energy);
    bool accept = true, reached = false;
    std::string reason = "every step passed";
    for (const auto& s : steps.array()) {
        reached = reached || s.get("step")->string() == "generated";
        if (accept && !std::get<bool>(s.get("ok")->v)) accept = false, reason = s.get("step")->string() + ": " + compact(*s.get("seen"));
    }
    accept = accept && reached;
    if (accept) reason = "every step passed";
    else if (reason == "every step passed") reason = "stopped";
    const json::Value verdict{json::Object{{"branch", str(branch)}, {"base", str(base)}, {"task", task}, {"accept", {accept}},
                                           {"reason", str(reason)}, {"steps", steps}}};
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
