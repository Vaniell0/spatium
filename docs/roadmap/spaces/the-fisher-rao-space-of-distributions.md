---
date: 2026-12-11
title: The Fisher-Rao space of distributions, and its forms at any size
files:
  - include/spatium/spaces/categorical.hpp
  - include/spatium/core/interval.hpp
  - tests/test_categorical.cpp
  - tests/test_interval.cpp
---
`Categorical<V>` is the open simplex of distributions over V outcomes with the Fisher-Rao metric, sum dp^2 / p. Under p -> 2 sqrt(p) it is the sphere of radius 2, so distance, exp and log are `Sphere<V - 1>`'s through the map and there is no second geodesic code; held against the Bhattacharyya closed form, the Fisher information written with 1/p, the divergence near a point, and exp against log. The distance is the chord form 4 asin(|sqrt p - sqrt q| / 2), exact for near points, held at a distance of about 1e-7 against long double.

A model's read-out has as many outcomes as its vocabulary, known only when its weights are read, so the closed forms are also free functions over spans of any scalar -- a double, an Interval for an enclosure, a Dual for a derivative: `bhattacharyya`, `hellinger2`, `fisher_rao_distance` (which `Categorical<V>::distance` now calls, to the bit as before), `softmax`, the metric pulled back through h -> softmax(W h) as `softmax_fisher`, G = W^T (diag p - p p^T) W, and `softmax_fisher_jacobian`, J with J^T J = G, and `fisher_rao_enclosure`, the distance of two distributions known only as intervals. Held: G against the sphere's metric pulled back through h -> 2 sqrt(softmax(W h)) by `spaces/pullback.hpp`'s dual partials, and against J^T J, both within 1e-14 of the largest entry; G without -p p^T and the Hellinger form on p instead of sqrt p are the cases that must fail; the enclosure of distributions each known to 1e-9 holds the distance and is under 1e-7 wide. For it an Interval gained `asin`, monotone on [-1, 1] with an end past it moved onto it and counted, held against sixty digits to the domain's ends.
