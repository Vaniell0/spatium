---
date: 2026-12-11
title: Shaders and pipelines cached on disk
files:
  - include/spatium/viewer/compute.hpp
  - src/viewer/compute.cpp
---
A compute kernel compiled its GLSL to SPIR-V and built its pipeline on every run. The SPIR-V is now cached by a hash of its source, and the pipelines in a Vulkan pipeline cache kept on disk, both under `SPATIUM_CACHE_DIR`; `SPATIUM_NO_CACHE` turns both off. A program whose source is the same as a run before starts without compiling it again; one whose numbers change but whose code does not (a net trained further) is the same source.
