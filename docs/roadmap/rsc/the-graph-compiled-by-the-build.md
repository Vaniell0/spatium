---
date: 2026-12-11
title: The typed graph compiled by the build
files:
  - rsc/spatium/graph_concepts.cpp
  - rsc/spatium/gen_graph.hpp
  - rsc/spatium/gen_graph_facts.cpp
  - rsc/spatium/gen_graph.cpp
  - rsc/spatium/graph.json
  - rsc/CMakeLists.txt
open:
  - the finder (`rsc_find.py`, `emit.py`) still compiles its routes from Python, in its own CI job
  - the space tables (what the matrix ran, which spaces are heavy) are written twice, in `gen_graph.hpp` and in `scripts/gen_connectivity.py`; the graph checks its copy against the cells of `expected.hpp`, and the copy goes when the matrix's generator is C++
---
`graph.json` was written by `gen_graph.py`, which parsed the concepts out of the headers in Python and then ran g++ once per type, a precompiled header and a hundred translation units, to ask the compiler which concepts each type satisfies; only a CI job compared the result with the committed file. The same work is now the build's. `graph_concepts` (C++) reads the concepts off `include/spatium/` at build time into a header of the build directory -- each concept's row and the refinement edges, parsed by the rules the script had -- and is run again whenever a header changes. `gen_graph_facts.cpp`, compiled four times (the matrix's spaces, the other types and scalars, the spaces over Real50, over Dual), evaluates every unary concept and the member and ADL detections of `core/access.hpp` on every type, with the type tables' static_asserts beside them; `gen_graph` reads the matrix's levels by including `tests/connectivity/expected.hpp` and writes the graph, or with `--check` fails where it would change, naming the lines that went and came. The ctest `rsc_graph_up_to_date` (label `rsc`, built with `SPATIUM_BOOST=ON`) runs it, and the CI job that ran the script is gone. Measured: the output is byte-identical to the script's but for the generator's name (82 concepts, 100 types, 1966 satisfies and 1524 operation edges); the tool builds from cold in 15 s at four jobs against the script's 37 s, and the check runs in under a second; a concept planted in `spaces/sphere.hpp` is a new node the check reports, and fails.
