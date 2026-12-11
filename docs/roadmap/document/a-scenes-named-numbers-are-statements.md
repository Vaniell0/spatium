---
date: 2026-12-11
title: A scene's named numbers are the document's statements
files:
  - include/spatium/io/build.hpp
  - include/spatium/io/document_trace.hpp
  - include/spatium/io/trace_text.hpp
  - site/gallery/gallery.json
  - tests/test_scene_symbols.cpp
---
`Trace` kept its own record of a named number -- a value, a root on a bracket, a parameter chosen on an interval -- beside the document's `Statement`, which says the same three things, and its own LaTeX writer for them. A `Definition` is now the statement and the number it came to: `let()` and `choose()` build the statement, or take the document's line as written when the scene is built from a document (`to_trace` passes it), and the scene's LaTeX writes a parameter's or a root's line with the document's `to_latex`, followed by what it came to. What a page sees changes in one place: a parameter reads `p \in [0.5, 4] => p = 1` (it was `p = 1, p \in [0.5, 4]`), and a root's line loses the space after its comma, as the document writes it; the gallery changed by one line.
