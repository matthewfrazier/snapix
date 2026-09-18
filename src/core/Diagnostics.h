// Device-side glue for breadcrumb capture.
//
// Owns the RTC-resident ring and the act of writing a report to flash.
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

// Call once at boot, after LittleFS is mounted. Records a Boot breadcrumb and
// notes whether the previous boot ended badly.
void begin(bool previousResetAbnormal, const char* resetReasonName);

// True once, when the previous boot ended abnormally and a report is owed.
// Writing it is deferred to the main loop: begin() runs before the display is
// initialised, and a ~7 KB LittleFS write there adds flash-erase latency to
// the boot the user is already unhappy about. The trail is in RTC memory, so
// nothing is at risk in the interim.
bool consumeCrashReportRequest();

// Record a breadcrumb at the current millis().
void record(Crumb type, uint8_t a = 0, int16_t b = 0);

// Name of the screen the device is on. Set at the state transition; the
// report has no other way to know, since StateMachine keeps its id private.
void setState(const char* stateName);

// Write a report. Returns the path written, or nullptr on failure. Safe to
// call with a fragmented heap: it allocates nothing.
const char* capture(const char* trigger);

// The live ring, for tests and for anything that wants to read the trail.
BreadcrumbRing& ring();

}  // namespace diag
}  // namespace snapix
