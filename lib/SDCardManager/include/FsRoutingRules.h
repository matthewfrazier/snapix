// Path → filesystem-backend classification. Pure, header-only, no ESP or
// SdFat deps — shared by the on-device FsManager, the host-test mock, and
// the routing unit test so they can't drift.

#pragma once

#include <cstring>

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

}  // namespace fsx
}  // namespace snapix
