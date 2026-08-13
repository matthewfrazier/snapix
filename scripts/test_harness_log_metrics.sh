#!/usr/bin/env bash
# Test for harness_log_metrics.sh against a synthetic raw log.
# Run: scripts/test_harness_log_metrics.sh
set -euo pipefail

script="$(dirname "$0")/harness_log_metrics.sh"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

log="$tmp/raw-1.log"
cat > "$log" <<'EOF'
>> [100] [ERR] [CACHE] OOM during create (pages=0)
>> [110] [ERR] [CACHE] OOM during create (pages=0)
>> [120] [ERR] [RDR_ASYNC] Aborting job: heap fragmented (largest=8180 free=24348)
>> [130] [ERR] [READER] Failed to load page spine=0 page=0 cache=1 pages=0 partial=0
>> [140] [INF] [CACHE] [CACHE] create done path=/cache/x/sections/0.bin pages=1 partial=0
>> [150] [ERR] [CACHE] [CACHE] create failed/aborted path=/cache/x/sections/0.bin pages=0 success=0 aborted=1
>> [160] [INF] [HTML_PARSER] Image loaded: 100x100
>> [170] [INF] [HTML_PARSER] fallback parser node=- src=x.g4
>> H: free=90000 largest=51188 minfree=40000 freeblocks=10 task=loopTask stack_hw=2760
>> H: free=80000 largest=40948 minfree=30000 freeblocks=12 task=loopTask stack_hw=2760
EOF

expected="raw-1.log: oom=2 frag=1 failpage=1 sect0_done=1 sect0_fail=1 img_ok=1 img_fallback=1 min_largest=8180"
actual=$("$script" "$log")

if [[ "$actual" == "$expected" ]]; then
  echo "ok   metrics line matches expected"
else
  echo "FAIL metrics mismatch"
  echo "  expected: $expected"
  echo "  actual:   $actual"
  exit 1
fi

# Empty file handling
: > "$tmp/raw-2.log"
out2=$("$script" "$tmp/raw-2.log")
if [[ "$out2" == "raw-2.log: empty" ]]; then
  echo "ok   empty log reported as empty"
else
  echo "FAIL empty log handling: $out2"
  exit 1
fi

echo "all passed"
