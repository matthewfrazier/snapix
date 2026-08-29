#include "Clock.h"

#include <Arduino.h>
#include <FsBridge.h>
#include <Logging.h>
#include <esp_sleep.h>

#include <cstring>
#include <ctime>

#include "../config.h"

#define TAG "CLOCK"

#ifndef SNAPIX_BUILD_EPOCH
// Fallback for builds that bypass scripts/build_epoch.py (host tests, IDE
// indexers). 1735689600 = 2025-01-01, safely before any real build.
#define SNAPIX_BUILD_EPOCH 1735689600
#endif

namespace snapix {
namespace chrono {

namespace {

constexpr int64_t kBuildFloor = static_cast<int64_t>(SNAPIX_BUILD_EPOCH);
constexpr uint32_t kMagic = 0x434C4B31;  // "CLK1"

// Survives deep sleep (RTC slow memory) but not a power cut. `sleepEpoch`
// is what the clock read as we went down; comparing it with the time on wake
// gives the free-running interval to drift-correct.
RTC_DATA_ATTR uint32_t rtcMagic = 0;
RTC_DATA_ATTR int64_t rtcSleepEpoch = 0;
RTC_DATA_ATTR int64_t rtcLastSetEpoch = 0;
RTC_DATA_ATTR int32_t rtcDriftPpm = 0;
RTC_DATA_ATTR int16_t rtcUtcOffsetMinutes = 0;
RTC_DATA_ATTR uint8_t rtcSource = 0;

struct PersistedClock {
  uint32_t magic;
  int64_t epoch;         // time at the moment of writing
  int64_t lastSetEpoch;  // when a trusted source last set it
  int32_t driftPpm;
  int16_t utcOffsetMinutes;
  uint8_t source;
  uint8_t pad;
};

int64_t systemEpoch() {
  timeval tv{};
  gettimeofday(&tv, nullptr);
  return static_cast<int64_t>(tv.tv_sec);
}

// POSIX TZ strings are inverted relative to "minutes east of UTC": UTC+2 is
// written "UTC-2". Getting this backwards puts the clock out by twice the
// offset, which reads as a broken clock rather than a wrong timezone.
void applyTimezone(int16_t offsetMinutes) {
  const int inverted = -offsetMinutes;
  const int hours = inverted / 60;
  const int mins = inverted % 60 < 0 ? -(inverted % 60) : inverted % 60;
  char tz[24];
  snprintf(tz, sizeof(tz), "UTC%+d:%02d", hours, mins);
  setenv("TZ", tz, 1);
  tzset();
}

void writeSystemEpoch(int64_t epoch) {
  timeval tv{};
  tv.tv_sec = static_cast<time_t>(epoch);
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);
}

}  // namespace

const char* timeSourceName(TimeSource s) {
  switch (s) {
    case TimeSource::None: return "none";
    case TimeSource::Manual: return "manual";
    case TimeSource::Browser: return "browser";
    case TimeSource::Harness: return "serial";
    case TimeSource::Ntp: return "ntp";
    case TimeSource::Restored: return "restored";
  }
  return "?";
}

Clock& Clock::getInstance() {
  static Clock instance;
  return instance;
}

void Clock::begin() {
  const bool wokeFromSleep = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;

  if (rtcMagic == kMagic && wokeFromSleep) {
    // RTC survived: IDF has already been advancing the clock from the RTC
    // oscillator while we slept. Adopt the stored state and correct the
    // sleep interval for this unit's measured drift.
    lastSetEpoch_ = rtcLastSetEpoch;
    driftPpm_ = rtcDriftPpm;
    utcOffsetMinutes_ = rtcUtcOffsetMinutes;
    source_ = static_cast<TimeSource>(rtcSource);
    applyTimezone(utcOffsetMinutes_);

    const int64_t now = systemEpoch();
    if (driftPpm_ != 0 && rtcSleepEpoch > 0 && now > rtcSleepEpoch) {
      const int64_t slept = now - rtcSleepEpoch;
      const int64_t corrected = applyDriftCorrection(slept, driftPpm_);
      if (corrected != slept) {
        writeSystemEpoch(rtcSleepEpoch + corrected);
        LOG_INF(TAG, "sleep %lld s corrected by %lld s (%d ppm)", (long long)slept,
                (long long)(corrected - slept), (int)driftPpm_);
      }
    }
    LOG_INF(TAG, "resumed: epoch=%lld src=%s drift=%d ppm", (long long)systemEpoch(),
            timeSourceName(source_), (int)driftPpm_);
    return;
  }

  // Cold boot: the RTC lost power. Anything we restore is approximate — the
  // device could have been off for a minute or a year — so mark it Restored
  // rather than claiming the original source's accuracy.
  load();
  applyTimezone(utcOffsetMinutes_);
  if (lastSetEpoch_ > 0) {
    source_ = TimeSource::Restored;
    LOG_INF(TAG, "cold boot: restored approximate epoch=%lld (stale)", (long long)systemEpoch());
  } else {
    LOG_INF(TAG, "cold boot: no stored time, clock unset");
  }
}

bool Clock::setEpoch(int64_t epoch, TimeSource source, int64_t predictedOverride) {
  if (!isPlausibleEpoch(epoch, kBuildFloor)) {
    LOG_ERR(TAG, "rejected implausible epoch %lld (floor %lld) from %s", (long long)epoch,
            (long long)kBuildFloor, timeSourceName(source));
    return false;
  }

  // Learn from the correction before overwriting the clock. Only meaningful
  // if we had a time already and it has been free-running long enough for
  // drift to dominate the user's own imprecision.
  const int64_t predicted = predictedOverride > 0 ? predictedOverride : systemEpoch();
  if (lastSetEpoch_ > 0 && predicted > lastSetEpoch_) {
    const int64_t elapsed = predicted - lastSetEpoch_;
    const DriftEstimate est = estimateDriftPpm(predicted, epoch, elapsed, driftPpm_);
    if (est.valid) {
      LOG_INF(TAG, "drift %d -> %d ppm (err %lld s over %lld s)", (int)driftPpm_, (int)est.ppm,
              (long long)(predicted - epoch), (long long)elapsed);
      driftPpm_ = est.ppm;
    }
  }

  writeSystemEpoch(epoch);
  lastSetEpoch_ = epoch;
  source_ = source;
  save();

  LOG_INF(TAG, "set epoch=%lld src=%s drift=%d ppm", (long long)epoch, timeSourceName(source),
          (int)driftPpm_);
  return true;
}

int64_t Clock::nowEpoch() const {
  const int64_t now = systemEpoch();
  return isPlausibleEpoch(now, kBuildFloor) ? now : 0;
}

void Clock::setUtcOffsetMinutes(int16_t minutes) {
  if (minutes < -12 * 60 || minutes > 14 * 60) return;
  utcOffsetMinutes_ = minutes;
  applyTimezone(utcOffsetMinutes_);
  save();
}

ClockConfidence Clock::confidence() const {
  const int64_t now = nowEpoch();
  if (now == 0) return ClockConfidence::Unset;
  // A restored time is untrustworthy regardless of how recent it looks: the
  // device may have been unpowered for months between the write and the read.
  if (source_ == TimeSource::Restored) return ClockConfidence::Stale;
  return clockConfidence(now, lastSetEpoch_);
}

void Clock::onBeforeSleep() {
  rtcMagic = kMagic;
  rtcSleepEpoch = systemEpoch();
  rtcLastSetEpoch = lastSetEpoch_;
  rtcDriftPpm = driftPpm_;
  rtcUtcOffsetMinutes = utcOffsetMinutes_;
  rtcSource = static_cast<uint8_t>(source_);
  save();
}

void Clock::load() {
  auto f = FsMan.openForRead(TAG, SNAPIX_CLOCK_FILE);
  if (!f) return;

  PersistedClock rec{};
  if (f->read(&rec, sizeof(rec)) != static_cast<int>(sizeof(rec)) || rec.magic != kMagic) {
    LOG_ERR(TAG, "clock file unreadable or wrong magic");
    return;
  }

  driftPpm_ = rec.driftPpm;
  utcOffsetMinutes_ = rec.utcOffsetMinutes;
  lastSetEpoch_ = rec.lastSetEpoch;

  // Restore the clock to the last value written. It is a floor, not the
  // truth — time passed while the device was unpowered and we cannot know
  // how much — but it beats 1970 for file timestamps and sort order.
  if (isPlausibleEpoch(rec.epoch, kBuildFloor)) {
    writeSystemEpoch(rec.epoch);
  }
}

void Clock::save() const {
  PersistedClock rec{};
  rec.magic = kMagic;
  rec.epoch = systemEpoch();
  rec.lastSetEpoch = lastSetEpoch_;
  rec.driftPpm = driftPpm_;
  rec.utcOffsetMinutes = utcOffsetMinutes_;
  rec.source = static_cast<uint8_t>(source_);

  auto f = FsMan.openForWrite(TAG, SNAPIX_CLOCK_FILE);
  if (!f) {
    LOG_ERR(TAG, "cannot write %s", SNAPIX_CLOCK_FILE);
    return;
  }
  f->write(reinterpret_cast<const uint8_t*>(&rec), sizeof(rec));
  f->close();
}

}  // namespace chrono
}  // namespace snapix
