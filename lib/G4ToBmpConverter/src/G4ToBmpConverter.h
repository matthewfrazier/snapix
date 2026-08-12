#pragma once

// Public wrapper around bitbank2's TIFF_G4 decoder (Apache-2.0, embedded in
// src/tiff_g4/). Decodes a CCITT Group 4 (T.6) encoded TIFF or raw G4
// bytestream into a 1-bit Windows BMP. Matches the shape of
// JpegToBmpConverter / PngToBmpConverter / Jbig2ToBmpConverter so
// ImageConverterFactory can dispatch by extension.
//
// Chosen over JBIG2 for the survival-library shipping path because G4's
// decode-side working set is ~1 KB (vs JBIG2's 64 KB stats-table alloc
// that repeatedly failed under reader heap pressure). Corpus size cost:
// ~2.6x vs JBIG2 template-0. Still leaves >1 MB slack in the 2 MB
// LittleFS budget for a 200-image book.

#include <FsBridge.h>

#include <cstddef>
#include <cstdint>
#include <functional>

class Print;

class G4ToBmpConverter {
 public:
  // Decode a CCITT Group 4 TIFF from `in` and emit a 1-bit Windows BMP
  // (palette {0=black, 1=white}) to `bmpOut`. Returns true on success.
  // `shouldAbort` (optional) is polled once before decoding starts.
  static bool g4FileToBmpStream(snapix::fsx::IFsFile& in, Print& bmpOut,
                                const std::function<bool()>& shouldAbort = nullptr);
};
