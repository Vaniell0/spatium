---
date: 2026-12-11
title: The camera a scene describes lives with the scene
files:
  - include/spatium/io/camera.hpp
  - include/spatium/io/scene.hpp
  - include/spatium/render/camera.hpp
  - modules/render.cppm
  - docs/dependency-graph.dot
---
`io/scene.hpp` included `render/camera.hpp` for one struct, so the document's layer read the renderer's while `render/cooked_scene.hpp` reads `io/build.hpp`: a cycle between the layers. The description of a camera -- position, target, up, field of view -- moves to `io/camera.hpp`; `render/camera.hpp` keeps the basis and the rays and names the struct with `using io::Camera`, so `render::Camera` is the same type wherever it was written. The dependency graph loses io -> render; the render and io modules and their test build with modules on.
