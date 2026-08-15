#!/usr/bin/env bash
# Clean host test run: wipes built binaries FIRST so stale artifacts from an
# earlier build cannot be counted as passes, then builds and runs.
#
# This exists because a stale bin/ once made a broken target look green and
# that number went into a commit message. Always use this before claiming a
# suite result.
#
# Build failures are derived from ground truth — configured target minus
# produced binary — not by grepping the build log. The log-grep version of
# this script reported false failures: a successful compile also prints
# "Building CXX object CMakeFiles/<target>.dir/...", so any target that
# happened to recompile (e.g. because a shared header changed) was counted
# as broken.
#
# Usage: test/scripts/clean_test_run.sh
set -uo pipefail

cd "$(dirname "$0")/.."
log=${TEST_BUILD_LOG:-/tmp/snapix-test-build.log}

rm -rf build/bin
./scripts/build_tests.sh > "$log" 2>&1
build_rc=$?

configured=$(ls -d build/CMakeFiles/*.dir 2>/dev/null \
  | xargs -r -n1 basename | sed 's/\.dir$//' | sort -u)
built=$(ls build/bin 2>/dev/null | sort -u)
missing=$(comm -23 <(printf '%s\n' "$configured") <(printf '%s\n' "$built"))

n_configured=$(printf '%s' "$configured" | grep -c . || true)
n_built=$(printf '%s' "$built" | grep -c . || true)
n_missing=$(printf '%s' "$missing" | grep -c . || true)

echo "build exit: $build_rc"
echo "targets configured: $n_configured"
echo "targets built: $n_built"
echo "targets failing to BUILD: $n_missing"
if [[ $n_missing -gt 0 ]]; then
  printf '%s\n' "$missing" | sed 's/^/  /'
  echo "(build log: $log)"
fi
echo

./scripts/run_tests.sh
