---
date: 2026-12-11
title: The laws held by ctest
files:
  - rsc/core/law_engine.hpp
  - rsc/spatium/rsc_laws.cpp
  - rsc/spatium/categorical_laws.cpp
  - rsc/spatium/categorical-laws.json
  - rsc/CMakeLists.txt
  - tests/test_law_record.cpp
open:
  - discover, the report and the tasks are still Python (rsc_laws.py), as is `--changed`, which maps a revision to the spaces its headers reach
  - the derived sphere's column is most of the cost (42 s of 77 s of the whole ctest in Release)
---
The laws of the spaces were checked only by `rsc_laws.py check` in CI, which compiled `rsc_laws.cpp` with g++ and compared its output with `laws.json` in Python; no local build ran it, so the laws were held by nothing on a branch that did not reach CI. The comparison is now C++: `law_engine.hpp` reads a recorded set of laws (`read_record`, through the JSON reader of `graph.hpp`), evaluates each again on the world's spaces and lists where one starts or stops holding or being defined (`changes`, the rules the Python had: a law of every space that a space cannot ask is no change), and `hold` prints and fails on them. `rsc_laws hold laws.json [space ...]` and `categorical_laws hold categorical-laws.json` are built with the library, and ctest runs one test a space of the matrix (`rsc_laws_<space>`, read from `laws.json`'s spaces at configure time) and one for the distributions, all labelled `rsc`. Measured on the record as it is: 637 laws on 25 spaces, no change, 62 s on one core against the Python's 60 s with its compile; a planted bit (a law marked failing on S2 where it holds) is reported as the one change and fails. `rsc_laws.py check` is now the build, a call of `hold` and `--changed`; the judge reads the same lines. `tests/test_law_record.cpp` holds the comparison's rules on spaces set by hand, the cases `test_rsc_laws.py` held in Python. `categorical-laws.json` is the size-7 discovery of the distributions' forms, 2833 laws.
