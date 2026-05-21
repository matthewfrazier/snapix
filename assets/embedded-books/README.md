# Embedded books

Drop `.epub` files into this folder. Each one is baked into the firmware
as a `const uint8_t[]` at build time and surfaced on the Home screen
under "Built-in books".

These are the survival library — the device can read them with no SD
card present, no WiFi, no host. Pick books you actually want available
under those conditions: short stories, references, manuals.

## Choosing what to include

- **Flash budget is tight.** Current free margin in the 6.25 MB app
  partition is small (run `pio run -e dev_harness` to see). Each EPUB
  consumes its own size in flash, *plus* the embedded font glyphs it
  uses at render time (already paid for if Literata).
- **Small is good.** A typical Project Gutenberg short-story EPUB is
  30–100 KB. Novels are 500 KB–2 MB and likely won't fit without
  freeing room first (drop the JetBrains Mono / IBM Plex Mono builtins,
  or repartition).
- **Public-domain only by default.** Anything baked into a flashed
  firmware image will travel with that image. Stick to OFL / public
  domain unless you're flashing only your own device.

## Build process

`scripts/embed-books.py` (run automatically by `extra_scripts` in
`platformio.ini`) scans this folder at build time, generates
`src/embedded_books.h` with one `const uint8_t[]` per file plus a
manifest table (`kEmbeddedBookCount`, `kEmbeddedBooks[]`), and the
firmware picks them up.

To force a rebuild after adding/removing files: `touch platformio.ini`.

## What the firmware exposes

At runtime (once the memory-backed reader lands — see
`docs/embedded-books-runtime.md` for the design):

- Home screen gets a "Built-in books" entry alongside "File".
- Each embedded EPUB shows as a row with title (from manifest) and size.
- Selecting opens via the memory-backed `Epub::loadFromMemory` path —
  no SD or LittleFS access required.

## Filename → title

The build script reads the EPUB's `metadata.opf` `<dc:title>` for the
display name. If the EPUB lacks a title, the filename (minus `.epub`)
is used. Keep filenames descriptive — they show up if metadata is
missing.
