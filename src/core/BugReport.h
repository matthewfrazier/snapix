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
#include <cstdarg>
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
  int64_t epoch;  // UTC; 0 when the clock was never set
  uint32_t heapFree;
  uint32_t heapLargest;
  uint32_t heapMinFree;
  bool sdPresent;
  const char* stateName;
  const char* bookPath;  // null when no book has been opened
};

using ReportSink = void (*)(void* user, const char* text);

inline const char* orElse(const char* s, const char* fallback) { return s ? s : fallback; }

// Format one line and hand it to the sink. Owning the buffer here keeps a
// snprintf from drifting away from the sink call that emits it.
inline void emit(ReportSink sink, void* user, const char* fmt, ...)
    __attribute__((format(printf, 3, 4)));

inline void emit(ReportSink sink, void* user, const char* fmt, ...) {
  char line[192];  // the book line carries a full path
  va_list args;
  va_start(args, fmt);
  vsnprintf(line, sizeof(line), fmt, args);
  va_end(args);
  sink(user, line);
}

inline void writeReport(const ReportContext& ctx, const BreadcrumbRing& ring, uint32_t nowMs,
                        ReportSink sink, void* user) {
  sink(user, "snapix bug report\n");
  emit(sink, user, "trigger %s\nfirmware %s\n", orElse(ctx.trigger, "?"),
       orElse(ctx.version, "?"));

  // A clock that was never set must not render as 1970; that reads as a real
  // timestamp and silently misdates the whole report.
  if (ctx.epoch > 0) {
    const time_t utc = static_cast<time_t>(ctx.epoch);
    tm tmv{};
#if defined(_WIN32)
    gmtime_s(&tmv, &utc);
#else
    gmtime_r(&utc, &tmv);
#endif
    emit(sink, user, "captured %04d-%02d-%02d %02d:%02d:%02d utc\n", tmv.tm_year + 1900,
         tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
  } else {
    emit(sink, user, "captured at uptime %" PRIu32 " ms, wall clock unset\n", ctx.uptimeMs);
  }

  emit(sink, user, "uptime %" PRIu32 " ms  boot #%" PRIu32 "  last reset %s\n", ctx.uptimeMs,
       ctx.bootCount, orElse(ctx.resetReason, "?"));

  // Largest-free matters more than free: the layout guard tests contiguity,
  // so a healthy total with a fragmented heap still fails to render a page.
  // These are read with the same cap mask the reader gates on, so the numbers
  // are comparable to its isHeapCritical/isHeapTight logging.
  emit(sink, user, "heap free %" PRIu32 "  largest %" PRIu32 "  min free seen %" PRIu32 "\n",
       ctx.heapFree, ctx.heapLargest, ctx.heapMinFree);

  sink(user, ctx.sdPresent ? "sd present\n" : "sd absent\n");
  emit(sink, user, "state %s\n", orElse(ctx.stateName, "?"));
  emit(sink, user, "book %s\n", orElse(ctx.bookPath, "none"));

  emit(sink, user, "\nbreadcrumbs %u of %u, %" PRIu32 " dropped\n",
       static_cast<unsigned>(ring.size()), static_cast<unsigned>(ring.capacity()), ring.dropped());

  // Ages relative to the capture, oldest first, so the trail runs downhill
  // into the fault. Unsigned subtraction carries the millis() wrap.
  for (uint16_t i = 0; i < ring.size(); ++i) {
    const Breadcrumb& c = ring.at(i);
    const uint32_t ageMs = static_cast<uint32_t>(nowMs - c.ms);
    emit(sink, user, "  -%" PRIu32 ".%03" PRIu32 " %s a=%u b=%d\n", ageMs / 1000, ageMs % 1000,
         crumbName(static_cast<Crumb>(c.type)), static_cast<unsigned>(c.a),
         static_cast<int>(c.b));
  }
}

}  // namespace diag
}  // namespace snapix
