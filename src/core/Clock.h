// Device clock: set it from any trustworthy source, keep it across sleep,
// correct it for this unit's measured drift.
//
// See ClockModel.h for why this exists and what the hardware does. In short:
// power-off is deep sleep so the RTC keeps counting, but the RTC is an
// internal RC oscillator with no crystal, so it drifts — measurably, and
// therefore correctably.
//
// NTP remains one source among several, not a requirement.

#pragma once

#include <cstdint>

#include "ClockModel.h"

namespace snapix {
namespace chrono {

// Where a time came from. Recorded so the UI (and a bug report) can say
// whether the clock was set by hand or by a network source.
enum class TimeSource : uint8_t {
  None = 0,
  Manual,   // on-device UI
  Browser,  // a browser POSTed its clock (works over the device's own AP)
  Harness,  // dev harness over USB serial (`Serial` is an Arduino global)
  Ntp,
  Restored,  // recovered approximately from flash after total power loss
};

const char* timeSourceName(TimeSource s);

class Clock {
 public:
  static Clock& getInstance();

  // Call once at boot, after the filesystem is up. Detects whether this is a
  // deep-sleep wake (RTC still valid, time already running) or a cold boot
  // (restore an approximate time from flash), and applies drift correction
  // for the interval spent asleep.
  void begin();

  // Adopt `epoch` as the current UTC time. Rejects implausible values.
  // Learns this unit's drift from the size of the correction when the clock
  // was already set and has been running long enough to be informative.
  //
  // `predictedOverride` is for sources that step the system clock themselves
  // before reporting — SNTP does. Reading the clock here would then compare
  // the new time against itself and learn a drift of zero, so such callers
  // pass what the clock read beforehand.
  bool setEpoch(int64_t epoch, TimeSource source, int64_t predictedOverride = 0);

  // Current UTC seconds, or 0 when never set.
  int64_t nowEpoch() const;

  // Minutes east of UTC. Kept separately from the epoch so a timezone change
  // is not mistaken for clock drift.
  int16_t utcOffsetMinutes() const { return utcOffsetMinutes_; }
  void setUtcOffsetMinutes(int16_t minutes);

  ClockConfidence confidence() const;
  TimeSource source() const { return source_; }
  int32_t driftPpm() const { return driftPpm_; }
  int64_t lastSetEpoch() const { return lastSetEpoch_; }

  // Stamp state before deep sleep so the wake path can measure and correct
  // the sleep interval.
  void onBeforeSleep();

 private:
  Clock() = default;
  void load();
  void save() const;

  int64_t lastSetEpoch_ = 0;
  int32_t driftPpm_ = 0;
  int16_t utcOffsetMinutes_ = 0;
  TimeSource source_ = TimeSource::None;
};

}  // namespace chrono
}  // namespace snapix

#define SNAPIX_CLOCK ::snapix::chrono::Clock::getInstance()
