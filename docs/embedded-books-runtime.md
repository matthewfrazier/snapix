# Embedded books — runtime design + status

The build pipeline (`scripts/embed-books.py` + `assets/embedded-books/`) is
in place AND the runtime read path is now wired through the Epub layer.
A live test verified the synthetic-path routing reaches the EPUB parser
and the first-page render attempt. **One remaining blocker** documented at
the bottom.

## What the build delivers

`src/embedded_books.h` is generated at every build, exposing:

```cpp
struct EmbeddedBook { const char* title; const uint8_t* data; size_t size; };
static constexpr size_t kEmbeddedBookCount = N;
static constexpr EmbeddedBook kEmbeddedBooks[N] = { {…}, … };
```

`data` is a `PROGMEM const uint8_t[]` containing the verbatim EPUB bytes. No
in-firmware decompression happens at build time — we just bake the .epub
file. The ZIP/zlib decompression continues to run at read time, same as
SD-streamed books.

## Runtime architecture

EPUBs are read via `lib/Epub/`. The blocker is `lib/ZipFile/src/ZipFile.h`:

```cpp
class ZipFile {
  const std::string& filePath;
  FsFile file;     // ← this is the chokepoint
  …
};
```

Every random-access read (`file.seek(off); file.read(buf, n);`) goes through
this `FsFile` member, which is SdFat-specific. To read from a memory buffer
we have two choices:

### Option A — minimal surgical (recommended)

Introduce a `RandomAccessReader` virtual interface internal to `ZipFile`:

```cpp
// In lib/ZipFile/src/ZipFile.h
class RandomAccessReader {
 public:
  virtual ~RandomAccessReader() = default;
  virtual bool seek(uint32_t pos) = 0;
  virtual int read(uint8_t* buf, size_t n) = 0;
  virtual uint32_t position() const = 0;
  virtual uint32_t size() const = 0;
  virtual bool isOpen() const = 0;
  virtual void close() = 0;
};
```

Two implementations:

- `SdFileReader` wraps an `FsFile&` (the current path; trivial refactor).
- `MemoryReader` wraps `const uint8_t* data; size_t size;` — read is `memcpy`
  from `data + pos`; seek is bounds-checked pos assignment.

`ZipFile` holds a `std::unique_ptr<RandomAccessReader>` instead of an
`FsFile`. Constructor variants:

```cpp
explicit ZipFile(const std::string& filePath);  // existing — uses SdFileReader
ZipFile(const uint8_t* data, size_t size);      // new — uses MemoryReader
```

The downstream Epub code (`Epub.cpp`) already takes a filepath string; we
need a second constructor / static factory for memory:

```cpp
static std::unique_ptr<Epub> Epub::fromMemory(const uint8_t* data, size_t size,
                                              const std::string& cacheDir);
```

Internal `tempNcxFile` / `tempNavFile` / `tempCssFile` continue to use the
SD/LittleFS cache directory — those are *output* paths, not reads from the
EPUB. They already live under the LittleFS cache root (`SNAPIX_CACHE_DIR`)
so missing SD is fine for embedded books.

Scope estimate: ~3-4 hours. Touches `lib/ZipFile/{ZipFile.h,ZipFile.cpp}`,
adds `lib/ZipFile/src/RandomAccessReader.h`, adds one Epub factory,
threads through `ContentHandle` constructor for memory mode.

### Option B — full StorageFile abstraction

Would also enable reading user-uploaded books from LittleFS, but that's
~6 hr of refactor across 117+ FsFile call sites. Out of scope for the
"survival library" goal — covered by the earlier session note.

## UI integration

`HomeState` currently surfaces "File" → opens `FileListState` at SD root.
Add a peer entry "Built-in":

- Visible only when `kEmbeddedBookCount > 0` (compile-time)
- Opens a new lightweight state `BuiltinBooksState` (or reuses
  `FileListState` with a `Source::Embedded` mode)
- Each row shows `kEmbeddedBooks[i].title` + size
- Selecting fires the existing reader-open transition with a synthetic
  path like `mem://<index>` that `ReaderState::enter()` recognises and
  routes to `Epub::fromMemory(kEmbeddedBooks[i].data, …)`

`ProgressManager` / `BookmarkManager` need a key that's stable across
boots: use `mem://<sanitised-title>` as the lookup key, persist in
LittleFS (cache root) since SD may be absent. Re-test that opening a
memory book and reopening preserves the last page.

## Cache invariants

The Epub cache key today is `std::hash(filepath)`. For memory books we
want determinism across reboots regardless of where the book lands in
memory, so the key must derive from *content*, not from a pointer.
Recommend FNV-1a of `(title, size, first 64 B of data)` — fast and
stable, low collision risk for the small embedded corpus.

## What's landed

- **Phase A — `RandomAccessReader` in ZipFile** (`lib/ZipFile/src/`):
  Abstract interface with two impls: `SdRandomAccessReader` (wraps FsFile
  via SdMan) and `MemoryRandomAccessReader` (wraps `const uint8_t*`).
  `ZipFile` now holds a `unique_ptr<RandomAccessReader>` instead of a
  raw FsFile member; `ZipInflateCtx::src` is the new abstraction.
