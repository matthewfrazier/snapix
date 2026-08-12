#include "Jbig2ToBmpConverter.h"

#include <Arduino.h>  // ESP.getFreeHeap / getMaxAllocHeap for alloc-failure diagnostics
#include <Logging.h>
#include <Print.h>

#include <cstdlib>
#include <cstring>
#include <memory>

// jbig2dec is C — include with C linkage explicit.
extern "C" {
#include "jbig2dec/jbig2.h"
}

#define TAG "JBIG2"

namespace {

// -- Shared decode arena ----------------------------------------------------
// A bump allocator over a boot-time-preallocated block. jbig2dec's peak
// allocation pattern (34 KB page bitmap + 64 KB context stats) fragments
// the general heap enough that the second alloc fails under normal reader
// heap pressure — measured on-device: 122 KB free at probe start
// collapsed to 27 KB free / 14 KB largest by the time the stats alloc
// fired. Routing all jbig2 allocs through one contiguous arena eliminates
// the fragmentation.
//
// Reset (g_arena_used = 0) happens at the start of each decode, so
// allocations LIFO-stack rather than persist across decodes.

constexpr uint32_t kArenaMagic = 0x4A423200;  // 'JB2\0'

struct BlockHeader {
  uint32_t magic;  // kArenaMagic if this block came from the arena
  uint32_t size;   // requested user size (excludes header)
};

static uint8_t* g_arena_base = nullptr;
static size_t g_arena_capacity = 0;
static size_t g_arena_used = 0;
static size_t g_arena_high_water = 0;  // peak `used` observed across all decodes

inline size_t alignUp8(size_t n) { return (n + 7u) & ~size_t(7u); }

void* arenaAlloc(size_t sz) {
  if (!g_arena_base) return nullptr;
  const size_t need = alignUp8(sizeof(BlockHeader) + sz);
  if (g_arena_used + need > g_arena_capacity) return nullptr;
  auto* h = reinterpret_cast<BlockHeader*>(g_arena_base + g_arena_used);
  h->magic = kArenaMagic;
  h->size = uint32_t(sz);
  g_arena_used += need;
  if (g_arena_used > g_arena_high_water) g_arena_high_water = g_arena_used;
  return reinterpret_cast<uint8_t*>(h) + sizeof(BlockHeader);
}

bool arenaOwns(const void* p) {
  if (!p || !g_arena_base) return false;
  const auto* bp = static_cast<const uint8_t*>(p);
  return bp >= g_arena_base + sizeof(BlockHeader)
      && bp <  g_arena_base + g_arena_capacity;
}

void arenaReset() { g_arena_used = 0; }

// Router: try arena first, fall through to std::malloc on exhaustion.
// The header lets `free`/`realloc` route the pointer back to the right
// underlying allocator.
void* jbig2Alloc(Jbig2Allocator*, size_t sz) {
  if (void* p = arenaAlloc(sz)) return p;
  void* p = std::malloc(sz);
  if (!p) {
    LOG_ERR(TAG, "malloc(%u) failed; free=%u largest=%u arena=%u/%u",
            (unsigned)sz, (unsigned)ESP.getFreeHeap(),
            (unsigned)ESP.getMaxAllocHeap(),
            (unsigned)g_arena_used, (unsigned)g_arena_capacity);
  }
  return p;
}

void jbig2Free(Jbig2Allocator*, void* p) {
  if (arenaOwns(p)) return;  // bump allocator resets globally
  std::free(p);
}

void* jbig2Realloc(Jbig2Allocator*, void* p, size_t sz) {
  if (!p) return jbig2Alloc(nullptr, sz);
  if (arenaOwns(p)) {
    auto* h = reinterpret_cast<BlockHeader*>(static_cast<uint8_t*>(p) - sizeof(BlockHeader));
    if (h->magic != kArenaMagic) {
      // Corrupt or foreign; fall through to std.
      return std::realloc(p, sz);
    }
    const size_t old_sz = h->size;
    if (sz <= old_sz) {
      h->size = uint32_t(sz);
      return p;
    }
    // Tail-extension in place if this is the last-allocated block.
    const size_t old_total = alignUp8(sizeof(BlockHeader) + old_sz);
    const bool is_tail = (reinterpret_cast<uint8_t*>(h) + old_total)
                        == (g_arena_base + g_arena_used);
    if (is_tail) {
      const size_t new_total = alignUp8(sizeof(BlockHeader) + sz);
      if (g_arena_used - old_total + new_total <= g_arena_capacity) {
        g_arena_used = g_arena_used - old_total + new_total;
        if (g_arena_used > g_arena_high_water) g_arena_high_water = g_arena_used;
        h->size = uint32_t(sz);
        return p;
      }
    }
    // Otherwise: allocate fresh (arena or heap), copy, orphan old block.
    void* np = jbig2Alloc(nullptr, sz);
    if (!np) return nullptr;
    std::memcpy(np, p, old_sz);
    return np;
  }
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
  // Route to our LOG_* macros. Everything at INFO or below is just noise
  // during normal decode (header parses, page starts). Only WARN/FATAL
  // matter for correctness triage.
  if (severity >= JBIG2_SEVERITY_WARNING) {
    LOG_ERR(TAG, "%s", msg);
  } else {
    LOG_DBG(TAG, "%s", msg);
  }
}

// 1-bit BMP header. Same layout convention as JpegToBmpConverter uses.
// Rows must be 4-byte aligned (BMP requirement); jbig2dec's stride is
// byte-aligned so we may need per-row padding.
void writeLE16(Print& out, uint16_t v) {
  out.write(uint8_t(v & 0xFF));
  out.write(uint8_t((v >> 8) & 0xFF));
}
void writeLE32(Print& out, uint32_t v) {
  out.write(uint8_t(v & 0xFF));
  out.write(uint8_t((v >> 8) & 0xFF));
  out.write(uint8_t((v >> 16) & 0xFF));
  out.write(uint8_t((v >> 24) & 0xFF));
}

// Emit a 1-bit BMP with palette {0=black, 1=white} for the given W×H image.
void writeBmpHeader(Print& out, int width, int height, int bmpRowBytes) {
  const uint32_t pixelDataSize = uint32_t(bmpRowBytes) * uint32_t(height);
  const uint32_t headerSize = 14 + 40 + 8;  // file + info + 2-entry palette
  const uint32_t fileSize = headerSize + pixelDataSize;
  // BITMAPFILEHEADER
  out.write('B');
  out.write('M');
  writeLE32(out, fileSize);
  writeLE16(out, 0);
  writeLE16(out, 0);
  writeLE32(out, headerSize);
  // BITMAPINFOHEADER
  writeLE32(out, 40);
  writeLE32(out, uint32_t(width));
  writeLE32(out, uint32_t(-height));  // negative = top-down
  writeLE16(out, 1);                   // planes
  writeLE16(out, 1);                   // bpp
  writeLE32(out, 0);                   // BI_RGB, no compression
  writeLE32(out, pixelDataSize);
  writeLE32(out, 2835);                // 72 dpi
  writeLE32(out, 2835);
  writeLE32(out, 2);                   // clrUsed
  writeLE32(out, 0);                   // clrImportant
  // Palette (BGRA order in BMP). Index 0 = black, index 1 = white.
  out.write((uint8_t)0);  out.write((uint8_t)0);  out.write((uint8_t)0);  out.write((uint8_t)0);
  out.write((uint8_t)255); out.write((uint8_t)255); out.write((uint8_t)255); out.write((uint8_t)0);
}

}  // namespace

