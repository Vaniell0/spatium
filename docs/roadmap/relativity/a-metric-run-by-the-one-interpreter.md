---
date: 2026-12-11
title: A metric run by the one interpreter and the one emitter
files:
  - include/spatium/physics/relativity/metric_field.hpp
  - include/spatium/physics/relativity/metric_glsl.hpp
  - include/spatium/io/field_pod.hpp
  - include/spatium/io/field_derivative.hpp
  - tests/test_metric_field.cpp
---
A metric as ten fields had its own copy of the interpreter (`evaluate_as`) and its own GLSL emitter with a forward-mode rule per op: a third interpreter and a second set of derivative rules beside the field IR's. Now the host runs the metric's pool through `io/field_pod.hpp`'s `interpret` in any arithmetic (the pool converted to `Dual` and `Dual<Dual>` once, when the metric is made), and the device's partials are the entries differentiated as fields (`derivative_in_coord`, the rules every field is differentiated by), emitted with the values by `emit_scalar_into` into one scope. Held: the partials as fields against the dual numbers' at three events, both Kerr forms, within 1e-13; `blackhole_live --check` device against double 7.41e-5 / 2.19e-6 / 6.53e-6 (7.73e-5 / 2.22e-6 / 7.21e-6 before), host float against double unchanged to the digit, the shadow unchanged, the device's time within the run-to-run spread of the iGPU. Noise and gathers in an arithmetic with no index read NaN, as other ops an arithmetic lacks do.
