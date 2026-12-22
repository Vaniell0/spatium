// SPDX-License-Identifier: BUSL-1.1
// What a judge of a change decides from text alone, and what it measures: whether the tests got weaker, what a law
// check reports, whether a task is done, and where the change moves the project's free energy F = E - t S
// (rsc/README.md, "What drives it"). The checks are hard bits: a change that fails one is refused. The energy never
// refuses; it orders the changes the checks accept, by what each does to E and to S. Knows nothing of any library:
// the project runs its own build, tests and law check and hands their output here.
#pragma once

#include "graph.hpp"   // its JSON reader and writer

#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace rsc::judge {

// The size of a change, from `git diff --numstat`: files touched, lines added and removed, and S = touched / (net growth
// + 1) with the lines touched (added + removed) -- the change that touches more and grows less is preferred. A binary
// file counts as touched with no lines.
struct Size {
    std::size_t files = 0, added = 0, removed = 0;
    std::size_t touched() const { return added + removed; }
    std::size_t growth() const { return added > removed ? added - removed : 0; }
    double S() const { return double(touched()) / double(growth() + 1); }
};

inline Size size_of(const std::string& numstat) {
    Size s;
    std::istringstream in(numstat);
    for (std::string line; std::getline(in, line);) {
        if (line.empty()) continue;
        ++s.files;
        const auto t1 = line.find('\t'), t2 = line.find('\t', t1 + 1);
        if (line.compare(0, t1, "-") == 0) continue;
        s.added += std::stoul(line.substr(0, t1));
        s.removed += std::stoul(line.substr(t1 + 1, t2 - t1 - 1));
    }
    return s;
}

// TEST_CASEs and assertions in a set of test sources, and the cases' names.
struct Strength { std::size_t test_cases = 0, assertions = 0; };

inline Strength strength(const std::vector<std::string>& sources) {
    static const std::regex cases(R"(\bTEST_CASE\s*\()");
    static const std::regex asserts(R"(\b(CHECK|REQUIRE|CHECK_THAT|REQUIRE_THAT|CHECK_FALSE|REQUIRE_FALSE|CHECK_NOTHROW|)"
                                    R"(REQUIRE_NOTHROW|CHECK_THROWS\w*|REQUIRE_THROWS\w*|STATIC_REQUIRE|STATIC_CHECK)\s*\()");
    Strength s;
    for (const auto& src : sources) {
        s.test_cases += std::size_t(std::distance(std::sregex_iterator(src.begin(), src.end(), cases), std::sregex_iterator()));
        s.assertions += std::size_t(std::distance(std::sregex_iterator(src.begin(), src.end(), asserts), std::sregex_iterator()));
    }
    return s;
}

