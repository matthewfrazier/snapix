#!/usr/bin/env bash
# Extract text (pdftotext, layout OR flow mode) and images (pdfimages -all)
# from a PDF into an output dir. Baseline for pdf-to-markdown pipeline.
#
#   MODE=layout  -> preserves columns/positioning (default)
#   MODE=flow    -> reflowable paragraphs (better for text-only epub)
set -euo pipefail

if [[ $# -lt 2 ]]; then
  echo "usage: $0 <pdf-path> <out-dir>" >&2
  echo "       env MODE=layout|flow  (default: layout)" >&2
  exit 2
fi

: "${MODE:=layout}"

src=$1
out=$2
mkdir -p "$out/images"

base=$(basename "${src%.*}")
txt="$out/${base}.txt"
info="$out/${base}.info.txt"

pdfinfo "$src" > "$info"
case "$MODE" in
  layout) pdftotext -layout "$src" "$txt" ;;
  flow)   pdftotext         "$src" "$txt" ;;
  *) echo "MODE must be layout or flow" >&2; exit 2 ;;
esac
pdfimages -all -p "$src" "$out/images/pg" > "$out/${base}.images.log" 2>&1 || true

lines=$(wc -l < "$txt")
chars=$(wc -c < "$txt")
img_count=$(find "$out/images" -maxdepth 1 -type f ! -name '*.log' | wc -l)
echo "text ($MODE): $lines lines, $chars chars -> $txt"
echo "images: $img_count files -> $out/images/"
echo "info: $info"
