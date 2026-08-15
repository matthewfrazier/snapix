#!/usr/bin/env bash
# Clean host test run: wipes built binaries FIRST so stale artifacts from an
# earlier build cannot be counted as passes, then builds and runs.
#
# This exists because a stale bin/ once made a broken target look green and
# that number went into a commit message. Always use this before claiming a
# suite result.
#
# Usage: test/scripts/clean_test_run.sh
set -uo pipefail

cd "$(dirname "$0")/.."
log=${TEST_BUILD_LOG:-/tmp/snapix-test-build.log}

rm -rf build/bin
./scripts/build_tests.sh > "$log" 2>&1
build_rc=$?

built=$(ls build/bin 2>/dev/null | wc -l)
failed_targets=$(grep -oE 'CMakeFiles/[A-Za-z0-9_]+\.dir' "$log" 2>/dev/null \
  | sed 's|CMakeFiles/||; s|\.dir||' | sort -u)
n_failed=$(printf '%s' "$failed_targets" | grep -c . || true)

echo "build exit: $build_rc"
echo "targets built: $built"
echo "targets failing to BUILD: $n_failed"
if [[ $n_failed -gt 0 ]]; then
  echo "$failed_targets" | sed 's/^/  /'
  echo "(build log: $log)"
fi
echo

./scripts/run_tests.sh
