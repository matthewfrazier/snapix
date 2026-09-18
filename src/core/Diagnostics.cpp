#include "Diagnostics.h"

#include <Arduino.h>
#include <CacheFs.h>
#include <LittleFS.h>
#include <Logging.h>
#include <SDCardManager.h>
#include <esp_heap_caps.h>

#include <ctime>

#include "../config.h"
#include "BugReport.h"
#include "Core.h"

#define TAG "DIAG"

namespace snapix {
namespace diag {

namespace {

// RTC slow memory: survives deep sleep (the device's "off") and a panic
// reset, which is the whole point. 256 entries is 2 KB of the ~8 KB region.
RTC_DATA_ATTR BreadcrumbHeader rtcHeader;
RTC_DATA_ATTR Breadcrumb rtcEntries[kBreadcrumbCapacity];
RTC_DATA_ATTR uint32_t rtcBootCount;

// Reports occupy fixed, recycled slots rather than timestamped names. Naming
// by time meant enumerating the directory on every capture to find the oldest
// — and each openNextFile() is a real file open (stat, lfs_file_open, and a
// 4 KB setvbuf buffer per entry), i.e. heap churn at the exact moment the heap
// is under suspicion. The wall clock is inside the report body anyway.
RTC_DATA_ATTR uint8_t rtcReportSlot;

constexpr uint8_t kMaxReports = 10;

// Anything before the build date is not a real wall-clock time. Without this
// an unset clock renders as 1970 and silently misdates the report.
#ifndef SNAPIX_BUILD_EPOCH
#define SNAPIX_BUILD_EPOCH 1735689600
#endif

const char* g_stateName = "?";
const char* g_lastResetReason = "?";
bool g_crashReportPending = false;
bool g_dirReady = false;
char g_lastReportPath[64] = {};

void fileSink(void* user, const char* text) { static_cast<File*>(user)->print(text); }

}  // namespace

BreadcrumbRing& ring() {
  static BreadcrumbRing instance(rtcHeader, rtcEntries, kBreadcrumbCapacity);
  return instance;
}

void record(Crumb type, uint8_t a, int16_t b) { ring().push(millis(), type, a, b); }

void setState(const char* stateName) { g_stateName = stateName ? stateName : "?"; }

bool consumeCrashReportRequest() {
  const bool pending = g_crashReportPending;
  g_crashReportPending = false;
  return pending;
}

void begin(bool previousResetAbnormal, const char* resetReasonName) {
  rtcBootCount++;
  g_lastResetReason = resetReasonName ? resetReasonName : "?";

  // cache_fs owns the recursive-mkdir logic; LittleFS::mkdir is not recursive.
  g_dirReady = cache_fs::ensureFlashDir(SNAPIX_REPORTS_DIR);
  if (!g_dirReady) {
    LOG_ERR(TAG, "cannot create %s", SNAPIX_REPORTS_DIR);
  }

  BreadcrumbRing& r = ring();
  LOG_INF(TAG, "breadcrumbs %s: %u entries, %lu dropped, boot #%lu",
          r.adopted() ? "carried over" : "initialised", static_cast<unsigned>(r.size()),
          static_cast<unsigned long>(r.dropped()), static_cast<unsigned long>(rtcBootCount));

  // Only ask for the report; the main loop writes it once the UI is up.
  g_crashReportPending = previousResetAbnormal && r.size() > 0;
  if (g_crashReportPending) {
    LOG_ERR(TAG, "abnormal reset (%s); report pending", g_lastResetReason);
  }

  record(Crumb::Boot, 0, static_cast<int16_t>(rtcBootCount));
}

const char* capture(const char* trigger) {
  if (!g_dirReady && !(g_dirReady = cache_fs::ensureFlashDir(SNAPIX_REPORTS_DIR))) {
    return nullptr;
  }

  snprintf(g_lastReportPath, sizeof(g_lastReportPath), SNAPIX_REPORTS_DIR "/%u.txt",
           static_cast<unsigned>(rtcReportSlot));
  rtcReportSlot = static_cast<uint8_t>((rtcReportSlot + 1) % kMaxReports);

  File f = LittleFS.open(g_lastReportPath, "w");
  if (!f) {
    LOG_ERR(TAG, "cannot open %s for write", g_lastReportPath);
    return nullptr;
  }

  const int64_t now = static_cast<int64_t>(time(nullptr));

  ReportContext ctx{};
  ctx.version = SNAPIX_VERSION;
  ctx.trigger = trigger;
  ctx.resetReason = g_lastResetReason;
  ctx.uptimeMs = millis();
  ctx.bootCount = rtcBootCount;
  ctx.epoch = now > static_cast<int64_t>(SNAPIX_BUILD_EPOCH) ? now : 0;
  // Same cap mask the reader gates on (ReaderSupport::readHeapState), so these
  // numbers can be compared against its isHeapCritical/isHeapTight logging.
  ctx.heapFree = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  ctx.heapLargest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  ctx.heapMinFree = ESP.getMinFreeHeap();
  ctx.sdPresent = SdMan.ready();
  ctx.stateName = g_stateName;
  // Read at capture time rather than shadowed: settings already track this and
  // a mirrored copy only introduces a way for it to go stale.
  ctx.bookPath = core.settings.lastBookPath[0] ? core.settings.lastBookPath : nullptr;

  writeReport(ctx, ring(), millis(), fileSink, &f);
  f.close();

  LOG_INF(TAG, "wrote %s", g_lastReportPath);
  return g_lastReportPath;
}

}  // namespace diag
}  // namespace snapix
