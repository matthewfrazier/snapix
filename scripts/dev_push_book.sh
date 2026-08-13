#!/usr/bin/env bash
# Push an epub to the device, wiping the reader's cache dir first so the
# next open re-parses from scratch. Optionally runs a scenario after push.
#
# Usage: dev_push_book.sh <local-epub> <device-basename> [scenario.yaml] [render-dir]
set -euo pipefail

if [[ $# -lt 2 ]]; then
  echo "usage: $0 <local-epub> <device-basename> [scenario.yaml] [render-dir]" >&2
  exit 2
fi

src=$1
dev_name=$2
scenario=${3:-}
render_dir=${4:-}

HARNESS=(python3 "${XTENIA_HARNESS:-$(dirname "$0")/../../tools/host-harness/xtenia_harness.py}")

dev_path="lfs:/books/$dev_name"

"${HARNESS[@]}" rm "$dev_path" || true
"${HARNESS[@]}" rm 'lfs:/cache/' || true
"${HARNESS[@]}" put "$src" "$dev_path" --timeout 180

if [[ -n "$scenario" ]]; then
  if [[ -z "$render_dir" ]]; then
    echo "scenario requires a render-dir arg" >&2
    exit 2
  fi
  mkdir -p "$render_dir"
  "${HARNESS[@]}" --log-dir "$render_dir" scenario "$scenario"
fi
