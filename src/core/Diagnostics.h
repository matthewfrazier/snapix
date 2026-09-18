// Device-side glue for breadcrumb capture.
//
// Owns the RTC-resident ring, the "what is on screen right now" context the
// report needs, and the act of writing a report to flash.
//
// Reports go to LittleFS, not the SD card, deliberately: a missing or failing
// card is one of the faults most worth reporting, and drivers::Storage is
// SD-only. A report that cannot be written when the card is the problem is
// worth very little.

#pragma once

#include <cstdint>

#include "Breadcrumbs.h"

namespace snapix {
namespace diag {

// Call once at boot, after LittleFS is mounted. Records a Boot breadcrumb,
// and if the previous reset was abnormal, writes a report automatically —
// nobody can hold a button chord after a panic has already rebooted them.
void begin(bool previousResetAbnormal, const char* resetReasonName);

// Record a breadcrumb at the current millis().
void record(Crumb type, uint8_t a = 0, int16_t b = 0);

// Keep the report's "where were we" fields current. Cheap; called from the
// same places that drop breadcrumbs.
void setState(const char* stateName);
void setBook(const char* bookPath, int16_t spine);
void setPage(int32_t page, int32_t pageCount);

// Write a report. Returns the path written, or nullptr on failure. Safe to
// call with a fragmented heap: it allocates nothing.
const char* capture(const char* trigger);

// The live ring, for tests and for anything that wants to read the trail.
BreadcrumbRing& ring();

}  // namespace diag
}  // namespace snapix
