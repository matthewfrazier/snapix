"""Shared EPUB 2.0.1 container helpers for the book-baking scripts.

Owns the spec subtleties so they live in exactly one place:
  - `mimetype` must be the FIRST zip entry, STORED (not deflated)
  - XML members deflate; already-compressed payloads (G4/JBIG2/JPEG) store
  - metadata strings are XML-escaped
"""
from __future__ import annotations

import zipfile
from html import escape
from pathlib import Path

MIMETYPE = "application/epub+zip"

CONTAINER_XML = """<?xml version="1.0" encoding="UTF-8"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles>
</container>
"""


def build_content_opf(book_id: str, title: str, author: str,
                      manifest_items: list[str], spine_items: list[str]) -> str:
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="2.0" unique-identifier="BookId">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="BookId">{escape(book_id)}</dc:identifier>
    <dc:title>{escape(title)}</dc:title>
    <dc:creator>{escape(author)}</dc:creator>
    <dc:language>en</dc:language>
  </metadata>
  <manifest>
    {chr(10).join('    ' + m for m in manifest_items).lstrip()}
  </manifest>
  <spine toc="ncx">
    {chr(10).join('    ' + s for s in spine_items).lstrip()}
  </spine>
</package>
"""


def build_toc_ncx(book_id: str, title: str, navpoints: list[str]) -> str:
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1">
  <head><meta name="dtb:uid" content="{escape(book_id)}"/></head>
  <docTitle><text>{escape(title)}</text></docTitle>
  <navMap>
    {chr(10).join('    ' + n for n in navpoints).lstrip()}
  </navMap>
</ncx>
"""


def write_epub(out: Path, content_opf: str, toc_ncx: str,
               xhtml_files: dict[str, str],
               binary_files: dict[str, bytes] | None = None,
               binary_prefix: str = "images/"):
    """Write a complete EPUB. xhtml_files/binary_files are name -> content
    maps; names are relative to OEBPS/ (binary names get binary_prefix).
    """
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w") as z:
        zi = zipfile.ZipInfo("mimetype")
        zi.compress_type = zipfile.ZIP_STORED
        z.writestr(zi, MIMETYPE.encode("ascii"))
        z.writestr("META-INF/container.xml", CONTAINER_XML, compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("OEBPS/content.opf", content_opf, compress_type=zipfile.ZIP_DEFLATED)
        z.writestr("OEBPS/toc.ncx", toc_ncx, compress_type=zipfile.ZIP_DEFLATED)
        for fname, content in xhtml_files.items():
            z.writestr(f"OEBPS/{fname}", content, compress_type=zipfile.ZIP_DEFLATED)
        for fname, blob in (binary_files or {}).items():
            z.writestr(f"OEBPS/{binary_prefix}{fname}", blob,
                       compress_type=zipfile.ZIP_STORED)
