#!/usr/bin/env python3
"""Assemble a reflowable text EPUB from pdftotext -flow output.

Input assumptions (matched to Hesperian WTIND 2009 PDF; adjust patterns
for other sources):
  - Page headers "Where There Is No Doctor 2009" appear on almost every page
    and are noise; stripped.
  - Chapters are delimited by a `CHAPTER` marker on its own line, preceded
    by (from bottom-up): blank / chapter-number / blank / title-lines / blank.
  - Body has paragraphs separated by blank lines; bullets start with `•`;
    all-caps short lines are section headings.

Output: EPUB 2.0.1 with one xhtml per chapter, plus a front-matter chapter
containing everything before the first CHAPTER marker.

Usage:
  build_reflowable_epub.py --text FILE.txt --out FILE.epub [--title T] [--author A]
"""
from __future__ import annotations

import argparse
import json
import re
from pathlib import Path
from html import escape

from epub_common import build_content_opf, build_toc_ncx, write_epub

CHAPTER_HEAD = ('<?xml version="1.0" encoding="UTF-8"?>\n'
                '<!DOCTYPE html>\n'
                '<html xmlns="http://www.w3.org/1999/xhtml"><head><title>{title}</title></head><body>\n')
CHAPTER_TAIL = "</body></html>\n"

PAGE_HEADER_RE = re.compile(r"^\s*Where There Is No Doctor 2009\s*$")
# Hesperian page markers all use the `w` prefix (e.g. w26, w27). Bare
# digit-only lines (`1`, `23`) are chapter numbers — do NOT strip them.
PAGE_NUM_RE = re.compile(r"^\s*w\d{1,4}\s*$")
CHAPTER_MARKER_RE = re.compile(r"^CHAPTER\s*$")
BULLET_RE = re.compile(r"^\s*[•\*]\s+")
ALL_CAPS_RE = re.compile(r"^[A-Z0-9][A-Z0-9 ,\.\-—:'/&()]{2,60}$")
# Sentinel line for a PDF page break (form-feed in pdftotext output).
# Preserved through clean_lines / slice_chapters so body_to_xhtml can
# insert page-scoped images.
PAGE_BREAK_TOKEN = "\x0cPAGE_BREAK\x0c"
PAGE_BREAK_RE = re.compile(re.escape(PAGE_BREAK_TOKEN))


def clean_lines(raw: str) -> list[str]:
    """Drop repeated page headers + page numbers, collapse triple blank runs.
    Convert form-feeds (pdftotext page delimiters) to explicit sentinels.
    """
    # A form-feed can appear at start-of-line or mid-line; normalize to
    # its own line first, then split ONLY on \n. str.splitlines() also
    # splits on \f / \v / etc. which would silently eat our sentinel.
    raw = raw.replace("\f", "\n\x0cPAGE\x0c\n")
    out: list[str] = []
    prev_blank = False
    for line in raw.split("\n"):
        if line == "\x0cPAGE\x0c":
            out.append(PAGE_BREAK_TOKEN)
            prev_blank = False
            continue
        stripped = line.rstrip()
        if PAGE_HEADER_RE.match(stripped) or PAGE_NUM_RE.match(stripped):
            continue
        if not stripped:
            if prev_blank:
                continue
            prev_blank = True
            out.append("")
            continue
        prev_blank = False
        out.append(stripped)
    return out


def number_pages(lines: list[str]) -> list[str]:
    """Replace bare PAGE_BREAK tokens with numbered sentinels
    `<PAGE:NN>` where NN is the 1-based PDF page count.
    """
    out: list[str] = []
    page = 0
    for ln in lines:
        if ln == PAGE_BREAK_TOKEN:
            page += 1
            out.append(f"<PAGE:{page}>")
        else:
            out.append(ln)
    return out


PAGE_MARKER_RE = re.compile(r"^<PAGE:(\d+)>$")


def slice_chapters(lines: list[str]) -> list[tuple[str, list[str]]]:
    """Return [(title, body_lines), ...]. First entry is front-matter."""
    marker_positions = [i for i, ln in enumerate(lines) if CHAPTER_MARKER_RE.match(ln)]
    if not marker_positions:
        return [("Text", lines)]

    chapters: list[tuple[str, list[str]]] = []

    # Front-matter: everything before the FIRST chapter's title block
    # (we scan back from the first CHAPTER marker to find where the
    # title begins).
    first_title_start, first_title = _extract_title(lines, marker_positions[0])
    chapters.append(("Front Matter", lines[:first_title_start]))

    for idx, mpos in enumerate(marker_positions):
        title_start, title = _extract_title(lines, mpos)
        # Body runs from just after the CHAPTER marker + any trailing blank
        body_start = mpos + 1
        while body_start < len(lines) and not lines[body_start]:
            body_start += 1
        # End = start of next chapter's title (or EOF)
        if idx + 1 < len(marker_positions):
            next_title_start, _ = _extract_title(lines, marker_positions[idx + 1])
            body_end = next_title_start
        else:
            body_end = len(lines)
        chapters.append((title, lines[body_start:body_end]))
    return chapters


