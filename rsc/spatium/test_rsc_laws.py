#!/usr/bin/env python3
"""The part of rsc_laws that needs no compiler: what becomes a task.

    python3 rsc/spatium/test_rsc_laws.py

What a comparison with the snapshot reports is C++ (rsc/core/law_engine.hpp `changes`, held by
tests/test_law_record.cpp); this holds what the report makes a task, on a snapshot small enough to read.
"""
import pathlib
import sys
import unittest

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE))
import rsc_laws as rl  # noqa: E402

SPACES = ["A", "B", "C", "D", "E", "F", "G", "H", "I", "J"]


def law(lhs, rhs, hold, defined, rel="=", size=4):
    return {"lhs": lhs, "rel": rel, "rhs": rhs, "size": size, "hold": hold, "defined": defined}


DATA = {
    "spaces": SPACES, "tuples": 1, "max_size": 4, "terms": 0, "merged": 0, "missing": [],
    "laws": [
        law("d(q,p)", "d(p,q)", "all", "all"),
        law("q", "exp(p,log(p,q))", "1111111110", "1111111111"),   # nine of ten: J is a suspect
        law("u", "log(p,exp(p,u))", "1111100000", "1111111111"),   # half: a class, not a defect
    ],
}


class Tasks(unittest.TestCase):
    def test_a_space_breaking_what_its_neighbours_keep_is_a_task(self):
        tasks = rl.tasks_of(DATA)
        self.assertEqual([(t["space"], t["claim"]) for t in tasks], [("J", "q = exp(p,log(p,q))")])

    def test_a_law_of_half_the_spaces_draws_a_class_and_no_task(self):
        tasks = rl.tasks_of({**DATA, "laws": DATA["laws"][2:]})
        self.assertEqual(tasks, [])

    def test_a_missing_operation_is_a_task(self):
        tasks = rl.tasks_of({**DATA, "laws": [], "missing": [{"space": "B", "operation": "unary minus on a tangent"}]})
        self.assertEqual([(t["kind"], t["space"]) for t in tasks], [("missing operation", "B")])


if __name__ == "__main__":
    unittest.main()
