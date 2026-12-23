---
date: 2026-12-12
title: The connectivity matrix builds in C++ and runs what changed
files:
  - tests/connectivity/gen_connectivity.cpp
  - tests/CMakeLists.txt
  - .github/workflows/ci.yml
  - scripts/ci_changes.cpp
open:
  - every program is still compiled on a change: the compiler is what says which cells it reached
---

The matrix generator was a Python script that compiled each of the 1168 cells as its own translation unit and ran
it. It is now `tests/connectivity/gen_connectivity.cpp`, built with the tests, and its output is the script's byte
for byte (the line naming the generator aside). Measured cold on six E-cores, cell by cell as before: 14.3 min, of
it 3491 s of compiling and 1486 s of linking and running.

The cells of one scalar and one space are now one program that runs the probe named on its command line, each probe
still its own process with its own timeout; where the program does not compile, its cells are compiled one by one
so the cell that does not is found. Compiling the matrix fell from 3491 s to 503 s (S2 alone: 6.7 s for eight cells
against 1.4 s together over double, 28.4 against 4.4 over Real50). The programs are compiled and linked first, then
every probe of them runs side by side, the slow ones first.

With `--cache DIR` a program's cells are kept under the hash of its object: a program whose object did not change is
not linked or run. On the same tree, warm: 1 min 27 s, every cell from the cache; a comment added to a header: no
cell run; the affine-invariant SPD distance scaled by 1.001: the 96 cells of SPD2-affine and its product with S2 run,
the other 1072 from the cache, 1 min 38 s, and `--check` fails as it must. CI keeps the directory in the Actions
cache.
