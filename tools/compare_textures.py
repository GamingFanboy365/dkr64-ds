#!/usr/bin/env python3
"""Compare a texture file from another Rare game or build with the textures of a Diddy Kong Racing ROM.

usage: compare_textures.py BIN TAB [--version us_v77] [--list] [--png DIR]

BIN holds texture entries in Diddy Kong Racing's own format, TAB their big-endian 32-bit offsets (0xFFFFFFFF pads
the end). Every entry is put in one of four classes: identical pixels, near (mean difference per channel up to 6 of
255), different, or not a texture of this format. See docs/star_fox_adventures_demo.md.
"""
import argparse
import struct
import sys
from collections import Counter
from pathlib import Path

import assets

NEAR = 6.0


def visible(rgba):
    """Pixels with the colour of fully transparent ones cleared: it never shows."""
    out = bytearray(rgba)
    for i in range(3, len(out), 4):
        if not out[i]:
            out[i - 3:i] = b"\0\0\0"
    return bytes(out)


def entries(data, table):
    offsets = [x for x in struct.unpack(f">{len(table) // 4}I", table[:len(table) & ~3]) if x != 0xFFFFFFFF]
    offsets = sorted({o for o in offsets if o < len(data)}) + [len(data)]
    return [(a, data[a:b]) for a, b in zip(offsets, offsets[1:])]


def decode(entry):
    """First frame as (info, pixels), or None when the header is not a plausible texture."""
    if len(entry) <= 0x20 or not entry[0] or not entry[1] or entry[2] & 15 >= len(assets.TEXTURE_FORMATS) \
            or not entry[0x12]:
        return None
    try:
        info, rgba = assets.texture_frames(entry)[0]
    except Exception:  # arbitrary data fails in many ways
        return None
    return (info, visible(rgba)) if len(rgba) == info["width"] * info["height"] * 4 else None


def retail(version):
    known = {}
    rom = assets.Assets(version)
    for bank in ("textures_2d", "textures_3d"):
        for i, entry in enumerate(rom.entries(bank)):
            for frame, (info, rgba) in enumerate(assets.texture_frames(entry) if entry else ()):
                known.setdefault((info["width"], info["height"]), {}).setdefault(
                    visible(rgba), f"{bank} {i}" + (f" frame {frame}" if frame else ""))
    return known


def closest(rgba, candidates):
    best = (256.0, None)
    for other, name in candidates.items():
        limit, total = best[0] * len(rgba), 0
        for i in range(0, len(rgba), 256):  # give up early on hopeless candidates
            total += sum(map(abs, map(int.__sub__, rgba[i:i + 256], other[i:i + 256])))
            if total >= limit:
                break
        else:
            best = (total / len(rgba), name)
    return best


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("bin", type=Path)
    p.add_argument("tab", type=Path)
    p.add_argument("--version", default="us_v77")
    p.add_argument("--list", action="store_true", help="print every entry, not only the totals")
    p.add_argument("--png", type=Path, metavar="DIR", help="write the entries that are not identical as PNG")
    a = p.parse_args()
    known, count, formats = retail(a.version), Counter(), Counter()
    if a.png:
        a.png.mkdir(parents=True, exist_ok=True)
    for i, (offset, entry) in enumerate(entries(a.bin.read_bytes(), a.tab.read_bytes())):
        tex = decode(entry)
        if not tex:
            count["not a texture"] += 1
            if a.list:
                print(f"{i:5} {offset:#08x} not a texture")
            continue
        info, rgba = tex
        w, h = info["width"], info["height"]
        same = known.get((w, h), {})
        diff, name = (0, same[rgba]) if rgba in same else closest(rgba, same)
        kind = "identical" if rgba in same else "near" if diff <= NEAR else "different"
        count[kind] += 1
        formats[info["format"]] += 1
        if a.list:
            print(f"{i:5} {offset:#08x} {w:3}x{h:<3} {info['format']:6} {kind}" + (f" {name}" if diff <= NEAR else ""))
        if a.png and kind != "identical":
            (a.png / f"{i:04}_{offset:06x}.png").write_bytes(assets.png(w, h, rgba))
    print(", ".join(f"{k}: {v}" for k, v in count.most_common()))
    print("formats:", ", ".join(f"{k} {v}" for k, v in formats.most_common()))


if __name__ == "__main__":
    sys.exit(main())
