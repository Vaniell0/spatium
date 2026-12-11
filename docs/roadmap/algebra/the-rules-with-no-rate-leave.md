---
date: 2026-12-11
title: The rules with no rate leave; Muon's factor at any shape
files:
  - include/spatium/algebra/analysis/optimize.hpp
  - tests/test_network.cpp
---
`LayerDoG`, `MuonDoG` and `PolyAverage` (`algebra/analysis/parameter_free.hpp`) are removed with their test and module partition: nothing in the library or downstream called them, and the one trial of DoG joined with Muon outside the library made a loop's training unstable. What a downstream trainer did use from that header, the orthogonal factor of a matrix whose shape is known only when it runs, is now `orthogonalized(g, R, C, epsilon)` beside `Muon` in `analysis/optimize.hpp`, and `Muon<N, R, C>::orthogonalized` calls it, so the library has one copy of the five Newton-Schulz steps where it had two; Muon's factor is bit-identical to before on a 6 by 8 and an 8 by 6 matrix. Held in `tests/test_network.cpp`: the factor at a run-time shape, wide and tall, has near-orthonormal rows or columns, and the same numbers read with the other shape must give another factor.
