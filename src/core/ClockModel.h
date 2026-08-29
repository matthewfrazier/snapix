// Keeping usable local time on hardware with no clock crystal.
//
// Three facts about this device drive everything here:
//
//  1. "Power off" is deep sleep (SleepState.cpp calls esp_deep_sleep_start
//     with a GPIO wake), not a power cut. The RTC keeps counting, and
//     CONFIG_LIBC_TIME_SYSCALL_USE_RTC_HRT backs the system clock with it.
//     So a clock set once survives power-off and soft reset. That is what
//     makes a no-NTP clock worth building at all.
//
//  2. There is no 32.768 kHz crystal — CONFIG_RTC_CLK_SRC_INT_RC selects the
//     internal RC oscillator. It is calibrated against the main crystal at
//     boot, but it is temperature-sensitive and drifts. Awake, time comes
//     from the crystal-derived high-resolution timer and is good; asleep, it
//     comes from the RC and is not. A set-and-forget clock therefore goes
//     wrong at a rate we cannot know in advance — but *can* measure.
//
//  3. Only a dead battery loses the RTC entirely. That is the one case
//     needing a flash fallback, and it can only ever restore an approximate
//     time.
//
// Hence: accept a time from any trustworthy source, sanity-check it, and
// learn this specific unit's drift rate from the size of each correction so
// later intervals are better. Pure and header-only so the drift maths is
// testable off-device — on hardware it would take days per iteration.

#pragma once

#include <cstdint>

namespace snapix {
namespace chrono {

// Reject a timestamp more than this far ahead of the build. Generous enough
// for a device found in a drawer years later, tight enough to catch a garbage
// value that would otherwise be accepted and displayed as fact.
constexpr int64_t kMaxFutureSeconds = 20LL * 365 * 86400;

// Below this the interval is too short to separate real oscillator drift from
// the user simply being a few seconds imprecise when they set the clock.
constexpr int64_t kMinDriftIntervalSeconds = 6 * 3600;

// A rate beyond this is not drift. It is a timezone change, a fat-fingered
// set, or a reset — learning from it would poison every later interval.
constexpr int32_t kMaxPlausibleDriftPpm = 100000;  // 10%

// How stale a set may get before the UI should stop implying precision.
constexpr int64_t kStaleAfterSeconds = 30LL * 86400;

enum class ClockConfidence : uint8_t {
  Unset,  // never set — show no time rather than 1970
  Good,   // set recently
  Stale,  // set long enough ago that drift is probably visible
};

// `buildFloor` is the build timestamp: the device cannot legitimately be
// earlier than the firmware running on it. Catches epoch-zero and garbage
// without needing to know the real time.
inline bool isPlausibleEpoch(int64_t epoch, int64_t buildFloor) {
  if (epoch <= 0) return false;
  if (epoch < buildFloor) return false;
  if (epoch > buildFloor + kMaxFutureSeconds) return false;
  return true;
}

struct DriftEstimate {
  int32_t ppm = 0;
  bool valid = false;
};

// Learn from a correction. `predicted` is what our clock believed the time
// was; `actual` is what a trusted source says it is; `elapsed` is how long
// the clock had been free-running since it was last set.
//
// A positive ppm means the oscillator runs fast. `priorPpm` is the previous
// estimate (0 if none) and is blended in, so a single noisy correction
// cannot discard everything learned earlier.
inline DriftEstimate estimateDriftPpm(int64_t predicted, int64_t actual, int64_t elapsed, int32_t priorPpm) {
  DriftEstimate out;
  if (elapsed < kMinDriftIntervalSeconds) return out;

  const int64_t errorSeconds = predicted - actual;
  const int64_t ppm = (errorSeconds * 1000000) / elapsed;
  if (ppm > kMaxPlausibleDriftPpm || ppm < -kMaxPlausibleDriftPpm) return out;

  // Equal-weight blend: converges quickly while damping outliers. A longer
  // history would need per-sample weights, which is more state than this
  // problem justifies.
  out.ppm = (priorPpm == 0) ? static_cast<int32_t>(ppm)
                            : static_cast<int32_t>((ppm + priorPpm) / 2);
  out.valid = true;
  return out;
}

// Correct a free-running interval by the learned rate. A clock running fast
// has over-counted, so the true interval is shorter.
//
// Never returns <= 0 for a positive input: a clock that is wrong is
// recoverable, one that jumps backwards mid-session corrupts reading
// progress and bookmark ordering.
inline int64_t applyDriftCorrection(int64_t elapsed, int32_t ppm) {
  if (elapsed <= 0 || ppm == 0) return elapsed;
  const int64_t adjustment = (elapsed * ppm) / 1000000;
  const int64_t corrected = elapsed - adjustment;
  return corrected > 0 ? corrected : 1;
}

inline ClockConfidence clockConfidence(int64_t now, int64_t lastSetEpoch) {
  if (lastSetEpoch <= 0) return ClockConfidence::Unset;
  return (now - lastSetEpoch) > kStaleAfterSeconds ? ClockConfidence::Stale : ClockConfidence::Good;
}

}  // namespace chrono
}  // namespace snapix
