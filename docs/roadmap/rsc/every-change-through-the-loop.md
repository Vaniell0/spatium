---
date: 2026-12-22
title: Every change through the judge's loop, and the measurements it reads made honest
files:
  - rsc/spatium/rsc_tests.cpp
  - rsc/core/judge.hpp
  - rsc/core/law_engine.hpp
  - rsc/core/mutate.hpp
  - rsc/core/process.hpp
  - rsc/core/coverage.hpp
  - .github/workflows/ci.yml
open:
  - rsc-pr has not run on GitHub: nothing is pushed while publication is frozen; it runs locally per change
  - the map comes from the nightly rsc-map through the cache; a pull request's map is the last night's, its lines shifted by what merged since
  - a change of rsc/ is checked by the changed tools; an oracle built at the base would need a second build
  - two test units (test_atom_upgrade, test_elements) do not build alone and are not in the map
---
`rsc_tests pr ROOT MAP BUILD BASE OUT` runs one change through `judge::Loop`: its size and whether it changes the
oracle (rsc/), reported; the test cases of the base still there by name and count; the cases the map selects for its
lines pass; the base's recorded laws on the spaces it reaches, every space when the oracle changed, where a check that
did not answer (`judge::hold_answered`: a timeout, a crash, a misnamed space) fails instead of passing; the mutants of
its changed lines with their survivors. `rsc_tests map` builds the map in C++ (813 s, 226 units, 1596 cases), the same
rows as the earlier script but for 16 of random orbital sampling, rooted at the repository so changes of rsc/ select
their tests too. CI: `rsc-pr` on every pull request, `rsc-map` nightly.

What the loop reads was corrected first. Mutants skip template brackets and raw strings (1075 mutants over nine commits
became 539, 585 that did not compile became 49; killed 366 and survived 81 as before, H = .819), and each case runs
unmutated first. A run's deadline holds until its output closes. Order compares every coordinate; a merge is recorded
where its terms are defined; a law that now holds on fewer tuples is a change, so leaving the failing tuples undefined
gains nothing; near-zero merge keys are compared; a merge never drops a term's values; instances join the closure; a
removal names the lines around it. The judge refuses a branch that changes rsc/. The records were written again: 574
laws (966 before, instances kept since 12-18), 61 categorical (2833).

Checked: a branch of today's work against this morning passes every step but the laws, where 130 laws recorded as
'all' (distance on Torus-chart and Sphere-implicit, which have none) now show as undefined; against HEAD it is accepted,
574 laws on 25 spaces; with one test case removed it is refused naming it.
