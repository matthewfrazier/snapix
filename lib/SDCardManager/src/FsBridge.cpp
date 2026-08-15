#include "FsBridge.h"

#include <Logging.h>
#include <SDCardManager.h>

#include <cstddef>
#include <cstring>
#include <new>

#define TAG "FSBR"

namespace snapix {
namespace fsx {

// The books volume. Mounted by main.cpp against partition label "books";
// until then every operation on it fails closed, which is the safe default.
fs::LittleFSFS BooksFS;

namespace {

// Static slab allocator for IFsFile impls.
//
// The chapter-render pipeline opens and closes several small files per page
// (source-html read, source-html write, normalized-html read/write, image
// temp files). Each open used to malloc/free the concrete impl (~90 bytes)
// on the general heap; over a session the small blocks fragmented the free
// list badly (observed: 124 KB free / 106 KB largest at boot → 41 KB free /
// 11 KB largest after browsing a few chapters, with 30 free-list blocks).
// Chapter layout needs 7-10 KB contiguous, which is what started failing.
//
// The slab pins N fixed-size slots at BSS init and hands them out to
// operator new for the two IFsFile subclasses. Slots are reused, so
// steady-state heap allocations from file opens = 0. Slab exhaustion falls
// back to the heap (still correct, just with the old fragmentation risk —
// logged so we notice if N is too small).
constexpr size_t kSlabSlotCount = 6;
constexpr size_t kSlabSlotBytes = 128;  // >= sizeof(SdFsFile), sizeof(LfsFsFile); asserted at end of file
alignas(std::max_align_t) uint8_t g_slabStorage[kSlabSlotCount][kSlabSlotBytes];
bool g_slabInUse[kSlabSlotCount] = {false};
size_t g_slabOverflows = 0;

void* slabAlloc(size_t sz) {
  if (sz > kSlabSlotBytes) return nullptr;
  for (size_t i = 0; i < kSlabSlotCount; ++i) {
    if (!g_slabInUse[i]) {
      g_slabInUse[i] = true;
      return g_slabStorage[i];
    }
  }
  return nullptr;  // caller falls back to ::operator new
}

bool slabFree(void* p) {
  for (size_t i = 0; i < kSlabSlotCount; ++i) {
    if (p == g_slabStorage[i]) {
      g_slabInUse[i] = false;
      return true;
    }
  }
  return false;
}


// SD-backed FsFile impl. Every operation grabs the shared SPI bus via
// SdMan's own retry paths.
class SdFsFile : public IFsFile {
 public:
  explicit SdFsFile(FsFile&& f) : file_(std::move(f)) {}
  explicit operator bool() const override { return const_cast<FsFile&>(file_).operator bool(); }
  void close() override {
    if (file_) file_.close();
  }
  uint32_t size() override { return file_ ? static_cast<uint32_t>(file_.size()) : 0u; }
  int available() override { return file_ ? file_.available() : 0; }
  uint32_t position() override { return file_ ? static_cast<uint32_t>(file_.position()) : 0u; }
  bool seek(uint32_t pos) override { return file_ && file_.seek(pos); }
  int read(void* buf, size_t n) override {
    if (!file_) return -1;
    return file_.read(buf, n);
  }
  int read() override {
    if (!file_) return -1;
    return file_.read();
  }
  size_t write(const uint8_t* buf, size_t n) override {
    if (!file_) return 0;
    return file_.write(buf, n);
  }
  size_t write(uint8_t b) override {
    if (!file_) return 0;
    return file_.write(b);
  }
  bool isDirectory() override { return file_ && file_.isDirectory(); }
  Print& asPrint() override { return file_; }

  std::unique_ptr<IFsFile> openNextFile() override {
    if (!file_) return nullptr;
    FsFile next = file_.openNextFile();
    if (!next) return nullptr;
    return std::make_unique<SdFsFile>(std::move(next));
  }
  bool name(char* buf, size_t len) override {
    if (!file_ || !buf || len == 0) return false;
    return file_.getName(buf, len);
  }

