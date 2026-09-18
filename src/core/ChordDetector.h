// "Hold these buttons together for N milliseconds."
//
// Used to trigger a diagnostic capture without stealing a single-button
// gesture from the reader. The chord MUST span ADC groups to be detectable:
// Back sits on the GPIO1 resistor ladder, Down on GPIO2, so both read at once.
// Two buttons on the same ladder produce one blended voltage that can alias to
// a third button entirely — see InputManager::getButtonFromADC. Choosing a
// same-ladder pair would give a chord that never fires and occasionally
// triggers something else.
//
// Pure and header-only: no Arduino, no clock of its own, so the timing rules
// can be tested without hardware.

#pragma once

#include <cstdint>

namespace snapix {
namespace diag {

class ChordDetector {
 public:
  ChordDetector(uint8_t mask, uint32_t holdMs) : mask_(mask), holdMs_(holdMs) {}

  // Feed the debounced button bitmask each poll. Returns true exactly once
  // per completed hold. Extra buttons beyond the chord are tolerated: on a
  // six-key device a stray press should not silently void a deliberate hold.
  bool update(uint8_t state, uint32_t nowMs) {
    const bool closed = (state & mask_) == mask_;

    if (!closed) {
      holding_ = false;
      fired_ = false;
      return false;
    }

    if (!holding_) {
      // fired_ is already false: every path that clears holding_ clears it too.
      holding_ = true;
      startMs_ = nowMs;
      return false;
    }

    if (fired_) {
      return false;  // one capture per hold, however long it lasts
    }

    // Unsigned subtraction so the ~49-day millis() wrap carries correctly;
    // comparing timestamps directly would fire instantly or never again.
    if (static_cast<uint32_t>(nowMs - startMs_) >= holdMs_) {
      fired_ = true;
      return true;
    }
    return false;
  }

  // Abandon an in-progress hold, for when the UI changes underfoot and the
  // buttons being held were meant for whatever is now on screen.
  void reset() {
    holding_ = false;
    fired_ = false;
  }

  // The chord is closed and being counted. Drives on-screen feedback — a user
  // with no indication that the hold registered will let go too early.
  bool armed() const { return holding_ && !fired_; }

  // Progress toward the capture, for that feedback.
  uint32_t heldMs(uint32_t nowMs) const {
    return holding_ ? static_cast<uint32_t>(nowMs - startMs_) : 0;
  }

 private:
  uint8_t mask_;
  uint32_t holdMs_;
  uint32_t startMs_ = 0;
  bool holding_ = false;
  bool fired_ = false;
};

}  // namespace diag
}  // namespace snapix
