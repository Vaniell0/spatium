#!/usr/bin/env bash
# One build job of .github/workflows/ci.yml -- configure, build, test -- written once, run the same by CI and on a
# laptop (scripts/ci/local.sh). The compiler comes from CC and CXX as the job sets them; ccache is the launcher.
#   scripts/ci/job.sh JOB [BUILD_DIR]      JOB: bare-build, debug-build, bare-build-no-boost, clang
set -euo pipefail
job=$1
dir=${2:-build-$job}
common=(-G Ninja -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_SCAN_FOR_MODULES=OFF
        -DSPATIUM_BUILD_VIEWER=OFF -DSPATIUM_BUILD_BENCHMARKS=OFF)
case $job in
  bare-build)          flags=(-DCMAKE_BUILD_TYPE=Release -DSPATIUM_BUILD_EXAMPLES=ON -DSPATIUM_EIGEN=ON -DSPATIUM_BOOST=ON) ;;
  debug-build)         flags=(-DCMAKE_BUILD_TYPE=Debug -DSPATIUM_BUILD_EXAMPLES=OFF -DSPATIUM_EIGEN=ON -DSPATIUM_BOOST=OFF) ;;
  bare-build-no-boost) flags=(-DCMAKE_BUILD_TYPE=Release -DSPATIUM_BUILD_EXAMPLES=ON -DSPATIUM_BUILD_TESTS=ON) ;;
  clang)               flags=(-DCMAKE_BUILD_TYPE=Release -DSPATIUM_BUILD_EXAMPLES=ON -DSPATIUM_BUILD_TESTS=ON) ;;
  *) echo "job.sh: no build job named $job" >&2; exit 2 ;;
esac
jobs=${JOBS:-}
cmake -B "$dir" "${common[@]}" "${flags[@]}"
cmake --build "$dir" -j ${jobs}
ccache -s 2>/dev/null | grep -E 'Hits|Misses|Cache size' || true
ctest --test-dir "$dir" --output-on-failure -j ${jobs}
