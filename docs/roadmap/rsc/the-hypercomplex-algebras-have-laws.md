---
date: 2026-12-15
title: The hypercomplex algebras have laws
stage: 7
files: [rsc/spatium/hyper_laws.hpp, rsc/spatium/hyper_laws.cpp, rsc/spatium/hyper-laws.json, rsc/core/law_engine.hpp]
open:
  - the record keeps an instance a variable (a, b, c, d): 1 529 laws where a few dozen schemas would say the same, in every law set of the engine
  - the dual numbers (epsilon squared is zero) and the polynomials are not spaces yet
  - a float lane and an interval lane a space, as the distributions have, so a law that survives rounding alone is seen
---

On 2026-12-15 the first laws outside the connectivity matrix's spaces: the same signature (a sum, a product, a negation, a conjugation, the squared norm, a real part, the real scalar product, the imaginary unit) evaluated on the complex numbers, the quaternions and the octonions, 64 tuples a space, terms to size 5. It started from a measurement: the law checks ran 702 of 715 executable lines in 21 of the 220 headers of `include/spatium`, so "the laws on every line" is a signature a domain, not line chasing. 1 411 terms kept, 1 561 merged as equal everywhere, 1 529 laws recorded. The domains come out as the engine says them: the product commutes on the complex numbers alone (112 laws on one space, `100`), associates on the complex numbers and the quaternions (60 laws `110`, broken by the octonions), and 1 357 hold on all three: the conjugation is an involution and an antihomomorphism of the product, the squared norm is multiplicative, the real part of a product of an element and its conjugate is its squared norm, `i*a*i` is the negation on the complex plane only. A control written before the record: the octonion product turned in one place (a conjugation dropped) fails 160 laws, every one on the octonions and none on their neighbours; restored, none. The law set is held by `ctest -R hyper_laws_hold`.

The same day the reader of prefix forms, written once in each law set, became the engine's: `rsc::laws::FormReader` takes the signature's operations with their sort and arity, and both law sets pass their table (`categorical_laws` and `hyper_laws` hold their records through it). `hyper_laws check` reads a law from stdin: `a+b = b+a` holds on the three algebras, `a*b = b*a` on the complex numbers only.

