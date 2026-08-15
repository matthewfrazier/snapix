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

  // --- books partition -----------------------------------------------------
  // Internal flash is split in two: a `books` partition the user fills, and a
  // `spiffs` partition the reader owns for its unbounded cache. The split is
  // physical so a full book shelf cannot starve the cache (or vice versa).
  // Path scheme is unchanged — `lfs:/books/…` simply selects the other
  // backend, so every existing caller keeps working.
  using snapix::fsx::booksRelativePath;
  using snapix::fsx::isBooksPath;

  runner.expectTrue(isBooksPath("lfs:/books/a.epub"), "lfs:/books/… is the books partition");
  runner.expectTrue(isBooksPath("lfs:/books"), "lfs:/books exact is the books partition");
  runner.expectTrue(isBooksPath("lfs:/books/"), "lfs:/books/ trailing slash");

  runner.expectFalse(isBooksPath("lfs:/cache/x"), "cache stays on the reader partition");
  runner.expectFalse(isBooksPath("lfs:/booksxyz/a.epub"), "lfs:/booksxyz is NOT a books prefix");
  runner.expectFalse(isBooksPath("/books/a.epub"), "bare /books is still SD, not the partition");
  runner.expectFalse(isBooksPath(""), "empty path is not books");
  runner.expectFalse(isBooksPath(nullptr), "null path is not books");

  // A books path must remain classified as LittleFS — the two predicates are
  // layered, not exclusive.
  runner.expectTrue(isLittleFsPath("lfs:/books/a.epub"), "books paths are still LittleFS paths");

  // Relative path handed to the books-partition FS instance (mounted at its
  // own base path, so the `lfs:/books` segment must come off).
  runner.expectEqual("/a.epub", booksRelativePath("lfs:/books/a.epub"), "strips lfs:/books prefix");
  runner.expectEqual("/sub/a.epub", booksRelativePath("lfs:/books/sub/a.epub"), "strips on nested path");
  runner.expectEqual("/", booksRelativePath("lfs:/books"), "bare books root becomes /");
  runner.expectEqual("/", booksRelativePath("lfs:/books/"), "books root with slash becomes /");

  // --- request-path normalization -----------------------------------------
  // The web/WebDAV layer normalizes caller-supplied paths before handing them
  // to the router. The naive "if it doesn't start with / prepend one" form
  // turns "lfs:/books" into "/lfs:/books", which the classifier then routes to
  // SD — the whole internal-flash volume becomes unaddressable from the web
  // UI. Normalization has to leave the scheme prefix at position 0.
  using snapix::fsx::normalizeRequestPath;

  runner.expectEqual("lfs:/books", normalizeRequestPath("lfs:/books"), "lfs: prefix survives normalization");
  runner.expectEqual("lfs:/books", normalizeRequestPath("lfs:/books/"), "trailing slash trimmed under lfs:");
  runner.expectEqual("lfs:/", normalizeRequestPath("lfs:/"), "lfs: root keeps its slash");
  runner.expectEqual("lfs:/", normalizeRequestPath("lfs:"), "bare lfs: gains a root slash");
  runner.expectEqual("lfs:/books/a.epub", normalizeRequestPath("lfs:books/a.epub"),
                     "missing slash inserted after the scheme, not before it");
  runner.expectTrue(snapix::fsx::isLittleFsPath(normalizeRequestPath("lfs:/books/").c_str()),
                    "normalized books path still routes to LittleFS");

  runner.expectEqual("/", normalizeRequestPath("/"), "SD root unchanged");
  runner.expectEqual("/sub", normalizeRequestPath("/sub/"), "trailing slash trimmed on SD");
  runner.expectEqual("/sub", normalizeRequestPath("sub"), "leading slash added on SD");
  runner.expectEqual("/", normalizeRequestPath(""), "empty path becomes root");

  return runner.allPassed() ? 0 : 1;
}
