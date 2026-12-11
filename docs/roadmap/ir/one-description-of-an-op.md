---
date: 2026-12-11
title: One description of what tells an op apart
files:
  - include/spatium/io/field.hpp
  - tests/test_field_consing.cpp
---
`content_id`, `canonical_key`, the consing hash and its equality each had a switch over the ops listing the parts that identify one, and a part added to one switch and not the others was a fault (a Sum's length was one). Each kind now names its parts once (`id_parts`), and one routine feeds them to a hash or a key (`describe`) or compares them (`same_parts`); the hash reads at most 32 words of an array. Three faults of the separate switches, each with a test that fails before: two layers over different vectors with the same weights had one `content_id`; a Sum of "ab" and a Sum of "a" centred on "b" had one (names hashed without their lengths); and merging two Picks with no weights dereferenced a null pointer. `field.hpp` is 101 lines shorter.