 private:
  FsFile file_;
};

// LittleFS-backed fs::File impl. No SPI lock needed — the flash controller
// handles concurrency on the internal partition.
class LfsFsFile : public IFsFile {
 public:
  explicit LfsFsFile(fs::File&& f) : file_(std::move(f)) {}
  explicit operator bool() const override { return const_cast<fs::File&>(file_).operator bool(); }
  void close() override {
    if (file_) file_.close();
  }
  uint32_t size() override { return file_ ? static_cast<uint32_t>(file_.size()) : 0u; }
  int available() override { return file_ ? file_.available() : 0; }
  uint32_t position() override { return file_ ? static_cast<uint32_t>(file_.position()) : 0u; }
  bool seek(uint32_t pos) override { return file_ && file_.seek(pos); }
  int read(void* buf, size_t n) override {
    if (!file_) return -1;
    return file_.read(static_cast<uint8_t*>(buf), n);
  }
  int read() override {
    if (!file_) return -1;
    return file_.read();
  }
  size_t write(const uint8_t* buf, size_t n) override {
    if (!file_) return 0;
    return file_.write(buf, n);
  }
  size_t write(uint8_t b) override {
    if (!file_) return 0;
    return file_.write(b);
  }
  bool isDirectory() override { return file_ && file_.isDirectory(); }
  Print& asPrint() override { return file_; }  // fs::File → Stream → Print

  std::unique_ptr<IFsFile> openNextFile() override {
    if (!file_) return nullptr;
    fs::File next = file_.openNextFile();
    if (!next) return nullptr;
    return std::make_unique<LfsFsFile>(std::move(next));
  }
  bool name(char* buf, size_t len) override {
    if (!file_ || !buf || len == 0) return false;
    // fs::File::name() returns the leaf name for LittleFS entries.
    const char* n = file_.name();
    if (!n) return false;
    std::strncpy(buf, n, len - 1);
    buf[len - 1] = '\0';
    return true;
  }

