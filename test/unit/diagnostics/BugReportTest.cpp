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
  ctx.sdHz = 40000000;
  ctx.stateName = "Reader";
  ctx.bookPath = "/achilles.epub";
  ctx.spine = 4;
  ctx.page = 37;
  ctx.pageCount = 293;
  return ctx;
}

}  // namespace

int main() {
  TestUtils::TestRunner runner("Bug Report");

  constexpr uint16_t kCap = 8;

  // The header carries what a reader checks first.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    std::string out;
    writeReport(baseContext(), ring, 125000, collect, &out);

    runner.expectTrue(has(out, "3.11.11"), "reports the firmware version");
    runner.expectTrue(has(out, "chord"), "reports what triggered the capture");
    runner.expectTrue(has(out, "panic"), "reports the previous reset reason");
    runner.expectTrue(has(out, "36852"), "reports the largest free block");
    runner.expectTrue(has(out, "21044"), "reports the heap low-water mark");
    runner.expectTrue(has(out, "/achilles.epub"), "reports the open book");
    runner.expectTrue(has(out, "Reader"), "reports the current state");
    runner.expectTrue(has(out, "37"), "reports the current page");
  }

  // Breadcrumbs read as ages before the capture, oldest first, so the trail
  // runs downhill into the fault.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ring.push(100000, Crumb::StateEnter, 2, 0);
    ring.push(120000, Crumb::PageTurn, 1, 37);
    std::string out;
    writeReport(baseContext(), ring, 125000, collect, &out);

    runner.expectTrue(has(out, "-25.000"), "oldest breadcrumb is 25s before capture");
    runner.expectTrue(has(out, "-5.000"), "newest breadcrumb is 5s before capture");
    runner.expectTrue(has(out, "state"), "names the breadcrumb kind");
    runner.expectTrue(has(out, "page"), "names the page-turn breadcrumb");
    runner.expectTrue(out.find("-25.000") < out.find("-5.000"), "oldest breadcrumb is printed first");
  }

  // An overflowed ring must say so. Silently printing the tail would let a
  // reader conclude the trail starts where it merely got truncated.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    for (uint32_t i = 0; i < kCap + 5; ++i) {
      ring.push(1000 * i, Crumb::PageTurn, 0, static_cast<int16_t>(i));
    }
    std::string out;
    writeReport(baseContext(), ring, 125000, collect, &out);
    runner.expectTrue(has(out, "dropped"), "says entries were dropped");
    runner.expectTrue(has(out, "5"), "reports how many were dropped");
  }

  // An empty ring is a legitimate state (first boot, or just cleared) and must
  // not render as a broken report.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    std::string out;
    writeReport(baseContext(), ring, 125000, collect, &out);
    runner.expectTrue(has(out, "3.11.11"), "an empty ring still produces a header");
    runner.expectTrue(out.size() > 40, "an empty ring still produces a usable report");
  }

  // An unset clock must not print a 1970 timestamp as if it were real.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ReportContext ctx = baseContext();
    ctx.epoch = 0;
    std::string out;
    writeReport(ctx, ring, 125000, collect, &out);
    runner.expectTrue(!has(out, "1970"), "an unset clock does not render as 1970");
    runner.expectTrue(has(out, "unset"), "an unset clock is labelled unset");
  }

  // No book open: spine -1 must not render as a book at spine -1.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ReportContext ctx = baseContext();
    ctx.bookPath = nullptr;
    ctx.spine = -1;
    ctx.page = 0;
    ctx.pageCount = 0;
    std::string out;
    writeReport(ctx, ring, 125000, collect, &out);
    runner.expectTrue(has(out, "none"), "no open book is reported as none");
    runner.expectTrue(!has(out, "spine=-1"), "a closed book does not print a spine index");
  }

  // A missing SD card is a fact worth stating plainly, since so many faults
  // trace back to it.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ReportContext ctx = baseContext();
    ctx.sdPresent = false;
    ctx.sdHz = 0;
    std::string out;
    writeReport(ctx, ring, 125000, collect, &out);
    runner.expectTrue(has(out, "absent"), "a missing SD card is reported as absent");
  }

  // We do not always know the SPI clock the card negotiated. Printing a
  // confident "0 Hz" invites a wrong diagnosis; say nothing instead.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ReportContext ctx = baseContext();
    ctx.sdPresent = true;
    ctx.sdHz = 0;
    std::string out;
    writeReport(ctx, ring, 125000, collect, &out);
    runner.expectTrue(has(out, "sd present"), "a present card is still reported");
    runner.expectTrue(!has(out, "0 Hz"), "an unknown SPI clock is not printed as 0 Hz");
  }

  // Null strings must not crash the one code path that runs when things are
  // already going wrong.
  {
    BreadcrumbHeader hdr{};
    Breadcrumb entries[kCap]{};
    BreadcrumbRing ring(hdr, entries, kCap);
    ReportContext ctx{};
    ctx.trigger = nullptr;
    ctx.version = nullptr;
    ctx.resetReason = nullptr;
    ctx.stateName = nullptr;
    ctx.bookPath = nullptr;
    std::string out;
    writeReport(ctx, ring, 0, collect, &out);
    runner.expectTrue(out.size() > 0, "a context of nulls still renders something");
  }

  return runner.allPassed() ? 0 : 1;
}
