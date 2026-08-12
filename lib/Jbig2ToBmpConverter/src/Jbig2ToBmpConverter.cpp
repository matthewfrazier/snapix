#include "Jbig2ToBmpConverter.h"

#include <Arduino.h>  // ESP.getFreeHeap / getMaxAllocHeap — diagnostic only
#include <Logging.h>
#include <Print.h>

#include <cstdlib>
#include <cstring>

// jbig2dec is C — include with C linkage explicit.
extern "C" {
#include "jbig2dec/jbig2.h"
}

#define TAG "JBIG2"

namespace {

// -- Allocator + error callback --------------------------------------------
// Deliberately plain-malloc — earlier iterations tried a 96 KB bump-arena
// warmup and a 64 KB static stats buffer; both starved other reader
// subsystems (mirrors v2.0.66 JpegToBmpConverter warmup removal). The
// real fix for the 64 KB GBTEMPLATE=0 stats alloc that keeps failing in
// reader context is jbig2enc-side: emit template 3 (stats table drops to
// 1 KB). See .traces/trace-jbig2-firmware-20260810/TRACE.md.
//
// The failed-alloc log line is kept — it's the fastest signal when the
// stats alloc trips again during in-context decode.

void* jbig2Alloc(Jbig2Allocator*, size_t sz) {
  void* p = std::malloc(sz);
  if (!p) {
    LOG_ERR(TAG, "malloc(%u) failed; free=%u largest=%u",
            (unsigned)sz, (unsigned)ESP.getFreeHeap(),
            (unsigned)ESP.getMaxAllocHeap());
  }
  return p;
}

void jbig2Free(Jbig2Allocator*, void* p) { std::free(p); }

void* jbig2Realloc(Jbig2Allocator*, void* p, size_t sz) {
  void* r = std::realloc(p, sz);
  if (!r && sz > 0) {
    LOG_ERR(TAG, "realloc(%u) failed; free=%u largest=%u",
            (unsigned)sz, (unsigned)ESP.getFreeHeap(),
            (unsigned)ESP.getMaxAllocHeap());
  }
  return r;
}

Jbig2Allocator kAllocator{jbig2Alloc, jbig2Free, jbig2Realloc};

void jbig2ErrorCallback(void* /*data*/, const char* msg, Jbig2Severity severity, uint32_t /*seg*/) {
  if (severity >= JBIG2_SEVERITY_WARNING) LOG_ERR(TAG, "%s", msg);
  else                                     LOG_DBG(TAG, "%s", msg);
}

// -- 1-bit BMP writer ------------------------------------------------------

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

// 1-bit BMP with palette {0=black, 1=white}. Top-down via negative height.
void writeBmpHeader(Print& out, int width, int height, int bmpRowBytes) {
  const uint32_t pixelDataSize = uint32_t(bmpRowBytes) * uint32_t(height);
  const uint32_t headerSize = 14 + 40 + 8;  // file + info + 2-entry palette
  const uint32_t fileSize = headerSize + pixelDataSize;
  out.write('B'); out.write('M');
  writeLE32(out, fileSize);
  writeLE16(out, 0); writeLE16(out, 0);
  writeLE32(out, headerSize);
  writeLE32(out, 40);
  writeLE32(out, uint32_t(width));
  writeLE32(out, uint32_t(-height));  // negative height = top-down
  writeLE16(out, 1);                   // planes
  writeLE16(out, 1);                   // bpp
  writeLE32(out, 0);                   // BI_RGB
  writeLE32(out, pixelDataSize);
  writeLE32(out, 2835); writeLE32(out, 2835);  // 72 dpi
  writeLE32(out, 2); writeLE32(out, 0);        // 2-colour palette
  // Palette entries (BGRA per BMP spec).
  out.write((uint8_t)0);   out.write((uint8_t)0);   out.write((uint8_t)0);   out.write((uint8_t)0);
  out.write((uint8_t)255); out.write((uint8_t)255); out.write((uint8_t)255); out.write((uint8_t)0);
}

}  // namespace

