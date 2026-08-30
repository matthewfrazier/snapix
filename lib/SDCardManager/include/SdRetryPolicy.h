// When to re-attempt SD detection after a failure.
//
// SDCardManager::begin() ran exactly once, at boot. Every operation then
// checked `initialized` and gave up, so a single transient detection failure
// — a cold contact, a jostled card, unlucky power-on timing — left the device
// with no SD for the whole session, showing "NO SD CARD" with a card sitting
// in the slot. Recovering needed a reboot the user had no reason to suspect.
//
// Retrying on every failed operation instead is not free: begin() walks a
// 40/20/10/4 MHz ladder with a 50 ms settle between rungs, so a genuinely
// empty slot would cost ~200 ms per file operation and make the UI crawl.
// Hence a rate limit — retry often enough to recover promptly, rarely enough
// that a truly absent card is cheap.
//
// Pure and header-only so the policy is testable without hardware or a clock.

#pragma once

#include <cstdint>

namespace snapix {
namespace sdx {

// Long enough that an empty slot costs little, short enough that a user who
// reseats a card sees it appear without knowing to reboot.
constexpr uint32_t kSdRetryIntervalMs = 3000;

// millis() wraps roughly every 49 days. Unsigned subtraction handles the wrap
// correctly; comparing timestamps directly would not, and would strand the
// device in the never-retry state until the next reboot.
inline bool shouldRetrySd(uint32_t lastAttemptMs, uint32_t nowMs, uint32_t intervalMs = kSdRetryIntervalMs) {
  if (lastAttemptMs == 0) return true;  // no attempt recorded yet
  return static_cast<uint32_t>(nowMs - lastAttemptMs) >= intervalMs;
}

}  // namespace sdx
}  // namespace snapix
