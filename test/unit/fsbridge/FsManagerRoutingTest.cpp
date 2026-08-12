// FsManager path-routing tests. The FsBridge production abstraction is the
// only place that knows a `/cache/…` write should go to LittleFS instead of
// SD — get it wrong and text rendering falls back to blank-page loops (the
// v2.0.60 → v2.0.67 regression this abstraction fixed). This test locks in
// the classification so we notice if a well-meaning refactor swaps a prefix.
//
// Routing itself (which backend gets called) is exercised on-device; here
// we assert only the classification predicate, which is pure and portable.

#include "test_utils.h"

// The shared classifier used by production FsManager, the host-test mock,
// and this test — including it directly (not FsBridge.h) means the test
// pins the same predicate the router hits, with no ESP or SdFat deps.
#include "FsRoutingRules.h"

int main() {
  TestUtils::TestRunner runner("FsManager Routing");

  using snapix::fsx::isLittleFsPath;

  // Explicit lfs: prefix — always LittleFS regardless of what follows.
  runner.expectTrue(isLittleFsPath("lfs:/books/a.epub"), "lfs: prefix routes to LittleFS");
  runner.expectTrue(isLittleFsPath("lfs:/"), "lfs: bare root routes to LittleFS");
  runner.expectTrue(isLittleFsPath("lfs:anything"), "lfs: with no slash still routes");

  // /cache is the migrated page-cache root — LittleFS since v2.0.60.
  runner.expectTrue(isLittleFsPath("/cache"), "/cache exact routes to LittleFS");
  runner.expectTrue(isLittleFsPath("/cache/"), "/cache/ trailing slash routes to LittleFS");
  runner.expectTrue(isLittleFsPath("/cache/epub_123/chapters/1.src.html"),
                    "/cache/… descendant routes to LittleFS");

  // Everything else is SD.
  runner.expectFalse(isLittleFsPath("/books/a.epub"), "bare /books stays on SD");
  runner.expectFalse(isLittleFsPath("/.snapix/bookmarks/foo.bin"),
                     "/.snapix/… stays on SD (user data lives on SD)");
  runner.expectFalse(isLittleFsPath("/cachex/other"),
                     "/cachex is NOT a /cache prefix — routes to SD");
  runner.expectFalse(isLittleFsPath("/"), "SD root stays on SD");
  runner.expectFalse(isLittleFsPath(""), "empty path is not LittleFS");
  runner.expectFalse(isLittleFsPath(nullptr), "null path is not LittleFS");

  return runner.allPassed() ? 0 : 1;
}
