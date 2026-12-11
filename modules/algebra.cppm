// Primary module unit for spatium.algebra. Re-exports all partitions.
// `vec_expr` is folded into `:vector` (see vector.cppm rationale).
export module spatium.algebra;
export import :concepts;
export import :vec_simd;
export import :vector;
export import :matrix;
export import :format;
export import :literals;
export import :complex;
export import :polynomial;
export import :roots;
export import :functions;
export import :quaternion;
export import :octonion;
export import :quadrature;
export import :series;
export import :monte_carlo;
export import :verify;
export import :groups_so3;
export import :groups_se3;
export import :groups_hyperoctahedral;
export import :groups_action;
export import :models_softmax;
export import :models_network;
export import :models_tree;
export import :analysis_optimize;
export import :analysis_parameter_free;
export import :dual;
export import :dual_n;
export import :ode;
export import :linear_solve;
export import :calculus;
// algebra/zeta.hpp stays header-only: as a partition, the quadrature, series and min/max
// instantiations its inline functions make were taken by importers as emitted there and were
// not, so a consumer of std::clamp<double> in spatium.render failed to link (GCC 15 modules-ts,
// the class of the Sky int-vector link failure). Module consumers `#include` it directly.
// algebra/eigen_interop.hpp stays header-only in Phase 1 — SSE intrinsics
// pulled by Eigen/Core and by vec_simd's GMF cause conflicting language linkage
// when both BMIs land in the same TU. Revisit once header units (or a SIMD
// rework) lets us share intrinsic decls. Module consumers can still
// `#include <spatium/algebra/eigen_interop.hpp>` directly.
