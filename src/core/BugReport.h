// Render a captured diagnostic report.
//
// Runs at the worst moment by definition — frequently because the heap is too
// fragmented to lay out a page — so it streams through a caller-supplied sink
// and one small stack buffer. No allocation, no String, no accumulating
// buffer: anything that needs memory here fails precisely when it is wanted.
//
// Output is plain text meant to be read by a person who was not holding the
// device, then attached to an issue.

#pragma once

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <ctime>

#include "Breadcrumbs.h"

namespace snapix {
namespace diag {

// Everything the report states about the moment of capture. Pointers may be
// null; the renderer substitutes a placeholder rather than dereferencing.
struct ReportContext {
  const char* version;
  const char* trigger;      // "chord", "crash"
  const char* resetReason;  // reason for the PREVIOUS boot
  uint32_t uptimeMs;
  uint32_t bootCount;
  int64_t epoch;  // 0 when the clock was never set
  int16_t tzMinutes;
  uint32_t heapFree;
  uint32_t heapLargest;
  uint32_t heapMinFree;
  bool sdPresent;
  uint32_t sdHz;
  const char* stateName;
  const char* bookPath;  // null when no book is open
  int16_t spine;
  int32_t page;
  int32_t pageCount;
};

using ReportSink = void (*)(void* user, const char* text);

inline const char* orElse(const char* s, const char* fallback) { return s ? s : fallback; }

inline void writeReport(const ReportContext& ctx, const BreadcrumbRing& ring, uint32_t nowMs,
                        ReportSink sink, void* user) {
  char line[192];

  sink(user, "snapix bug report\n");

  snprintf(line, sizeof(line), "trigger %s\nfirmware %s\n", orElse(ctx.trigger, "?"),
           orElse(ctx.version, "?"));
  sink(user, line);

  // A clock that was never set must not render as 1970; that reads as a real
  // timestamp and silently misdates the whole report.
  if (ctx.epoch > 0) {
    const time_t local = static_cast<time_t>(ctx.epoch) + ctx.tzMinutes * 60;
    tm tmv{};
#if defined(_WIN32)
    gmtime_s(&tmv, &local);
#else
    gmtime_r(&local, &tmv);
#endif
    snprintf(line, sizeof(line), "captured %04d-%02d-%02d %02d:%02d:%02d (utc%+d min)\n",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
             static_cast<int>(ctx.tzMinutes));
  } else {
    snprintf(line, sizeof(line), "captured at uptime %" PRIu32 " ms, wall clock unset\n",
             ctx.uptimeMs);
  }
  sink(user, line);

  snprintf(line, sizeof(line), "uptime %" PRIu32 " ms  boot #%" PRIu32 "  last reset %s\n",
           ctx.uptimeMs, ctx.bootCount, orElse(ctx.resetReason, "?"));
  sink(user, line);

  // Largest-free matters more than free: the layout guard tests contiguity,
  // so a healthy total with a fragmented heap still fails to render a page.
  snprintf(line, sizeof(line),
           "heap free %" PRIu32 "  largest %" PRIu32 "  min free seen %" PRIu32 "\n", ctx.heapFree,
           ctx.heapLargest, ctx.heapMinFree);
  sink(user, line);

  // The negotiated SPI clock is not always known. Printing a confident
  // "0 Hz" reads as a real measurement and points at the wrong fault.
  if (ctx.sdPresent && ctx.sdHz > 0) {
    snprintf(line, sizeof(line), "sd present at %" PRIu32 " Hz\n", ctx.sdHz);
  } else if (ctx.sdPresent) {
    snprintf(line, sizeof(line), "sd present, clock unknown\n");
  } else {
    snprintf(line, sizeof(line), "sd absent\n");
  }
  sink(user, line);

  snprintf(line, sizeof(line), "state %s\n", orElse(ctx.stateName, "?"));
  sink(user, line);

  if (ctx.bookPath && ctx.spine >= 0) {
    snprintf(line, sizeof(line), "book %s  spine %d  page %d/%d\n", ctx.bookPath,
             static_cast<int>(ctx.spine), static_cast<int>(ctx.page),
             static_cast<int>(ctx.pageCount));
  } else {
    snprintf(line, sizeof(line), "book none\n");
  }
  sink(user, line);

  snprintf(line, sizeof(line), "\nbreadcrumbs %u of %u, %" PRIu32 " dropped\n",
           static_cast<unsigned>(ring.size()), static_cast<unsigned>(ring.capacity()),
           ring.dropped());
  sink(user, line);

  // Ages relative to the capture, oldest first, so the trail runs downhill
  // into the fault. Unsigned subtraction carries the millis() wrap.
  for (uint16_t i = 0; i < ring.size(); ++i) {
    const Breadcrumb& c = ring.at(i);
    const uint32_t ageMs = static_cast<uint32_t>(nowMs - c.ms);
    snprintf(line, sizeof(line), "  -%" PRIu32 ".%03" PRIu32 " %s a=%u b=%d\n", ageMs / 1000,
             ageMs % 1000, crumbName(static_cast<Crumb>(c.type)), static_cast<unsigned>(c.a),
             static_cast<int>(c.b));
    sink(user, line);
  }
}

}  // namespace diag
}  // namespace snapix
