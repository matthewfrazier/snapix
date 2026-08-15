// Filesystem bridge: FsHandle + FsMan.
//
// The chapter-render pipeline (EpubChapterParser, ChapterHtmlSlimParser,
// CssParser) reads and writes files whose storage backend depends on the
// path prefix — book source may live on SD, but the derived `/cache/…`
// intermediates live on LittleFS (moved from SD in v2.0.60, see
// PageCache.cpp CACHE_FILE_VERSION comment). Historically those callers
// hard-referenced SdMan+FsFile, which silently failed on `/cache/…` writes
// once the migration happened (worked only because SD cards happened to
// contain a `/cache/` dir too). FsMan does the routing so callers don't
// have to know.
//
// Routing rules:
//   * "lfs:PATH"    → LittleFS.open("PATH", …)
//   * "/cache/…"    → LittleFS.open(path, …)          [migrated in v2.0.60]
//   * everything else → SdMan (SD card via SdFat)
//
// Adding backends later is a two-file change (FsBridge.h + .cpp).

#pragma once

// LittleFS.h must precede SdFat to avoid FILE_READ/FILE_WRITE redefinition.
#include <LittleFS.h>
#include <FS.h>
#include <Print.h>
#include <SdFat.h>

#include "FsRoutingRules.h"  // shared prefix classifier (also used by test mock + routing test)

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>

namespace snapix {
namespace fsx {

// Uniform file handle. The method set is the subset of the SdFat FsFile /
// Arduino fs::File surface that the chapter-render pipeline actually uses;
// widen it as new call sites migrate.
//
// Allocation: IFsFile instances go through a fixed static slab (see
// FsBridge.cpp). Open/close cycles reuse the same slots, so file opens
// do not fragment the general heap. The general heap fallback still
// works if the slab is momentarily exhausted.
class IFsFile {
 public:
  static void* operator new(std::size_t sz);
  static void operator delete(void* p) noexcept;

  virtual ~IFsFile() = default;
  virtual explicit operator bool() const = 0;
  virtual void close() = 0;
  virtual uint32_t size() = 0;
  virtual int available() = 0;
  virtual uint32_t position() = 0;
  virtual bool seek(uint32_t pos) = 0;
  virtual int read(void* buf, size_t n) = 0;
  // Single-byte read: returns -1 on EOF/error, else 0..255.
  virtual int read() = 0;
  virtual size_t write(const uint8_t* buf, size_t n) = 0;
  virtual size_t write(uint8_t b) = 0;
  virtual bool isDirectory() = 0;
  // Callers that need to pass the file to a Print-accepting API (e.g.
  // Epub::readItemContentsToStream) borrow this reference; ownership stays
  // with the FsHandle and the reference is invalidated by close().
  virtual Print& asPrint() = 0;

  // -- directory iteration --------------------------------------------------
  // Only meaningful when isDirectory(). openNextFile() walks entries once,
  // returning nullptr at the end; name() fills `buf` with the entry's leaf
  // name (not a full path) and returns false if unavailable.
  //
  // These exist so callers that list directories — the web file manager, and
  // WebDAV PROPFIND — can be backend-agnostic. Without them such callers had
  // to reach past the router straight to SdFat, which silently broke on
  // SD-less units and would bypass the books/cache split.
  virtual std::unique_ptr<IFsFile> openNextFile() = 0;
  virtual bool name(char* buf, size_t len) = 0;
};

using FsHandle = std::unique_ptr<IFsFile>;

// The user-facing books volume (partition label "books"), mounted by main.cpp
// at boot. Separate from the stock `LittleFS` global, which owns the "spiffs"
// partition where the reader keeps its unbounded page/image cache. The split
// is physical so neither can starve the other — see partitions.csv.
//
// Prefer routing through FsManager rather than touching this directly; it is
// exposed for the mount call and for directory iteration, which FsManager
// does not wrap.
extern fs::LittleFSFS BooksFS;

// Backend + backend-relative path for an internal-flash path. Books paths land
// on BooksFS with the `lfs:/books` segment stripped (that instance is mounted
// at its own base path); everything else lands on the reader volume.
struct LfsTarget {
  fs::LittleFSFS& fs;
  const char* path;
};
inline LfsTarget lfsTargetFor(const char* path) {
  if (isBooksPath(path)) return {BooksFS, booksRelativePath(path)};
  return {LittleFS, stripLfsPrefix(path)};
}

// Adopt an already-open SdFat FsFile into an FsHandle. Lets code paths that
// still open through SdMan directly (Fb2's image pipeline, cover extraction)
// hand a file off to APIs that now take IFsFile& — without a wholesale
// migration of the caller. The FsHandle takes ownership; the source FsFile
// is left in a moved-from state.
FsHandle adoptSdFile(FsFile&& f);

// Router. Prefix rules documented at top of file.
class FsManager {
 public:
  // `tag` is a short module label used only for log lines (matches the
  // SdMan tag convention: "EPUB", "EHP", "CSS", …).
  FsHandle openForRead(const char* tag, const char* path);
  FsHandle openForRead(const char* tag, const std::string& path) {
    return openForRead(tag, path.c_str());
  }
  FsHandle openForWrite(const char* tag, const char* path);
  FsHandle openForWrite(const char* tag, const std::string& path) {
    return openForWrite(tag, path.c_str());
  }
  bool exists(const char* path);
  bool exists(const std::string& path) { return exists(path.c_str()); }
  bool remove(const char* path);
  bool remove(const std::string& path) { return remove(path.c_str()); }
  bool rename(const char* from, const char* to);
  // Recursive mkdir on a directory path. Idempotent; returns true if the
  // directory exists at return time. Routes by prefix like the rest of the
  // API. openForWrite calls this on the parent automatically, so callers
  // only need mkdirs() when they want a directory that has no file yet.
  bool mkdirs(const char* dirPath);
  bool mkdirs(const std::string& dirPath) { return mkdirs(dirPath.c_str()); }
  // Remove a single empty directory. Non-recursive on both backends —
  // callers that want a tree walk it themselves.
  bool rmdir(const char* dirPath);
  bool rmdir(const std::string& dirPath) { return rmdir(dirPath.c_str()); }

  // True if the routing rules send this path to LittleFS. Exposed mostly
  // for tests and for the rare caller that needs to skip a shared-bus
  // lock it would otherwise take. Delegates to the shared classifier so
  // prod/mock/test can't drift.
  static bool isLittleFsPath(const char* path) { return ::snapix::fsx::isLittleFsPath(path); }

  static FsManager& getInstance() {
    static FsManager instance;
    return instance;
  }

 private:
  FsManager() = default;
};

}  // namespace fsx
}  // namespace snapix

#define FsMan ::snapix::fsx::FsManager::getInstance()
