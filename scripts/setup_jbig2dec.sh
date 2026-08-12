#!/usr/bin/env bash
# Set up lib/Jbig2ToBmpConverter/src/jbig2dec by copying the needed jbig2dec
# 0.20 sources from a clone of https://github.com/ArtifexSoftware/jbig2dec.
#
# License note: jbig2dec is AGPL-3.0. Personal-use only for now; revisit
# before any distribution. See .traces/trace-jbig2-firmware-20260810/.
#
# What we import:
#   - Decoder core:   jbig2*.c + jbig2*.h + jbig2_priv.h + os_types.h
#   - Excluded:       CLI (jbig2dec.c), image I/O (jbig2_image_pbm.c,
#                     jbig2_image_png.c), utility (getopt*, sha1.c,
#                     memcmp.c, memento.c, pbm2png.c). These pull in stdio
#                     and libpng which we don't need — the decoder writes to
#                     an in-memory bitmap our converter serialises.
#
# What is NOT stripped by this script (do that separately once base build
# works): the symbol-dict / text / refinement / halftone / mmr / huffman
# segments. Initial build keeps everything and relies on --gc-sections;
# a later pass edits jbig2_parse_segment() to short-circuit + drops files.

set -euo pipefail

SRC="${SRC:-/tmp/claude-1000/-home-ra-code/a094c239-568d-483f-aeca-de52689b1106/scratchpad/jbig2dec-src}"
DST="${DST:-/home/ra/code/xtenia/snapix/lib/Jbig2ToBmpConverter}"

mkdir -p "$DST/src/jbig2dec" "$DST/include"

# Copy everything jbig2*.c/h + os_types + jbig2_priv + memento header.
# memento.h is unconditionally #included by jbig2_priv.h. Without MEMENTO
# defined it acts as a no-op wrapper — safe to include the header without
# building memento.c.
#
# Also skip the .c files for segment types we short-circuit below
# (symbol dict, text, refinement, halftone, mmr, huffman). Their .h files
# stay so declarations referenced from jbig2_priv.h + friends still resolve.
find "$SRC" -maxdepth 1 -type f \( -name 'jbig2*.c' -o -name 'jbig2*.h' \
                                 -o -name 'os_types.h' -o -name 'memento.h' \) \
  ! -name 'jbig2dec.c' \
  ! -name 'jbig2_image_pbm.c' \
  ! -name 'jbig2_image_png.c' \
  ! -name 'jbig2_symbol_dict.c' \
  ! -name 'jbig2_text.c' \
  ! -name 'jbig2_refinement.c' \
  ! -name 'jbig2_halftone.c' \
  ! -name 'jbig2_mmr.c' \
  ! -name 'jbig2_huffman.c' \
  ! -name 'jbig2_hufftab.c' \
  -exec cp {} "$DST/src/jbig2dec/" \;

# Patch jbig2_segment.c dispatchers to skip stripped segment types.
# Without this the linker fails on unresolved references to
# jbig2_symbol_dictionary / jbig2_text_region / etc.
python3 - "$DST/src/jbig2dec/jbig2_segment.c" <<'PYEOF'
import re, sys
path = sys.argv[1]
src = open(path).read()

# 1. Rewrite parse-dispatcher: cases 0/4/6/7/16/20/22/23/40/42/43/53 -> log warn
#    (these are the segment types whose handlers live in files we dropped).
DQ = chr(34)  # literal " for embedding inside C source strings

def sub_case_call(text, cases, call_signature):
    """Replace `case N: ... return jbig2_xxx(...);` with a warning stub for
       each case in `cases`. Uses the labeled block preceding call_signature."""
    for case_id in cases:
        pattern = re.compile(
            rf"(case {case_id}:.*?)"                     # case label
            rf"return {call_signature}\(ctx, segment, segment_data\);",
            re.DOTALL)
        replacement = (
            rf"\1return jbig2_error(ctx, JBIG2_SEVERITY_WARNING, segment->number, "
            + DQ + f"segment type {case_id} (stripped from build)" + DQ + ");")
        text, n = pattern.subn(replacement, text, count=1)
        if n == 0:
            print(f"WARN: case {case_id} / {call_signature} not matched", file=sys.stderr)
    return text

