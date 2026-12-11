---
date: 2026-12-11
title: A central difference with its own bound
files:
  - include/spatium/algebra/calculus.hpp
  - tests/test_calculus.cpp
  - tests/symmetry/pairs/gradient_dual.cpp
---
A check of a derivative against central differences took a tolerance typed beside it: the pair of `Dual`'s gradient against the differences promised 1e-9 of the gradient's size, because a step of cbrt(eps) was expected to leave about that. `central_difference(g, h)` in `algebra/calculus.hpp` gives the difference with the bound it carries itself: the differences at h and h/2, the second the estimate, 4/3 of their disagreement for its truncation (Richardson: where the error goes as h^2 it is a third of it) and 8 eps (|g(0)| + 1) / h for the rounding of the evaluations. A smooth function gets a tight bound, one with a fast part a loose one, at the same step. Held: the derivative of sin(x) exp(x/2) at five points and three steps lies within the bound, a derivative off by a part in a million lies outside it at the two finer steps, and a sine with a small fast part gets a bound over a hundred times the plain sine's. The gradient pair now takes the bound from it, with steps of 1e-3: 2000 inputs, no failure, the worst distance 0.25 of the bound -- the third of the disagreement the rule expects, under the 4/3 it takes. A downstream checker of trained gradients had the same rule written in its own harness and now calls this one.
