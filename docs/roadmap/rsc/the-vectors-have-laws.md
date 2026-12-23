---
date: 2026-12-15
title: The vectors have laws
stage: 7
files: [rsc/spatium/vector_laws.hpp, rsc/spatium/vector_laws.cpp, rsc/spatium/vector-laws.json, include/spatium/algebra/vector.hpp, rsc/core/law_engine.hpp]
open:
  - in float the cross product's orthogonality (`dot(a, a x b) = 0`) and some laws of the reflection and of the distance do not hold, most likely the cancellation of the large tuples (x 100) over the tolerance; not measured tuple by tuple
  - the Lagrange identity, the Jacobi identity and the reflection's formula need terms of size 7 to 9; the record stops at 5 (size 6 gives 5 520 laws)
  - the record keeps an instance a variable, as every law set of the engine does
---

On 2026-12-15 the second signature outside the connectivity matrix's spaces: `algebra/vector.hpp` (a sum, a difference, a negation, the scalar product, the dot product, the cross product, the squared norm, the distance, a reflection in a unit normal) on six spaces, `Vec<double, N>` and `Vec<float, N>` for N of 2, 3 and 4; 76 tuples a space, terms to size 5. 1 500 terms kept, 2 287 merged, 1 345 laws. What the record says: the dot product is symmetric and bilinear and `dot(a, a)` is the squared norm everywhere; the cross product is zero on a vector against itself and orthogonal to both its arguments; a reflection is linear in the vector and an involution; `d(a, a) = 0` and `d(a, a + n) = 1` for a unit normal. The spaces that lack the cross product (N of 2 and 4) have it reported missing. The float spaces break laws the double spaces keep: `dot(a, a x b) = 0` holds on `d3` and not on `f3`, and `refl(refl(c, n), n) = c`, `d(a, a + n) = 1` and two linearity laws of the reflection hold on the three double spaces and fail on one float space each. The control before the record: the cross product turned in one sign fails 848 laws, 454 on `d3` and 394 on `f3`, none on the four spaces that have no cross product; restored, none. Held by `ctest -R vector_laws_hold`.

Two things it shows about the method. A space is a rounding as well as a type: the same header in float says which laws are exact and which are a tolerance's worth from it, which no test of one type sees. And the law engine's tolerance is `tol * (1 + |value|)` on an absolute scale: a float cancellation at a tuple of size 100 moves a law that is true by 1e-3, so a float lane needs either tuples without the large group or a tolerance relative to the magnitudes that cancelled; which, is to be measured before the float lanes are trusted.
