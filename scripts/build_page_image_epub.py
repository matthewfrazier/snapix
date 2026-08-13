#!/usr/bin/env python3
"""Assemble a page-image EPUB from a directory of images.

Every image becomes one page in the chapter HTML — `<div class="p"><img
src="images/pgNNN.jb2"/></div>`. The reader's pagination lays them out
one per page. Works with any image extension the on-device
ImageConverterFactory understands (jpg / png / jb2 / g4 as of 2026-08).

Usage:
  build_page_image_epub.py --images DIR --out FILE.epub [--title T] [--author A]
"""
from __future__ import annotations

import argparse
from pathlib import Path

from epub_common import build_content_opf, build_toc_ncx, write_epub

CHAPTER_HEAD = """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Pages</title></head><body>
"""
CHAPTER_TAIL = "</body></html>\n"


MEDIA_TYPES = {
    ".jpg": "image/jpeg", ".jpeg": "image/jpeg",
    ".png": "image/png",
    ".bmp": "image/bmp",
    ".jb2": "image/x-jbig2", ".jbig2": "image/x-jbig2",
    ".g4":  "image/tiff",  # CCITT Group 4 TIFF; on-device G4ToBmpConverter routes .g4
}


def build(images_dir: Path, out: Path, title: str, author: str, book_id: str):
    imgs = sorted(p for p in images_dir.iterdir()
                  if p.is_file() and p.suffix.lower() in MEDIA_TYPES)
    if not imgs:
        raise SystemExit(f"no supported images in {images_dir}")

    manifest_items = [
        '<item id="chapter" href="chapter.xhtml" media-type="application/xhtml+xml"/>',
        '<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>',
    ]
    chapter_body_lines = []
    image_files: dict[str, bytes] = {}
    for i, img in enumerate(imgs):
        media = MEDIA_TYPES[img.suffix.lower()]
        manifest_items.append(
            f'<item id="img{i:04d}" href="images/{img.name}" media-type="{media}"/>')
        chapter_body_lines.append(f'<div class="p"><img src="images/{img.name}"/></div>')
        image_files[img.name] = img.read_bytes()
    chapter_xhtml = CHAPTER_HEAD + "\n".join(chapter_body_lines) + "\n" + CHAPTER_TAIL

    spine_items = ['<itemref idref="chapter"/>']
    navpoints = ['<navPoint id="np1" playOrder="1">'
                 '<navLabel><text>Pages</text></navLabel>'
                 '<content src="chapter.xhtml"/></navPoint>']

    content_opf = build_content_opf(book_id, title, author, manifest_items, spine_items)
    toc_ncx = build_toc_ncx(book_id, title, navpoints)
    write_epub(out, content_opf, toc_ncx,
               {"chapter.xhtml": chapter_xhtml}, image_files)
    print(f"wrote {out}  ({out.stat().st_size} bytes, {len(imgs)} images)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--images", required=True, help="directory of images")
    ap.add_argument("--out", required=True, help="output .epub path")
    ap.add_argument("--title", default="Pages")
    ap.add_argument("--author", default="unknown")
    ap.add_argument("--id", default="urn:xtenia:page-image-book")
    args = ap.parse_args()
    build(Path(args.images), Path(args.out), args.title, args.author, args.id)


if __name__ == "__main__":
    main()
