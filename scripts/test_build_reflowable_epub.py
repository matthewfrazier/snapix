#!/usr/bin/env python3
"""Tests for build_reflowable_epub: the text->epub workflow invariants that
bit us on-device.

Run: python3 scripts/test_build_reflowable_epub.py
"""
from __future__ import annotations

import json
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_reflowable_epub import (  # noqa: E402
    PAGE_BREAK_TOKEN, _chunk_body, body_to_xhtml, build, clean_lines,
    number_pages, slice_chapters,
)

failures = []


def check(cond: bool, label: str):
    print(("ok  " if cond else "FAIL") + f" {label}")
    if not cond:
        failures.append(label)


def test_clean_lines():
    # Regression: str.splitlines() consumes \f, silently dropping page
    # markers. clean_lines must convert every form-feed to a sentinel.
    raw = "alpha\n\fbeta\ngamma\fdelta\n"
    lines = clean_lines(raw)
    check(lines.count(PAGE_BREAK_TOKEN) == 2, "every form-feed becomes a page sentinel")

    # Bare digit lines are chapter numbers — keep. w-prefixed are page
    # numbers — strip. Repeated running header — strip.
    raw = "1\nw26\nWhere There Is No Doctor 2009\ntext\n"
    lines = clean_lines(raw)
    check("1" in lines, "bare digit (chapter number) kept")
    check("w26" not in lines, "w-prefixed page number stripped")
    check(all("No Doctor 2009" not in ln for ln in lines), "running header stripped")


def test_page_numbering():
    lines = ["a", PAGE_BREAK_TOKEN, "b", PAGE_BREAK_TOKEN, "c"]
    numbered = number_pages(lines)
    check("<PAGE:1>" in numbered and "<PAGE:2>" in numbered,
          "page sentinels numbered sequentially")


def _sample_book_text() -> str:
    # Two chapters in the Hesperian layout: title block, blank, number,
    # blank, CHAPTER marker. Form-feeds mark PDF page boundaries.
    return (
        "front matter text\n\f"
        "Home Cures\nand Popular Beliefs\n\n1\n\nCHAPTER\n\n"
        "chapter one text\n\f"
        "more chapter one\n\f"
        "Sicknesses That Are Often Confused\n\n2\n\nCHAPTER\n\n"
        "chapter two text\n"
    )


def test_chapter_slicing():
    lines = number_pages(clean_lines(_sample_book_text()))
    chapters = slice_chapters(lines)
    titles = [t for t, _ in chapters]
    check(titles[0] == "Front Matter", "front matter first")
    check(titles[1] == "1. Home Cures and Popular Beliefs", "multi-line title joined + numbered")
    check(titles[2] == "2. Sicknesses That Are Often Confused", "second chapter title")
    check("chapter one text" in " ".join(chapters[1][1]), "body assigned to right chapter")


def test_image_insertion():
    lines = number_pages(clean_lines(_sample_book_text()))
    chapters = slice_chapters(lines)
    page_images = {2: ["pg-002-000.g4"], 3: ["pg-003-000.g4", "pg-003-001.g4"]}
    ch1_xhtml = body_to_xhtml(chapters[1][1], page_images=page_images)
    check(ch1_xhtml.count("<img") == 3, "page-scoped images land in owning chapter")
    check('src="images/pg-002-000.g4"' in ch1_xhtml, "img src uses images/ prefix")
    ch2_xhtml = body_to_xhtml(chapters[2][1], page_images=page_images)
    check("<img" not in ch2_xhtml, "other chapters get no leaked images")


def test_chunking():
    # No chunk may exceed the target: oversized paragraphs must split at
    # sentence boundaries (reader heap ceiling ~8 KB largest block).
    long_p = "<p>" + " ".join(f"Sentence number {i}." for i in range(400)) + "</p>"
    body = long_p + "<h2>HEAD</h2><p>small</p>"
    chunks = _chunk_body(body, target_bytes=1000)
    check(len(chunks) > 1, "oversized body splits into multiple chunks")
    check(max(len(c) for c in chunks) <= 1200, "no chunk grossly exceeds target")
    check("".join(chunks).count("<p>") == "".join(chunks).count("</p>"),
          "chunking preserves balanced <p> tags")


def test_end_to_end_build():
    with tempfile.TemporaryDirectory() as td:
        tdir = Path(td)
        text = tdir / "book.txt"
        text.write_text(_sample_book_text())
        imgs = tdir / "imgs"
        imgs.mkdir()
        (imgs / "pg-002-000.g4").write_bytes(b"II*\x00fake-g4")
        index = tdir / "index.json"
        index.write_text(json.dumps({"target_px": 200,
                                     "pages": {"2": ["pg-002-000.g4"]}}))
        out = tdir / "book.epub"
        build(text, out, "T", "A", "urn:test:e2e", chunk_bytes=3000,
              images_dir=imgs, images_index=index)
        with zipfile.ZipFile(out) as z:
            names = z.namelist()
            check(names[0] == "mimetype", "e2e: mimetype first")
            check("OEBPS/images/pg-002-000.g4" in names, "e2e: referenced image bundled")
            spine_xhtml = [n for n in names if n.endswith(".xhtml")]
            check(len(spine_xhtml) >= 3, "e2e: one xhtml per chapter minimum")
            joined = b"".join(z.read(n) for n in spine_xhtml)
            check(b"pg-002-000.g4" in joined, "e2e: img ref present in xhtml")


def main():
    test_clean_lines()
    test_page_numbering()
    test_chapter_slicing()
    test_image_insertion()
    test_chunking()
    test_end_to_end_build()
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
