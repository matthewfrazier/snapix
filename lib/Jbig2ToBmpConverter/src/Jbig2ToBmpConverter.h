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
  // between chunks of the byte-feed loop.
  //
  // Peak RAM includes jbig2dec's 64 KB arithmetic-context stats table for
  // GBTEMPLATE=0 encodings (jbig2enc's default) — plus a page-sized
  // bitmap (rounded up to stride). Under mid-book reader heap pressure the
  // 64 KB alloc may fail; caller should treat return=false as "convert
  // failed, keep going" and show a placeholder. The durable fix is a
  // jbig2enc-side template-3 patch; see the trace under
  // .traces/trace-jbig2-firmware-20260810/ for the arena/pinning attempts
  // that made things worse.
  static bool jbig2FileToBmpStream(snapix::fsx::IFsFile& in, Print& bmpOut,
                                   const std::function<bool()>& shouldAbort = nullptr);
};
