// A ring of breadcrumbs recording what the device was doing before a fault.
//
// The hard requirement is survival: this storage lives in RTC memory so it
// outlives both deep sleep and a panic reset. That means the ring's own
// bookkeeping (head, count, dropped) lives in that storage too, and a fresh
// BreadcrumbRing constructed at boot must ADOPT what is already there rather
// than reinitialise it. A ring that resets itself on construction would erase
// exactly the evidence it exists to keep.

#include "Breadcrumbs.h"
#include "test_utils.h"

using snapix::diag::Breadcrumb;
using snapix::diag::BreadcrumbHeader;
using snapix::diag::BreadcrumbRing;
using snapix::diag::Crumb;

int main() {
  TestUtils::TestRunner runner("Breadcrumb Ring");

  // Small capacity so wrap behaviour is legible.
  constexpr uint16_t kCap = 4;

  // A fresh, zeroed store must be initialised, not adopted.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    runner.expectTrue(!ring.adopted(), "a zeroed store is initialised, not adopted");
    runner.expectEq<uint16_t>(0, ring.size(), "a new ring is empty");
    runner.expectEq<uint32_t>(0, ring.dropped(), "a new ring has dropped nothing");
  }

  // Pushes below capacity keep order, oldest first.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ring.push(10, Crumb::Boot, 1, 100);
    ring.push(20, Crumb::StateEnter, 2, 200);

    runner.expectEq<uint16_t>(2, ring.size(), "size counts what was pushed");
    runner.expectEq<uint32_t>(10, ring.at(0).ms, "at(0) is the oldest entry");
    runner.expectEq<uint32_t>(20, ring.at(1).ms, "at(1) is the newer entry");
    runner.expectEq<uint8_t>(static_cast<uint8_t>(Crumb::StateEnter), ring.at(1).type,
                             "type round-trips");
    runner.expectEq<uint8_t>(2, ring.at(1).a, "byte payload round-trips");
    runner.expectEq<int16_t>(200, ring.at(1).b, "short payload round-trips");
  }

  // Overflow evicts the oldest and counts the loss. Without the count, a
  // report cannot say whether it holds the whole story or a tail of it.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    for (uint32_t i = 1; i <= 6; ++i) {
      ring.push(i * 10, Crumb::PageTurn, static_cast<uint8_t>(i), static_cast<int16_t>(i));
    }

    runner.expectEq<uint16_t>(kCap, ring.size(), "size saturates at capacity");
    runner.expectEq<uint32_t>(2, ring.dropped(), "dropped counts evicted entries");
    runner.expectEq<uint32_t>(30, ring.at(0).ms, "oldest surviving entry is third pushed");
    runner.expectEq<uint32_t>(60, ring.at(3).ms, "newest entry is last pushed");
  }

  // Negative payloads must survive: spine index is -1 when no book is open.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ring.push(1, Crumb::BookOpen, 0, -1);
    runner.expectEq<int16_t>(-1, ring.at(0).b, "negative payload survives");
  }

  // Adoption: the whole point. Re-constructing over live storage, as happens
  // on every boot, must recover the existing contents untouched.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    {
      BreadcrumbRing first(hdr, entries, kCap);
      first.push(11, Crumb::Error, 7, 70);
      first.push(22, Crumb::SdEvent, 8, 80);
    }
    BreadcrumbRing second(hdr, entries, kCap);
    runner.expectTrue(second.adopted(), "an initialised store is adopted on reconstruction");
    runner.expectEq<uint16_t>(2, second.size(), "adopted ring keeps its entries");
    runner.expectEq<uint32_t>(11, second.at(0).ms, "adopted ring keeps oldest entry");
    runner.expectEq<uint32_t>(22, second.at(1).ms, "adopted ring keeps newest entry");

    // And it must keep recording from where it left off.
    second.push(33, Crumb::Chord, 9, 90);
    runner.expectEq<uint16_t>(3, second.size(), "adopted ring continues recording");
    runner.expectEq<uint32_t>(33, second.at(2).ms, "continued entry lands after the old ones");
  }

  // Garbage in RTC memory (cold boot, unprogrammed area) must NOT be adopted
  // as if it were a valid ring, or the report is fiction.
  {
    BreadcrumbHeader hdr{};
    hdr.magic = 0xDEADBEEF;
    hdr.head = 9999;
    hdr.count = 9999;
    hdr.dropped = 12345;
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    runner.expectTrue(!ring.adopted(), "a wrong magic is not adopted");
    runner.expectEq<uint16_t>(0, ring.size(), "a rejected store starts empty");
    runner.expectEq<uint32_t>(0, ring.dropped(), "a rejected store resets dropped");
  }

  // A valid magic with an out-of-range head or count is still corrupt. Trusting
  // it would index past the entry array.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    {
      BreadcrumbRing seed(hdr, entries, kCap);
      seed.push(1, Crumb::Boot, 0, 0);
    }
    hdr.count = kCap + 7;  // impossible
    BreadcrumbRing ring(hdr, entries, kCap);
    runner.expectTrue(!ring.adopted(), "an impossible count is rejected");
    runner.expectEq<uint16_t>(0, ring.size(), "a rejected store starts empty");
  }

  // clear() wipes bookkeeping so a dumped ring does not repeat itself in the
  // next report.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ring.push(1, Crumb::Boot, 0, 0);
    ring.push(2, Crumb::Boot, 0, 0);
    ring.clear();
    runner.expectEq<uint16_t>(0, ring.size(), "clear empties the ring");
    runner.expectEq<uint32_t>(0, ring.dropped(), "clear resets the dropped count");
    ring.push(3, Crumb::Boot, 0, 0);
    runner.expectEq<uint16_t>(1, ring.size(), "ring records again after clear");
    runner.expectEq<uint32_t>(3, ring.at(0).ms, "post-clear entry is the oldest");
  }

  // Eight bytes per entry is the budget that makes 256 of them affordable in
  // RTC memory; a silent grow would blow it.
  runner.expectEq<size_t>(8, sizeof(Breadcrumb), "a breadcrumb stays 8 bytes");

  return runner.allPassed() ? 0 : 1;
}
