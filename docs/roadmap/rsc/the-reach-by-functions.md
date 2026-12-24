---
date: 2026-12-16
title: The reach by functions, and the miss its gate found
stage: 4
files: [rsc/core/law_map.hpp, rsc/spatium/rsc_laws.cpp, rsc/core/coverage.hpp]
open:
  - the IR is produced by hand today (`clang++ -O0 -g -S -emit-llvm` on rsc_laws.cpp, 19 s, 89 MB); the build does not make it, and it must be made again after the change it judges, since an inserted line moves the lines below it
  - the change it judges must be compiled into the tool too: the laws are evaluated in the process, so a header change does not reach the verdicts until `rsc_laws` is rebuilt (77 s on one core group)
  - each operation of the signature is a case of one function (`Impl::eval`), so the reach names a space, not a law; the cases as functions of their own would give the law
  - law_map.py of rsc-sqlite (127 lines, Python) is the same idea for a C project; it is to use this header and go
---

On 2026-12-15 `rsc/core/law_map.hpp`: the call graph of a -O0 IR with debug information, in the core and in C++ (the reach by call graph was Python in rsc-sqlite's tools). It reads 89 MB of IR in 0.5 s: 15 222 functions; each with the lines its body names (an instruction's location through lexical blocks to its function); `closure` forward, `reaching` backward, `hit` by changed lines. Its first consumer is `rsc_laws delta --ir FILE`: the changed lines from `git diff -U0`, the functions they are in, what reaches them, and a space for each function that belongs to the space's `Impl`. Where it cannot be trusted it says so and falls back to the include closure: a changed line of code in no function (a constant at namespace scope, a template parameter), a removal, a change in the tool or in the probes' support.

## The miss, and what it was

The gate of 12-15 found the reach unsound on products: moving the hyperbolic distance by 1e-4 reached H1, H2, H4 and not S2xH2, H2xE3, which missed 151 of 411 changes. The diagnosis was a call edge the IR's text does not show. It is not: the edge is there. `ProductSpace<Sphere<2>, Hyperbolic<2>>::distance` names `distance_fn<Sphere<2>>` and `distance_fn<Hyperbolic<2>>` in its body, and `reaching` from `Hyperbolic<N>::distance` already held `laws::Impl<connectivity::Prod<S2, H2>>`.

What failed was the name comparison. A space was recognised by `name.find("ImplI" + typeid(Space).name())`, and the mangled spelling of a compound type depends on the substitutions the enclosing symbol has already made:

| | |
|---|---|
| `typeid(Prod<S2, H2>).name()` | `N12connectivity4ProdINS_2S2ENS_2H2EEE` |
| the symbol in the IR | `_ZN4laws4ImplIN12connectivity4ProdINS1_2S2ENS1_2H2EEEE5stageEv` |

`connectivity` is `S_` in the type's own name and `S1_` inside `Impl<...>`, so the type's mangled name is a substring of no `Impl` symbol at all, and every product space (`S2xH2`, `H2xE3`, `S2xE1`, `S2xS2`, `CylinderxE3`, `SPDAffxS2`) was out of reach by functions. Fixed in `a4f5a6d`: `law_map::demangled` (the shared half) and a comparison of demangled names with the spaces dropped, prefixed by `laws::Impl<`.

## The gates, measured again on a clean tree

| the change | by the include closure | by functions |
|---|---|---|
| a comment line in `spaces/hyperbolic.hpp` | 5 of 25 spaces, 0 changes | none of 25, 0 changes |
| `Hyperbolic::log_map` scaled by 1e-4 | 5 of 25: H1, H2, H4, S2xH2, H2xE3; 580 changes, 86 s | the same 5; 580 changes, 3.2 s; nothing missed |
| `Euclidean::log_map` scaled by 1e-4 | 20 of 25; 677 changes, 82 s | 6 of 25: E1, E3, E4, S2xE1, H2xE3, CylinderxE3; 677 changes, 3.2 s; nothing missed |

`--verify` green on both (rc=0), and `ctest -R rsc_laws` 26 of 26 on the clean tree. The narrow reach is 25 times faster than the wide one on these headers, which is the number the staged judge lives on.

## Two things the gate taught about the laws

A uniform move of the distance is not a discriminating change. The laws recorded on these spaces are symmetries and homogeneities (`d(q,p) = d(p,q)`, `g_p(w,u) = g_p(u,w)`, `d(P,P) <= d(P,P)+d(P,P)`): scaling the distance by 1.0001 broke none of the 966, so that measurement read 0 changes on every space and would have passed any reach. A change the laws see has to alter the structure — the log's scale, the round trip `P = exp(P, log(P,P))` — not the unit.

And the change must be compiled into the tool. The laws are evaluated in the process that judges them, so a header change reaches the verdicts only after `rsc_laws` is rebuilt; the first run of the distance gate read 0 changes for that reason alone.
