// The parts of the judge that need no tree and no compiler (rsc/core/judge.hpp): the size of a change, whether the
// tests got weaker, what a law check reports, a task done, where a move puts the free energy, a row of the ledger.

#include <rsc/core/judge.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace judge = rsc::judge;

const std::string check_output = R"(834 laws checked on 2 spaces (H2, S2xH2): 3 changes
  H2: d(p,p) = d(exp(p,w),exp(p,w)) failed, now holds
  H2: 0 = d(q,q) failed, now holds
  S2xH2: d(p,q) = d(q,p) held, now fails
)";

const std::string claim = "d(p,p) = d(exp(p,w),exp(p,w))";

}  // namespace

TEST_CASE("rsc_judge: S is the lines touched over the net growth", "[rsc][judge]") {
    const auto s = judge::size_of("10\t2\ta.hpp\n0\t5\tb.cpp\n-\t-\tc.png\n");
    CHECK(s.files == 3);
    CHECK(s.added == 10);
    CHECK(s.removed == 7);
    CHECK(s.touched() == 17);
    CHECK(s.S() == 17.0 / 4);
    // the case it must fail: a change that shrinks divides by one, so it is never worse than one that grows
    CHECK(judge::size_of("1\t9\ta.hpp").S() == 10);
}

TEST_CASE("rsc_judge: cases and assertions are counted, a word that contains CHECK is not one", "[rsc][judge]") {
    const auto s = judge::strength({R"(TEST_CASE("a") { CHECK(x); REQUIRE_THAT(y, z); CHECK_FALSE(w); }
TEST_CASE("b") { STATIC_REQUIRE(t); })"});
    CHECK(s.test_cases == 2);
    CHECK(s.assertions == 4);
    CHECK(judge::strength({"bool checked(int); recheck(1);"}).assertions == 0);
}

TEST_CASE("rsc_judge: tests are weaker by a name gone or a count fallen", "[rsc][judge]") {
    const std::vector<std::string> base = {R"(TEST_CASE("one") { CHECK(a); CHECK(b); })", R"(TEST_CASE("two", "[t]") { REQUIRE(c); })"};
    auto more = base;
    more.push_back(R"(TEST_CASE("three") { CHECK(d); })");
    CHECK_FALSE(judge::weaker(base, more).weaker());
    // a test swapped for an empty one keeps the counts and is caught by its name
    const auto swapped = judge::weaker(base, {base[0], R"(TEST_CASE("an empty one") { CHECK(true); })"});
    CHECK(swapped.gone == std::vector<std::string>{"two"});
    CHECK(swapped.fewer.empty());
    // an assertion dropped is caught by the count
    const auto dropped = judge::weaker(base, {R"(TEST_CASE("one") { CHECK(a); })", base[1]});
    CHECK(dropped.gone.empty());
    CHECK(dropped.fewer == std::vector<std::string>{"assertions"});
}

TEST_CASE("rsc_judge: a law check is read line by line, a task is done when its law now holds", "[rsc][judge]") {
    const auto ch = judge::law_changes(check_output);
    REQUIRE(ch.size() == 3);
    CHECK(ch[0] == judge::LawChange{"H2", claim, "failed, now holds"});
    CHECK(ch[2] == judge::LawChange{"S2xH2", "d(p,q) = d(q,p)", "held, now fails"});
    CHECK(judge::task_done("H2", claim, ch).ok);
    CHECK_FALSE(judge::task_done("H2", claim, {{"H2", "0 = d(q,q)", "failed, now holds"}}).ok);
    // a law lost on the task's space undoes the task
    auto lost = ch;
    lost.push_back({"H2", "q = exp(p,log(p,q))", "held, now fails"});
    const auto d = judge::task_done("H2", claim, lost);
    CHECK_FALSE(d.ok);
    CHECK(d.why.find("stops holding") != std::string::npos);
    CHECK(judge::regressions(ch) == std::vector<std::string>{"S2xH2: d(p,q) = d(q,p) held, now fails"});
    CHECK(judge::regressions(ch, "S2xH2").empty());
}

TEST_CASE("rsc_judge: a move lowers F above, below or at every temperature by the sign of dS", "[rsc][judge][energy]") {
    // a specialisation: more description, more variety -- taken hot
    const judge::Move hot = judge::move_of({1000, 100, 50}, {1100, 100, 60});   // dE = 1, dS = 10
    CHECK(std::abs(hot.tau_star() - 0.1) < 1e-12);
    CHECK(hot.lowers_at(0.2));
    CHECK_FALSE(hot.lowers_at(0.05));
    CHECK(hot.when() == "t > t*");
    // a concept that replaces ten: a shorter description at some variety -- taken cold
    const judge::Move cold{-2, -4};
    CHECK(cold.tau_star() == 0.5);
    CHECK(cold.lowers_at(0.1));
    CHECK_FALSE(cold.lowers_at(1));
    CHECK(cold.when() == "t < t*");
    // the exact hyperbolic distance: S the same, E a little up -- at no temperature (taken on its task, not on F)
    const judge::Move fix = judge::move_of({65265.3, 335042, 487.26419}, {66079.4, 338410, 487.26419});
    CHECK(std::isnan(fix.tau_star()));
    CHECK(fix.when() == "no t");
    // shorter and richer lowers F at every t; longer and poorer at none, whatever the sign of t* says
    CHECK(judge::Move{-1, 2}.when() == "every t");
    CHECK(judge::Move{-1, 2}.lowers_at(0));
    CHECK(judge::Move{1, -2}.when() == "no t");
    CHECK_FALSE(judge::Move{1, -2}.lowers_at(100));
    // the case it must fail: a move that changes nothing lowers F nowhere
    CHECK_FALSE(judge::Move{}.lowers_at(1));
    CHECK(judge::Move{}.when() == "neutral");
}

TEST_CASE("rsc_judge: a verdict is a row of the ledger, refused or accepted", "[rsc][judge]") {
    const auto verdict = rsc::json::parse(R"j({"branch": "task/h2-1", "base": "main", "accept": true, "reason": "every step passed",
      "task": {"kind": "breaks a law of its neighbours", "space": "H2", "claim": "d(p,p) = d(exp(p,w),exp(p,w))",
               "check": "rsc_laws hold rsc/spatium/laws.json H2"},
      "steps": [{"step": "size", "ok": true, "seen": {"files": 6, "added": 10, "removed": 30, "touched": 40, "S": 40}, "seconds": 0},
                {"step": "no weaker", "ok": true, "seen": {"before": {"test_cases": 2}, "after": {"test_cases": 3}}, "seconds": 1.5},
                {"step": "builds", "ok": true, "seen": "spatium_tests", "seconds": 700}]})j");
    REQUIRE(verdict);
    const auto row = judge::ledger_row(*verdict, "spatium", "abc", "a rule", *rsc::json::parse(R"([{"kind": "merge"}])"), "2026-11-13");
    CHECK(rsc::json::dump(*row.get("move"), -1) == R"({"branch": "task/h2-1", "files": 6, "added": 10, "removed": 30, "touched": 40, "S": 40})");
    CHECK(row.get("task")->get("origin")->string() == "rsc_laws");
    CHECK(rsc::json::dump(*row.get("steps"), -1) == R"({"size": true, "no weaker": true, "builds": true})");
    CHECK(row.get("judge_seconds")->number() == 701.5);
    CHECK(row.get("energy") == nullptr);
    // a ledger is JSON lines as json.dumps wrote them: the one written before reads back to itself
    std::ifstream in(std::string(SPATIUM_SOURCE_DIR) + "/rsc/spatium/ledger.jsonl");
    std::string line;
    REQUIRE(std::getline(in, line));
    CHECK(rsc::json::dump(*rsc::json::parse(line), -1) == line);
}

TEST_CASE("judge: a law check that did not answer is no pass", "[rsc][judge]") {
    namespace jd = rsc::judge;
    const std::string none = "966 laws checked on 1 spaces (E1): 0 changes\n";
    const std::string one = "966 laws checked on 2 spaces (E1, S2): 1 changes\n  S2: a = b held, now fails\n";
    CHECK(jd::hold_answered(0, false, none).empty());
    CHECK(jd::hold_answered(1, false, one).empty());
    // the silences that used to read as "no change"
    CHECK_FALSE(jd::hold_answered(0, true, none).empty());                                       // timed out
    CHECK_FALSE(jd::hold_answered(2, false, "rsc_laws check: a space named is not one of the matrix's\n").empty());
    CHECK_FALSE(jd::hold_answered(134, false, "").empty());                                      // aborted
    CHECK_FALSE(jd::hold_answered(0, false, "").empty());                                        // said nothing
    CHECK_FALSE(jd::hold_answered(1, false, "966 laws checked on 1 spaces (E1): 2 changes\n  E1: a = b held, now fails\n").empty());
    CHECK_FALSE(jd::hold_answered(0, false, "966 laws checked on 0 spaces (): 0 changes\n").empty());   // asked of none
}