 private:
  fs::File file_;
};

// Recursive mkdir on LittleFS. LittleFS.mkdir is single-level, so walk each
// slash-separated segment and create anything missing. `dirPath` is treated
// as a directory (no leaf stripping); pass the parent yourself if you have
// a file path. Idempotent.
bool littleFsMkdirs(fs::LittleFSFS& lfs, const char* dirPath) {
  if (!dirPath || !*dirPath) return false;
  const size_t len = std::strlen(dirPath);
  if (len >= 200) return false;  // sanity — LittleFS name-max is 255 but a full 200-char path is already extreme
  char buf[200];
  std::memcpy(buf, dirPath, len + 1);
  // Strip trailing slash (except root) so the leaf mkdir uses the right name.
  size_t effLen = len;
  while (effLen > 1 && buf[effLen - 1] == '/') buf[--effLen] = '\0';
  for (size_t i = 1; i <= effLen; ++i) {
    if (i == effLen || buf[i] == '/') {
      char save = buf[i];
      buf[i] = '\0';
      if (!lfs.exists(buf) && !lfs.mkdir(buf)) {
        buf[i] = save;
        return false;
      }
      buf[i] = save;
    }
  }
  return true;
}

// Convenience: mkdirs the parent directory of a file path.
void ensureLittleFsParent(fs::LittleFSFS& lfs, const char* filePath) {
  const char* last = std::strrchr(filePath, '/');
  if (!last || last == filePath) return;
  char parent[200];
  size_t dlen = static_cast<size_t>(last - filePath);
  if (dlen >= sizeof(parent)) return;
  std::memcpy(parent, filePath, dlen);
  parent[dlen] = '\0';
  littleFsMkdirs(lfs, parent);
}

}  // namespace

void* IFsFile::operator new(std::size_t sz) {
  if (void* p = slabAlloc(sz)) return p;
  ++g_slabOverflows;
  if (g_slabOverflows == 1 || (g_slabOverflows & 0x0f) == 0) {
    LOG_ERR(TAG, "slab exhausted (n=%u), falling back to heap for %u bytes",
            (unsigned)g_slabOverflows, (unsigned)sz);
  }
  return ::operator new(sz);
}

void IFsFile::operator delete(void* p) noexcept {
  if (!p) return;
  if (slabFree(p)) return;
  ::operator delete(p);
}

FsHandle adoptSdFile(FsFile&& f) {
  if (!f) return nullptr;
  return std::make_unique<SdFsFile>(std::move(f));
}

FsHandle FsManager::openForRead(const char* tag, const char* path) {
  if (isLittleFsPath(path)) {
    const LfsTarget t = lfsTargetFor(path);
    fs::File f = t.fs.open(t.path, FILE_READ);
    if (!f) {
      LOG_DBG(tag, "lfs read miss: %s", t.path);
      return nullptr;
    }
    return std::make_unique<LfsFsFile>(std::move(f));
  }
  FsFile sf;
  if (!SdMan.openFileForRead(tag, path, sf)) return nullptr;
  return std::make_unique<SdFsFile>(std::move(sf));
}

FsHandle FsManager::openForWrite(const char* tag, const char* path) {
  if (isLittleFsPath(path)) {
    const LfsTarget t = lfsTargetFor(path);
    ensureLittleFsParent(t.fs, t.path);
    fs::File f = t.fs.open(t.path, FILE_WRITE);
    if (!f) {
      LOG_ERR(tag, "lfs write open failed: %s", t.path);
      return nullptr;
    }
    return std::make_unique<LfsFsFile>(std::move(f));
  }
  FsFile sf;
  if (!SdMan.openFileForWrite(tag, path, sf)) return nullptr;
  return std::make_unique<SdFsFile>(std::move(sf));
}

bool FsManager::exists(const char* path) {
  if (isLittleFsPath(path)) {
    const LfsTarget t = lfsTargetFor(path);
    return t.fs.exists(t.path);
  }
  return SdMan.exists(path);
}

bool FsManager::remove(const char* path) {
  if (isLittleFsPath(path)) {
    const LfsTarget t = lfsTargetFor(path);
    return t.fs.remove(t.path);
  }
  return SdMan.remove(path);
}

bool FsManager::mkdirs(const char* dirPath) {
  if (!dirPath || !*dirPath) return false;
  if (isLittleFsPath(dirPath)) {
    const LfsTarget t = lfsTargetFor(dirPath);
    return littleFsMkdirs(t.fs, t.path);
  }
  return SdMan.ensureDirectoryExists(dirPath);
}

bool FsManager::rmdir(const char* dirPath) {
  if (!dirPath || !*dirPath) return false;
  if (isLittleFsPath(dirPath)) {
    const LfsTarget t = lfsTargetFor(dirPath);
    return t.fs.rmdir(t.path);
  }
  return SdMan.rmdir(dirPath);
}

bool FsManager::rename(const char* from, const char* to) {
  // Cross-backend renames aren't supported; both ends must live on the same
  // filesystem. That now includes the books/cache split — LittleFS.rename
  // cannot move a file between partitions, so refuse rather than corrupt.
  // Chapter-render callers only rename within /cache.
  const bool fromLfs = isLittleFsPath(from);
  const bool toLfs = isLittleFsPath(to);
  if (fromLfs != toLfs || isBooksPath(from) != isBooksPath(to)) {
    LOG_ERR(TAG, "cross-backend rename refused: %s -> %s", from, to);
    return false;
  }
  if (fromLfs) {
    const LfsTarget f = lfsTargetFor(from);
    const LfsTarget t = lfsTargetFor(to);
    return f.fs.rename(f.path, t.path);
  }
  return SdMan.rename(from, to);
}

// Compile-time guardrail: if a subclass grows past the slab slot, every
// alloc silently spills to the heap and we're back to the fragmentation
// bug that motivated this file. Bump kSlabSlotBytes if this fires, and
// re-check the arithmetic (slot × count × alignof matters).
static_assert(sizeof(SdFsFile) <= kSlabSlotBytes, "SdFsFile too large for slab; bump kSlabSlotBytes");
static_assert(sizeof(LfsFsFile) <= kSlabSlotBytes, "LfsFsFile too large for slab; bump kSlabSlotBytes");

}  // namespace fsx
}  // namespace snapix
