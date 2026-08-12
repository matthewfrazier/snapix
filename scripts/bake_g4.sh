#!/usr/bin/env bash
# Production baking pipeline: source raster illustration -> compact 1-bit
# CCITT Group 4 TIFF. Mirrors scripts/bake_jbig2.sh (same trim + resize +
# dither preprocessing) but emits `.g4` (a plain TIFF with T.6 compression).
# The on-device G4ToBmpConverter and ImageConverterFactory route the `.g4`
# extension through the TIFF_G4 decoder.
#
# Chosen over JBIG2 for shipping because CCITT G4 decode peak RAM is <1 KB
# (vs JBIG2's 64 KB stats table that keeps failing under reader heap
# pressure). Corpus is ~2.6x larger than JBIG2 but still well under budget.
#
# Usage:
#   bake_g4.sh [--out DIR] [--max-px N] <input.{jpg,png,pbm}...>
#
# Deps: convert (imagemagick), tiffcp (libtiff-tools).

set -euo pipefail

OUT_DIR="${OUT_DIR:-./g4_out}"
MAX_PX="${MAX_PX:-300}"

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

mkdir -p "$OUT_DIR"

total_src=0
total_g4=0
n_ok=0
n_skip=0

for src in "$@"; do
  base=$(basename "$src")
  stem="${base%.*}"
  pbm="$OUT_DIR/${stem}.pbm"
  raw_tif="$OUT_DIR/${stem}.raw.tif"
  g4="$OUT_DIR/${stem}.g4"

  rm -f "$pbm" "$raw_tif" "$g4"

  # Preprocess: trim whitespace, downscale, Floyd-Steinberg 1-bit dither.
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

  # convert to TIFF then re-compress with tiffcp -c g4 (Group 4). Doing it in
  # one convert call also works but tiffcp gives cleaner exit codes.
  convert "$pbm" "$raw_tif" 2>/dev/null || true
  if [ ! -s "$raw_tif" ]; then
    echo "[skip] $base (convert to raw TIFF failed)" >&2
    n_skip=$((n_skip + 1))
    continue
  fi
  # -r sets RowsPerStrip; a very large value forces single-strip output
  # (bitbank2/TIFF_G4 only supports single-strip TIFFs — see tiffg4.c:629).
  if ! tiffcp -c g4 -r 4294967295 "$raw_tif" "$g4" 2>/dev/null; then
    echo "[skip] $base (tiffcp -c g4 failed)" >&2
    n_skip=$((n_skip + 1))
    rm -f "$g4"
    continue
  fi
  rm -f "$raw_tif"

  src_bytes=$(stat -c '%s' "$src")
  g4_bytes=$(stat -c '%s' "$g4")
  dims=$(identify -format '%wx%h' "$pbm")
  total_src=$((total_src + src_bytes))
  total_g4=$((total_g4 + g4_bytes))
  n_ok=$((n_ok + 1))
  printf '[bake] %-32s %5s  %8d -> %6d  (%s)\n' "$base" "$dims" "$src_bytes" "$g4_bytes" "$stem.g4"
done

echo
echo "== corpus =="
printf '  images:  %d ok, %d skipped\n' "$n_ok" "$n_skip"
printf '  src sum: %10d bytes (%.1f KB)\n' "$total_src" "$(awk "BEGIN {print $total_src/1024}")"
printf '  g4 sum:  %10d bytes (%.1f KB)\n' "$total_g4" "$(awk "BEGIN {print $total_g4/1024}")"
if [ "$total_src" -gt 0 ] && [ "$total_g4" -gt 0 ]; then
  ratio=$(awk "BEGIN {printf \"%.1f\", $total_src/$total_g4}")
  printf '  ratio:   %sx smaller\n' "$ratio"
fi
