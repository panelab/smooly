#!/usr/bin/env python3
"""Pack the cursor themes that have no vector masters for download.

smooly draws its vector themes (cursors/<Theme>/svg) on the user's PC, so Windows
ships only those vectors. The themes that came as finished .cur / .ani files (no svg
folder) are downloaded when first picked instead. This writes one pack per such theme
and cursors/packs.ini, which the app reads to find, check and unpack them
(src/app/cursorcache.cpp):

  .venv/bin/python tools/cursorpack.py OUT_DIR

Pack format (little-endian), deterministic for the same files:
  b"SMOOLYPACK1\\n"
  per file: u16 path length, UTF-8 path relative to the theme ("Regular/Busy.ani"),
            u32 size, the bytes
  u16 0 (end)

Upload OUT_DIR/*.smpack to the release tag named in packs.ini (`base`) unchanged:
the app refuses a pack whose size or SHA-256 differs from packs.ini.
"""
from __future__ import annotations

import hashlib
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CURSORS = os.path.join(ROOT, "cursors")
TAG = "cursor-packs-1"
BASE = f"https://github.com/panelab/smooly/releases/download/{TAG}/"
MAGIC = b"SMOOLYPACK1\n"
KEEP = (".cur", ".ani", ".inf")


def slug(name: str) -> str:
    return re.sub(r"[^A-Za-z0-9]+", "-", name).strip("-")


def pack(theme_dir: str) -> bytes:
    files = []
    for dirpath, dirnames, filenames in os.walk(theme_dir):
        dirnames.sort()
        for f in sorted(filenames):
            if f.lower().endswith(KEEP):
                full = os.path.join(dirpath, f)
                files.append((os.path.relpath(full, theme_dir).replace(os.sep, "/"), full))
    out = [MAGIC]
    for rel, full in sorted(files):
        data = open(full, "rb").read()
        p = rel.encode("utf-8")
        out += [struct.pack("<H", len(p)), p, struct.pack("<I", len(data)), data]
    out.append(struct.pack("<H", 0))
    return b"".join(out)


def main(argv):
    if len(argv) != 1:
        sys.exit(__doc__)
    out_dir = argv[0]
    os.makedirs(out_dir, exist_ok=True)
    ini = ["; Cursor themes smooly downloads when they are first picked (Windows): the ones that",
           "; came as finished .cur / .ani files. Written by tools/cursorpack.py; the app checks",
           "; each download against size and sha256 before unpacking it.",
           "[packs]", f"base = {BASE}", ""]
    for name in sorted(os.listdir(CURSORS)):
        d = os.path.join(CURSORS, name)
        if not os.path.isdir(d) or os.path.exists(os.path.join(d, "svg", "index.ini")):
            continue
        data = pack(d)
        fn = slug(name) + ".smpack"
        with open(os.path.join(out_dir, fn), "wb") as fh:
            fh.write(data)
        ini += [f"[{name}]", f"file = {fn}", f"size = {len(data)}",
                f"sha256 = {hashlib.sha256(data).hexdigest()}", ""]
        print(f"{name}: {fn}, {len(data) / 1e6:.1f} MB")
    with open(os.path.join(CURSORS, "packs.ini"), "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(ini))


if __name__ == "__main__":
    main(sys.argv[1:])
