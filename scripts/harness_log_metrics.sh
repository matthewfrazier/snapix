#!/usr/bin/env bash
# Summarize a dev-harness raw log: OOM/fragmentation events, section-0
# cache outcome, min largest-block from H: telemetry lines.
# Usage: harness_log_metrics.sh <raw.log> [...]
set -euo pipefail

if [[ $# -lt 1 ]]; then
  echo "usage: $0 <raw.log> [...]" >&2
  exit 2
fi

for f in "$@"; do
  [[ -s "$f" ]] || { echo "$(basename "$f"): empty"; continue; }
  oom=$(grep -c 'OOM during create' "$f" || true)
  frag=$(grep -c 'heap fragmented' "$f" || true)
  failpage=$(grep -c 'Failed to load page' "$f" || true)
  sect0_done=$(grep -c 'create done.*sections/0\.bin' "$f" || true)
  sect0_fail=$(grep -c 'create failed.*sections/0\.bin' "$f" || true)
  imgs_ok=$(grep -c 'Image loaded' "$f" || true)
  imgs_fallback=$(grep -c 'fallback parser' "$f" || true)
  min_largest=$(grep -oE 'largest=[0-9]+' "$f" | cut -d= -f2 | sort -n | head -1)
  echo "$(basename "$f"): oom=$oom frag=$frag failpage=$failpage sect0_done=$sect0_done sect0_fail=$sect0_fail img_ok=$imgs_ok img_fallback=$imgs_fallback min_largest=${min_largest:-n/a}"
done
