#!/usr/bin/env python3
"""Build a playable ROM with the earlier menu text and textures of the Star Fox Adventures demo.

usage: early_rom.py SOURCE [--version us_v77] [--out FILE]

SOURCE is your own disc image of the E3 2002 demo, or a folder with its files (see star_fox_demo.py). The demo holds no
program code of Diddy Kong Racing, so your own ROM in baseroms/ supplies the game; this only replaces data in it. The result is not a
prototype: it is the released game with the older data that has an obvious place in it. Do not share the output.
See docs/star_fox_adventures_demo.md.
"""
import argparse
import struct
from pathlib import Path

import assets as A
from compare_tracks import offsets
from star_fox_demo import read_source
from versions import VERSIONS

# (entry of TEX.bin, texture of the 3D bank that shows the same thing in its released design)
TEXTURES = (
    (462, 5), (478, 140),                               # water
    (484, 31), (484, 165), (485, 163), (486, 164),      # arrow signs, pink instead of blue
    (560, 339), (561, 466), (565, 343),                 # Bumper: eyes and two plain colours, blue instead of grey
    (588, 70), (612, 107), (645, 124), (831, 1144),     # walls and a fence, small changes
    (626, 451), (627, 452),                             # sky
    (707, 434), (710, 436), (778, 564), (830, 627),     # green dinosaur, tiny changes
    (717, 179),                                         # chrome of a menu model
    (520, 246), (791, 224),                             # ivy and rock of the levels
)
# Race position 1st to 8th: the 2D texture with one frame per number, and the tiles that make up each early number
POSITION, DIGITS = 294, ((23,), (24, 25), (26,), (27, 28), (29, 30), (31,), (32,), (33,))
# Sprite: its early tiles. They are added to the end of the 2D bank.
SPRITES = {62: (14, 15, 16, 17, 18), 64: (19, 20, 21)}      # "FINISH", "GO!"
SAME_LAYOUT = ("us_v77", "pal_v77")         # the later builds have more strings and other texture numbers


def header_checksums(rom):
    """The two words at 0x10 that the boot code (CIC 6103) compares with the first MiB after itself."""
    mask = 0xFFFFFFFF
    a = b = c = d = e = f = 0xA3886759
    for v in struct.unpack_from(">262144I", rom, 0x1000):
        if f + v > mask:
            d += 1
        f = f + v & mask
        c ^= v
        shift = v & 31
        r = (v << shift | v >> 32 - shift) & mask
        e = e + r & mask
        b ^= r if b > v else f ^ v
        a = a + (e ^ v) & mask
    return ((f ^ d & mask) + c) & mask, ((e ^ b) + a) & mask


def pad(data):
    return data + bytes(-len(data) % 16)


def with_banks(rom, start, banks):
    """The ROM with its asset banks replaced. The game finds them through the table in front of them."""
    ends = [0]
    for bank in banks:
        ends.append(ends[-1] + len(bank))
    block = struct.pack(f">{len(ends) + 1}I", len(banks), *ends) + b"".join(banks)
    if start + len(block) > len(rom):
        raise SystemExit("the new data does not fit into the ROM")
    out = bytearray((rom[:start] + block).ljust(len(rom), b"\xFF"))
    struct.pack_into(">2I", out, 0x10, *header_checksums(out))
    return bytes(out)


def replace_entries(assets, name, new, added=()):
    """{bank: data, its table: data} with some entries replaced, {number: data}, and others added at the end"""
    data, starts, table = assets[name], assets.offsets(name), name + "_table"
    out, ends = bytearray(), [0]
    parts = [pad(new[n]) if n in new else data[a:b] for n, (a, b) in enumerate(zip(starts, starts[1:]))]
    for part in (*parts, *map(pad, added)):
        out += part
        ends.append(len(out))
    words = struct.pack(f">{len(ends)}I", *ends)
    rest = assets[table][4 * len(starts):] if not added else pad(words + b"\xFF" * 4)[len(words):]
    return {name: bytes(out + data[starts[-1]:]), table: words + rest}


