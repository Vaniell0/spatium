---
date: 2026-12-11
title: Vector ops in the field IR, and a kernel op the caller defines
files:
  - include/spatium/io/field.hpp
  - include/spatium/io/field_pod.hpp
  - include/spatium/io/field_glsl.hpp
  - include/spatium/io/field_derivative.hpp
  - tests/test_field_pod.cpp
  - tests/test_field_consing.cpp
---
The field IR learned to run a model's step on a device: named vectors a program reads and writes, `MatVec` (a matrix times a vector, a row per instance with `matvec_rows`), `At` and `Pick` (an element of a vector, by index or by a computed one; `at_head` the first elements), and `Sum` over a vector, plain or centred on another (a mean, a variance), each through the field, its lowering, both interpreters, the derivative and the GLSL module; `GlslModule::share_blocks` turns off the shared weight blocks for a module whose weights change between runs. The ops came with one model's state update written in as `Op::Wkv`, seven named vectors in that body's order. That is gone: `Op::Kernel` takes a `KernelDef` from the caller -- the vectors it reads, its value on the host in double and in float (the fp32 twin), and the body of the GLSL function a device calls, `{q}` its q-th vector -- identified by its name and vectors as the other ops are, NaN in an arithmetic it gives no function for. A recurrence a model needs is defined beside the model, and the next one needs no change here.

Four faults of the vector ops were found by tests written first, each failing before its fix: two Sums over one vector of different lengths were merged (the length was in none of the pool's record, id, hash or equality, so sum(x, 5) - sum(x, 3) read 0); in a point field whose components each sum a vector, every component called the first reduction (the Sum index restarted per factor); a WebGL2 field accepted the vector ops and wrote a shader that does not compile -- they are refused by name now, and the ES prelude is what it declared before, since its `field_pick` had read an undeclared name and broken every net plotted in WebGL2; and `glsl_prelude()` could be called without the noise and gather bindings its helpers read. `converted()` dropped a kernel's row, a Sum's centre and a transposed MatVec's rows, so the fp32 twin read a centred Sum uncentred; it carries every field now. Held by the dot product of two vectors as a kernel: host, lowered bit for bit, fp32, merged once, NaN without a float function, and its GLSL.
