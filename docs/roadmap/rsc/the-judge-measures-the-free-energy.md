---
date: 2026-12-12
title: The judge measures the free energy
files:
  - rsc/core/judge.hpp
  - rsc/core/law_engine.hpp
  - rsc/core/ir_length.hpp
  - rsc/core/graph.hpp
  - rsc/spatium/rsc_judge.cpp
  - rsc/spatium/rsc_laws.cpp
  - rsc/spatium/rsc_energy.cpp
  - tests/test_rsc_judge.cpp
  - tests/test_law_record.cpp
  - tests/test_ir_length.cpp
resolves: [rsc/the-laws-held-by-ctest#1]
open:
  - the generated checks the judge runs (roadmap, capabilities, consumers) are still Python scripts
  - t is not derived yet: the one move in the ledger left S where it was, so it bounds no temperature; the bounds come from moves that change S, which the history has few of
  - L is the law code alone (the translation unit of rsc_laws), not every function the tests instantiate
---
RSC lowers a free energy, F = E - t S (rsc/README.md, "What drives it"); nothing computed it, and the judge measured a change by the files it touched. Three parts are now measured and the judge reports where a change moves them.

K, what the library holds, is `rsc_laws held`: on each space, every fact relating two terms -- an equality, or of an ordered sort each of a <= b and b <= a, so an equality of numbers is two facts and one that becomes a strict order loses one -- over every spelling of the terms up to size 7 (1 396 terms; the merged enumeration builds on kept terms only, so a defect that keeps two terms apart breeds terms counted on every space). Its first count fell across the exact hyperbolic distance (85 200 -> 76 907, on E1 too, which that change does not touch); three defects of the count were the cause, each now a test that fails on the old one. Across that change it is now 335 042 -> 338 410, E1 and S2 equal to the fact, H2 14 118 -> 14 816; an asymmetric distance planted on H drops it on H and its products only.

L, the description, is `rsc_energy length`: the instructions of the library's functions in the -O0 IR of the law code, each function once, and in bits each instruction coded by its opcode under the frequencies of the opcodes used (35 opcodes, 65 663 bits, 3.23 an instruction), equal after a reformat with comments. S is the entropy of the routes (`rsc_find --all --energy`, 487.26 bits), the same unit, so the temperature has none. E = L / K is 0.194 bits a fact.

`rsc_judge` is C++ (`rsc_judge.cpp`, with what needs no tree in `rsc/core/judge.hpp`), the same steps as before, S of a change in lines touched over net growth; a branch it accepts is measured on its merge base and on itself, and the verdict carries dE, dS and t* = dE / dS: the move lowers F above t* where dS > 0 (a description paid for variety), below it where dS < 0 (variety given up for a shorter description), at every t or none where S does not move. So accepted branches are ordered with no t chosen. A state's energy is kept by its commit; `rsc_judge --energy REV` gives one. The exact hyperbolic distance, the one row of the ledger, left S at 487.264190 and raised E from 0.19480 to 0.19526: taken on its task, it lowers F at no temperature. The laws and the routes see different defects: 1e-8 at zero passes the routes within their tolerance and fails the laws; a distance scaled by 1.001 passes every law up to size 7 (d^2 = g(log, log) needs size 8).

The Python it called is gone with it: `rsc_laws discover`, `write` (the report and the tasks from the record, byte for byte what the script wrote but the commands they name; the ctest `rsc_laws_record_up_to_date`) and `changed` (the spaces a revision reaches, by the compiler's include closure, the script's answer on each revision tried) are `rsc_laws`, and `graph.hpp` writes JSON as `json.dumps` did, so the records and the ledger read back to themselves.
