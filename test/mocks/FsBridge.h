// Host-test mock of the real FsBridge (lib/SDCardManager/include/FsBridge.h).
//
// Tests don't distinguish SD from LittleFS — both back-end options in the
// real FsMan collapse onto the single mock SDCardManager. Tests keep using
// SdMan.registerFile / setFileData to seed state, then call FsMan.openForRead
// on the SAME path; the routing is inert but the surface is present so
// migrated production code compiles unchanged.
//
// If a test ever needs to exercise the /cache- or lfs:-prefix routing,
// add a MockLittleFS-backed branch here; today the production coverage
// happens on-device.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>

#include "SDCardManager.h"
#include "SdFat.h"
#include "platform_stubs.h"  // provides mock Print

// Shared classifier: keeps prod/mock/test in lockstep on the routing rules.
#include "FsRoutingRules.h"

namespace snapix {
namespace fsx {

class IFsFile {
 public:
  virtual ~IFsFile() = default;
  virtual explicit operator bool() const = 0;
  virtual void close() = 0;
  virtual uint32_t size() = 0;
  virtual int available() = 0;
  virtual uint32_t position() = 0;
  virtual bool seek(uint32_t pos) = 0;
  virtual int read(void* buf, size_t n) = 0;
  virtual int read() = 0;
  virtual size_t write(const uint8_t* buf, size_t n) = 0;
  virtual size_t write(uint8_t b) = 0;
  virtual bool isDirectory() = 0;
  virtual Print& asPrint() = 0;
  // Directory iteration — the mock filesystem is flat, so these are inert
  // stubs that keep migrated production code compiling. Real coverage is
  // on-device.
  virtual std::unique_ptr<IFsFile> openNextFile() = 0;
  virtual bool name(char* buf, size_t len) = 0;
};

using FsHandle = std::unique_ptr<IFsFile>;

// Mirrors the production volume router. Both volumes collapse onto the single
// mock filesystem here, but the call shape matches so production code compiles.
using ::BooksFS;
struct LfsTarget {
  fs::LittleFSFS& fs;
  const char* path;
};
inline LfsTarget lfsTargetFor(const char* path) {
  if (isBooksPath(path)) return {BooksFS, booksRelativePath(path)};
  return {::LittleFS, stripLfsPrefix(path)};
}

namespace detail {

// Wraps a mock FsFile. All I/O forwards to the mock; asPrint() returns a
// discard sink so callers can pass the handle to a Print-accepting API
// (no test currently reads back what was printed through it).
class MockFsFile : public IFsFile {
 public:
  explicit MockFsFile(FsFile&& f) : file_(std::move(f)) {}
  explicit operator bool() const override { return const_cast<FsFile&>(file_).size() > 0 || const_cast<FsFile&>(file_).available(); }
  void close() override { /* mock FsFile has no close() — buffer stays until dtor */ }
  uint32_t size() override { return static_cast<uint32_t>(file_.size()); }
  int available() override { return file_.available() ? 1 : 0; }
  uint32_t position() override { return static_cast<uint32_t>(file_.position()); }
  bool seek(uint32_t pos) override { return file_.seek(pos); }
  int read(void* buf, size_t n) override { return file_.read(buf, n); }
  int read() override { return file_.read(); }
  size_t write(const uint8_t* buf, size_t n) override { return file_.write(buf, n); }
  size_t write(uint8_t b) override { return file_.write(b); }
  bool isDirectory() override { return false; }
  Print& asPrint() override {
    static Print sink;  // discard — test coverage for Print-forwarding paths is on-device
    return sink;
  }
  std::unique_ptr<IFsFile> openNextFile() override { return nullptr; }
  bool name(char* buf, size_t len) override {
    if (!buf || len == 0) return false;
    buf[0] = '\0';
    return false;
  }

 private:
  FsFile file_;
};

}  // namespace detail

class FsManager {
 public:
  FsHandle openForRead(const char* tag, const char* path) {
    FsFile f;
    if (!SdMan.openFileForRead(tag, path, f)) return nullptr;
    return std::make_unique<detail::MockFsFile>(std::move(f));
  }
  FsHandle openForRead(const char* tag, const std::string& path) { return openForRead(tag, path.c_str()); }
  FsHandle openForWrite(const char* tag, const char* path) {
    FsFile f;
    if (!SdMan.openFileForWrite(tag, path, f)) return nullptr;
    return std::make_unique<detail::MockFsFile>(std::move(f));
  }
  FsHandle openForWrite(const char* tag, const std::string& path) { return openForWrite(tag, path.c_str()); }

  bool exists(const char* path) { return SdMan.exists(path); }
  bool exists(const std::string& path) { return SdMan.exists(path.c_str()); }
  bool remove(const char* /*path*/) { return true; }
  bool remove(const std::string& /*path*/) { return true; }
  bool rename(const char* /*from*/, const char* /*to*/) { return true; }
  bool mkdirs(const char* /*dirPath*/) { return true; }
  bool mkdirs(const std::string& /*dirPath*/) { return true; }
  bool rmdir(const char* /*dirPath*/) { return true; }
  bool rmdir(const std::string& /*dirPath*/) { return true; }

  // Delegates to the shared classifier — production, mock, and
  // FsManagerRoutingTest all use the same rules.
  static bool isLittleFsPath(const char* path) { return ::snapix::fsx::isLittleFsPath(path); }

  static FsManager& getInstance() {
    static FsManager instance;
    return instance;
  }
};

}  // namespace fsx
}  // namespace snapix

#define FsMan ::snapix::fsx::FsManager::getInstance()
