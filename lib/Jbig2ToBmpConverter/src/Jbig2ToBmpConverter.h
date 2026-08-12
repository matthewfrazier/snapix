#pragma once

// Public wrapper around the Artifex jbig2dec 0.20 decoder embedded in
// src/jbig2dec/. Decodes a full JBIG2 file into an in-memory 1-bit page
// image and writes a 1-bit BMP stream to bmpOut. Matches the shape of
// JpegToBmpConverter / PngToBmpConverter so ImageConverterFactory can
// dispatch by extension.
//
// LICENSE: jbig2dec is AGPL-3.0. See src/jbig2dec/LICENSE. Personal use
// only pending licensing review — do not distribute compiled firmware
// that includes this decoder without addressing the copyleft cascade.

#include <FsBridge.h>

#include <cstddef>
#include <cstdint>
#include <functional>

class Print;

class Jbig2ToBmpConverter {
 public:
  // Decode the entire JBIG2 stream in `in` and emit a 1-bit Windows BMP
  // (bfType='BM', 1 bpp, no compression, palette {black, white}) to
  // `bmpOut`. Returns true on success. `shouldAbort` (optional) is polled
  // periodically inside the byte-feed loop.
  static bool jbig2FileToBmpStream(snapix::fsx::IFsFile& in, Print& bmpOut,
                                   const std::function<bool()>& shouldAbort = nullptr);

  // Preallocate the shared decode arena at boot when the heap is still
  // unfragmented (~124 KB largest block available). Every decode reuses
  // this block via a bump allocator, so the 64 KB arithmetic-context table
  // + 34 KB page bitmap don't fight normal reader allocations for
  // contiguous space. Call once from `earlyInit()` in main.cpp; safe to
  // omit (decodes then fall back to system malloc, which will fail on
  // full-panel pages under normal reader heap pressure).
  //
  // `size` is arena capacity in bytes. Default 96 KB fits the observed
  // peak (34 KB page + 64 KB stats + small overhead) with a bit of slack.
  static void warmup(size_t size = 96 * 1024);

  // Free bytes currently unused in the shared arena. Diagnostic.
  static size_t arenaFreeBytes();
  static size_t arenaCapacity();
};
