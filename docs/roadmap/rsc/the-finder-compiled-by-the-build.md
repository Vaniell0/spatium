---
date: 2026-12-11
title: The finder compiled by the build
files:
  - rsc/spatium/find.hpp
  - rsc/spatium/rsc_find_emit.cpp
  - rsc/spatium/rsc_find.cpp
  - rsc/spatium/rsc_route.cpp
  - rsc/spatium/find-report.md
  - tests/test_rsc_find.cpp
  - rsc/CMakeLists.txt
resolves: [rsc/the-graph-compiled-by-the-build#1]
---
The finder was three Python files: `rsc_find.py` built `rsc_route` with g++ to list the routes, `emit.py` wrote each route as C++, and the script compiled a translation unit per type (by operation, then by route, where one failed), ran each, and compared the report and the witness pairs in a CI job of its own. It is now `find.hpp`, one header over `rsc/core` with the same rules -- what an edge becomes, the reference, the independence of two routes, the outcomes, the witness files and the report -- and the routes are compiled by the build: `rsc_find_emit` writes them into eight translation units of the build directory whenever `graph.json` changes (a unit is rewritten only when its text changes), and `rsc_find` runs them in process, four units at a time, then writes the report and the pairs or, with `--check`, fails where either would change. The ctest `rsc_find_up_to_date` (label `rsc`) runs it. A route that does not compile now fails the build of `rsc_find` rather than becoming a row of the report, so the report's red-cell row and section are gone; there were none. `rsc_route` keeps its table of one type's routes; its `--all --json` listing had no reader left. The rules `test_rsc_find.py` held are `tests/test_rsc_find.cpp`. Measured: the report and the 53 witness files are what the script wrote, number for number (264 pairs, 1179 routes, 61 witnesses, the one disagreement with its worst input), but for the command named in their headers; the finder builds from cold in 71 s at four jobs and runs in 8 s, where the script took 147 s for both.
