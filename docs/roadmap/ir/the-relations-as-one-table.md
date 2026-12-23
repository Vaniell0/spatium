---
date: 2026-12-11
title: The relations as one table
files:
  - include/spatium/io/field_mathjson.hpp
  - include/spatium/io/document.hpp
  - include/spatium/answer/respond.hpp
  - examples/site_reference.cpp
  - tests/test_document.cpp
---
A relation was known in six places: the document's list of written forms, `relation_latex`, the MathJSON reader's head pairs, five rows of `mathjson_heads`, the reader's refusal of a relation inside a formula, and the answers' "where it does not hold". `relations` (`io/field_mathjson.hpp`) now holds each once -- as written, in LaTeX, its MathJSON head, its negation, its caption -- and those places read it. The line's lexical reader of a relation stays code, held to the table by a test: each relation read back as written, named by its head, undone by its negation. The generated site reference and gallery are byte for byte the same.
