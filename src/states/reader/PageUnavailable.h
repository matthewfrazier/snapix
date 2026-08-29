// Why a reader page could not be shown, and how to say so on screen.
//
// The reader had one message — "Failed to load page" — for several unrelated
// causes, and discarded which one applied. On a device with no console
// attached that is unactionable: a page past the end of a section, a cache
// object that was never built, and a read that failed under memory pressure
// all look identical, and only the first is benign.
//
// Pure and header-only on purpose. The failures it describes only reproduce
// on-device, so the formatting has to be verifiable off-device — see
// test/unit/reader/PageUnavailableTest.cpp. Same reasoning as FsRoutingRules.h.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace snapix {
namespace reader {

enum class PageUnavailable : uint8_t {
  None = 0,          // page is available
  NoCache,           // no PageCache object exists for this section
  PageOutOfRange,    // cache is complete and the page is past its end
  LoadReturnedNull,  // cache claimed the page, reading it back failed
};

// Everything worth knowing at the moment of failure. Heap figures are
// included because a page load that fails under memory pressure is a
// different bug from one that fails because the page does not exist, and the
// two are indistinguishable without them.
struct PageUnavailableContext {
  PageUnavailable reason = PageUnavailable::None;
  int spineIndex = 0;
  uint32_t pageNum = 0;
  uint32_t cachedPages = 0;
  bool partial = false;
  uint32_t freeHeap = 0;
  uint32_t largestBlock = 0;
};

inline const char* pageUnavailableCause(PageUnavailable reason) {
  switch (reason) {
    case PageUnavailable::None: return "ok";
    case PageUnavailable::NoCache: return "no cache";
    case PageUnavailable::PageOutOfRange: return "past end";
    case PageUnavailable::LoadReturnedNull: return "read failed";
  }
  return "unknown";
}

// Render the failure into `buf`. Returns the number of characters written,
// excluding the terminator; always null-terminates when len > 0. Truncates
// rather than overrunning — this draws into a fixed on-screen line, so an
// overrun would corrupt the framebuffer instead of reporting the error it
// was called for.
inline size_t describePageUnavailable(const PageUnavailableContext& ctx, char* buf, size_t len) {
  if (!buf || len == 0) return 0;

  const int n = snprintf(buf, len, "%s: sec %d pg %u of %u%s, heap %u/%u",
                         pageUnavailableCause(ctx.reason), ctx.spineIndex,
                         static_cast<unsigned>(ctx.pageNum), static_cast<unsigned>(ctx.cachedPages),
                         ctx.partial ? " partial" : "", static_cast<unsigned>(ctx.freeHeap),
                         static_cast<unsigned>(ctx.largestBlock));
  if (n < 0) {
    buf[0] = '\0';
    return 0;
  }
  // snprintf reports what it *would* have written; clamp to what it did.
  return (static_cast<size_t>(n) >= len) ? len - 1 : static_cast<size_t>(n);
}

}  // namespace reader
}  // namespace snapix
