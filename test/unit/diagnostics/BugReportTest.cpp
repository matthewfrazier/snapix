// Rendering a captured report.
//
// This runs at the worst possible moment — often because the heap is already
// too fragmented to lay out a page — so it streams through a caller-owned
// sink and a small stack buffer instead of building a string. Anything that
// allocates here fails exactly when it is needed.
//
// The tests care about two things: that the facts a reader needs are present
// and correctly attributed, and that the breadcrumb trail reads backwards in
// time from the capture, which is how a person actually retraces a fault.

#include <string>

#include "BugReport.h"
#include "test_utils.h"

using snapix::diag::Breadcrumb;
using snapix::diag::BreadcrumbHeader;
using snapix::diag::BreadcrumbRing;
using snapix::diag::Crumb;
using snapix::diag::ReportContext;
using snapix::diag::writeReport;

namespace {

void collect(void* user, const char* text) { static_cast<std::string*>(user)->append(text); }

bool has(const std::string& hay, const char* needle) { return hay.find(needle) != std::string::npos; }

ReportContext baseContext() {
  ReportContext ctx{};
  ctx.version = "3.11.11";
  ctx.trigger = "chord";
  ctx.resetReason = "panic";
  ctx.uptimeMs = 125000;
  ctx.bootCount = 7;
  ctx.epoch = 1788105980;
  ctx.heapFree = 46556;
  ctx.heapLargest = 36852;
  ctx.heapMinFree = 21044;
  ctx.sdPresent = true;
  ctx.stateName = "Reader";
  ctx.bookPath = "/achilles.epub";
  return ctx;
}

// Every case needs the same live ring over its own storage; only the contents
// differ. BreadcrumbRingTest keeps its setup explicit on purpose, because
// several of its cases doctor the header.
constexpr uint16_t kCap = 8;

struct Fixture {
  BreadcrumbHeader hdr{};
  Breadcrumb entries[kCap]{};
  BreadcrumbRing ring{hdr, entries, kCap};
  std::string out;
};

}  // namespace

int main() {
  TestUtils::TestRunner runner("Bug Report");

  // The header carries what a reader checks first.
  {
    Fixture f;
    writeReport(baseContext(), f.ring, 125000, collect, &f.out);

    runner.expectTrue(has(f.out, "3.11.11"), "reports the firmware version");
    runner.expectTrue(has(f.out, "chord"), "reports what triggered the capture");
    runner.expectTrue(has(f.out, "panic"), "reports the previous reset reason");
    runner.expectTrue(has(f.out, "36852"), "reports the largest free block");
    runner.expectTrue(has(f.out, "21044"), "reports the heap low-water mark");
    runner.expectTrue(has(f.out, "/achilles.epub"), "reports the open book");
    runner.expectTrue(has(f.out, "Reader"), "reports the current state");
      }

  // Breadcrumbs read as ages before the capture, oldest first, so the trail
  // runs downhill into the fault.
  {
    Fixture f;
    f.ring.push(100000, Crumb::StateEnter, 2, 0);
    f.ring.push(120000, Crumb::Chord, 1, 37);
    writeReport(baseContext(), f.ring, 125000, collect, &f.out);

    runner.expectTrue(has(f.out, "-25.000"), "oldest breadcrumb is 25s before capture");
    runner.expectTrue(has(f.out, "-5.000"), "newest breadcrumb is 5s before capture");
    runner.expectTrue(has(f.out, "state"), "names the breadcrumb kind");
    runner.expectTrue(has(f.out, "chord"), "names a second, different breadcrumb kind");
    runner.expectTrue(f.out.find("-25.000") < f.out.find("-5.000"), "oldest breadcrumb is printed first");
  }

  // An overflowed ring must say so. Silently printing the tail would let a
  // reader conclude the trail starts where it merely got truncated.
  {
    Fixture f;
    for (uint32_t i = 0; i < kCap + 5; ++i) {
      f.ring.push(1000 * i, Crumb::Chord, 0, static_cast<int16_t>(i));
    }
    writeReport(baseContext(), f.ring, 125000, collect, &f.out);
    runner.expectTrue(has(f.out, "dropped"), "says entries were dropped");
    runner.expectTrue(has(f.out, "5"), "reports how many were dropped");
  }

  // An empty ring is a legitimate state (first boot, or just cleared) and must
  // not render as a broken report.
  {
    Fixture f;
    writeReport(baseContext(), f.ring, 125000, collect, &f.out);
    runner.expectTrue(has(f.out, "3.11.11"), "an empty ring still produces a header");
    runner.expectTrue(f.out.size() > 40, "an empty ring still produces a usable report");
  }

  // An unset clock must not print a 1970 timestamp as if it were real.
  {
    Fixture f;
    ReportContext ctx = baseContext();
    ctx.epoch = 0;
    writeReport(ctx, f.ring, 125000, collect, &f.out);
    runner.expectTrue(!has(f.out, "1970"), "an unset clock does not render as 1970");
    runner.expectTrue(has(f.out, "unset"), "an unset clock is labelled unset");
  }

  // No book open: spine -1 must not render as a book at spine -1.
  {
    Fixture f;
    ReportContext ctx = baseContext();
    ctx.bookPath = nullptr;
    writeReport(ctx, f.ring, 125000, collect, &f.out);
    runner.expectTrue(has(f.out, "none"), "no open book is reported as none");
    runner.expectTrue(!has(f.out, "/achilles.epub"), "a closed book prints no path");
  }

  // A missing SD card is a fact worth stating plainly, since so many faults
  // trace back to it.
  {
    Fixture f;
    ReportContext ctx = baseContext();
    ctx.sdPresent = false;
    writeReport(ctx, f.ring, 125000, collect, &f.out);
    runner.expectTrue(has(f.out, "absent"), "a missing SD card is reported as absent");
  }

  // Null strings must not crash the one code path that runs when things are
  // already going wrong.
  {
    Fixture f;
    ReportContext ctx{};
    ctx.trigger = nullptr;
    ctx.version = nullptr;
    ctx.resetReason = nullptr;
    ctx.stateName = nullptr;
    ctx.bookPath = nullptr;
    writeReport(ctx, f.ring, 0, collect, &f.out);
    runner.expectTrue(f.out.size() > 0, "a context of nulls still renders something");
  }

  return runner.allPassed() ? 0 : 1;
}