void Jbig2ToBmpConverter::warmup(size_t size) {
  if (g_arena_base) {
    if (size <= g_arena_capacity) return;  // already have at least this much
    // Grow: free the old block and allocate a bigger one. Only safe at
    // boot before any decode has run.
    std::free(g_arena_base);
    g_arena_base = nullptr;
    g_arena_capacity = 0;
    g_arena_used = 0;
    g_arena_high_water = 0;
  }
  g_arena_base = static_cast<uint8_t*>(std::malloc(size));
  if (!g_arena_base) {
    LOG_ERR(TAG, "warmup(%u) failed; free=%u largest=%u",
            (unsigned)size, (unsigned)ESP.getFreeHeap(),
            (unsigned)ESP.getMaxAllocHeap());
    return;
  }
  g_arena_capacity = size;
  g_arena_used = 0;
  LOG_INF(TAG, "arena ready: %u bytes (free after=%u largest after=%u)",
          (unsigned)size, (unsigned)ESP.getFreeHeap(),
          (unsigned)ESP.getMaxAllocHeap());
}

size_t Jbig2ToBmpConverter::arenaFreeBytes() {
  return g_arena_base ? (g_arena_capacity - g_arena_used) : 0;
}

size_t Jbig2ToBmpConverter::arenaCapacity() { return g_arena_capacity; }

