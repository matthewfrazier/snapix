#!/usr/bin/env bash
# End-to-end verification: push every .jb2 in a directory to lfs:/verify/ on
# the device, then invoke the `jbig2` harness probe on each and record
# ok/fail + timing. The "verifiable reward test" for the JBIG2 shipping
# story.
#
# Usage: verify_jbig2_corpus.sh <dir-of-.jb2> <summary.tsv>

set -euo pipefail

SRC_DIR="${1:?src dir required}"
OUT="${2:?output summary tsv required}"

HARNESS="python3 /home/ra/code/xtenia/tools/host-harness/xtenia_harness.py"

echo -e "file\tsize\tok\tdecode_ms\tbmp_bytes\theap_before\theap_after\tlargest_before\tlargest_after" > "$OUT"

n_pushed=0
n_ok=0
n_fail=0

for jb2 in "$SRC_DIR"/*.jb2; do
  base=$(basename "$jb2")
  # Push to device
  if ! $HARNESS put "$jb2" "lfs:/verify/$base" --timeout 30 >/dev/null 2>&1; then
    echo "[push-fail] $base" >&2
    printf '%s\t%s\tpush-fail\t-\t-\t-\t-\t-\t-\n' "$base" "$(stat -c '%s' "$jb2")" >> "$OUT"
    continue
  fi
  n_pushed=$((n_pushed + 1))

  # Probe decode
  probe=$($HARNESS jbig2 "lfs:/verify/$base" --timeout 20 2>&1 || true)
  # Parse probe output (multi-line KV block). Extract ms, bmp bytes, heap.
  ms=$(echo "$probe" | awk -F: '/decode ms:/ {print $2+0}')
  bmp=$(echo "$probe" | awk -F: '/bmp bytes:/ {print $2+0}')
  heap_line=$(echo "$probe" | awk -F: '/heap:/ {print substr($0, index($0, ":") + 1)}')
  ok=$(echo "$probe" | awk -F: '/ok:/ {gsub(/ /, "", $2); print $2}')
  size=$(stat -c '%s' "$jb2")

  # Extract heap numbers via regex (heap: A -> B (peak delta D, largest E -> F))
  hb=$(echo "$heap_line" | grep -oE '[0-9]+' | sed -n '1p')
  ha=$(echo "$heap_line" | grep -oE '[0-9]+' | sed -n '2p')
  lb=$(echo "$heap_line" | grep -oE '[0-9]+' | sed -n '4p')
  la=$(echo "$heap_line" | grep -oE '[0-9]+' | sed -n '5p')

  if [ "$ok" = "1" ]; then
    n_ok=$((n_ok + 1))
    printf '%s\t%d\tok\t%s\t%s\t%s\t%s\t%s\t%s\n' \
      "$base" "$size" "${ms:-?}" "${bmp:-?}" "${hb:-?}" "${ha:-?}" "${lb:-?}" "${la:-?}" >> "$OUT"
  else
    n_fail=$((n_fail + 1))
    printf '%s\t%d\tfail\t%s\t%s\t%s\t%s\t%s\t%s\n' \
      "$base" "$size" "${ms:-?}" "${bmp:-?}" "${hb:-?}" "${ha:-?}" "${lb:-?}" "${la:-?}" >> "$OUT"
    echo "[decode-fail] $base" >&2
  fi
done

echo
echo "== summary =="
echo "  pushed:   $n_pushed"
echo "  decoded:  $n_ok"
echo "  failed:   $n_fail"
echo "  tsv:      $OUT"
