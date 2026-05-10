# xtenia fork backlog

Open work tracked on the `xtenia/devharness` branch. Companion to the
top-level investigation at
`/home/ra/code/xtenia/snapix-telemetry-plan.md`.

## Bug A — IniParser silently coerces `0xFF`-style values to 0

**Status:** fix landing in this branch (`parseColor` accepts `0x` prefix).

**Symptom:** a `.theme` file containing `text_color = 0xFF` gets parsed as
`0` (`strtol` with base 10 stops at the `x`), making `selectionTextBlack =
true`. Highlighted Settings rows render black-on-black; the theme name is
unreadable. First hit: `light-literata-body.theme` during the SD-streamed
Literata work, 2026-05-09.

**Root cause:** `src/IniParser.cpp:174` uses `strtol(value, &end, 10)`.

**Fix shipped here:** `parseColor` checks for a `0x`/`0X` prefix and uses
base-16 in that branch; `parseInt` unchanged (avoids accidental octal
regressions on `01`, `09`, etc).

**Still owed:**
- Add unit tests for hex literals; today
  `test/unit/ini/IniParserTest.cpp` duplicates the parser as a private mock
  (lines 19-145), so the live class is not exercised. Refactor the test
  target to compile the production `IniParser.cpp` in.
- Add a parse-warning channel emitting `W:` events for ambiguous values
  (hex prefix that didn't match, surrounding quotes, out-of-range numerics,
  unknown named colors). Plumb through `WarnCallback` parameter on
  `parseFile` / `parseString`. ~30 LOC, ~250 B flash.

**Affected callsites surveyed** (no shipped `.theme` file in tree uses
hex; only user themes at risk):
- `src/ThemeManager.cpp:75,81,83,89,91` — 5 color keys via `parseColor`
- `src/ThemeManager.cpp:97-122` — 9 layout keys via `parseInt` (decimal
  conventions; clamped after parse, so symptoms mild)

## Bug B — heap fragmentation aborts during image extraction

**Status:** root cause identified, fix not yet attempted.

**Symptom:** snapix's `ReaderAsyncJobsController.cpp:188-211` aborts
ongoing async jobs when free heap < 15 KB or largest contiguous block <
8 KB. We saw `largest=7668 free=16200` while extracting `OEBPS/Images/title.jpg`
in chapter 4 of `City_of_Ash_and_Red`. Reader retries 3×, then leaves the
section cache truncated; user must reset.

**Real failing allocation:** the gate fires preventively; the actual would-fail
alloc is the **32 KB inflate dictionary** (`INFLATE_DICT_SIZE` in
`lib/InflateReader/src/InflateReader.cpp:7`), allocated by
`InflateReader::init(true, nullptr)` because the image-extract path's
`readItemFn` does not plumb a `dictBuffer` (signature at
`lib/Epub/src/Epub/parsers/ChapterHtmlSlimParser.h:92`).

**Fix to land:** plumb `dictBuffer` (the framebuffer, 48 KB DRAM, already
allocated and idle during read) through `readItemFn`. Every other extraction
path in the codebase already does this — see `lib/Epub/src/Epub.cpp:22-27`,
used at `:80`, `:118`, `:160`, `:227`, `:300`, and via
`EpubChapterParser.cpp:233-237`. Image extract is the only outlier.

**Estimated win:** removes the largest contiguous allocation from the image
pipe; the 8 KB largest-block gate becomes a true safety net rather than the
principal failure mode.

**Estimated risk:** the framebuffer is single-resource and already
borrowed by other render passes; need to verify no concurrent renderer can
collide. The chapter-extract path already coexists, so precedent exists.

**Heap-headroom gate constants** (4 sets, no unified policy — followup):
| Site | free | largest |
|---|---|---|
| `ReaderAsyncJobsController.cpp:197,206` (async abort) | 15 KB | 8 KB |
| `ReaderSupport.cpp:62` (`isHeapCritical`) | 28 KB | 10 KB |
| `PageCache.cpp:858` (hot-extend defrag) | — | 15 KB |
| `PageCache.cpp:896-905` (cold-extend) | 50 KB | 25 KB |

## Cold-extend livelock (suspected)

`PageCache.cpp::tryExtendPageCache` returns `false` and emits
`cold extend deferred — heap headroom insufficient` repeatedly when the
gate is breached. Nothing in the path frees memory, so the worker keeps
re-attempting on each idle wake. No automatic recovery wired.

**Proposed mitigation:** after N consecutive deferrals without progress,
call `FontManager::clearStreamingBitmapCaches()` once before the next
attempt (function exists at `src/FontManager.cpp:468`, called at book
transitions today via `src/states/ReaderState.cpp:565`). Would close the
livelock loop.

**Why deferred:** want telemetry data showing the livelock is real before
changing recovery logic.