def _extract_title(lines: list[str], marker_pos: int) -> tuple[int, str]:
    """Scan backward from CHAPTER marker for: blank / number / blank / title-lines.
    Returns (line-index-of-first-title-line, joined-title-string).
    """
    i = marker_pos - 1
    # skip trailing blanks
    while i >= 0 and not lines[i]:
        i -= 1
    # chapter number (or short marker like "1")
    number = ""
    if i >= 0 and re.fullmatch(r"\d+", lines[i]):
        number = lines[i]
        i -= 1
    # skip blanks
    while i >= 0 and not lines[i]:
        i -= 1
    # Collect contiguous non-blank lines above = title lines. Page markers
    # terminate the scan: a title never spans a page break, and swallowing
    # the marker would both corrupt the title text and silently drop that
    # page's images (the marker stays in the previous chapter's body).
    title_lines: list[str] = []
    while (i >= 0 and lines[i] and not PAGE_HEADER_RE.match(lines[i])
           and not PAGE_MARKER_RE.match(lines[i])):
        title_lines.append(lines[i])
        i -= 1
    title_lines.reverse()
    title = " ".join(title_lines).strip() or f"Chapter {number}" if number else "Chapter"
    if number:
        title = f"{number}. {title}"
    title_start = i + 1
    while title_start < marker_pos and not lines[title_start]:
        title_start += 1
    return title_start, title


def body_to_xhtml(body_lines: list[str],
                  page_images: dict[int, list[str]] | None = None) -> str:
    """Convert cleaned text lines to xhtml paragraphs / headings / bullets.
    When a `<PAGE:N>` marker appears, emit `<img>` tags for all images that
    were extracted from PDF page N (via `page_images`).
    """
    if page_images is None:
        page_images = {}
    out: list[str] = []
    paragraph: list[str] = []
    in_list = False

    def flush_paragraph():
        if paragraph:
            text = " ".join(paragraph).strip()
            if text:
                out.append(f"<p>{escape(text)}</p>")
            paragraph.clear()

    def close_list():
        nonlocal in_list
        if in_list:
            out.append("</ul>")
            in_list = False

    for ln in body_lines:
        pg = PAGE_MARKER_RE.match(ln)
        if pg:
            flush_paragraph()
            close_list()
            for fname in page_images.get(int(pg.group(1)), ()):
                out.append(f'<div class="fig"><img src="images/{fname}"/></div>')
            continue
        if not ln:
            flush_paragraph()
            close_list()
            continue
        if BULLET_RE.match(ln):
            flush_paragraph()
            if not in_list:
                out.append("<ul>")
                in_list = True
            item = BULLET_RE.sub("", ln).strip()
            out.append(f"<li>{escape(item)}</li>")
            continue
        # Heading heuristic: line is standalone (surrounded by blanks in
        # source), short-ish, all caps. Cheap detect: current paragraph
        # empty AND next line will be blank/heading. We approximate with:
        # "line alone and all-caps".
        if not paragraph and ALL_CAPS_RE.match(ln):
            close_list()
            out.append(f"<h2>{escape(ln.strip())}</h2>")
            continue
        close_list()
        paragraph.append(ln)
    flush_paragraph()
    close_list()
    return "\n".join(out)


def _split_oversized_p(block: str, target_bytes: int) -> list[str]:
    """Split an over-large <p>…</p> block at sentence boundaries into
    multiple <p> blocks that each fit target_bytes. Only touches <p> —
    other tags (headings, list items) are rare-large and pass through
    unchanged.
    """
    m = re.match(r"<p>(.*)</p>\s*$", block, re.DOTALL)
    if not m:
        return [block]
    text = m.group(1)
    # Split on sentence-ends followed by space; keep the delimiter.
    parts = re.split(r"(?<=[\.!?])\s+", text)
    out: list[str] = []
    cur: list[str] = []
    cur_len = 0
    for part in parts:
        if cur and cur_len + len(part) + 8 > target_bytes:  # +8 for <p></p>
            out.append(f"<p>{' '.join(cur)}</p>")
            cur = [part]
            cur_len = len(part)
        else:
            cur.append(part)
            cur_len += len(part) + 1
    if cur:
        out.append(f"<p>{' '.join(cur)}</p>")
    return out or [block]


