// A small ring of "what was happening just before" records.
//
// Bugs that appear after a long, varied session are hard to attribute from a
// snapshot taken once the damage is done. CrashDebug already had the right
// idea with a single RTC-resident marker; this is that idea with capacity,
// so the report can show the run-up rather than only the moment.
//
// Storage lives in RTC slow memory, which survives both deep sleep (the
// device's "off") and a panic reset. So the ring's bookkeeping lives in that
// storage too, and construction ADOPTS a valid store rather than clearing it
// — a ring that reinitialised itself at boot would destroy the evidence from
// the crash that just rebooted us.
//
// The ring is a view over caller-supplied storage rather than owning a fixed
// array, purely so it can be tested at a legible capacity without hardware.

#pragma once

#include <cstdint>

namespace snapix {
namespace diag {

// What happened. Kept deliberately coarse: these are breadcrumbs, not a log.
enum class Crumb : uint8_t {
  None = 0,
  Boot,        // a=reset reason, b=boot count
  StateEnter,  // a=state id
  BookOpen,    // b=spine index
  PageTurn,    // a=direction, b=page number
  HeapLow,     // b=largest free block / 64
  SdEvent,     // a=0 lost, 1 detected, 2 retry
  Error,       // a=error code, b=detail
  CacheFail,   // b=section index
  Wifi,        // a=0 down, 1 up, b=disconnect reason
  Sleep,       // a=0 entering, 1 woke
  Chord,       // the capture chord fired
};

// Eight bytes, so 256 of them cost 2 KB of a scarce RTC budget. `ms` is
// millis() at the time, which wraps every ~49 days; the report prints ages
// relative to capture, so a wrap between two entries is cosmetic.
struct Breadcrumb {
  uint32_t ms;
  uint8_t type;
  uint8_t a;
  int16_t b;
};

static_assert(sizeof(Breadcrumb) == 8, "breadcrumb must stay 8 bytes to fit the RTC budget");

// Bookkeeping, separated from the entries so both can live in RTC memory and
// be handed to the ring as a view.
struct BreadcrumbHeader {
  uint32_t magic;
  uint16_t head;  // next write slot
  uint16_t count;
  uint32_t dropped;
};

constexpr uint32_t kBreadcrumbMagic = 0x42434D31;  // "BCM1"
constexpr uint16_t kBreadcrumbCapacity = 256;      // 2 KB of entries

inline const char* crumbName(Crumb c) {
  switch (c) {
    case Crumb::None: return "none";
    case Crumb::Boot: return "boot";
    case Crumb::StateEnter: return "state";
    case Crumb::BookOpen: return "book";
    case Crumb::PageTurn: return "page";
    case Crumb::HeapLow: return "heap";
    case Crumb::SdEvent: return "sd";
    case Crumb::Error: return "err";
    case Crumb::CacheFail: return "cachefail";
    case Crumb::Wifi: return "wifi";
    case Crumb::Sleep: return "sleep";
    case Crumb::Chord: return "chord";
  }
  return "?";
}

class BreadcrumbRing {
 public:
  BreadcrumbRing(BreadcrumbHeader& header, Breadcrumb* entries, uint16_t capacity)
      : hdr_(header), entries_(entries), capacity_(capacity) {
    // Adopt only a store that is internally consistent. Uninitialised RTC
    // memory can hold anything, and a plausible-looking magic with a bogus
    // count would index past the array.
    adopted_ = hdr_.magic == kBreadcrumbMagic && hdr_.count <= capacity_ && hdr_.head < capacity_;
    if (!adopted_) {
      reinit();
    }
  }

  // True when the previous session's contents were recovered.
  bool adopted() const { return adopted_; }

  void push(uint32_t ms, Crumb type, uint8_t a = 0, int16_t b = 0) {
    entries_[hdr_.head] = Breadcrumb{ms, static_cast<uint8_t>(type), a, b};
    hdr_.head = static_cast<uint16_t>((hdr_.head + 1) % capacity_);
    if (hdr_.count < capacity_) {
      hdr_.count++;
    } else {
      hdr_.dropped++;  // overwrote an entry nobody has read
    }
  }

  uint16_t size() const { return hdr_.count; }
  uint32_t dropped() const { return hdr_.dropped; }
  uint16_t capacity() const { return capacity_; }

  // Index 0 is the oldest surviving entry.
  const Breadcrumb& at(uint16_t i) const {
    const uint16_t oldest = static_cast<uint16_t>((hdr_.head + capacity_ - hdr_.count) % capacity_);
    return entries_[(oldest + i) % capacity_];
  }

  void clear() { reinit(); }

 private:
  void reinit() {
    hdr_.magic = kBreadcrumbMagic;
    hdr_.head = 0;
    hdr_.count = 0;
    hdr_.dropped = 0;
  }

  BreadcrumbHeader& hdr_;
  Breadcrumb* entries_;
  uint16_t capacity_;
  bool adopted_ = false;
};

}  // namespace diag
}  // namespace snapix