- **Phase B — `Epub` memory constructor** (`lib/Epub/src/Epub.{h,cpp}`):
  New constructor `Epub(data, size, syntheticPath, cacheDir)` plus a
  `makeZip()` helper that picks the right ZipFile ctor. `memData_`/
  `memSize_` private fields, explicit move-only.
- **Phase C — `EpubProvider::openFromMemory`** (`src/content/EpubProvider.{h,cpp}`)
  and synthetic-path routing in `ContentHandle::open` (`src/content/`):
  paths of the form `embedded:N` get dispatched to the in-memory open
  path (where N indexes `kEmbeddedBooks[]`).
- **Phase D (partial) — Home shortcut** (`src/states/HomeState.cpp`):
  Up button on Home opens `embedded:0` directly when at least one book
  is baked in. Multi-book picker still TODO.

## Phase E (this session) — Epub metadata cache migrated to LittleFS

`setupCacheDir`, `parseTocNcxFile`, `parseTocNavFile`, `parseCssFiles`,
plus `BookMetadataCache` and `ContentOpfParser` (all the metadata-cache
sites in the parse path) now use `fs::File` + `LittleFS.*` instead of
`FsFile` + `SdMan.*`. Adds `ensureLfsDir` / `removeLfsTree` helpers in
`Epub.cpp` for recursive mkdir/rmdir (Arduino LittleFS is non-recursive).

This was always the intent of v2.0.60 per `config.h` — the path
`/cache/epub_<hash>/` is on the LittleFS root, not SD, and the SdMan
calls were the lingering bug.

## Next migration tier — chapter rendering

Page-render path still uses SdMan for cache file I/O:

- `lib/PageCache/src/EpubChapterParser.cpp` — writes the prepared
  chapter HTML (`/cache/epub_X/chapters/N.src.html` and `.norm.html`).
  ~10 SdMan call sites; quarantine logic on corrupt cache.
- `lib/Epub/src/Epub/parsers/ChapterHtmlSlimParser.cpp` — reads the
  prepared HTML for rendering. ~24 sites including image-cache writes
  (`/cache/epub_X/images/...bmp` + `.failed` markers).
- `lib/Epub/src/Epub/css/CssParser.cpp` — `parseFile()` opens via
  SdMan; CSS just doesn't apply on embedded books right now (non-fatal).

Same migration pattern as Phase E: replace `FsFile` with `fs::File`,
`SdMan.*` with `LittleFS.*`. Estimate 1-2 hours.

## Original blocker (pre-Phase-E) — Epub cache writes use SdMan

Live test (May 22) confirmed routing works end-to-end up to the parser:

```
[INF] [HOME]   Opening embedded book 0: <title>
[INF] [READER] Entering with path: embedded:0
[INF] [EPUB]   Loading ePub: <title>
[INF] [EPUB]   Cache not found, building spine/TOC cache
[ERR] [EPUB]   Failed to create cache dir: /cache/epub_NNNN
[ERR] [BMC]    Failed to open file for writing: /cache/epub_NNNN/spine.bin.tmp
[ERR] [READER] Failed to open content: Parse failed
```

`Epub::load()` writes its parsed spine/TOC/NCX/NAV/CSS into `cachePath`
(default `/cache/epub_<hash>`) using direct `SdMan.mkdir` / `SdMan.openFileForWrite`
calls (`lib/Epub/src/Epub.cpp` lines ~437–477 and the temp-file paths
around lines 156/231/302). On a device without SD, every one of those
fails. The `config.h` comment claims the page cache lives on LittleFS as
of v2.0.60, but the Epub *metadata* cache code still calls `SdMan` here.

### Fix outline (next session)

Two reasonable options:

1. **Migrate Epub's cache writes to LittleFS-only.** The cache files are
   internal scratch — there's no reason they must live on SD. Replace
   the ~10 `SdMan.*` cache call sites in `Epub.cpp` and
   `BookMetadataCache.cpp` with Arduino `LittleFS.*` equivalents. The
   `FsFile` writes become `fs::File` writes (different type but same
   read/write/close shape for these scratch uses). Scope: ~1-2 hours,
   contained to two files.

2. **Route SdMan calls through a fallback when SD is absent.** Adapter
   inside `SDCardManager.cpp` that detects unmounted-SD and substitutes
   LittleFS for paths under `/cache/`. More invasive (changes FsFile
   semantics) but doesn't touch Epub code. Probably worse — duplicates
   the SD/LittleFS abstraction problem we just navigated.

Recommend option 1.

## Testing checklist (when implementing)

- [ ] Build pipeline regenerates `embedded_books.h` on EPUB add/remove
- [ ] Empty `assets/embedded-books/` produces a valid empty manifest
- [ ] Firmware compiles + flashes with 1 small EPUB embedded
- [ ] Home shows "Built-in" entry; selecting opens picker
- [ ] Picker shows correct title + size; selecting opens reader
- [ ] First open builds spine/TOC cache to LittleFS (not SD)
- [ ] Re-open after power cycle resumes at last page
- [ ] Bookmarks land in LittleFS keyed by content hash
- [ ] SD card still works normally when present (no regression)
- [ ] Font cycling + Go-to-page work in embedded-book reader (same
      ReaderState code path)
