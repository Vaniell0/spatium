---
date: 2026-12-12
title: The breaker searches sequences of moves
files:
  - rsc/spatium/rsc_laws.cpp
  - rsc/spatium/breaks.inc
  - rsc/spatium/laws.json
  - rsc/spatium/tasks.json
open:
  - the search has a uniform prior; a learned one is what plain search is measured against
  - the five new tasks (a point's distance from itself on three products with a sphere, the triangle inequality on the derived sphere, the affine-invariant SPD distance not symmetric far apart, d(p, exp(p, u)) against d(p, exp(p, -u)) on the derived plane and the typed torus)
---

The fixed breaker moved each of the sampler's tuples by one of its kinds: a point drawn toward p, two points made
one, a tangent along a log, a tangent made long. Its kinds are now moves a tuple takes in sequence, and
`rsc_laws break laws.json SPACE [budget] [search|random|fixed] [depth]` hunts the laws the record says hold on a
space: a tree search over sequences of at most four moves (`rsc/core/tree_search.hpp`, one player, a uniform prior, a
state valued by the worst ratio of a law's residual to the tolerance `hold` judges by), random sequences, or the fixed
moves, at one budget of tuples. A break is shrunk to the fewest moves that still break the law and printed as its
sampler tuple and moves, which give the tuple again on any build.

On the record as it was (637 laws), 540 tuples a space at depth 4 over the 25 spaces: the fixed moves on other tuples
broke laws on 6 spaces (17 breaks), random sequences on 14 (125), the search on 8 (90). The search did not cover
more spaces than random sequences; it found the one break no other arm did, d(q, q) = 3e-4 on S2xS2 after q = p, a
shrink and a lengthening. The shortest break per space and law, 45 of them, is `breaks.inc`, tuples the matrix takes
after the fixed breaker's; discovered again with them, 53 laws went (inequalities that held at the sampler's scale,
monotonicity past a sphere's antipode, symmetries the affine-invariant SPD distance loses far apart), 382 laws came
that the gone ones had derived, 39 changed their spaces: 966 laws. Five tasks opened, each a space breaking what its
neighbours keep.
