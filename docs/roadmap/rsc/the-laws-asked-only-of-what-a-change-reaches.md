---
date: 2026-12-15
title: The laws asked only of what a change reaches, and the delta written down
stage: 7
files: [rsc/spatium/rsc_laws.cpp, rsc/spatium/laws.json, rsc/core/law_engine.hpp]
open:
  - the gate cannot be run on history: no commit has both the record as it is since 2026-12-12 and a change of a header; two more turns of other spaces, and a turn in a header the reach does not list, are the gate still to make
  - the reach is a hand-written table of 25 root headers and two files that reach everything (probes.hpp, rsc_laws.cpp itself); it is not read off the cells' programs
  - the matrix and the laws are still two states: the matrix's cache is keyed by the object's hash and records no cell, the laws' by the include closure; one state and one delta record a change are not built
  - the reach of the -O0 call graph (what `ir_length.hpp` reads) is not used
---

On 2026-12-15 `rsc_laws delta laws.json ROOT REV [--verify]`: the recorded laws asked again of the spaces a change since REV reaches (by the include closure `changed` already computed), the changes written as JSON with the revision and the spaces reached. With `--verify` the same laws are asked of every space and the two runs compared: a space the reach does not go to whose laws moved is a miss, and the command fails. First run, on a change that reaches all 25 spaces (the tool itself changed): the delta 48.4 s, every space 50.5 s, no change in either. The gate on past commits cannot be run: no commit has both the record as it is since 2026-12-12 (`c51f7ec` put the breaker's inputs in it) and a change of one header, and the tool of today does not build on the commits before it. So it was made by hand, on a clean tree, `--verify` against `HEAD` each time:

| the change | spaces reached | delta | every space | outcome |
|---|---|---|---|---|
| a comment line in `spaces/hyperbolic.hpp` | 5 of 25 | 1.5 s | 74 s | no change in either |
| a comment line in `spaces/sphere.hpp` | 12 of 25 | 1.9 s | 72 s | no change in either |
| a comment line in `spaces/spd.hpp`, in `spaces/categorical.hpp` | 14 of 25 | 2.0 s | 75 s | no change in either |
| a comment line in `spaces/euclidean.hpp`, `core/interval.hpp`, `algebra/polynomial.hpp`, `io/field_glsl.hpp` | 20 of 25 | 20 to 23 s | 75 to 79 s | no change in either |
| the hyperbolic distance scaled by 1.0001 | 5 of 25 | 1.2 s | 72 s | no change in either |
| the hyperbolic distance moved by 1e-4 | 5 of 25 (H1, H2, H4, S2xH2, H2xE3) | 411 changes, 1.4 s | 411 changes, 81 s | the same 411, none where the reach does not go |

So the delta equals the full run on the one real change, and a narrow header costs a fiftieth of the full run. Three things it shows besides. The include closure is wide: `io/field_glsl.hpp` and `algebra/polynomial.hpp` reach the same 20 spaces as `spaces/euclidean.hpp`, because the Euclidean spaces' headers pull them in; a reach by functions (the call graph) would be narrower. A distance scaled by 1.0001 moves no recorded law, as the README says of 1.001: the law that ties the distance to the metric needs size 8 and the enumeration stops at 7, which is a gap of the record, to be closed by the breaker or by a larger size. And two earlier runs of the gate measured nothing: today's tool cannot be built on the commits before the record changed, and an uncommitted edit of the law tool makes every change reach every space (the rule that the tool itself reaches all), so the tree is checked clean before a run now.

Found on the way, by an unknown word given to the tool: the bare form `rsc_laws [max size] [derivations]` took any word for a size of 0 and the next argument for its derivations file, which it wrote over; `rsc_laws delta rsc/spatium/laws.json . REV` so emptied the law record (twice, in a work tree, restored from git). A word that is not a number is refused now. A tool that writes to a path it was not given on purpose is a task for the breaker on questions, as `algebra-as-search` A7 names it.

