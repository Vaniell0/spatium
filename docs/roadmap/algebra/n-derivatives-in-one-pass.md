---
date: 2026-12-11
title: N derivatives in one pass
files:
  - include/spatium/algebra/dual_n.hpp
  - modules/algebra/dual_n.cppm
  - tests/test_dual_n.cpp
open:
  - the one-dimensional roots_on keeps Dual<Interval>: one tangent is all it needs
  - a Jacobian wider than N is the caller's ceil(n / N) passes; nothing in the library asks for one yet
---
`algebra/dual_n.hpp`: `DualN<T, N>`, a value and N tangents in a fixed array, every operation's value computed once and its rule -- `Dual`'s, the same set of elementary functions -- applied to each tangent; a constant carries no tangents, so an operation on constants runs no loop. Over `Interval<T>` it is an enclosure as `Dual<Interval<T>>` is (`field_pod`'s `encloses` and `unbounded` take it), so a lowered field runs in it unchanged. Its first caller is Krawczyk's step in `roots_on` over N unknowns: the Jacobian on a box was N passes of `Dual<Interval>`, each evaluating the whole system, and is now one; the systems `answer/evaluate.hpp` proves lower to `DualN<Interval<double>, N>`. Measured on `respond` (best of 5, one E-core): x^2 + y^2 = 4, x - y = 1 takes 781 evaluations against 1100 and 2.47 ms against 2.72; the three-unknown sphere, plane and line 2129 against 3857 and 31.7 ms against 34.9; the answers, roots and sheets equal apart from the cost. Held by a layer's Jacobian two ways -- n passes of `Dual` and ceil(n / 8) of `DualN<., 8>` -- equal to 1e-14 in double and, in intervals, columns that meet, hold the point's derivative and are the same width to 1e-6; each elementary function against `Dual` in a seeded lane with the others zero; the lowered field run in `DualN<Interval, 2>` against two `Dual<Interval>` passes; and a pass seeded a lane over, which must report its columns moved.
