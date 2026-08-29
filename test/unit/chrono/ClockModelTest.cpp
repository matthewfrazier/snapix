// The device has no 32.768 kHz crystal (CONFIG_RTC_CLK_SRC_INT_RC), so the
// clock that runs through deep sleep is an internal RC oscillator with real
// drift. A clock that is only ever set — never corrected — is therefore wrong
// within days. These tests pin the model that makes a manually-set clock
// usable: plausibility checks on what we accept, and a learned drift rate so
// each correction improves the next interval.
//
// Pure and host-testable on purpose: drift only manifests over hours of real
// elapsed time on hardware, which is not a loop you can iterate in.

#include <string>

#include "ClockModel.h"
#include "test_utils.h"

int main() {
  TestUtils::TestRunner runner("Clock Model");

  using namespace snapix::chrono;

  // A representative "now" well after any plausible build date.
  constexpr int64_t kNow = 1786000000;  // 2026-08-15-ish

  // --- plausibility -------------------------------------------------------
  // Anything we accept from a browser, a serial command or a restored file
  // gets checked. A zero or garbage epoch silently accepted is worse than no
  // clock at all: the UI shows 1970 and the user cannot tell it is broken.
  runner.expectTrue(isPlausibleEpoch(kNow, kNow - 86400), "a current timestamp is plausible");
  runner.expectFalse(isPlausibleEpoch(0, kNow - 86400), "epoch zero is rejected");
  runner.expectFalse(isPlausibleEpoch(-1, kNow - 86400), "negative is rejected");
  runner.expectFalse(isPlausibleEpoch(kNow - 86400 - 1, kNow - 86400),
                     "before the build floor is rejected");
  runner.expectTrue(isPlausibleEpoch(kNow - 86400, kNow - 86400),
                    "exactly the build floor is accepted");
  runner.expectFalse(isPlausibleEpoch(kNow + kMaxFutureSeconds + 1, kNow - 86400),
                     "absurdly far future is rejected");

  // --- drift estimation ---------------------------------------------------
  // When the user corrects the clock we learn from the size of the error.
  // Gaining 60s over 10 days is +69 ppm.
  {
    const int64_t elapsed = 10 * 86400;
    const DriftEstimate d = estimateDriftPpm(kNow + 60, kNow, elapsed, 0);
    runner.expectTrue(d.valid, "10-day correction yields a usable estimate");
    runner.expectEq(69, static_cast<int>(d.ppm), "gaining 60s over 10 days is +69 ppm");
  }
  {
    const int64_t elapsed = 10 * 86400;
    const DriftEstimate d = estimateDriftPpm(kNow - 60, kNow, elapsed, 0);
    runner.expectEq(-69, static_cast<int>(d.ppm), "losing 60s over 10 days is -69 ppm");
  }

  // Too short an interval cannot distinguish drift from the user being a few
  // seconds sloppy when they set it. Refuse rather than learn noise.
  {
    const DriftEstimate d = estimateDriftPpm(kNow + 5, kNow, 60, 0);
    runner.expectFalse(d.valid, "a 60s interval is too short to learn from");
  }
  {
    const DriftEstimate d = estimateDriftPpm(kNow + 5, kNow, 0, 0);
    runner.expectFalse(d.valid, "zero elapsed cannot yield a rate");
  }

  // An implausibly large rate means something other than drift happened —
  // a timezone change, a bad set, a reset. Learning from it would poison the
  // estimate for every later interval.
  {
    const DriftEstimate d = estimateDriftPpm(kNow + 86400, kNow, 2 * 86400, 0);
    runner.expectFalse(d.valid, "half-a-day-per-day is not drift, it is a bad set");
  }

  // Successive estimates are blended, not replaced: one noisy correction
  // should not throw away everything learned before it.
  {
    const DriftEstimate d = estimateDriftPpm(kNow + 60, kNow, 10 * 86400, 100);
    runner.expectTrue(d.valid, "blends with a prior estimate");
    runner.expectTrue(d.ppm > 69 && d.ppm < 100,
                      "blended rate lands between the prior and the new observation");
  }

  // --- applying drift -----------------------------------------------------
  // A clock running 100 ppm fast has gained 8.64s after a day; correcting
  // means subtracting that.
  runner.expectEq(int64_t{86400 - 8}, applyDriftCorrection(86400, 100),
                  "100 ppm fast over a day is corrected by ~8s");
  runner.expectEq(int64_t{86400 + 8}, applyDriftCorrection(86400, -100),
                  "100 ppm slow over a day is corrected the other way");
  runner.expectEq(int64_t{86400}, applyDriftCorrection(86400, 0), "zero ppm is a no-op");
  runner.expectEq(int64_t{0}, applyDriftCorrection(0, 500), "zero elapsed stays zero");

  // Correction must never run the clock backwards or to zero, however wild
  // the stored rate is — a monotonic clock that is wrong beats one that
  // jumps backwards mid-session.
  runner.expectTrue(applyDriftCorrection(86400, 2000000) > 0,
                    "an absurd stored rate cannot invert the interval");

  // --- confidence ---------------------------------------------------------
  // The UI needs to distinguish "set and trustworthy" from "set a long time
  // ago and probably minutes out" from "never set".
  runner.expectTrue(clockConfidence(0, 0) == ClockConfidence::Unset,
                    "never set reads as Unset");
  runner.expectTrue(clockConfidence(kNow, kNow - 3600) == ClockConfidence::Good,
                    "set an hour ago is Good");
  runner.expectTrue(clockConfidence(kNow, kNow - 40 * 86400) == ClockConfidence::Stale,
                    "set 40 days ago is Stale");

  return runner.allPassed() ? 0 : 1;
}
