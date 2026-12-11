---
date: 2026-12-11
title: The laws of the distributions sized at run time, judged by enclosure
files:
  - rsc/core/law_engine.hpp
  - rsc/spatium/categorical_laws.hpp
  - rsc/spatium/categorical_laws.cpp
  - tests/test_categorical_laws.cpp
---
The law engine compared two rows of values at a relative tolerance. A row may now carry a half-width per coordinate: two such rows are equal where their midpoints differ by no more than the sum of the half-widths plus the tolerance, so an interval lane stands for what it encloses; rows without one compare as before. The first space that uses it is the distributions of `spaces/categorical.hpp`: `categorical_laws.hpp` gives the engine their closed forms -- softmax, the Bhattacharyya coefficient, Hellinger, sums and products -- in double, float and Interval, the interval lane judged by its enclosures. `categorical_laws` discovers them as JSON or checks laws read back; at sizes 5, 6 and 7 it finds 216, 1018 and 2833 laws, byte for byte what the tool it replaces downstream found. The engine's verdict on one law is now a function that the check and the tests share. Held: the identities hold on every lane, two false laws fail on every lane, discovery merges h2(q, p) into h2(p, q), and the reader refuses bad forms.
