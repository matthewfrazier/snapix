// Detecting "hold Back and Down together for 3 seconds" to capture a report.
//
// The chord must cross ADC groups to be detectable at all: Back sits on the
// GPIO1 resistor ladder and Down on GPIO2, so both can be read at once. Two
// buttons on the SAME ladder blend into one voltage and can alias to a third
// button entirely, which is why this is not a free choice of any two keys.
//
// Everything here is about not firing when the user did not mean it, and
// firing exactly once when they did.

#include "ChordDetector.h"
#include "test_utils.h"

using snapix::diag::ChordDetector;

namespace {
// Button bit positions follow snapix::Button (Up, Down, Left, Right, Center,
// Back, Power).
constexpr uint8_t kDown = 1u << 1;
constexpr uint8_t kBack = 1u << 5;
constexpr uint8_t kChord = kDown | kBack;
constexpr uint8_t kCenter = 1u << 4;
constexpr uint32_t kHold = 3000;
}  // namespace

int main() {
  TestUtils::TestRunner runner("Chord Detector");

  // Held for the full duration: fires once, and only once.
  {
    ChordDetector d(kChord, kHold);
    runner.expectTrue(!d.update(kChord, 0), "does not fire the instant the chord closes");
    runner.expectTrue(!d.update(kChord, kHold - 1), "does not fire one ms early");
    runner.expectTrue(d.update(kChord, kHold), "fires exactly at the hold duration");
    runner.expectTrue(!d.update(kChord, kHold + 1), "does not fire again while still held");
    runner.expectTrue(!d.update(kChord, kHold + 5000), "does not repeat on a long hold");
  }

  // Released and held again: fires a second time. Capturing twice is a
  // legitimate thing to want.
  {
    ChordDetector d(kChord, kHold);
    d.update(kChord, 0);
    runner.expectTrue(d.update(kChord, kHold), "first capture fires");
    d.update(0, kHold + 100);  // released
    d.update(kChord, kHold + 200);
    runner.expectTrue(d.update(kChord, kHold + 200 + kHold), "fires again after release and re-hold");
  }

  // Letting go early must not fire, and must not leave credit behind: the
  // next attempt starts the clock over.
  {
    ChordDetector d(kChord, kHold);
    d.update(kChord, 0);
    runner.expectTrue(!d.update(kDown, kHold - 500), "releasing Back before the hold cancels");
    runner.expectTrue(!d.update(kChord, kHold), "re-closing the chord restarts the timer");
    runner.expectTrue(d.update(kChord, kHold + kHold), "fires only after a full fresh hold");
  }

  // A partial chord never fires however long it is held. Down alone is a page
  // turn and Back alone exits; neither may capture a report.
  {
    ChordDetector d(kChord, kHold);
    d.update(kDown, 0);
    runner.expectTrue(!d.update(kDown, kHold * 3), "Down alone never fires");
    d.update(kBack, 0);
    runner.expectTrue(!d.update(kBack, kHold * 3), "Back alone never fires");
    runner.expectTrue(!d.update(0, kHold * 4), "no buttons never fires");
  }

  // Extra buttons alongside the chord still count. The user is holding two
  // keys on a small device; a stray third press should not silently void it.
  {
    ChordDetector d(kChord, kHold);
    d.update(kChord | kCenter, 0);
    runner.expectTrue(d.update(kChord | kCenter, kHold), "a superset of the chord still fires");
  }

  // millis() wraps about every 49 days. Signed or naive arithmetic here would
  // either fire instantly or never again until reboot.
  {
    ChordDetector d(kChord, kHold);
    constexpr uint32_t nearMax = 0xFFFFFFFFu - 1000;
    d.update(kChord, nearMax);
    runner.expectTrue(!d.update(kChord, nearMax + 500), "across the wrap, still waiting mid-hold");
    runner.expectTrue(d.update(kChord, nearMax + kHold), "across the wrap, fires at the right time");
  }

  // reset() abandons an in-progress hold. Used when the UI changes underfoot
  // so a capture is not triggered by buttons meant for something else.
  {
    ChordDetector d(kChord, kHold);
    d.update(kChord, 0);
    d.reset();
    runner.expectTrue(!d.update(kChord, kHold), "reset abandons the in-progress hold");
    runner.expectTrue(d.update(kChord, kHold * 2), "a full hold after reset still fires");
  }

  // armed() drives on-screen feedback: the user needs to know the hold is
  // being counted, or they will let go early and think it is broken.
  {
    ChordDetector d(kChord, kHold);
    runner.expectTrue(!d.armed(), "not armed before the chord closes");
    d.update(kChord, 0);
    runner.expectTrue(d.armed(), "armed while the chord is being held");
    d.update(0, 100);
    runner.expectTrue(!d.armed(), "not armed once released");
  }

  // heldMs() lets the UI show progress toward the capture.
  {
    ChordDetector d(kChord, kHold);
    d.update(kChord, 1000);
    runner.expectEq<uint32_t>(0, d.heldMs(1000), "held time starts at zero");
    runner.expectEq<uint32_t>(500, d.heldMs(1500), "held time tracks the hold");
    d.update(0, 1600);
    runner.expectEq<uint32_t>(0, d.heldMs(2000), "held time is zero when not holding");
  }

  return runner.allPassed() ? 0 : 1;
}
