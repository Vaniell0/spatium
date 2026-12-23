---
date: 2026-12-11
title: A net of normed layers as field programs
files:
  - include/spatium/algebra/models/network.hpp
  - include/spatium/io/field_layers.hpp
  - tests/test_field_layers.cpp
  - tests/test_compute.cpp
---
The vector ops of the field IR had no caller in the library. `LayerNet` (`algebra/models/network.hpp`) is one: dense layers sized at run time, each after a layer norm, ReLU between them; `layer_stages` (`io/field_layers.hpp`) writes it as programs of the IR -- mean and variance by `Sum`, plain and centred, the normed input by `At`, `at_head` and `Pick`, the layer by `matvec_rows` -- each reading what the ones before it wrote. Held four ways: the programs and their lowered form equal `LayerNet::value` to the bit, the fp32 twin within 1e-5, the same programs as GLSL on a Vulkan device within 1e-4 (8.8e-8 on an Iris Xe), and two nets of one shape emit the same shader. Two faults came out on the way, each with a test that fails before its fix: a Sum centred on the module's first vector was emitted uncentred (index 0 read as no centre), and an instance past a layer's rows read the last row in one interpreter and the first in the other -- both read NaN now, as At and Pick do past their vectors. `emit_value`, which nothing called, is removed; the consumers check passes with its baseline not raised.
