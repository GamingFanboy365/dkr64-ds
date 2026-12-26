#!/usr/bin/env python3
"""Makes the icon of the .nds, Diddy's portrait from the race display, from your ROM.

usage: make_icon.py [<rom>] [<icon.bmp>]      defaults: the first supported ROM in baseroms/, build/port/icon.bmp

The icon is not in the repository because it is a picture from the game. Needs only Python.
"""
import struct
import sys
from pathlib import Path

from convert_assets import BANKS, ROOT, inflate, load, read_table, supported_rom

PORTRAIT = 131              # ASSET_TEX2D_HUD_DIDDYICON
SIZE = 32
COLOURS = 15                # colour 0 is transparent


def picture(banks):
    """{(x, y): (r, g, b)} of the portrait, 5 bits per channel, and its size."""
    number = {name: i for i, (name, _) in BANKS.items()}
    table = [x & 0xFFFFFF for x in read_table(banks[number["textures_2d_table"]])]
    entry = banks[number["textures_2d"]][table[PORTRAIT]:table[PORTRAIT + 1]]
    data = inflate(entry, 0x20) if entry[0x1D] else entry
    width, height, kind = data[0], data[1], data[2] & 15
    if kind not in (0, 1):
        sys.exit(f"the portrait has format {kind}, expected RGBA")
    swapped = struct.unpack_from(">H", data, 6)[0] & 4      # interlaced: the words of odd lines are swapped
    pixels = {}
    for y in range(height):
        for x in range(width):
            if kind == 1:
                at = 0x20 + 2 * (y * width + (x ^ 2 if swapped and y & 1 else x))
                v = struct.unpack_from(">H", data, at)[0]
                r, g, b, a = v >> 11, v >> 6 & 31, v >> 1 & 31, v & 1
            else:
                at = 0x20 + 4 * (y * width + (x ^ 2 if swapped and y & 1 else x))
                r, g, b, a = data[at] >> 3, data[at + 1] >> 3, data[at + 2] >> 3, data[at + 3] >> 7
            if a:
                pixels[x, y] = r, g, b
    return pixels, width, height


def fit(pixels, width, height):
    """The picture without its empty border, as large as it fits, centred."""
    xs, ys = [x for x, _ in pixels], [y for _, y in pixels]
    left, top = min(xs), min(ys)
    width, height = max(xs) - left + 1, max(ys) - top + 1
    big = max(width, height)
    out_w, out_h = max(1, width * SIZE // big), max(1, height * SIZE // big)
    at_x, at_y = (SIZE - out_w) // 2, (SIZE - out_h) // 2
    out = {}
    for y in range(out_h):
        for x in range(out_w):
            source = left + x * width // out_w, top + y * height // out_h
            if source in pixels:
                out[at_x + x, at_y + y] = pixels[source]
    return out


def palette(colours):
    """Median cut, then a few rounds of k-means."""
    boxes = [list(colours)]
    while len(boxes) < COLOURS:
        spread = lambda box: max(max(c[i] for c in box) - min(c[i] for c in box) for i in range(3))
        box = max(boxes, key=lambda b: spread(b) * len(b) ** 0.5)
        if not spread(box):
            break
        boxes.remove(box)
        axis = max(range(3), key=lambda i: max(c[i] for c in box) - min(c[i] for c in box))
        box.sort(key=lambda c: c[axis])
        half = next((i for i in range(len(box) // 2, len(box)) if box[i][axis] != box[i - 1][axis]), None)
        if half is None:
            half = next(i for i in range(len(box) // 2, 0, -1) if box[i][axis] != box[i - 1][axis])
        boxes += [box[:half], box[half:]]
    centres = [tuple(sum(c[i] for c in b) / len(b) for i in range(3)) for b in boxes]
    for _ in range(12):
        groups = [[] for _ in centres]
        for c in colours:
            groups[nearest(c, centres)].append(c)
        centres = [tuple(sum(c[i] for c in g) / len(g) for i in range(3)) if g else centre
                   for g, centre in zip(groups, centres)]
    return [tuple(round(v) for v in c) for c in centres]


def nearest(c, centres):
    return min(range(len(centres)), key=lambda k: sum((a - b) ** 2 for a, b in zip(c, centres[k])))


def bmp(pixels, colours):
    """4 bits per pixel, bottom line first."""
    lut = [(31, 0, 31)] + colours + [(0, 0, 0)] * (COLOURS - len(colours))
    rows = b""
    for y in reversed(range(SIZE)):
        line = [nearest(pixels[x, y], colours) + 1 if (x, y) in pixels else 0 for x in range(SIZE)]
        rows += bytes(a << 4 | b for a, b in zip(line[::2], line[1::2]))
    table = b"".join(bytes((b << 3 | b >> 2, g << 3 | g >> 2, r << 3 | r >> 2, 0)) for r, g, b in lut)
    start = 14 + 40 + len(table)
    return (struct.pack("<2sIHHI", b"BM", start + len(rows), 0, 0, start) +
            struct.pack("<IiiHHIIiiII", 40, SIZE, SIZE, 1, 4, 0, len(rows), 0, 0, 16, 0) + table + rows)


def main():
    if len(sys.argv) > 3 or "-h" in sys.argv or "--help" in sys.argv:
        sys.exit(__doc__.strip())
    rom = sys.argv[1] if len(sys.argv) > 1 else supported_rom()
    out = Path(sys.argv[2] if len(sys.argv) > 2 else ROOT / "build/port/icon.bmp")
    pixels = fit(*picture(load(rom)))
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(bmp(pixels, palette(list(pixels.values()))))
    print(f"{out}: Diddy's portrait")


if __name__ == "__main__":
    main()
