#pragma once

// What a scene says about the camera it is seen from: where it stands, what it looks at, which way is up, and how
// wide it sees. A description, written and read with the scene (io/scene.hpp); what a ray tracer makes of it -- the
// basis and a pixel's ray -- is render/camera.hpp, which reads this one, so the scene's layer reads nothing of the
// renderer's.

#include <spatium/_export_macro.hpp>
#ifndef SPATIUM_BUILDING_MODULE
#  include <spatium/algebra/vector.hpp>
#  include <spatium/core/concepts.hpp>
#endif

SPATIUM_EXPORT namespace spatium::io {

template<Scalar T = double>
struct Camera {
    Vec<T, 3> position;
    Vec<T, 3> target;
    Vec<T, 3> up{0, 0, 1};
    T fov_deg = T{38};
};

}  // namespace spatium::io
