#include "G4ToBmpConverter.h"

#include <Arduino.h>
#include <Logging.h>
#include <Print.h>

#include <cstdlib>
#include <cstring>
#include <memory>

#include "tiff_g4/TIFF_G4.h"

#define TAG "G4"

namespace {

// -- BMP writer (1-bit, palette {0=black, 1=white}, top-down) --------------

inline void writeLE16(Print& o, uint16_t v) {
  o.write(uint8_t(v & 0xFF));
  o.write(uint8_t((v >> 8) & 0xFF));
}
inline void writeLE32(Print& o, uint32_t v) {
  o.write(uint8_t(v & 0xFF));
  o.write(uint8_t((v >> 8) & 0xFF));
  o.write(uint8_t((v >> 16) & 0xFF));
  o.write(uint8_t((v >> 24) & 0xFF));
}

void writeBmpHeader(Print& out, int width, int height, int bmpRowBytes) {
  const uint32_t pixelDataSize = uint32_t(bmpRowBytes) * uint32_t(height);
  const uint32_t headerSize = 14 + 40 + 8;
  const uint32_t fileSize = headerSize + pixelDataSize;
  out.write('B'); out.write('M');
  writeLE32(out, fileSize);
  writeLE16(out, 0); writeLE16(out, 0);
  writeLE32(out, headerSize);
  writeLE32(out, 40);
  writeLE32(out, uint32_t(width));
  writeLE32(out, uint32_t(-height));
  writeLE16(out, 1);
  writeLE16(out, 1);
  writeLE32(out, 0);
  writeLE32(out, pixelDataSize);
  writeLE32(out, 2835); writeLE32(out, 2835);
  writeLE32(out, 2); writeLE32(out, 0);
  out.write((uint8_t)0);   out.write((uint8_t)0);   out.write((uint8_t)0);   out.write((uint8_t)0);
  out.write((uint8_t)255); out.write((uint8_t)255); out.write((uint8_t)255); out.write((uint8_t)0);
}

// Draw callback state — passed via TIFFG4::setUserPointer.
struct DrawCtx {
  Print* out;
  int width;
  int bmpRowBytes;
  bool anyRowFailed;
  bool headerWritten;
  bool invertBits;  // set true if source photometric is WhiteIsZero
};

// One row at a time. Convert G4 1bpp row to BMP 1bpp row (with padding +
// optional bit inversion) and write to Print. TIFF_G4 emits pixel-source
// bits into pDraw->pPixels; the caller-provided BMP palette is
// {0=black, 1=white}, so if the source uses 1=black we invert.
void tiffDraw(TIFFDRAW* pDraw) {
  auto* ctx = static_cast<DrawCtx*>(pDraw->pUser);
  if (!ctx || ctx->anyRowFailed) return;

  // 1-bit output rows only.
  if (pDraw->ucPixelType != TIFF_PIXEL_1BPP) {
    LOG_ERR(TAG, "unexpected pixel type %u in draw callback", (unsigned)pDraw->ucPixelType);
    ctx->anyRowFailed = true;
    return;
  }

  const int width = ctx->width;
  const int copyBytes = (width + 7) / 8;
  static uint8_t rowBuf[512];  // 4096 px max width; ample for e-ink panel
  if (size_t(ctx->bmpRowBytes) > sizeof(rowBuf)) {
    ctx->anyRowFailed = true;
    return;
  }
  const uint8_t* src = pDraw->pPixels;
  if (ctx->invertBits) {
    for (int x = 0; x < copyBytes; x++) rowBuf[x] = uint8_t(~src[x]);
  } else {
    std::memcpy(rowBuf, src, copyBytes);
  }
  for (int x = copyBytes; x < ctx->bmpRowBytes; x++) rowBuf[x] = 0xFF;
  if (ctx->out->write(rowBuf, size_t(ctx->bmpRowBytes)) != size_t(ctx->bmpRowBytes)) {
    ctx->anyRowFailed = true;
  }
}

}  // namespace

bool G4ToBmpConverter::g4FileToBmpStream(snapix::fsx::IFsFile& in, Print& bmpOut,
                                          const std::function<bool()>& shouldAbort) {
  if (!in) { LOG_ERR(TAG, "input file not open"); return false; }

  // Slurp the whole file — bitbank2's openTIFF wants a contiguous byte
  // buffer. G4 TIFFs at our target resolution are 500 B - 5 KB, so
  // holding the whole thing is cheap and simpler than the callback API.
  const uint32_t srcSize = in.size();
  if (srcSize == 0 || srcSize > 128 * 1024) {
    LOG_ERR(TAG, "input file size out of range: %u", (unsigned)srcSize);
    return false;
  }
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[srcSize]);
  if (!buf) {
    LOG_ERR(TAG, "OOM slurping %u-byte input; free=%u largest=%u",
            (unsigned)srcSize, (unsigned)ESP.getFreeHeap(),
            (unsigned)ESP.getMaxAllocHeap());
    return false;
  }
  uint32_t got = 0;
  while (got < srcSize) {
    int n = in.read(buf.get() + got, srcSize - got);
    if (n <= 0) break;
    got += n;
  }
  if (got != srcSize) {
    LOG_ERR(TAG, "short read: got %u of %u", (unsigned)got, (unsigned)srcSize);
    return false;
  }
  if (shouldAbort && shouldAbort()) {
    LOG_ERR(TAG, "aborted after read");
    return false;
  }

  // Heap-allocate TIFFG4 — its private TIFFIMAGE struct is ~13 KB
  // (2×MAX_IMAGE_WIDTH int16_t arrays + buffers). Too big for a task
  // stack; not needed after decode, so plain heap is fine.
  auto tiff = std::make_unique<TIFFG4>();
  if (!tiff) {
    LOG_ERR(TAG, "OOM allocating TIFFG4");
    return false;
  }

  if (!tiff->openTIFF(buf.get(), int(srcSize), tiffDraw)) {
    LOG_ERR(TAG, "openTIFF failed err=%d", tiff->getLastError());
    return false;
  }
  const int width = tiff->getWidth();
  const int height = tiff->getHeight();
  if (width <= 0 || height <= 0) {
    LOG_ERR(TAG, "invalid dimensions %dx%d", width, height);
    tiff->close();
    return false;
  }

  const int bmpRowBytes = ((width + 31) / 32) * 4;

  DrawCtx ctx;
  ctx.out = &bmpOut;
  ctx.width = width;
  ctx.bmpRowBytes = bmpRowBytes;
  ctx.anyRowFailed = false;
  ctx.headerWritten = true;
  // libtiff/G4 fax is typically PhotometricInterpretation=0 (WhiteIsZero:
  // 1 in source = black), same as JBIG2. Our BMP palette is {0=black,
  // 1=white}, so a source "1" must land as BMP palette-index 0.
  // Solution: invert bits on write.
  ctx.invertBits = true;

  writeBmpHeader(bmpOut, width, height, bmpRowBytes);

  tiff->setUserPointer(&ctx);
  // decode() returns pPage->iError from the underlying Decode() — 0 =
  // TIFF_SUCCESS, non-zero = error code. The public header comment above
  // TIFFG4::decode() lies about "1 = good, 0 = error"; the C code
  // (tiffg4.c line 1711 `return pPage->iError`) is authoritative.
  const int rc = tiff->decode();
  tiff->close();
  if (rc != 0) {
    LOG_ERR(TAG, "decode returned err=%d", rc);
    return false;
  }
  if (ctx.anyRowFailed) {
    LOG_ERR(TAG, "row-write failed mid-decode");
    return false;
  }
  return true;
}