bool Jbig2ToBmpConverter::jbig2FileToBmpStream(snapix::fsx::IFsFile& in, Print& bmpOut,
                                                const std::function<bool()>& shouldAbort) {
  if (!in) { LOG_ERR(TAG, "input file not open"); return false; }

  Jbig2Ctx* ctx = jbig2_ctx_new(&kAllocator, JBIG2_OPTIONS_EMBEDDED,
                                 /*global_ctx=*/nullptr, jbig2ErrorCallback, nullptr);
  if (!ctx) { LOG_ERR(TAG, "jbig2_ctx_new failed"); return false; }

  // Feed the stream to jbig2dec in bounded chunks so shouldAbort gets a
  // check point. The decoder maintains its own internal ctx->buf that
  // realloc-grows to hold copied source bytes; chunk size just affects
  // call frequency, not peak RAM.
  constexpr size_t kChunk = 512;
  uint8_t buf[kChunk];
  while (in.available()) {
    if (shouldAbort && shouldAbort()) {
      LOG_ERR(TAG, "aborted mid-feed");
      jbig2_ctx_free(ctx);
      return false;
    }
    int n = in.read(buf, kChunk);
    if (n <= 0) break;
    if (jbig2_data_in(ctx, buf, size_t(n)) < 0) {
      LOG_ERR(TAG, "jbig2_data_in rejected chunk (n=%d)", n);
      jbig2_ctx_free(ctx);
      return false;
    }
  }

  // jbig2enc's `-p` output has no trailing EOS segment — flush explicitly.
  if (jbig2_complete_page(ctx) < 0) {
    LOG_ERR(TAG, "jbig2_complete_page failed");
    jbig2_ctx_free(ctx);
    return false;
  }

  Jbig2Image* page = jbig2_page_out(ctx);
  if (!page || !page->data || page->width == 0 || page->height == 0) {
    LOG_ERR(TAG, "no page image after decode");
    if (page) jbig2_release_page(ctx, page);
    jbig2_ctx_free(ctx);
    return false;
  }

  // JBIG2 stores 1 = foreground (black); our BMP palette is {index 0 =
  // black, index 1 = white}. Invert bytes on write so a JBIG2 "1" pixel
  // picks palette index 0 (the black entry).
  const int width = int(page->width);
  const int height = int(page->height);
  const int srcStride = int(page->stride);
  const int bmpRowBytes = ((width + 31) / 32) * 4;  // BMP requires 4-byte row alignment

  uint8_t rowBuf[512];  // 512*8 = 4096 px max width — plenty for 800 px panel
  if (size_t(bmpRowBytes) > sizeof(rowBuf)) {
    LOG_ERR(TAG, "image too wide (%d px, rowBytes=%d)", width, bmpRowBytes);
    jbig2_release_page(ctx, page);
    jbig2_ctx_free(ctx);
    return false;
  }

  writeBmpHeader(bmpOut, width, height, bmpRowBytes);
  const int copyBytes = (width + 7) / 8;
  for (int y = 0; y < height; y++) {
    const uint8_t* srcRow = page->data + size_t(y) * size_t(srcStride);
    for (int x = 0; x < copyBytes; x++) rowBuf[x] = uint8_t(~srcRow[x]);
    for (int x = copyBytes; x < bmpRowBytes; x++) rowBuf[x] = 0xFF;
    if (bmpOut.write(rowBuf, size_t(bmpRowBytes)) != size_t(bmpRowBytes)) {
      LOG_ERR(TAG, "short write on row %d", y);
      jbig2_release_page(ctx, page);
      jbig2_ctx_free(ctx);
      return false;
    }
  }

  jbig2_release_page(ctx, page);
  jbig2_ctx_free(ctx);
  return true;
}
