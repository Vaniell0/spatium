#!/usr/bin/env bash
# A change's CI on a laptop, from the same steps as .github/workflows/ci.yml. By default what a pull request runs:
# rsc_tests pr in units mode (the cases the test map selects, built alone; the laws on the spaces the change reaches;
# the mutants of its lines) -- seconds for a small change. FULL=1 runs the build jobs main and the nightly run
# (scripts/ci/job.sh), one after another, and prints each one's wall time. Inside the dev shell.
#   scripts/ci/local.sh [BASE] [OUT_DIR]      BASE: origin/main; OUT_DIR: ~/tmp/ci-local
#   env: MAP (default ~/tmp/spatium-cov/tmap/v2/map.tsv), BUILD (a configured tree with rsc_tests and rsc_laws built)
set -uo pipefail
base=${1:-origin/main}
out=${2:-$HOME/tmp/ci-local}
mkdir -p "$out"
if [ "${FULL:-0}" != 1 ]; then
  build=${BUILD:-build}
  start=$SECONDS
  RSC_PR_UNITS=1 "$build/rsc/rsc_tests" pr . "${MAP:-$HOME/tmp/spatium-cov/tmap/v2/map.tsv}" "$build" "$base" "$out/pr" "${JOBS:-6}"
  rc=$?
  echo "pull request checks: exit $rc, $((SECONDS - start)) s"
  exit $rc
fi
g++ -std=c++23 -O1 scripts/ci_changes.cpp -o "$out/ci_changes" || exit 2
"$out/ci_changes" --selftest > /dev/null || exit 2
needs=$(git diff --name-only "$base" | "$out/ci_changes")
echo "$needs"
want() { grep -q "^$1=true" <<< "$needs"; }
jobs=()
if want code; then
  jobs+=(bare-build debug-build bare-build-no-boost)
  if command -v clang++ > /dev/null; then jobs+=(clang); else echo "clang: no clang++ here, left to CI"; fi
fi
status=0
: > "$out/times.tsv"
for job in "${jobs[@]}"; do
  start=$SECONDS
  if [ "$job" = clang ]; then CC=clang CXX=clang++ scripts/ci/job.sh "$job" "$out/build-$job" > "$out/$job.log" 2>&1
  else scripts/ci/job.sh "$job" "$out/build-$job" > "$out/$job.log" 2>&1; fi
  rc=$?
  printf '%s\t%s\t%s\n' "$job" "$rc" "$((SECONDS - start))" | tee -a "$out/times.tsv"
  [ "$rc" = 0 ] || status=1
done
[ ${#jobs[@]} -gt 0 ] && sort -t$'\t' -k3 -n "$out/times.tsv" | tail -1 | awk -F'\t' '{print "slowest: " $1 ", " $3 " s"}'
exit $status
