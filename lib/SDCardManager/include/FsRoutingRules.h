// Path → filesystem-backend classification. Pure, header-only, no ESP or
// SdFat deps — shared by the on-device FsManager, the host-test mock, and
// the routing unit test so they can't drift.

#pragma once

#include <cstring>
#include <string>

namespace snapix {
namespace fsx {

// Returns true if the router should treat `path` as living on LittleFS
// rather than SD. Rules:
//   * "lfs:…"      — explicit LittleFS prefix (caller strips it before open)
//   * "/cache"     — the page-cache root (moved to LittleFS in v2.0.60)
//   * "/cache/…"   — anything under it
inline bool isLittleFsPath(const char* path) {
  if (!path || !*path) return false;
  if (std::strncmp(path, "lfs:", 4) == 0) return true;
  if (std::strncmp(path, "/cache/", 7) == 0) return true;
  if (std::strcmp(path, "/cache") == 0) return true;
  return false;
}

// Internal flash is two partitions: `books` (user-filled) and `spiffs`
// (reader-owned cache). The split is physical, so a full shelf cannot starve
// the cache and a runaway cache cannot eat the shelf.
//
// The path scheme is deliberately unchanged — `lfs:/books/…` still means what
// it always did, it just selects the other backend. Callers, on-device state
// and harness commands keep working untouched.
//
// isBooksPath() is a refinement of isLittleFsPath(), not an alternative: every
// books path is also a LittleFS path.
inline bool isBooksPath(const char* path) {
  if (!path || !*path) return false;
  if (std::strncmp(path, "lfs:/books", 10) != 0) return false;
  const char after = path[10];
  return after == '\0' || after == '/';
}

// Strip the "lfs:" prefix if present. Caller keeps ownership; returned
// pointer aliases `path` past the prefix.
inline const char* stripLfsPrefix(const char* path) {
  return (path && std::strncmp(path, "lfs:", 4) == 0) ? path + 4 : path;
}

// Path as the books-partition FS instance wants it. That instance is mounted
// at its own base path, so the `lfs:/books` segment is stripped; the root
// collapses to "/".
inline const char* booksRelativePath(const char* path) {
  if (!isBooksPath(path)) return path;
  const char* rest = path + 10;  // strlen("lfs:/books")
  if (rest[0] == '\0' || (rest[0] == '/' && rest[1] == '\0')) return "/";
  return rest;
}


// Normalize a caller-supplied path from the web / WebDAV layer before it
// reaches the router: guarantee a leading slash on the path part and drop a
// trailing slash except at root.
//
// The scheme prefix has to stay at position 0. The obvious form of this —
// `if (!p.startsWith("/")) p = "/" + p;` — rewrites "lfs:/books" as
// "/lfs:/books", which isLittleFsPath() then classifies as SD, making the
// whole internal-flash volume unaddressable from the web UI on a unit that
// has no SD card at all.
inline std::string normalizeRequestPath(const std::string& in) {
  const bool lfs = in.compare(0, 4, "lfs:") == 0;
  std::string body = lfs ? in.substr(4) : in;
  if (body.empty() || body[0] != '/') body.insert(body.begin(), '/');
  while (body.size() > 1 && body.back() == '/') body.pop_back();
  return lfs ? "lfs:" + body : body;
}

}  // namespace fsx
}  // namespace snapix