def _chunk_body(body_xhtml: str, target_bytes: int) -> list[str]:
    """Split rendered body xhtml into chunks that each fit within target_bytes,
    breaking at top-level block boundaries. Oversized <p> blocks are split
    at sentence boundaries; other oversized blocks are passed through.
    """
    raw_blocks = [b for b in re.split(r"(?=<(?:p|h[1-6]|ul|div)\b)", body_xhtml)
                  if b.strip()]
    blocks: list[str] = []
    for b in raw_blocks:
        if len(b) > target_bytes and b.lstrip().startswith("<p>"):
            blocks.extend(_split_oversized_p(b, target_bytes))
        else:
            blocks.append(b)

    chunks: list[str] = []
    cur: list[str] = []
    cur_len = 0
    for block in blocks:
        if cur and cur_len + len(block) > target_bytes:
            chunks.append("".join(cur))
            cur = [block]
            cur_len = len(block)
        else:
            cur.append(block)
            cur_len += len(block)
    if cur:
        chunks.append("".join(cur))
    return chunks or [""]


def build(text: Path, out: Path, title: str, author: str, book_id: str,
          chunk_bytes: int = 8192,
          images_dir: Path | None = None,
          images_index: Path | None = None):
    lines = number_pages(clean_lines(text.read_text(encoding="utf-8", errors="replace")))
    chapters = slice_chapters(lines)

    page_images: dict[int, list[str]] = {}
    image_files: dict[str, bytes] = {}
    if images_index and images_dir:
        idx_data = json.loads(images_index.read_text())
        for pg_str, fnames in idx_data.get("pages", {}).items():
            page_images[int(pg_str)] = list(fnames)
        # Collect only files that are actually referenced.
        referenced = {f for names in page_images.values() for f in names}
        for f in sorted(images_dir.iterdir()):
            if f.name in referenced:
                image_files[f.name] = f.read_bytes()

    manifest_items = ['<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>']
    spine_items: list[str] = []
    navpoints: list[str] = []
    chapter_files: dict[str, str] = {}
    file_summary: list[tuple[str, int]] = []
    play_order = 0

    # NB: we intentionally skip registering images in the OPF manifest.
    # The reader's img tag handler resolves `src="images/…"` directly
    # against the ZIP, so per-file manifest entries just bloat
    # content.opf. On a book with 800+ figures that inflation blows the
    # heap during opf parse and the reader panics on Load.

    for idx, (ch_title, body) in enumerate(chapters):
        body_xhtml = body_to_xhtml(body, page_images=page_images)
        chunks = _chunk_body(body_xhtml, target_bytes=chunk_bytes)
        for part, chunk in enumerate(chunks):
            fname = f"chap{idx:03d}_{part:02d}.xhtml"
            item_id = f"ch{idx:03d}_{part:02d}"
            head = (f"<h1>{escape(ch_title)}</h1>\n" if part == 0
                    else f"<h2>{escape(ch_title)} (cont.)</h2>\n")
            content = CHAPTER_HEAD.format(title=escape(ch_title)) + head + chunk + "\n" + CHAPTER_TAIL
            chapter_files[fname] = content
            manifest_items.append(f'<item id="{item_id}" href="{fname}" media-type="application/xhtml+xml"/>')
            spine_items.append(f'<itemref idref="{item_id}"/>')
            file_summary.append((fname, len(content)))
            # Only the first chunk of each chapter gets a top-level nav point.
            if part == 0:
                play_order += 1
                navpoints.append(
                    f'<navPoint id="np{idx}" playOrder="{play_order}">'
                    f'<navLabel><text>{escape(ch_title)}</text></navLabel>'
                    f'<content src="{fname}"/></navPoint>')

    content_opf = build_content_opf(book_id, title, author, manifest_items, spine_items)
    toc_ncx = build_toc_ncx(book_id, title, navpoints)
    write_epub(out, content_opf, toc_ncx, chapter_files, image_files)

    print(f"wrote {out}  ({out.stat().st_size} bytes, "
          f"{len(chapters)} chapters, {len(chapter_files)} xhtml files, "
          f"target={chunk_bytes}B)")
    biggest = sorted(file_summary, key=lambda t: t[1], reverse=True)[:5]
    print("  biggest xhtml files:")
    for fname, sz in biggest:
        print(f"    {sz:6d}  {fname}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--text", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--title", default="Reflowable Text")
    ap.add_argument("--author", default="unknown")
    ap.add_argument("--id", default="urn:xtenia:reflowable-text-book")
    ap.add_argument("--chunk-bytes", type=int, default=8192,
                    help="target size per xhtml file (heap fragmentation limit)")
    ap.add_argument("--images-dir", default=None,
                    help="dir of baked .g4 tiles (produced by bake_pdf_images.py)")
    ap.add_argument("--images-index", default=None,
                    help="JSON index mapping page number -> filenames")
    args = ap.parse_args()
    imgs_dir = Path(args.images_dir) if args.images_dir else None
    imgs_idx = Path(args.images_index) if args.images_index else None
    build(Path(args.text), Path(args.out), args.title, args.author, args.id,
          chunk_bytes=args.chunk_bytes,
          images_dir=imgs_dir, images_index=imgs_idx)


if __name__ == "__main__":
    main()
