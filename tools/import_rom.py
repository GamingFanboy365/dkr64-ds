#!/usr/bin/env python3
"""Identify DKR ROMs, normalise them to big-endian and store them as baseroms/<version>.z64.

usage: import_rom.py [rom-or-zip ...]     (default: everything in baseroms/)
Accepts .z64 / .v64 (byte-swapped) / .n64 (word-swapped), optionally inside a .zip.
"""
import hashlib
import sys
import zipfile
from pathlib import Path

from versions import BY_SHA1

BASEROMS = Path(__file__).resolve().parent.parent / "baseroms"


def normalise(data):
    b = bytearray(data)
    magic = bytes(b[:4])
    if magic == b"\x37\x80\x40\x12":
        b[0::2], b[1::2] = b[1::2], b[0::2]
    elif magic == b"\x40\x12\x37\x80":
        b[0::4], b[1::4], b[2::4], b[3::4] = b[3::4], b[2::4], b[1::4], b[0::4]
    elif magic != b"\x80\x37\x12\x40":
        return None
    return bytes(b)


def candidates(path):
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as z:
            for name in z.namelist():
                yield f"{path.name}:{name}", z.read(name)
    else:
        yield path.name, path.read_bytes()


def main():
    paths = [Path(p) for p in sys.argv[1:]] or [
        p for p in sorted(BASEROMS.iterdir()) if p.suffix.lower() in (".z64", ".v64", ".n64", ".zip")]
    found = 0
    for path in paths:
        for name, data in candidates(path):
            rom = normalise(data)
            ver = rom and BY_SHA1.get(hashlib.sha1(rom).hexdigest())
            if not ver:
                print(f"skipped   {name}: not a known Diddy Kong Racing dump")
                continue
            out = BASEROMS / f"{ver.key}.z64"
            if not (out.exists() and out.read_bytes() == rom):
                out.write_bytes(rom)
            print(f"{ver.key:9} {name}")
            found += 1
    if not found:
        sys.exit("no usable ROM found: put your own dump in baseroms/")


if __name__ == "__main__":
    main()
