#!/usr/bin/env python3
"""Convert a pdfimages-extract dir into device-ready .g4 tiles indexed by page.

Given `<extract_dir>/images/pg-NNN-MMM.<ccitt|png|jp2>` (+ `.params` sidecars
for CCITT), this:
  1. Filters out images below `--min-bytes` (decorations)
  2. Deduplicates by content hash — if a file appears on more than
     `--max-repeat` distinct pages, it's treated as a decorative frame
     and dropped
  3. Wraps raw CCITT streams into TIFFs (fax2tiff) and bakes everything
     through scripts/bake_g4.sh — the canonical trim/dither/single-strip-G4
     pipeline — sized to `--target-px` on the long side
  4. Emits into `<out_dir>/pg-NNN-MMM.g4` and writes an index JSON
     mapping page number -> [file names in order]

Usage:
  bake_pdf_images.py --extract-dir DIR --out-dir DIR --index-json FILE
                     [--target-px 300] [--min-bytes 500] [--max-repeat 5]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import tempfile
from collections import defaultdict
from pathlib import Path

PG_RE = re.compile(r"^pg-(\d{1,4})-(\d{1,4})$")


def _sha1(path: Path) -> str:
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def _parse_params(params_path: Path) -> list[str]:
    return params_path.read_text().split()


def _ccitt_to_tiff(ccitt: Path, params_path: Path, dst_tif: Path) -> bool:
    """Wrap a raw CCITT stream + params into a TIFF using fax2tiff."""
    params = _parse_params(params_path)
    cmd = ["fax2tiff", *params, "-o", str(dst_tif), str(ccitt)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode == 0 and dst_tif.exists()


def _bake_batch(srcs: list[Path], out_dir: Path, target_px: int) -> set[str]:
    """Bake all prepared rasters via scripts/bake_g4.sh (the single canonical
    trim/dither/G4 pipeline — do NOT reimplement it here). Stems are
    preserved; blank-after-trim pages are skipped by the baker. Returns the
    set of stems that produced a .g4.
    """
    if not srcs:
        return set()
    script = Path(__file__).resolve().parent / "bake_g4.sh"
    with tempfile.TemporaryDirectory() as td:
        r = subprocess.run(
            [str(script), "--out", td, "--max-px", str(target_px),
             *[str(s) for s in srcs]],
            capture_output=True, text=True)
        if r.returncode != 0:
            raise SystemExit(f"bake_g4.sh failed:\n{r.stderr[-2000:]}")
        baked: set[str] = set()
        for g4 in Path(td).glob("*.g4"):
            shutil.move(str(g4), out_dir / g4.name)
            baked.add(g4.stem)
        return baked


def bake(extract_dir: Path, out_dir: Path, index_json: Path,
         target_px: int, min_bytes: int, max_repeat: int):
    imgdir = extract_dir / "images"
    if not imgdir.is_dir():
        raise SystemExit(f"no images/ subdir in {extract_dir}")
    out_dir.mkdir(parents=True, exist_ok=True)

    # Discover candidates
    per_page: dict[int, list[tuple[int, Path]]] = defaultdict(list)
    for f in sorted(imgdir.iterdir()):
        if not f.is_file() or f.suffix.lower() in (".log", ".params"):
            continue
        m = PG_RE.match(f.stem)
        if not m:
            continue
        if f.stat().st_size < min_bytes:
            continue
        page = int(m.group(1))
        idx = int(m.group(2))
        per_page[page].append((idx, f))

    total = sum(len(v) for v in per_page.values())
    print(f"candidates (>= {min_bytes} B): {total} across {len(per_page)} pages")

    # Content-hash dedup — a hash appearing on > max_repeat pages is decorative
    hash_pages: dict[str, set[int]] = defaultdict(set)
    file_hash: dict[Path, str] = {}
    for page, entries in per_page.items():
        for _idx, f in entries:
            h = _sha1(f)
            file_hash[f] = h
            hash_pages[h].add(page)
    decorative_hashes = {h for h, pages in hash_pages.items() if len(pages) > max_repeat}
    print(f"decorative hashes dropped (> {max_repeat} pages): {len(decorative_hashes)}")

    # Prepare rasters (CCITT streams need fax2tiff wrapping first; PNG/JP2
    # pass through), then bake everything in one bake_g4.sh batch.
    ordered: list[tuple[int, str]] = []  # (page, stem) in emit order
    fail = 0
    with tempfile.TemporaryDirectory() as td:
        srcs: list[Path] = []
        for page in sorted(per_page):
            for _idx, f in sorted(per_page[page]):
                if file_hash[f] in decorative_hashes:
                    continue
                if f.suffix.lower() == ".ccitt":
                    params = f.with_suffix(".params")
                    if not params.exists():
                        print(f"[warn] missing params for {f.name}, skipping")
                        continue
                    intermediate = Path(td) / f"{f.stem}.tif"
                    if not _ccitt_to_tiff(f, params, intermediate):
                        print(f"[fail] fax2tiff {f.name}")
                        fail += 1
                        continue
                    srcs.append(intermediate)
                else:
                    srcs.append(f)
                ordered.append((page, f.stem))
        baked = _bake_batch(srcs, out_dir, target_px)

    index: dict[str, list[str]] = {}
    ok = 0
    for page, stem in ordered:
        if stem in baked:
            index.setdefault(str(page), []).append(f"{stem}.g4")
            ok += 1
        else:
            fail += 1

    with open(index_json, "w") as jf:
        json.dump({"target_px": target_px, "pages": index}, jf, indent=2)
    total_bytes = sum(p.stat().st_size for p in out_dir.iterdir() if p.suffix == ".g4")
    print(f"baked: ok={ok}, skipped={fail}, total bytes={total_bytes}, pages indexed={len(index)}")
    print(f"index -> {index_json}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--extract-dir", required=True)
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--index-json", required=True)
    ap.add_argument("--target-px", type=int, default=300)
    ap.add_argument("--min-bytes", type=int, default=500)
    ap.add_argument("--max-repeat", type=int, default=5)
    args = ap.parse_args()
    bake(Path(args.extract_dir), Path(args.out_dir), Path(args.index_json),
         args.target_px, args.min_bytes, args.max_repeat)


if __name__ == "__main__":
    main()
