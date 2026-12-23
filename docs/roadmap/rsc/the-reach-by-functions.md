---
date: 2026-12-15
title: The reach by functions, and the miss its gate found
stage: 4
files: [rsc/core/law_map.hpp, rsc/spatium/rsc_laws.cpp, rsc/core/coverage.hpp]
open:
  - the static call graph of the -O0 IR has no edge from a product space's distance to its factors': a change of Hyperbolic::distance moves 151 laws of S2xH2 and H2xE3 that the reach by functions does not name; until the edge is found the reach by functions is opt-in (`--ir`) and its `--verify` is the only thing that makes it safe
  - the IR is produced by hand today (`clang++ -O0 -g -S -emit-llvm` on rsc_laws.cpp, 14 s, 78 MB); the build does not make it, and it must be made again after the change it judges, since an inserted line moves the lines below it
  - each operation of the signature is a case of one function (`Impl::eval`), so the reach names a space, not a law; the cases as functions of their own would give the law
  - law_map.py of rsc-sqlite (127 lines, Python) is the same idea for a C project; it is to use this header and go
---

On 2026-12-15 `rsc/core/law_map.hpp`: the call graph of a -O0 IR with debug information, in the core and in C++ (the reach by call graph was Python in rsc-sqlite's tools). It reads 78 MB of IR in 0.5 s: 15 221 functions, 15 220 with their file, 645 under `include/spatium`; each with the lines its body names (an instruction's location through lexical blocks to its function); `closure` forward, `reaching` backward, `hit` by changed lines. Its first consumer is `rsc_laws delta --ir FILE`: the changed lines from `git diff -U0`, the functions they are in, what reaches them, and a space for each function named for the space's implementation type. Where it cannot be trusted it says so and falls back to the include closure: a changed line of code in no function (a constant at namespace scope, a template parameter), a removal, a change in the tool or in the probes' support.

Measured by hand, clean tree, IR made after each change:

| the change | by the include closure | by functions |
|---|---|---|
| a comment line in `spaces/hyperbolic.hpp` | 5 of 25 spaces | none, 1 s |
| a comment line in `core/interval.hpp` | 20 of 25 spaces, 20 s | none, 2 s |
| a constant at namespace scope in `hyperbolic.hpp` | 5 of 25 | falls back: 5 of 25 |
| the hyperbolic distance moved by 1e-4 | 5 of 25: H1, H2, H4, S2xH2, H2xE3; 411 changes | H1, H2, H4 only; 260 changes; **151 missed**, and `--verify` fails |

The miss is the finding. The forward closure of the product space's implementation (428 functions, none with an indirect call) holds `distance_fn<ProductSpace<Sphere<2>, Hyperbolic<2>>>` and no function of `Hyperbolic<2>`; yet the product's `d(p, q)` moved with the factor's distance. So an edge the IR's text does not show as a call carries it, and the reach by functions is not sound until that edge is found. The include closure is wide (20 spaces for any header of the core) and always right; the reach by functions is narrow and, on this evidence, wrong for a product. The gate is what told them apart, which is why `--verify` stays in the command.
