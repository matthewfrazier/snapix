#!/usr/bin/env bash
# Set up lib/G4ToBmpConverter/src/tiff_g4 from a clone of bitbank2/TIFF_G4
# (Apache-2.0 — MIT-compatible, unlike the AGPL jbig2dec).
#
# What we import: src/tiffg4.c + TIFF_G4.h + TIFF_G4.cpp.
# Excluded: examples/, test_images/, linux/, MacOS/, CMakeLists.txt
# (target-side ESP-IDF build controls compilation).

set -euo pipefail

SRC="${SRC:-/tmp/claude-1000/-home-ra-code/a094c239-568d-483f-aeca-de52689b1106/scratchpad/tiff_g4-src/src}"
DST="${DST:-/home/ra/code/xtenia/snapix/lib/G4ToBmpConverter}"

mkdir -p "$DST/src/tiff_g4"

cp "$SRC/tiffg4.c"   "$DST/src/tiff_g4/tiffg4.c"
cp "$SRC/TIFF_G4.h"  "$DST/src/tiff_g4/TIFF_G4.h"
cp "$SRC/TIFF_G4.cpp" "$DST/src/tiff_g4/TIFF_G4.cpp"

# Keep the LICENSE alongside for provenance and compliance record.
cp "$SRC/../LICENSE" "$DST/src/tiff_g4/LICENSE"

cat > "$DST/library.json" <<'JSON'
{
  "name": "G4ToBmpConverter",
  "version": "0.1.0-tiff_g4",
  "description": "CCITT Group 4 (TIFF T.6) 1-bit decoder wrapping bitbank2/TIFF_G4 (Apache-2.0).",
  "platforms": "espressif32",
  "frameworks": ["arduino"],
  "build": {
    "srcDir": "src",
    "includeDir": "src",
    "flags": [
      "-Wno-unused-function",
      "-Wno-sign-compare"
    ]
  }
}
JSON

echo "[setup_tiff_g4] imported $(ls "$DST/src/tiff_g4" | wc -l) files to $DST/src/tiff_g4"
ls "$DST/src/tiff_g4"
