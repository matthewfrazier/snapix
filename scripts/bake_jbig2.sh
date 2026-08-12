#!/usr/bin/env bash
# Production baking pipeline: source raster illustration -> compact 1-bit JBIG2.
#
# Steps:
#   1. Trim non-white whitespace (many WTIND source images are page-scans
#      with a small figure surrounded by empty page).
#   2. Downsize so the longer dimension is <= MAX_PX (default 300). This
#      keeps the on-device page bitmap alloc under ~15 KB and the JBIG2
#      decode footprint fits the ESP32-C3's fragmented reader-time heap.
#      See .traces/trace-jbig2-firmware-20260810/TRACE.md.
#   3. Floyd-Steinberg dither to 1-bit.
#   4. Encode via jbig2enc (-p -S, template 0, generic-region-only).
#
# Inputs: any number of source paths (JPEG/PNG/PBM).
# Outputs: parallel .jb2 files under $OUT_DIR/, plus a summary.
#
# Usage:
#   bake_jbig2.sh [--out DIR] [--max-px N] <input...>
#
# Deps: convert (imagemagick), jbig2enc.

set -euo pipefail

OUT_DIR="${OUT_DIR:-./jbig2_out}"
MAX_PX="${MAX_PX:-300}"
JBIG2_BIN="${JBIG2_BIN:-/tmp/claude-1000/-home-ra-code/a094c239-568d-483f-aeca-de52689b1106/scratchpad/jbig2enc-src/src/jbig2}"

# Parse flags
while [ $# -gt 0 ]; do
  case "$1" in
    --out) OUT_DIR="$2"; shift 2 ;;
    --max-px) MAX_PX="$2"; shift 2 ;;
    --) shift; break ;;
    -*) echo "unknown flag: $1" >&2; exit 2 ;;
    *)  break ;;
  esac
done

if [ $# -eq 0 ]; then
  echo "usage: $0 [--out DIR] [--max-px N] <input.{jpg,png,pbm}...>" >&2
  exit 2
fi

if [ ! -x "$JBIG2_BIN" ]; then
  echo "jbig2enc not found at $JBIG2_BIN (set JBIG2_BIN=... to override)" >&2
  exit 3
fi

mkdir -p "$OUT_DIR"

total_src=0
total_jb2=0
n_ok=0
n_skip=0

for src in "$@"; do
  base=$(basename "$src")
  stem="${base%.*}"
  pbm="$OUT_DIR/${stem}.pbm"
  jb2="$OUT_DIR/${stem}.jb2"

  # Trim + resize + dither in one convert call. -fuzz 5% to catch off-white
  # page background; -trim strips the whitespace; -resize with ">"
  # geometry only shrinks (never enlarges); -monochrome runs 1-bit
  # Floyd-Steinberg dither.
  #
  # convert exits 0 even when -trim reduces an all-white page to nothing —
  # it just doesn't write the output. Check that separately.
  rm -f "$pbm"
  convert "$src" \
      -fuzz 5% -trim +repage \
      -resize "${MAX_PX}x${MAX_PX}>" \
      -dither FloydSteinberg -monochrome \
      "$pbm" 2>/dev/null || true
  if [ ! -s "$pbm" ]; then
    echo "[skip] $base (empty after trim — blank page?)" >&2
    n_skip=$((n_skip + 1))
    continue
  fi

  # jbig2enc emits directly to stdout for a single file.
  if ! "$JBIG2_BIN" -p -S "$pbm" > "$jb2" 2>/dev/null; then
    echo "[skip] $base (jbig2enc failed)" >&2
    n_skip=$((n_skip + 1))
    rm -f "$jb2"
    continue
  fi

  src_bytes=$(stat -c '%s' "$src")
  jb2_bytes=$(stat -c '%s' "$jb2")
  dims=$(identify -format '%wx%h' "$pbm")
  total_src=$((total_src + src_bytes))
  total_jb2=$((total_jb2 + jb2_bytes))
  n_ok=$((n_ok + 1))
  printf '[bake] %-32s %5s  %8d -> %6d  (%s)\n' "$base" "$dims" "$src_bytes" "$jb2_bytes" "$stem.jb2"
done

echo
echo "== corpus =="
printf '  images:   %d ok, %d skipped\n' "$n_ok" "$n_skip"
printf '  src sum:  %10d bytes (%.1f KB)\n' "$total_src" "$(awk "BEGIN {print $total_src/1024}")"
printf '  jb2 sum:  %10d bytes (%.1f KB)\n' "$total_jb2" "$(awk "BEGIN {print $total_jb2/1024}")"
if [ "$total_src" -gt 0 ]; then
  ratio=$(awk "BEGIN {printf \"%.1f\", $total_src/$total_jb2}")
  printf '  ratio:    %sx smaller\n' "$ratio"
fi