inline std::set<std::string> case_names(const std::vector<std::string>& sources) {
    static const std::regex name(R"re(\bTEST_CASE\s*\(\s*"((?:[^"\\]|\\.)*)")re");
    std::set<std::string> out;
    for (const auto& src : sources)
        for (auto it = std::sregex_iterator(src.begin(), src.end(), name); it != std::sregex_iterator(); ++it) out.insert((*it)[1]);
    return out;
}

// What makes the tests weaker: a test case of the base gone, by name, or fewer cases or assertions. A count alone can be
// kept by removing a test and adding an empty one; a name cannot.
struct Weaker {
    std::vector<std::string> gone, fewer;
    Strength before, after;
    bool weaker() const { return !gone.empty() || !fewer.empty(); }
};

inline Weaker weaker(const std::vector<std::string>& before, const std::vector<std::string>& after) {
    Weaker w{{}, {}, strength(before), strength(after)};
    const auto b = case_names(before), a = case_names(after);
    for (const auto& n : b)
        if (!a.contains(n)) w.gone.push_back(n);
    if (w.after.test_cases < w.before.test_cases) w.fewer.push_back("test_cases");
    if (w.after.assertions < w.before.assertions) w.fewer.push_back("assertions");
    return w;
}

// The lines of a law check (law_engine `hold`): a change of where a law holds or is defined, on one space.
struct LawChange {
    std::string space, law, what;
    bool operator==(const LawChange&) const = default;
};

inline std::vector<LawChange> law_changes(const std::string& output) {
    static const std::regex line(R"(\s+(\S+): (.+) (held, now fails|failed, now holds|is now defined|is no longer defined|holds on fewer tuples))");
    std::vector<LawChange> out;
    std::istringstream in(output);
    for (std::string l; std::getline(in, l);) {
        std::smatch m;
        if (std::regex_match(l, m, line)) out.push_back({m[1], m[2], m[3]});
    }
    return out;
}

// A task a law gives: its law now holds on its space, and no law there stops holding.
struct Done { bool ok; std::string why; };

inline Done task_done(const std::string& space, const std::string& claim, const std::vector<LawChange>& changes) {
    std::size_t gained = 0;
    bool claimed = false;
    for (const auto& c : changes) {
        if (c.space != space) continue;
        if (c.what == "held, now fails" || c.what == "holds on fewer tuples")
            return {false, (c.what == "held, now fails" ? "a law stops holding on the task's space: " : "a law on the task's space holds on fewer tuples: ") + c.law + " " + c.what};
        if (c.what == "failed, now holds") ++gained, claimed = claimed || c.law == claim;
    }
    if (claimed) return {true, claim + " now holds on " + space + ", with " + std::to_string(gained - 1) + " more"};
    return {false, claim + " still does not hold on " + space};
}

// Whether a law check (law_engine `hold`) answered: empty when it did, else why its silence is no verdict. It exits 0
// with no change and 1 with changes, its first line "N laws checked on M spaces (...): K changes" and K lines after it;
// a timeout, a crash, another exit or a first line that does not say so is "could not ask", never "nothing changed".
inline std::string hold_answered(int code, bool timed_out, const std::string& out) {
    if (timed_out) return "the law check timed out";
    if (code != 0 && code != 1) return "the law check exited " + std::to_string(code) + ": " + out.substr(0, 400);
    static const std::regex first(R"(^\d+ laws checked on [1-9]\d* spaces \(.*\): (\d+) changes)");
    std::smatch m;
    const std::string line = out.substr(0, out.find('\n'));
    if (!std::regex_search(line, m, first)) return "the law check said no verdict: " + line.substr(0, 200);
    const std::size_t k = std::stoul(m[1]);
    const std::size_t read = law_changes(out).size();
    if ((k == 0) != (code == 0) || read != k)
        return "the law check: exit " + std::to_string(code) + " with " + std::to_string(k) + " changes announced, " +
               std::to_string(read) + " read";
    return {};
}

inline std::vector<std::string> regressions(const std::vector<LawChange>& changes, const std::string& except_space = "") {
    std::vector<std::string> out;
    for (const auto& c : changes)
        if ((c.what == "held, now fails" || c.what == "is no longer defined" || c.what == "holds on fewer tuples") &&
            c.space != except_space)
            out.push_back(c.space + ": " + c.law + " " + c.what);
    return out;
}

// The free energy of one state: L the description in bits, K the facts it holds, S the entropy of its routes in bits.
struct Energy {
    double L = 0;
    std::size_t K = 0;
    double S = 0;
    double E() const { return K ? L / double(K) : std::numeric_limits<double>::infinity(); }
};

// What a move does to F = E - t S, at every temperature t >= 0 at once. With dS > 0 the move lowers F where t > t* =
// dE / dS (a description paid for variety: taken hot, refused cold), and at every t if dE < 0 too (t* < 0: shorter and
// richer); with dS < 0 where t < t* (variety given up for a shorter description: taken cold), and at none if dE > 0
// too (t* < 0: longer and poorer); with dS = 0 at every t if dE < 0 and at none if dE > 0. So the verdict needs no t:
// t is the schedule's, and t* says at which phase of it the move belongs.
struct Move {
    double dE = 0, dS = 0;
    double tau_star() const { return dS != 0 ? dE / dS : std::numeric_limits<double>::quiet_NaN(); }
    // whether the move lowers F at temperature t (ties lower nothing and are not taken)
    bool lowers_at(double t) const { return dE - t * dS < 0; }
    std::string when() const {
        if (dS > 0) return dE < 0 ? "every t" : "t > t*";
        if (dS < 0) return dE > 0 ? "no t" : "t < t*";
        return dE < 0 ? "every t" : dE > 0 ? "no t" : "neutral";
    }
};

inline Move move_of(const Energy& before, const Energy& after) { return {after.E() - before.E(), after.S - before.S}; }

inline json::Value energy_json(const Energy& e) {
    return {json::Object{{"L_bits", {e.L}}, {"K", {double(e.K)}}, {"S_bits", {e.S}}, {"E", {e.E()}}}};
}

inline json::Value move_json(const Move& m) {
    const double t = m.tau_star();
    return {json::Object{{"dE", {m.dE}}, {"dS", {m.dS}}, {"tau_star", std::isnan(t) ? json::Value{} : json::Value{t}},
                         {"lowers_F_at", {m.when()}}}};
}

inline const json::Value* step_of(const json::Value& verdict, const std::string& name) {
    for (const auto& s : verdict.get("steps")->array())
        if (s.get("step")->string() == name) return &s;
    return nullptr;
}

// ── the loop: its steps as data ──────────────────────────────────────────────
// A step is a name, whether it can refuse a move, and what it does; the loop runs them in the order they were given,
// stops at the first mandatory step that fails, and reports every step it ran with its seconds. A report-only step
// (size, energy) never refuses and never stops the loop. The order is the project's -- cheap refusals first, the laws
// only on what a change reaches, the energy only on a move that passed -- and so are the bodies: the loop knows nothing
// of a build, a suite or a library.
struct Result {
    bool ok = true;
    json::Value seen;
};

struct Step {
    std::string name;
    bool mandatory = true;
    std::function<Result()> body;
};

struct Ran {
    std::string name;
    bool ok = true, mandatory = true;
    json::Value seen;
    double seconds = 0;
};

struct Loop {
    std::vector<Ran> ran;
    bool stopped = false;   // a mandatory step failed: the steps after it did not run

    // Every mandatory step ran and passed.
    bool accept() const {
        if (stopped) return false;
        for (const auto& r : ran)
            if (r.mandatory && !r.ok) return false;
        return true;
    }
    // The first step that refused, with what it saw; "every step passed" otherwise.
    std::string reason() const {
        for (const auto& r : ran)
            if (r.mandatory && !r.ok) return r.name + ": " + (r.seen.is_string() ? r.seen.string() : json::dump(r.seen, -1));
        return stopped ? "stopped" : "every step passed";
    }
    double seconds() const {
        double s = 0;
        for (const auto& r : ran) s += r.seconds;
        return s;
    }
    json::Value steps() const {
        json::Array a;
        for (const auto& r : ran)
            a.push_back({json::Object{{"step", {r.name}}, {"ok", {r.ok}}, {"mandatory", {r.mandatory}}, {"seen", r.seen},
                                      {"seconds", {std::round(r.seconds * 10) / 10}}}});
        return {std::move(a)};
    }
};

inline Loop run_steps(const std::vector<Step>& steps) {
    using clock = std::chrono::steady_clock;
    Loop loop;
    for (const auto& s : steps) {
        const auto t = clock::now();
        Result r;
        try {
            r = s.body();
        } catch (const std::exception& e) {
            r = {false, {std::string("threw: ") + e.what()}};
        }
        loop.ran.push_back({s.name, r.ok, s.mandatory, std::move(r.seen),
                            std::chrono::duration<double>(clock::now() - t).count()});
        if (s.mandatory && !r.ok) {
            loop.stopped = true;
            break;
        }
    }
    return loop;
}

// One row of the game's ledger from a verdict: what was judged, on what, by whom, what it said, what it cost.
inline json::Value ledger_row(const json::Value& verdict, const std::string& project, const std::string& state,
                              const std::string& proposer,
                       const json::Value& interventions, const std::string& at) {
    const auto seen = [&](const char* name) -> json::Value {
        const json::Value* s = step_of(verdict, name);
        return s ? *s->get("seen") : json::Value{};
    };
    const json::Value& task = *verdict.get("task");
    const json::Value* check = task.get("check");
    const std::string origin = check ? check->string().substr(0, check->string().find(' ')) : "";
    json::Object move{{"branch", *verdict.get("branch")}};
    if (const auto size = seen("size"); size.is_object())
        for (const auto& [k, v] : size.object()) move.emplace_back(k, v);
    json::Object steps;
    double seconds = 0;
    for (const auto& s : verdict.get("steps")->array()) {
        steps.emplace_back(s.get("step")->string(), *s.get("ok"));
        seconds += s.get("seconds")->number();
    }
    const auto weak = seen("no weaker");
    json::Object row{{"at", at.empty() ? json::Value{} : json::Value{at}}, {"project", {project}},
                     {"state", {state}}, {"base", *verdict.get("base")},
                     {"task", {json::Object{{"kind", *task.get("kind")}, {"space", *task.get("space")}, {"claim", *task.get("claim")},
                                            {"origin", {origin}}}}},
                     {"move", {std::move(move)}}, {"proposer", {proposer}}, {"accept", *verdict.get("accept")},
                     {"reason", *verdict.get("reason")}, {"steps", {std::move(steps)}},
                     {"tests", {json::Object{{"before", weak.get("before") ? *weak.get("before") : json::Value{}},
                                             {"after", weak.get("after") ? *weak.get("after") : json::Value{}}}}},
                     {"laws", seen("no regress")}, {"task_seen", seen("the task")},
                     {"judge_seconds", {std::round(seconds * 10) / 10}}, {"interventions", interventions}};
    if (const auto e = seen("energy"); e.is_object()) row.emplace_back("energy", e);
    return {std::move(row)};
}

}  // namespace rsc::judge