src = sub_case_call(src, [0], "jbig2_symbol_dictionary")
src = sub_case_call(src, [4, 6, 7], "jbig2_text_region")
src = sub_case_call(src, [16], "jbig2_pattern_dictionary")
src = sub_case_call(src, [20, 22, 23], "jbig2_halftone_region")
src = sub_case_call(src, [40, 42, 43], "jbig2_refinement_region")
src = sub_case_call(src, [53], "jbig2_table")

# 2. Rewrite free-dispatcher: stripped types' cleanup functions also gone.
#    Replace calls to jbig2_sd_release / jbig2_hd_release / jbig2_table_free
#    with a comment. Simple string substitution since the calls are unique.
for call in ("jbig2_sd_release(ctx, (Jbig2SymbolDict *) segment->result);",
             "jbig2_hd_release(ctx, (Jbig2PatternDict *) segment->result);",
             "jbig2_table_free(ctx, (Jbig2HuffmanParams *) segment->result);"):
    if call not in src:
        print(f"WARN: cleanup call not found: {call[:40]}", file=sys.stderr)
    src = src.replace(call, "/* stripped: */ (void) segment;")

# 3. Any lingering reference to a stripped function via jbig2_generic.c's
#    jbig2_decode_generic_mmr path — leave alone, jbig2_generic.c decides
#    at runtime whether to call it. `--gc-sections` should drop it since
#    the caller conditional is against `mmr` flag set only by segments
#    we've stripped.
open(path, "w").write(src)
print(f"patched dispatchers in {path}")
PYEOF

# Stub jbig2_decode_generic_mmr — called from jbig2_generic.c line ~1476
# when a generic-region segment has the mmr flag set. jbig2enc `-s0 -S` never
# emits MMR so the branch is dead in practice; --gc-sections can't drop it
# because the call is conditional at runtime. Provide a fatal stub.
cat > "$DST/src/jbig2dec/jbig2_mmr_stubs.c" <<'CEOF'
/* Stubs for stripped MMR handler. See setup_jbig2dec.sh.
 * Header include order mirrors jbig2_mmr.c (which we dropped) so all
 * forward-declared types resolve. */
#include <stddef.h>
#include <stdint.h>

#include "os_types.h"
#include "jbig2.h"
#include "jbig2_priv.h"
#include "jbig2_arith.h"
#include "jbig2_generic.h"
#include "jbig2_image.h"
#include "jbig2_segment.h"
#include "jbig2_mmr.h"

int
jbig2_decode_generic_mmr(Jbig2Ctx *ctx, Jbig2Segment *segment,
                         const Jbig2GenericRegionParams *params,
                         const byte *data, size_t size, Jbig2Image *image)
{
    (void)params; (void)data; (void)size; (void)image;
    return jbig2_error(ctx, JBIG2_SEVERITY_FATAL, segment->number,
                       "MMR decode requested but MMR support stripped from build");
}
CEOF
echo "[setup_jbig2dec] wrote jbig2_mmr_stubs.c"

# LICENSE + CHANGES for AGPL compliance record.
cp "$SRC/LICENSE" "$DST/src/jbig2dec/LICENSE"
cp "$SRC/CHANGES" "$DST/src/jbig2dec/CHANGES" 2>/dev/null || true

# PIO library manifest so this dir is picked up as a lib_dep candidate.
cat > "$DST/library.json" <<'JSON'
{
  "name": "Jbig2ToBmpConverter",
  "version": "0.1.0-jbig2dec-0.20",
  "description": "JBIG2 -> in-memory bitmap decoder. Wraps a stripped Artifex jbig2dec 0.20 (AGPL-3.0). Personal use only pending licensing review.",
  "authors": [{"name": "snapix", "maintainer": true}],
  "platforms": "espressif32",
  "frameworks": ["arduino"],
  "build": {
    "srcDir": "src",
    "includeDir": "src",
    "flags": [
      "-Wno-unused-function",
      "-Wno-sign-compare",
      "-Wno-implicit-fallthrough",
      "-Wno-incompatible-pointer-types"
    ]
  }
}
JSON

echo "[setup_jbig2dec] copied $(ls "$DST/src/jbig2dec" | wc -l) files to $DST/src/jbig2dec"
ls "$DST/src/jbig2dec"
