---
date: 2026-12-11
title: An interval's tanh and middle, and an interval as an Eigen scalar
files:
  - include/spatium/core/interval.hpp
  - include/spatium/core/epsilon.hpp
  - include/spatium/algebra/eigen_interop.hpp
  - tests/test_interval.cpp
  - tests/test_eigen_interop.cpp
---
What a model's body run over intervals needed from the library and found missing, written downstream until now: `tanh` of an Interval, monotone, its ends the ends' values moved three units (glibc's bound for tanh is two, where for exp it is under one), kept inside [-1, 1], held against sixty digits in doubles and a hundred and twenty for `Real<50>` out to where tanh is one to the last bit; `primal_double` of an interval is its middle, through `Dual` layers as well, what a decision reads; and `Eigen::NumTraits<Interval<T>>` in `algebra/eigen_interop.hpp`, so an Eigen matrix of enclosures multiplies and factors, held as two routes to one product -- Eigen's and the library's `Matrix` -- each holding the exact dyadic product and meeting on a product of tenths.