def tile(entry):
    """(x, y, width, height, pixels) of a piece of a picture"""
    info, rgba = A.texture_frames(entry)[0]
    return (*struct.unpack_from(">2b", entry, 3), info["width"], info["height"], rgba)


def position_numbers(released, early):
    """The texture with the eight race positions. The early numbers are larger, so all frames get the size of the
    largest; the game reads it from the header."""
    pictures = []
    for tiles in DIGITS:
        _, _, width, height, rgba = A.compose([tile(early[n]) for n in tiles])
        rows = [rgba[i:i + width * 4] for i in range(0, len(rgba), width * 4)]
        while not any(rows[-1][3::4]):
            rows.pop()
        while not any(rows[0][3::4]):
            rows.pop(0)
        pictures.append((width, rows))
    width, height = max(w for w, _ in pictures), max(len(rows) for _, rows in pictures)
    if width * height > 1024:
        raise SystemExit("the numbers are too large for the texture memory")
    out = b""
    for w, rows in pictures:
        left, top = (width - w) // 2, (height - len(rows)) // 2
        rows = [b""] * top + [bytes(left * 4) + row for row in rows] + [b""] * (height - top - len(rows))
        pixels = pad(b"".join(row.ljust(width * 4, b"\0") for row in rows))
        header = bytearray(released[:0x20])
        header[0:2] = width, height
        struct.pack_into(">H", header, 0x16, 0x20 + len(pixels))
        header[0x1D] = 0        # not compressed
        out += header + pixels
    return out


def build(assets, files):
    starts = offsets(files["TEX.tab"])
    old, new = assets.entries("textures_3d"), {}
    for source, target in TEXTURES:
        entry = files["TEX.bin"][starts[source]:starts[source + 1]]
        layout = lambda e: [(i["width"], i["height"], i["format"]) for i, _ in A.texture_frames(e)]
        if layout(entry) != layout(old[target]):
            raise SystemExit(f"texture {source} does not fit into the place of {target}; is this another build of the demo?")
        new[target] = entry
    early = [files["TEX.bin"][a:b] for a, b in zip(starts, starts[1:])]
    flat, added, sprites = assets.entries("textures_2d"), [], {}
    for number, tiles in SPRITES.items():
        left, top, width, height, _ = A.compose([tile(early[n]) for n in tiles])
        # first texture, frames, centre, 0, 0, then the first tile of each frame and the end
        sprites[number] = struct.pack(">4h2h2B", len(flat) + len(added), 1, left + width // 2, top + height // 2, 0, 0,
                                      0, len(tiles))
        added += [early[n] for n in tiles]
    changed = {**replace_entries(assets, "textures_3d", new), **replace_entries(assets, "sprites", sprites),
               **replace_entries(assets, "textures_2d", {POSITION: position_numbers(flat[POSITION], early)}, added)}
    if files["FRONTTEXT.tab"][:4] != assets["menu_text_table"][:4]:
        raise SystemExit("the menu text has another number of strings than the ROM")
    changed["menu_text"] = pad(files["FRONTTEXT.bin"])
    changed["menu_text_table"] = files["FRONTTEXT.tab"].ljust(len(assets["menu_text_table"]), b"\0")
    banks = [changed.get(name, bank) for bank, (name, _) in zip(assets.banks, A.BANKS.values())]
    return with_banks(assets.rom, VERSIONS[assets.version].assets, banks)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("source", type=Path)
    p.add_argument("--version", choices=SAME_LAYOUT, default="us_v77")
    p.add_argument("--out", type=Path)
    a = p.parse_args()
    if not (A.ROOT / "baseroms" / f"{a.version}.z64").exists():
        raise SystemExit(f"no ROM for {a.version} in baseroms/; see tools/import_rom.py")
    out = a.out or A.ROOT / "build" / f"{a.version}_early.z64"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(build(A.Assets(a.version), read_source(a.source)))
    print(f"{out}: {len(TEXTURES)} textures, the race position, \"FINISH\", \"GO!\" and the menu text replaced")


if __name__ == "__main__":
    main()
