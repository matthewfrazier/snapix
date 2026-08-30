// A card that was physically in the slot went undetected for an entire
// session because SDCardManager::begin() ran once at boot and nothing ever
// retried it. These tests pin the retry policy that fixes it — in particular
// the millis() wraparound, which if handled naively strands the device in the
// never-retry state for the rest of the session.

#include "SdRetryPolicy.h"
#include "test_utils.h"

int main() {
  TestUtils::TestRunner runner("SD Retry Policy");

  using snapix::sdx::kSdRetryIntervalMs;
  using snapix::sdx::shouldRetrySd;

  // Nothing attempted yet: always try, so the first failed operation after
  // boot immediately gets a second chance.
  runner.expectTrue(shouldRetrySd(0, 0), "no prior attempt retries immediately");
  runner.expectTrue(shouldRetrySd(0, 999999), "no prior attempt retries regardless of now");

  // Inside the interval: hold off. Without this a genuinely empty slot pays
  // the full 40/20/10/4 MHz ladder on every file operation.
  runner.expectFalse(shouldRetrySd(1000, 1000), "same instant does not retry");
  runner.expectFalse(shouldRetrySd(1000, 1000 + kSdRetryIntervalMs - 1),
                     "just inside the interval does not retry");

  // At or past the interval: retry.
  runner.expectTrue(shouldRetrySd(1000, 1000 + kSdRetryIntervalMs),
                    "exactly at the interval retries");
  runner.expectTrue(shouldRetrySd(1000, 1000 + kSdRetryIntervalMs + 1),
                    "past the interval retries");

  // --- millis() wraparound -------------------------------------------------
  // millis() wraps to 0 about every 49 days. A naive `now - last >= interval`
  // on signed types, or a `now > last` guard, would refuse to retry forever
  // after the wrap. Unsigned arithmetic must carry it correctly.
  {
    constexpr uint32_t nearMax = 0xFFFFFFFFu - 1000;
    runner.expectFalse(shouldRetrySd(nearMax, nearMax + 500),
                       "across the wrap, inside the interval still holds off");
    runner.expectTrue(shouldRetrySd(nearMax, nearMax + kSdRetryIntervalMs),
                      "across the wrap, past the interval retries");
  }

  // A custom interval is honoured — used to make the on-device behaviour
  // testable at a tighter cadence than the shipped default.
  runner.expectTrue(shouldRetrySd(100, 200, 100), "custom interval elapsed");
  runner.expectFalse(shouldRetrySd(100, 150, 100), "custom interval not yet elapsed");

  return runner.allPassed() ? 0 : 1;
}
