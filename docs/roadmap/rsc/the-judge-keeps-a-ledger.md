---
date: 2026-11-29
title: The judge keeps a ledger of the game
files:
  - rsc/spatium/rsc_judge.cpp
  - rsc/spatium/ledger.jsonl
open:
  - the proposer's cost and the people's interventions are passed in by whoever runs the judge; rsc_propose.py does not hand them over yet
  - the E vector beyond S (description length, cost, capability) is not in the row; the judge does not compute it yet
---

With `--ledger PATH` every verdict of `rsc_judge.py` is also appended to the game's ledger as one row: the commit it was judged on, the task and the check that found it, the move (the branch, files touched, lines added and removed, S), who proposed it and at what cost, every step's outcome, the tests before and after, what the law checks saw, the judge's seconds, and what people did to the change (carried it, merged it). A refused verdict is a row too. `--from-verdict FILE` writes the row of a verdict made before, which is how the first game entered: the hyperbolic distance of a point from itself, proposed by a general model in 1913 s for $0.71, accepted on every step in 1010 s of judging, then carried onto main with the law snapshot rediscovered and merged as #242 -- two interventions by people. Each row is a training row for whatever learns to propose, and the count of interventions per accepted change is the measure of how far the loop is from running alone.
