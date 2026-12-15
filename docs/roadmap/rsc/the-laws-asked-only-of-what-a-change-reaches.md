---
date: 2026-12-15
title: The laws asked only of what a change reaches, and the delta written down
stage: 6
files: [rsc/spatium/rsc_laws.cpp, rsc/spatium/laws.json, rsc/core/law_engine.hpp]
open:
  - the gate on a sample of past commits (`delta --verify` against the full run on each) is not run yet
  - the reach is a hand-written table of 25 root headers and two files that reach everything (probes.hpp, rsc_laws.cpp itself); it is not read off the cells' programs
  - the matrix and the laws are still two states: the matrix's cache is keyed by the object's hash and records no cell, the laws' by the include closure; one state and one delta record a change are not built
  - the reach of the -O0 call graph (what `ir_length.hpp` reads) is not used
---

On 2026-12-15 `rsc_laws delta laws.json ROOT REV [--verify]`: the recorded laws asked again of the spaces a change since REV reaches (by the include closure `changed` already computed), the changes written as JSON with the revision and the spaces reached. With `--verify` the same laws are asked of every space and the two runs compared: a space the reach does not go to whose laws moved is a miss, and the command fails. First run, on a change that reaches all 25 spaces (the tool itself changed): the delta 48.4 s, every space 50.5 s, no change in either. The saving will show on a change that reaches few spaces; the sample of past commits that change one algebra header is the gate, not run yet.

Found on the way, by an unknown word given to the tool: the bare form `rsc_laws [max size] [derivations]` took any word for a size of 0 and the next argument for its derivations file, which it wrote over; `rsc_laws delta rsc/spatium/laws.json . REV` so emptied the law record (twice, in a work tree, restored from git). A word that is not a number is refused now. A tool that writes to a path it was not given on purpose is a task for the breaker on questions, as `algebra-as-search` A7 names it.
