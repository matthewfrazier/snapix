#!/usr/bin/env python3
"""Embed EPUB files from assets/embedded-books/ into a generated C header.

Run automatically as a PlatformIO pre-build step (wired via extra_scripts
in platformio.ini). Also runnable standalone:

    python3 scripts/embed-books.py

Output: src/embedded_books.h with:
  - One `static const uint8_t kBook_<slug>[]` per .epub
  - A `kEmbeddedBookCount` constant
  - A `kEmbeddedBooks[]` manifest of {title, data, size}
"""

from __future__ import annotations

import re
import sys
import zipfile
from pathlib import Path
from xml.etree import ElementTree as ET

# Find the project root from cwd: PlatformIO invokes extra_scripts with cwd
# set to the project directory. Standalone runs default to cwd as well, but
# we walk up from the script location in that case so the dev workflow
# "python3 scripts/embed-books.py" works from anywhere.
def _find_root() -> Path:
    cwd = Path.cwd()
    if (cwd / "platformio.ini").is_file():
        return cwd
    # Walk up from the script file if available; falls back to cwd.
    try:
        here = Path(globals().get("__file__", "")).resolve()
        for candidate in [here.parent, *here.parents]:
            if (candidate / "platformio.ini").is_file():
                return candidate
    except (TypeError, ValueError):
        pass
    return cwd


ROOT = _find_root()
BOOKS_DIR = ROOT / "assets" / "embedded-books"
OUTPUT_HEADER = ROOT / "src" / "embedded_books.h"

# OPF namespaces used by Project Gutenberg / calibre / sigil etc.
NS = {
    "opf": "http://www.idpf.org/2007/opf",
    "dc": "http://purl.org/dc/elements/1.1/",
}


def slugify(text: str) -> str:
    """C-identifier-safe slug from an arbitrary string."""
    s = re.sub(r"[^A-Za-z0-9_]+", "_", text).strip("_")
    if not s or s[0].isdigit():
        s = "book_" + s
    return s.lower()


def read_opf_title(epub_path: Path) -> str | None:
    """Pull <dc:title> from the EPUB's content.opf, or None on any failure."""
    try:
        with zipfile.ZipFile(epub_path) as zf:
            # Locate the OPF via META-INF/container.xml.
            try:
                container_xml = zf.read("META-INF/container.xml")
            except KeyError:
                return None
            container_root = ET.fromstring(container_xml)
            rootfile = container_root.find(".//{urn:oasis:names:tc:opendocument:xmlns:container}rootfile")
            if rootfile is None:
                return None
            opf_path = rootfile.attrib.get("full-path")
            if not opf_path:
                return None
            try:
                opf_bytes = zf.read(opf_path)
            except KeyError:
                return None
            opf_root = ET.fromstring(opf_bytes)
            title_el = opf_root.find(".//dc:title", NS)
            if title_el is None or title_el.text is None:
                return None
            return title_el.text.strip()
    except (zipfile.BadZipFile, ET.ParseError, OSError):
        return None


def c_escape(s: str) -> str:
    """Escape a string for inclusion in a C string literal."""
    out = []
    for ch in s:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ord(ch) < 0x20 or ord(ch) > 0x7E:
            out.append("\\x%02x" % ord(ch))
        else:
            out.append(ch)
    return "".join(out)


def emit_byte_array(name: str, data: bytes) -> str:
    """Format a uint8_t array literal, 16 bytes per row."""
    lines = [f"static const uint8_t PROGMEM {name}[] = {{"]
    for i in range(0, len(data), 16):
        chunk = data[i : i + 16]
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    lines.append("};")
    return "\n".join(lines)


def discover_books() -> list[tuple[Path, str, bytes]]:
    """Return [(path, title, content), ...] for every .epub in BOOKS_DIR."""
    if not BOOKS_DIR.is_dir():
        return []
    books = []
    for path in sorted(BOOKS_DIR.glob("*.epub")):
        data = path.read_bytes()
        title = read_opf_title(path) or path.stem.replace("_", " ").replace("-", " ").title()
        books.append((path, title, data))
    return books


def generate_header(books: list[tuple[Path, str, bytes]]) -> str:
    """Render the full embedded_books.h."""
    if not books:
        body = (
            "// No .epub files in assets/embedded-books/. Drop some in and rebuild.\n"
            "static constexpr size_t kEmbeddedBookCount = 0;\n"
            "static constexpr const EmbeddedBook kEmbeddedBooks[1] = {{nullptr, nullptr, 0}};\n"
        )
    else:
        arrays = []
        manifest_rows = []
        for path, title, data in books:
            slug = slugify(path.stem)
            arrays.append(f"// {path.name}  ({len(data)} bytes)\n" + emit_byte_array(f"kBook_{slug}", data))
            manifest_rows.append(
                f'    {{ "{c_escape(title)}", kBook_{slug}, sizeof(kBook_{slug}) }},'
            )
        body = "\n\n".join(arrays) + "\n\n"
        body += f"static constexpr size_t kEmbeddedBookCount = {len(books)};\n"
        body += "static constexpr EmbeddedBook kEmbeddedBooks[kEmbeddedBookCount] = {\n"
        body += "\n".join(manifest_rows) + "\n};\n"

    return (
        "// AUTO-GENERATED by scripts/embed-books.py — do not edit by hand.\n"
        "// Source: assets/embedded-books/\n"
        "#pragma once\n"
        "\n"
        "#include <Arduino.h>\n"
        "#include <stddef.h>\n"
        "#include <stdint.h>\n"
        "\n"
        "struct EmbeddedBook {\n"
        "  const char* title;\n"
        "  const uint8_t* data;\n"
        "  size_t size;\n"
        "};\n"
        "\n" + body
    )


def main(argv: list[str]) -> int:
    books = discover_books()
    header = generate_header(books)

    # Only rewrite if changed — keeps incremental builds fast.
    new = header.encode()
    if OUTPUT_HEADER.exists() and OUTPUT_HEADER.read_bytes() == new:
        print(f"[embed-books] {OUTPUT_HEADER.name}: up to date ({len(books)} books)")
        return 0

    OUTPUT_HEADER.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT_HEADER.write_bytes(new)

    total = sum(len(d) for _, _, d in books)
    print(f"[embed-books] wrote {OUTPUT_HEADER.name}: {len(books)} books, {total} bytes")
    for path, title, data in books:
        print(f"  • {path.name} → '{title}' ({len(data)} bytes)")
    return 0


# PlatformIO extra-script entry point: PIO loads this file via SConscript-style
# `Import("env")` semantics. The `Import` name is only defined inside that
# context, so guard the auto-run on its presence — keeps standalone execution
# clean.
try:
    Import("env")  # type: ignore[name-defined]  # noqa: F821
    main([])
except NameError:
    if __name__ == "__main__":
        sys.exit(main(sys.argv))