bool Jbig2ToBmpConverter::jbig2FileToBmpStream(snapix::fsx::IFsFile& in, Print& bmpOut,
                                                const std::function<bool()>& shouldAbort) {
  if (!in) {
    LOG_ERR(TAG, "input file not open");
    return false;
  }

  // Reset arena between decodes — bump allocator has no per-block free.
  // (No-op if warmup() was never called, which is the current default —
  // pinning a large arena at boot starved other subsystems' working
  // budget, per the v2.0.66 JpegToBmpConverter warmup removal note.)
  arenaReset();

  Jbig2Ctx* ctx = jbig2_ctx_new(&kAllocator, JBIG2_OPTIONS_EMBEDDED,
                                 /*global_ctx=*/nullptr, jbig2ErrorCallback, nullptr);
  if (!ctx) {
    LOG_ERR(TAG, "jbig2_ctx_new failed");
    return false;
  }

  // Slurp the file into ONE buffer, feed in a single jbig2_data_in call.
  // The decoder's internal ctx->buf realloc-grows on every chunk feed —
  // pushing many small chunks fragmented the heap enough that the 64 KB
  // arithmetic-context table alloc failed (measured on-device: 122 KB free
  // + 106 KB largest at probe start → 27 KB free + 14 KB largest at the
  // failing alloc). Feeding once lets jbig2_data_in size ctx->buf right
  // the first time.
  const uint32_t srcSize = in.size();
  if (srcSize == 0) {
    LOG_ERR(TAG, "input file is empty");
    jbig2_ctx_free(ctx);
    return false;
  }
  std::unique_ptr<uint8_t[]> whole(new (std::nothrow) uint8_t[srcSize]);
  if (!whole) {
    LOG_ERR(TAG, "OOM slurping %u-byte input", (unsigned)srcSize);
    jbig2_ctx_free(ctx);
    return false;
  }
  uint32_t got = 0;
  while (got < srcSize) {
    int n = in.read(whole.get() + got, srcSize - got);
    if (n <= 0) break;
    got += n;
  }
  if (got != srcSize) {
    LOG_ERR(TAG, "short read: got %u of %u bytes", (unsigned)got, (unsigned)srcSize);
    jbig2_ctx_free(ctx);
    return false;
  }
  if (shouldAbort && shouldAbort()) {
    LOG_ERR(TAG, "aborted after read");
    jbig2_ctx_free(ctx);
    return false;
  }
  if (jbig2_data_in(ctx, whole.get(), size_t(srcSize)) < 0) {
    LOG_ERR(TAG, "jbig2_data_in rejected the stream");
    jbig2_ctx_free(ctx);
    return false;
  }
  // The slurp buffer can be freed now — the decoder has copied what it
  // needs into ctx->buf. Do it explicitly so the 64 KB stats alloc doesn't
  // fight for the same space.
  whole.reset();

  // Encoders that emit sequential (non-random-access) streams like
  // jbig2enc's `-p` flag rely on end-of-file to close the page — invoke
  // the completion hook explicitly since we don't have a T.88 EOS segment.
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

  // Serialise to 1-bit BMP. Jbig2Image is 1bpp packed rows (byte stride);
  // BMP wants 4-byte row alignment. Compute pad and emit per-row.
  //
  // Bit convention: JBIG2 stores 1 = foreground (black); BMP with palette
  // {black,white} means index 0 = black. So we need to INVERT bits so a
  // JBIG2 "1" pixel picks palette index 0. Simpler: swap palette so
  // index 1 = black. But standard BMP viewers assume {black,white} — we
  // invert bytes on write instead. Snapix's e-paper pipeline already
  // handles this convention (see JpegToBmpConverter writeBmpHeader1bit).
  const int width = int(page->width);
  const int height = int(page->height);
  const int srcStride = int(page->stride);
  const int bmpRowBytes = ((width + 31) / 32) * 4;

  writeBmpHeader(bmpOut, width, height, bmpRowBytes);

  uint8_t rowBuf[512];  // 512*8 = 4096px max width — plenty for 800px panel
  if (size_t(bmpRowBytes) > sizeof(rowBuf)) {
    LOG_ERR(TAG, "image too wide (%d px, rowBytes=%d)", width, bmpRowBytes);
    jbig2_release_page(ctx, page);
    jbig2_ctx_free(ctx);
    return false;
  }

  for (int y = 0; y < height; y++) {
    const uint8_t* srcRow = page->data + size_t(y) * size_t(srcStride);
    // Invert (JBIG2 1 = black = index 0 in our palette).
    int copyBytes = (width + 7) / 8;
    for (int x = 0; x < copyBytes; x++) rowBuf[x] = uint8_t(~srcRow[x]);
    // Zero-pad up to 4-byte alignment.
    for (int x = copyBytes; x < bmpRowBytes; x++) rowBuf[x] = 0xFF;  // white fill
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
