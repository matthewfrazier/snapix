#include "Diagnostics.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <Logging.h>
#include <SDCardManager.h>
#include <esp_heap_caps.h>

#include <ctime>

#include "../config.h"
#include "BugReport.h"

#define TAG "DIAG"

namespace snapix {
namespace diag {

namespace {

// RTC slow memory: survives deep sleep (the device's "off") and a panic
// reset, which is the whole point. 256 entries is 2 KB.
RTC_DATA_ATTR BreadcrumbHeader rtcHeader;
RTC_DATA_ATTR Breadcrumb rtcEntries[kBreadcrumbCapacity];
RTC_DATA_ATTR uint32_t rtcBootCount;

// Where reports land. The cache volume is shared with the page cache, so the
// count is capped rather than left to grow.
constexpr const char* kReportDir = "/reports";
constexpr uint8_t kMaxReports = 10;

// Anything before the build date is not a real wall-clock time. Without this
// an unset clock renders as 1970 and silently misdates the report.
#ifndef SNAPIX_BUILD_EPOCH
#define SNAPIX_BUILD_EPOCH 1735689600
#endif

struct LiveContext {
  const char* stateName = "?";
  const char* bookPath = nullptr;
  int16_t spine = -1;
  int32_t page = 0;
  int32_t pageCount = 0;
  const char* lastResetReason = "?";
};

LiveContext g_ctx;
char g_lastReportPath[64] = {};

void fileSink(void* user, const char* text) { static_cast<File*>(user)->print(text); }

// Keep only the newest kMaxReports files. Unbounded reports on a volume the
// page cache also uses would eventually starve the reader.
void pruneReports() {
  File dir = LittleFS.open(kReportDir);
  if (!dir || !dir.isDirectory()) return;

  uint16_t count = 0;
  char oldest[64] = {};
  uint32_t oldestKey = UINT32_MAX;

  File e = dir.openNextFile();
  while (e) {
    count++;
    const uint32_t key = static_cast<uint32_t>(strtoul(e.name(), nullptr, 10));
    if (key < oldestKey) {
      oldestKey = key;
      snprintf(oldest, sizeof(oldest), "%s/%s", kReportDir, e.name());
    }
    e = dir.openNextFile();
  }
  dir.close();

  if (count > kMaxReports && oldest[0]) {
    LittleFS.remove(oldest);
  }
}

}  // namespace

BreadcrumbRing& ring() {
  static BreadcrumbRing instance(rtcHeader, rtcEntries, kBreadcrumbCapacity);
  return instance;
}

void record(Crumb type, uint8_t a, int16_t b) { ring().push(millis(), type, a, b); }

void setState(const char* stateName) { g_ctx.stateName = stateName ? stateName : "?"; }

void setBook(const char* bookPath, int16_t spine) {
  g_ctx.bookPath = bookPath;
  g_ctx.spine = spine;
}

void setPage(int32_t page, int32_t pageCount) {
  g_ctx.page = page;
  g_ctx.pageCount = pageCount;
}

void begin(bool previousResetAbnormal, const char* resetReasonName) {
  rtcBootCount++;
  g_ctx.lastResetReason = resetReasonName ? resetReasonName : "?";

  BreadcrumbRing& r = ring();
  const bool carriedOver = r.adopted();

  LOG_INF(TAG, "breadcrumbs %s: %u entries, %lu dropped, boot #%lu",
          carriedOver ? "carried over" : "initialised", static_cast<unsigned>(r.size()),
          static_cast<unsigned long>(r.dropped()), static_cast<unsigned long>(rtcBootCount));

  // Capture BEFORE adding this boot's own crumb, so the report shows the trail
  // that led to the fault rather than the recovery from it.
  if (previousResetAbnormal && carriedOver && r.size() > 0) {
    const char* path = capture("crash");
    LOG_ERR(TAG, "abnormal reset (%s); report %s", g_ctx.lastResetReason,
            path ? path : "NOT WRITTEN");
    r.clear();
  }

  record(Crumb::Boot, 0, static_cast<int16_t>(rtcBootCount));
}

const char* capture(const char* trigger) {
  if (!LittleFS.exists(kReportDir) && !LittleFS.mkdir(kReportDir)) {
    LOG_ERR(TAG, "cannot create %s", kReportDir);
    return nullptr;
  }

  const int64_t now = static_cast<int64_t>(time(nullptr));
  const bool clockSet = now > static_cast<int64_t>(SNAPIX_BUILD_EPOCH);

  // Name by wall clock when we have one, else by uptime; either way the
  // leading number sorts oldest-first for pruning.
  snprintf(g_lastReportPath, sizeof(g_lastReportPath), "%s/%lu.txt", kReportDir,
           static_cast<unsigned long>(clockSet ? now : millis() / 1000));

  File f = LittleFS.open(g_lastReportPath, "w");
  if (!f) {
    LOG_ERR(TAG, "cannot open %s for write", g_lastReportPath);
    return nullptr;
  }

  ReportContext ctx{};
  ctx.version = SNAPIX_VERSION;
  ctx.trigger = trigger;
  ctx.resetReason = g_ctx.lastResetReason;
  ctx.uptimeMs = millis();
  ctx.bootCount = rtcBootCount;
  ctx.epoch = clockSet ? now : 0;
  ctx.tzMinutes = 0;
  ctx.heapFree = ESP.getFreeHeap();
  ctx.heapLargest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  ctx.heapMinFree = ESP.getMinFreeHeap();
  ctx.sdPresent = SdMan.ready();
  ctx.sdHz = 0;
  ctx.stateName = g_ctx.stateName;
  ctx.bookPath = g_ctx.bookPath;
  ctx.spine = g_ctx.spine;
  ctx.page = g_ctx.page;
  ctx.pageCount = g_ctx.pageCount;

  writeReport(ctx, ring(), millis(), fileSink, &f);
  f.close();

  pruneReports();
  LOG_INF(TAG, "wrote %s", g_lastReportPath);
  return g_lastReportPath;
}

}  // namespace diag
}  // namespace snapix
