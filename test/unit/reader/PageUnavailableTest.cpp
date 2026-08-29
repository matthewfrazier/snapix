// The reader used to show a bare "Failed to load page" for every distinct
// cause: no cache object, a page past the end of a complete cache, or a
// section whose page count shrank under it. On a device with no console
// attached that message is unactionable — it does not say which page, which
// section, or why. These tests pin the diagnostic formatter that replaces it
// in non-release builds.
//
// The formatter is pure and header-only for exactly this reason: the failure
// it describes only reproduces on-device, so the string itself has to be
// verifiable off-device.

#include <string>

#include "PageUnavailable.h"
#include "test_utils.h"

static bool has(const char* hay, const char* needle) {
  return std::string(hay).find(needle) != std::string::npos;
}

int main() {
  TestUtils::TestRunner runner("Reader Page Unavailable");

  using snapix::reader::describePageUnavailable;
  using snapix::reader::PageUnavailable;
  using snapix::reader::PageUnavailableContext;

  char buf[192];

  // --- reason names -------------------------------------------------------
  // Each cause must be distinguishable in the rendered text. A reader that
  // says only "failed" sends you to the serial console; that is the bug.
  PageUnavailableContext ctx{};
  ctx.reason = PageUnavailable::NoCache;
  ctx.spineIndex = 3;
  ctx.pageNum = 7;
  describePageUnavailable(ctx, buf, sizeof(buf));
  runner.expectTrue(has(buf, "no cache"), "NoCache names the cause");
  runner.expectTrue(has(buf, "sec 3"), "NoCache reports the section");
  runner.expectTrue(has(buf, "pg 7"), "NoCache reports the page");

  ctx = PageUnavailableContext{};
  ctx.reason = PageUnavailable::PageOutOfRange;
  ctx.spineIndex = 2;
  ctx.pageNum = 9;
  ctx.cachedPages = 4;
  describePageUnavailable(ctx, buf, sizeof(buf));
  runner.expectTrue(has(buf, "past end"), "PageOutOfRange names the cause");
  runner.expectTrue(has(buf, "4"), "PageOutOfRange reports the cached page count");

  ctx = PageUnavailableContext{};
  ctx.reason = PageUnavailable::LoadReturnedNull;
  ctx.spineIndex = 1;
  ctx.pageNum = 0;
  describePageUnavailable(ctx, buf, sizeof(buf));
  runner.expectTrue(has(buf, "read failed"), "LoadReturnedNull names the cause");

  // --- heap is part of the diagnosis --------------------------------------
  // Page loads fail under memory pressure, and the cache trims itself when
  // the heap is tight. Without the heap figures on screen you cannot tell an
  // OOM from a genuinely missing page.
  ctx = PageUnavailableContext{};
  ctx.reason = PageUnavailable::LoadReturnedNull;
  ctx.freeHeap = 41234;
  ctx.largestBlock = 9000;
  describePageUnavailable(ctx, buf, sizeof(buf));
  runner.expectTrue(has(buf, "41234"), "reports free heap");
  runner.expectTrue(has(buf, "9000"), "reports largest block");

  // --- truncation safety --------------------------------------------------
  // This renders to a fixed on-screen line; a formatter that overruns would
  // corrupt the framebuffer rather than report the error it was called for.
  char tiny[12];
  ctx = PageUnavailableContext{};
  ctx.reason = PageUnavailable::PageOutOfRange;
  ctx.spineIndex = 123456;
  ctx.pageNum = 654321;
  ctx.cachedPages = 999999;
  ctx.freeHeap = 4294967295u;
  const size_t written = describePageUnavailable(ctx, tiny, sizeof(tiny));
  runner.expectTrue(written < sizeof(tiny), "never writes past the buffer");
  runner.expectTrue(tiny[sizeof(tiny) - 1] == '\0', "always null-terminates");

  // A zero-sized buffer must be a no-op rather than a write to buf[-1].
  runner.expectEq(size_t{0}, describePageUnavailable(ctx, buf, 0), "zero-length buffer writes nothing");
  runner.expectEq(size_t{0}, describePageUnavailable(ctx, nullptr, sizeof(buf)), "null buffer writes nothing");

  // --- None is not an error ----------------------------------------------
  ctx = PageUnavailableContext{};
  ctx.reason = PageUnavailable::None;
  describePageUnavailable(ctx, buf, sizeof(buf));
  runner.expectTrue(has(buf, "ok"), "None describes success, not a failure");

  return runner.allPassed() ? 0 : 1;
}
