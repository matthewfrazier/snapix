#!/usr/bin/env python3
"""Tests for epub_common: EPUB container spec invariants.

Run: python3 scripts/test_epub_common.py
"""
from __future__ import annotations

import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from epub_common import build_content_opf, build_toc_ncx, write_epub  # noqa: E402

failures = []


def check(cond: bool, label: str):
    print(("ok  " if cond else "FAIL") + f" {label}")
    if not cond:
        failures.append(label)


def main():
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "t.epub"
        opf = build_content_opf(
            "urn:test:1", 'A & B <Title>', "O'Author & Co",
            ['<item id="c" href="c.xhtml" media-type="application/xhtml+xml"/>',
             '<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>'],
            ['<itemref idref="c"/>'])
        ncx = build_toc_ncx("urn:test:1", "A & B <Title>",
                            ['<navPoint id="n1" playOrder="1"><navLabel><text>t</text></navLabel>'
                             '<content src="c.xhtml"/></navPoint>'])
        write_epub(out, opf, ncx,
                   {"c.xhtml": "<html/>"},
                   {"x.g4": b"\x00\x01payload"})

        with zipfile.ZipFile(out) as z:
            infos = z.infolist()
            check(infos[0].filename == "mimetype", "mimetype is first entry")
            check(infos[0].compress_type == zipfile.ZIP_STORED, "mimetype is STORED")
            check(z.read("mimetype") == b"application/epub+zip", "mimetype content exact")
            check(z.getinfo("OEBPS/content.opf").compress_type == zipfile.ZIP_DEFLATED,
                  "opf deflated")
            check(z.getinfo("OEBPS/images/x.g4").compress_type == zipfile.ZIP_STORED,
                  "binary payload stored, not deflated")
            check(z.read("OEBPS/images/x.g4") == b"\x00\x01payload", "binary verbatim")
            check("META-INF/container.xml" in z.namelist(), "container.xml present")

        check("A &amp; B &lt;Title&gt;" in opf, "opf title escaped")
        check("O&#x27;Author &amp; Co" in opf, "opf author escaped")
        check("A &amp; B &lt;Title&gt;" in ncx, "ncx title escaped")

    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
