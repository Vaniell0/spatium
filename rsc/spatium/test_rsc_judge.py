#!/usr/bin/env python3
"""The parts of the judge that need no tree and no compiler: size, strength, what a check reports, a task done.

    python3 rsc/spatium/test_rsc_judge.py
"""
import pathlib
import sys
import unittest

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE))
import rsc_judge as rj  # noqa: E402

TASK = {"kind": "breaks a law of its neighbours", "space": "H2", "claim": "d(p,p) = d(exp(p,w),exp(p,w))"}

CHECK = """834 laws checked on 2 spaces (H2, S2xH2): 3 changes
  H2: d(p,p) = d(exp(p,w),exp(p,w)) failed, now holds
  H2: 0 = d(q,q) failed, now holds
  S2xH2: d(p,q) = d(q,p) held, now fails
A law that now fails is a regression; one that now holds is a gain -- run `rsc_laws.py discover` to take it.
"""


class Ledger(unittest.TestCase):
    VERDICT = {"branch": "task/h2-1", "base": "main", "accept": True, "reason": "every step passed",
               "task": TASK | {"check": "python3 rsc/spatium/rsc_laws.py check H2"},
               "steps": [{"step": "size", "ok": True, "seen": {"touched": 6, "added": 10, "removed": 30, "S": 6.0}, "seconds": 0.0},
                         {"step": "no weaker", "ok": True, "seen": {"before": {"test_cases": 2}, "after": {"test_cases": 3}}, "seconds": 1.5},
                         {"step": "builds", "ok": True, "seen": "spatium_tests", "seconds": 700.0}]}

    def test_a_row_says_what_was_judged_by_whom_and_what_it_cost(self):
        r = rj.ledger_row(self.VERDICT, "abc", "a rule", [{"kind": "merge"}], "2026-11-13")
        self.assertEqual(r["move"], {"branch": "task/h2-1", "touched": 6, "added": 10, "removed": 30, "S": 6.0})
        self.assertEqual(r["task"]["origin"], "python3 rsc/spatium/rsc_laws.py")
        self.assertEqual(r["steps"], {"size": True, "no weaker": True, "builds": True})
        self.assertEqual(r["judge_seconds"], 701.5)
        self.assertEqual(r["interventions"], [{"kind": "merge"}])

    def test_a_refused_verdict_is_a_row_too(self):
        v = self.VERDICT | {"accept": False, "reason": "builds: error"}
        v["steps"] = self.VERDICT["steps"][:2] + [{"step": "builds", "ok": False, "seen": "error", "seconds": 3.0}]
        r = rj.ledger_row(v, "abc", "a rule", [], None)
        self.assertFalse(r["accept"])
        self.assertFalse(r["steps"]["builds"])


class Size(unittest.TestCase):
    def test_s_is_touched_over_net_growth(self):
        self.assertEqual(rj.size_of("10\t2\ta.hpp\n0\t5\tb.cpp\n-\t-\tc.png"),
                         {"touched": 3, "added": 10, "removed": 7, "S": round(3 / 4, 4)})

    def test_a_change_that_shrinks_divides_by_one(self):
        self.assertEqual(rj.size_of("1\t9\ta.hpp")["S"], 1.0)


class Strength(unittest.TestCase):
    def test_cases_and_assertions_are_counted(self):
        src = 'TEST_CASE("a") { CHECK(x); REQUIRE_THAT(y, z); CHECK_FALSE(w); }\nTEST_CASE("b") { STATIC_REQUIRE(t); }'
        self.assertEqual(rj.strength([src]), {"test_cases": 2, "assertions": 4})

    def test_a_word_that_only_contains_check_is_not_one(self):
        self.assertEqual(rj.strength(["bool checked(int); recheck(1);"])["assertions"], 0)


class Weaker(unittest.TestCase):
    BASE = ['TEST_CASE("one") { CHECK(a); CHECK(b); }', 'TEST_CASE("two", "[t]") { REQUIRE(c); }']

    def test_a_test_added_is_no_weaker(self):
        gone, fewer, _, _ = rj.weaker(self.BASE, self.BASE + ['TEST_CASE("three") { CHECK(d); }'])
        self.assertEqual((gone, fewer), ([], []))

    def test_a_test_swapped_for_another_is_caught_by_name(self):
        after = [self.BASE[0], 'TEST_CASE("an empty one") { CHECK(true); }']
        gone, fewer, _, _ = rj.weaker(self.BASE, after)
        self.assertEqual(gone, ["two"])
        self.assertEqual(fewer, [])

    def test_an_assertion_dropped_is_caught_by_count(self):
        gone, fewer, _, _ = rj.weaker(self.BASE, ['TEST_CASE("one") { CHECK(a); }', self.BASE[1]])
        self.assertEqual((gone, fewer), ([], ["assertions"]))


class Laws(unittest.TestCase):
    def test_the_check_output_is_read_line_by_line(self):
        self.assertEqual(rj.law_changes(CHECK), [
            ("H2", "d(p,p) = d(exp(p,w),exp(p,w))", "failed, now holds"),
            ("H2", "0 = d(q,q)", "failed, now holds"),
            ("S2xH2", "d(p,q) = d(q,p)", "held, now fails"),
        ])

    def test_the_task_is_done_when_its_law_now_holds(self):
        ok, why = rj.task_done(TASK, rj.law_changes(CHECK))
        self.assertTrue(ok, why)

    def test_the_task_is_not_done_when_its_law_still_fails(self):
        ok, _ = rj.task_done(TASK, [("H2", "0 = d(q,q)", "failed, now holds")])
        self.assertFalse(ok)

    def test_a_law_lost_on_the_task_space_undoes_the_task(self):
        changes = rj.law_changes(CHECK) + [("H2", "q = exp(p,log(p,q))", "held, now fails")]
        ok, why = rj.task_done(TASK, changes)
        self.assertFalse(ok)
        self.assertIn("stops holding", why)

    def test_a_regression_anywhere_is_listed(self):
        self.assertEqual(rj.regressions(rj.law_changes(CHECK)), ["S2xH2: d(p,q) = d(q,p) held, now fails"])


if __name__ == "__main__":
    unittest.main()
