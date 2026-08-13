#!/usr/bin/env python3
"""Tests for bake_pdf_images: dedup/filter/index workflow.

Integration-level: exercises the real bake_g4.sh pipeline on tiny generated
PNGs (needs imagemagick + libtiff-tools, same as the pipeline itself).

Run: python3 scripts/test_bake_pdf_images.py
"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bake_pdf_images import bake  # noqa: E402

failures = []


def check(cond: bool, label: str):
    print(("ok  " if cond else "FAIL") + f" {label}")
    if not cond:
        failures.append(label)


def _make_png(path: Path, label: str):
    # Distinct content per label so hashes differ; >500 B so it passes the
    # min-bytes filter.
    subprocess.run(
        ["convert", "-size", "120x120", "xc:white",
         "-fill", "black", "-pointsize", "24",
         "-annotate", "+10+60", label, str(path)],
        check=True, capture_output=True)


def main():
    with tempfile.TemporaryDirectory() as td:
        tdir = Path(td)
        imgdir = tdir / "extract" / "images"
        imgdir.mkdir(parents=True)

        # Real figures on pages 1 and 2 (two on page 2, ordered).
        _make_png(imgdir / "pg-001-000.png", "fig-A")
        _make_png(imgdir / "pg-002-000.png", "fig-B")
        _make_png(imgdir / "pg-002-001.png", "fig-C")

        # Decorative frame: identical bytes repeated on 7 pages (> max_repeat 5).
        deco = imgdir / "pg-010-000.png"
        _make_png(deco, "deco")
        for pg in range(11, 17):
            (imgdir / f"pg-{pg:03d}-000.png").write_bytes(deco.read_bytes())

        # Below min-bytes: filtered before hashing.
        (imgdir / "pg-003-000.png").write_bytes(b"tiny")

        out_dir = tdir / "g4"
        index_json = tdir / "index.json"
        bake(tdir / "extract", out_dir, index_json,
             target_px=100, min_bytes=500, max_repeat=5)

        idx = json.loads(index_json.read_text())
        pages = idx["pages"]
        baked = sorted(p.name for p in out_dir.glob("*.g4"))

        check(idx["target_px"] == 100, "index records target_px")
        check(pages.get("1") == ["pg-001-000.g4"], "page 1 indexed")
        check(pages.get("2") == ["pg-002-000.g4", "pg-002-001.g4"],
              "page 2 keeps emit order")
        check("3" not in pages, "sub-min-bytes file filtered")
        check(all(str(pg) not in pages for pg in range(10, 17)),
              "decorative repeat dropped from every page")
        check(len(baked) == 3, "exactly the three real figures baked")
        check(all(sz > 0 for sz in ((out_dir / n).stat().st_size for n in baked)),
              "baked tiles are non-empty")

    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
