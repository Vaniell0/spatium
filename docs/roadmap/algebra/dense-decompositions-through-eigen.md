---
date: 2026-12-11
title: Dense eigendecomposition and SVD through Eigen where it is compiled in
files:
  - include/spatium/algebra/eigen_decomp.hpp
  - include/spatium/algebra/svd.hpp
  - tests/test_dense_dispatch.cpp
  - benchmarks/bench_eigen_decomp.cpp
---
With `SPATIUM_EIGEN` on, `eigen_decompose` and `svd` hand float, double and long double matrices from size 8 (min(M, N) for an SVD) to Eigen's `SelfAdjointEigenSolver` and `JacobiSVD`; below that, for other scalars, and in a build without Eigen, the native paths run as before, and by name (`eigen_decompose_jacobi`, `svd_normal`). Not in the module build, where Eigen's SSE meets `vec_simd`'s BMI. Measured on one E-core, median of five on a loaded machine: an 8 by 8 eigendecomposition 9.1 -> 5.3 us, 16 by 16 210 -> 22 us, 4 by 4 unchanged (native). A tall 16 by 8 SVD is slower through Eigen (9.8 -> 25.7 us), and that is for the digits: on a matrix of condition 1e9 the normal equations put the smallest singular value off by a factor of 40 and Eigen within 1e-8 of it, which a test holds as the case the native path must fail.