## Telemetry plan

See `/home/ra/code/xtenia/snapix-telemetry-plan.md` for the full design.
Headlines:

- New event tags: `A:` heap allocs, `K:` threshold breaches, `W:` parse
  warnings; extend existing `H:` with `minfree` + free-block-count.
- Per-allocation tag stack (`XTH_ALLOC_TAG`) for attributing alloc
  pressure to logical phases (ZIP-extract / JPEG-decode / Font-load).
- Host-side `tools/host-harness/heap_analyzer.py` ingests the new event
  stream and produces timeline / tag-histogram / near-miss reports.
- Total cost: < 200 B DRAM steady-state, ~1.5 KB flash on top of the
  existing harness.

## Glyph cache corruption (Bug C, observed 2026-05-09 evening)

**Status:** known to occur, root cause not yet pinpointed; soft reset clears.

**Symptom:** during extended Literata-streaming reading session, the
lowercase `d` glyph (U+0064) rendered as a solid black tofu rectangle
across every occurrence on every page until the device was reset. Confirmed
deterministic per-session — it was 100% on every `d`, no other letter
affected — but cleared by a soft RTS reset. After reset, body text rendered
`d` correctly with no other change made.

**Verified not in the file:** pulled `/config/fonts/literata-18/regular.epdfont`
back via the harness `read` command, parsed the glyph table, confirmed `d`
(idx 68) has `w=22 h=30 advX=23 left=1 top=29 dataLen=165` matching `b`'s
metrics exactly, with non-degenerate bitmap data starting `00 00 01 aa a0 …`.
File was identical to what we wrote.

**Implication:** the corruption is in snapix's runtime per-font streaming
glyph cache (the LRU bitmap cache populated on first lookup of each glyph),
not on disk. Most plausible cause: a heap-fragmentation event during a
cache load wrote a partial bitmap into the slot, OR an eviction-during-read
race left invalid bytes.

**Telemetry that would catch this:**
- Per-glyph bitmap CRC32 stored alongside the cache entry; checked on every
  hit. Mismatch logs `E: glyph-cache-mismatch font=<id> codepoint=<U+xxxx>`
  and invalidates the slot. Cost: ~1 KB DRAM for CRCs at typical cache
  sizes; one CRC32 per hit (~few µs at 160 MHz on 165 B).
- Bubble SD read errors as harness `E:` events instead of letting
  `Storage.cpp` swallow them. Today, an SD I/O hiccup mid-glyph-load is
  invisible to the host.
- Heap-state tag attached to cache populations: when an entry is loaded,
  record `(free, largest)` at load time; on mismatch, the snapshot tells us
  whether fragmentation co-occurred.

**Proposed fix path** (after telemetry confirms cause):
- If fragmentation-correlated → call `clearStreamingBitmapCaches()` from a
  recovery hook when largest_block drops below a soft threshold (e.g.,
  12 KB) before cache loads, not after corruption.
- If eviction race → ensure cache writes are atomic (full bitmap copied
  before the entry's `loaded=true` flag is set).

## Other deferred items

- **Unify the four heap thresholds** into named constants in one header
  (`8/10/15/25 KiB` largest, `15/28/50 KiB` free) so we can audit them as
  a unit. Useful refactor; no behaviour change.
- **JPEG arena reset between books** — `getSharedArena()` grows
  monotonically within a session. Reset in `clearStreamingBitmapCaches()`
  if no active decode in flight.
- **Font cache eviction on size change** — verify whether
  `setupReaderFontForSize` keeps prior sizes loaded when the user changes
  Font Size in Settings. If yes, evict the inactive sizes.

## What's already landed on this branch

- Dev-harness library integration (USB-CDC command parser, synthetic input,
  framebuffer dump, file write, file list, refresh hooks, periodic heap
  snapshots).
- `XTH_MINIMAL=1` build flag drops the GPTimer profile sampler + cycle
  markers (~5 KB DRAM, ~3 KB flash).
- Auto-keepalive (`snapix::core.input.resetIdleTimer()` in dev-harness
  loop) prevents auto-sleep during dev sessions.
- XLarge font size enum + Lexend Deca 20pt builtin + theme/UI plumbing.
- PT Mono drop (was 4× redundant mono fonts).
- ThemeManager parses `reader_font_xlarge` key.
- IniParser bugfix for hex color literals (Bug A).

## Long-term: upstream contribution

Several of these are general-interest fixes worth offering upstream once
stable on our fork:

- IniParser hex bug (Bug A) — clear bug, isolated diff.
- dictBuffer plumbing for image extract (Bug B) — clear improvement,
  matches existing pattern in chapter-extract.
- XLarge font size enum — adds a feature; depends on font budget,
  upstream may prefer SD-only.
- Telemetry hooks — opt-in via build flag, low risk.
