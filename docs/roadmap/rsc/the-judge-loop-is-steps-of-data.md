---
date: 2026-12-16
title: The judge's loop is steps of data, and its speed is a number
files:
  - rsc/core/process.hpp
  - rsc/core/judge.hpp
  - rsc/spatium/rsc_judge.cpp
  - rsc/spatium/rsc_laws.cpp
open:
  - the full verdict was not re-run on this machine yet; the numbers below are a refused move and the law step alone
  - a verdict builds the law code's IR twice, once for the reach and once for L; the two steps share no artifact
  - the build step is 770 s of a thousand, so the loop's rate is the build's rate until it stops rebuilding the world
---

The eight checks of `rsc_judge` were a straight line with a `return verdict()` at every refusal, and the process call that runs a build was written three times -- the judge, the law tool, the adapters of SQLite and btrfs -- with no deadline, so a build that hangs hangs the judge. They are now a list of steps: each says its name, whether it can refuse, and what it does, and the loop runs them in the order it was given, stops at the first mandatory step that fails, and reports every step it ran with its seconds. A report-only step, the size of the change and the energy of the move, never refuses and never stops the loop. The loop itself knows nothing of a build, a suite or a library; a project supplies the bodies, which is what makes it the one loop three projects can share rather than three judges.

Beside it `rsc/core/process.hpp` is one process with a deadline: the child runs in its own process group, so the deadline reaches a compiler it started, its stdin is `/dev/null`, so a step that asks a question gets no answer instead of the judge's terminal, and its output is read as it comes instead of at the end. Each step of the judge names its own deadline: an hour for a build, half an hour for the suite, fifteen minutes for a law check, ten for the generated checks.

The laws step now asks what the change reaches by functions off the branch's own `-O0` IR (`rsc_laws changed ROOT REV --ir FILE`), and falls back to the include closure where clang cannot write the IR or where the change is outside every function's lines. Measured on the box while another job held three cores, the IR of the law code took 27.4 s to write and the reach 0.8 s over it -- 28 s against the 46.8 s and 127.9 s the closure took on the two branches judged in November. Alone the IR takes 19 s, so the step is 20 s where the closure was 20 to 128 s: it does not lose where the change is small and it wins where the change is wide.

The verdict carries `judge_seconds` and `moves_per_hour`, and `--rate LEDGER` reads that one number off the game's own rows, dividing by the same rounded seconds the row keeps. A refused move is the loop's floor: a branch that deletes one test case was refused at the second step in 4.3 s, 837 moves an hour, the ledger row written and read back. A full verdict is another matter: the builds took 768.6 s and 878.9 s on the two November branches, so a thousand seconds a move is what the loop costs today, and 3.6 moves an hour is what the plan's gate will be read against until the build stops rebuilding what did not change.
