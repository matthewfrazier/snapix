#!/usr/bin/env bash
# Run every scripts/test_* (python + bash). Exit non-zero on any failure.
# Run: scripts/run_script_tests.sh
set -uo pipefail

dir="$(dirname "$0")"
rc=0

for t in "$dir"/test_*.py; do
  echo "runner: $t"
  python3 "$t" || rc=1
done

for t in "$dir"/test_*.sh; do
  echo "runner: $t"
  bash "$t" || rc=1
done

if [[ $rc -eq 0 ]]; then
  echo "runner: all script tests passed"
else
  echo "runner: FAILURES present"
fi
exit $rc
