#!/usr/bin/env python3
"""Assemble a page-image EPUB from a directory of images.

Every image becomes one page in the chapter HTML — `<div class="p"><img
src="images/pgNNN.jb2"/></div>`. The reader's pagination lays them out
one per page. Works with any image extension the on-device
ImageConverterFactory understands (jpg / png / jb2 as of 2026-08).

Usage:
  build_page_image_epub.py --images DIR --out FILE.epub [--title T] [--author A]

The output is a valid EPUB 2.0.1 container:
  mimetype (STORED, not deflated, first entry — EPUB spec requires this)
  META-INF/container.xml
  OEBPS/content.opf   — manifest + spine
  OEBPS/toc.ncx       — NCX table of contents (v2 compat)
  OEBPS/chapter.xhtml — single chapter listing every image
  OEBPS/images/*      — the images verbatim
"""
from __future__ import annotations

import argparse
import zipfile
from pathlib import Path

MIMETYPE = "application/epub+zip"

CONTAINER_XML = """<?xml version="1.0" encoding="UTF-8"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles>
</container>
"""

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

    # Manifest entries + spine has one item: chapter.xhtml.
    manifest_lines = [
        '<item id="chapter" href="chapter.xhtml" media-type="application/xhtml+xml"/>',
        '<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>',
    ]
    chapter_body_lines = []
    for i, img in enumerate(imgs):
        media = MEDIA_TYPES[img.suffix.lower()]
        item_id = f"img{i:04d}"
        manifest_lines.append(
            f'<item id="{item_id}" href="images/{img.name}" media-type="{media}"/>')
        chapter_body_lines.append(f'<div class="p"><img src="images/{img.name}"/></div>')
    chapter_xhtml = CHAPTER_HEAD + "\n".join(chapter_body_lines) + "\n" + CHAPTER_TAIL

    content_opf = f"""<?xml version="1.0" encoding="UTF-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="2.0" unique-identifier="BookId">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="BookId">{book_id}</dc:identifier>
    <dc:title>{title}</dc:title>
    <dc:creator>{author}</dc:creator>
    <dc:language>en</dc:language>
  </metadata>
  <manifest>
    {chr(10).join('    ' + m for m in manifest_lines).lstrip()}
  </manifest>
  <spine toc="ncx"><itemref idref="chapter"/></spine>
</package>
"""

    toc_ncx = f"""<?xml version="1.0" encoding="UTF-8"?>
<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1">
  <head><meta name="dtb:uid" content="{book_id}"/></head>
  <docTitle><text>{title}</text></docTitle>
  <navMap>
    <navPoint id="np1" playOrder="1">
      <navLabel><text>Pages</text></navLabel>
      <content src="chapter.xhtml"/>
    </navPoint>
  </navMap>
</ncx>
"""

    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w") as z:
        # mimetype MUST be first, STORED (no deflate), with no extra field.
        zi = zipfile.ZipInfo("mimetype")
        zi.compress_type = zipfile.ZIP_STORED
        z.writestr(zi, MIMETYPE.encode("ascii"))
        z.writestr("META-INF/container.xml", CONTAINER_XML,
                   compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("OEBPS/content.opf", content_opf,
                   compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("OEBPS/toc.ncx", toc_ncx,
                   compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("OEBPS/chapter.xhtml", chapter_xhtml,
                   compress_type=zipfile.ZIP_DEFLATED)
        for img in imgs:
            # Images: JBIG2 is already compressed; skip deflate. JPEGs too.
            # Only PBM / BMP benefits, and we won't ship those.
            z.write(img, f"OEBPS/images/{img.name}",
                    compress_type=zipfile.ZIP_STORED)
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
