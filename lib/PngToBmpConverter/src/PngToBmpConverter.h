#pragma once

#include <FsBridge.h>

#include <functional>

class Print;

class PngToBmpConverter {
 public:
  static bool pngFileToBmpStreamWithSize(snapix::fsx::IFsFile& pngFile, Print& bmpOut, int targetMaxWidth, int targetMaxHeight,
                                         const std::function<bool()>& shouldAbort = nullptr);
  // Quick preview mode: simple threshold instead of dithering (faster but lower quality)
  static bool pngFileToBmpStreamQuick(snapix::fsx::IFsFile& pngFile, Print& bmpOut, int targetMaxWidth, int targetMaxHeight,
                                      const std::function<bool()>& shouldAbort = nullptr);
  // Header-only peek: parses the IHDR chunk for width / height without
  // decompressing pixel data — used by FB2 fast-mode image registration.
  static bool peekDimensions(snapix::fsx::IFsFile& pngFile, int& outWidth, int& outHeight);
};
