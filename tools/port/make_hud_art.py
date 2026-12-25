#!/usr/bin/env python3
"""Draws the place numbers and the lap counter of the upper screen and writes port/common/hud_art.c.

All shapes are strokes defined below; no font or game graphic is used. Needs Pillow.
Usage: make_hud_art.py [preview.png]
"""
import math
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[2]
S = 8  # supersampling


def arc(cx, cy, rx, ry, a, b, n=28):
    """Points of an ellipse from a to b degrees, clockwise from the right, y down."""
    return [(cx + rx * math.cos(math.radians(a + (b - a) * i / n)),
             cy + ry * math.sin(math.radians(a + (b - a) * i / n))) for i in range(n + 1)]


# strokes in a box 10 wide and 16 high (the centre line of the pen)
GLYPHS = {
    '0': [arc(5, 8, 5, 8, 0, 360)],
    '1': [[(2, 3.6), (6, 0), (6, 16)]],
    '2': [arc(5, 4.6, 5, 4.6, 190, 385) + [(0, 16), (10, 16)]],
    '3': [arc(4.6, 4, 4.8, 4, 205, 440) + arc(4.6, 11.8, 5.4, 4.2, 280, 515)],
    '4': [[(7.4, 16), (7.4, -0.6), (-1.6, 11.6), (10.6, 11.6)]],
    '5': [[(9, 0), (1.4, 0), (0.8, 7.2)] + arc(4.6, 10.8, 5.4, 5.2, 225, 510)],
    '6': [[(7.6, 0), (1.4, 7.6)] + arc(5, 11, 5, 5, 200, 560)],
    '7': [[(0, 0), (10, 0), (3.6, 16)]],
    '8': [arc(5, 3.9, 4.2, 3.9, 90, 450), arc(5, 11.9, 5, 4.1, -90, 270)],
    '9': [arc(5, 5, 5, 5, 20, 380) + [(3, 16)]],
    'x': [[(0, 0), (10, 16)], [(10, 0), (0, 16)]],
    '/': [[(8.4, -0.6), (1.6, 16.6)]],
    'L': [[(0, 0), (0, 16), (8.6, 16)]],
    'A': [[(0, 16), (5, 0), (10, 16)], [(2, 11), (8, 11)]],
    'P': [[(0, 16), (0, 0), (5, 0)] + arc(5, 4.6, 4.6, 4.6, -90, 90) + [(0, 9.2)]],
    'S': [arc(5, 4, 4.8, 4, -30, -270) + arc(5, 12, 4.8, 4, -90, 150)],
    'T': [[(0, 0), (10, 0)], [(5, 0), (5, 16)]],
    'N': [[(0, 16), (0, 0), (10, 16), (10, 0)]],
    'D': [[(0, 0), (4, 0)] + arc(4, 8, 6, 8, -90, 90) + [(0, 16), (0, 0)]],
    'R': [[(0, 16), (0, 0), (5, 0)] + arc(5, 4.4, 4.6, 4.4, -90, 90) + [(0, 8.8)], [(4.6, 8.8), (9.6, 16)]],
    'H': [[(0, 0), (0, 16)], [(10, 0), (10, 16)], [(0, 8), (10, 8)]],
}
THINNER = {'4': 0.8}  # leaves a wider hole
GOLD = ((255, 250, 150), (255, 176, 0))
SILVER = ((255, 255, 255), (150, 172, 205))
BRONZE = ((255, 206, 150), (206, 98, 32))
BLUE = ((190, 240, 255), (40, 130, 255))
RED = ((255, 40, 32), (216, 8, 8))
WHITE = ((255, 255, 255), (214, 224, 240))


def draw(text, size, glyph, pen, gap, colours, slant=0.18, rim=1.25, outline=1.25):
    """text centred on a canvas of `size`; glyph = (w, h) of the pen's box, pen = its width, all in pixels."""
    W, H = size[0] * S, size[1] * S
    ink = Image.new('L', (W, H), 0)
    d = ImageDraw.Draw(ink)
    gw, gh = glyph
    total = len(text) * (gw + pen) + (len(text) - 1) * gap
    x0 = (size[0] - total) / 2 + pen / 2
    y0 = (size[1] - gh) / 2
    for ch in text:
        thin = THINNER.get(ch, 1)
        r = pen * S / 2 * thin
        for stroke in GLYPHS[ch]:
            pts = [((x0 + x * gw / 10 + slant * (gh / 2 - y * gh / 16)) * S, (y0 + y * gh / 16) * S) for x, y in stroke]
            d.line(pts, fill=255, width=round(pen * S * thin))
            for x, y in pts:
                d.ellipse((x - r, y - r, x + r, y + r), fill=255)
        x0 += gw + pen + gap

    def grow(mask, by):
        by = round(by * S)
        for _ in range(by // 4):
            mask = mask.filter(ImageFilter.MaxFilter(9 if _ % 2 else 7))
        return mask

    white = grow(ink, rim)
    dark = grow(white, outline)
    dark = ImageChops.lighter(dark, ImageChops.offset(dark, 0, S))  # a little weight below
    top, low = colours
    fill = Image.new('RGB', (1, H))
    a, b = (y0 - pen / 2) * S, (y0 + gh + pen / 2) * S
    for y in range(H):
        t = min(1, max(0, (y - a) / (b - a)))
        t = 0.75 * t if t < 0.5 else 0.45 + 0.55 * t  # a hard step in the middle, like polished metal
        fill.putpixel((0, y), tuple(round(top[k] + (low[k] - top[k]) * t) for k in range(3)))
    fill = fill.resize((W, H))
    out = Image.new('RGB', (W, H), (16, 12, 48))
    if rim:
        out.paste((255, 255, 255), mask=white)
    out.paste(fill, mask=ink)
    out = out.resize(size, Image.BOX)
    alpha = dark.resize(size, Image.BOX).point(lambda v: 255 if v >= 128 else 0)
    out.putalpha(alpha)
    return out


def pointer(size, colours, outline=1.5):
    """An arrowhead that points right."""
    W, H = size[0] * S, size[1] * S
    o = outline * S
    x0, x1, y0, y1 = 1.5 * o, W - 1.8 * o, 2 * o, H - 2 * o
    ink = Image.new('L', (W, H), 0)
    ImageDraw.Draw(ink).polygon([(x0, y0), (x1, H / 2), (x0, y1)], fill=255)
    dark = ink
    for _ in range(round(o / 4)):
        dark = dark.filter(ImageFilter.MaxFilter(9))
    out = Image.new('RGB', (W, H), (16, 12, 48))
    fill = Image.new('RGB', (1, H))
    for y in range(H):
        fill.putpixel((0, y), colours[0] if y < H / 2 else colours[1])  # lit from above
    out.paste(fill.resize((W, H)), mask=ink)
    out = out.resize(size, Image.BOX)
    out.putalpha(dark.resize(size, Image.BOX).point(lambda v: 255 if v >= 128 else 0))
    return out


def art():
    places = [(n, GOLD if n == 1 else SILVER if n == 2 else BRONZE if n == 3 else BLUE) for n in range(1, 9)]
    yield 'gHudArtPlace', 32, 40, [draw(str(n), (32, 40), (15, 26), 6.4, 0, c) for n, c in places]
    yield 'gHudArtBigPlace', 64, 64, [draw(str(n), (64, 64), (25, 43), 10.6, 0, c, rim=2, outline=2) for n, c in places]
    yield 'gHudArtSuffix', 32, 16, [draw(t, (32, 16), (6, 8), 2.8, 2.0, WHITE, rim=0) for t in ('ST', 'ND', 'RD', 'TH')]
    yield 'gHudArtBigSuffix', 64, 32, [draw(t, (64, 32), (11, 15), 5.2, 3.6, WHITE, rim=0, outline=2)
                                       for t in ('ST', 'ND', 'RD', 'TH')]
    yield 'gHudArtLap', 32, 16, [draw('LAP', (32, 16), (4.6, 8), 2.6, 1.8, GOLD, rim=0, slant=0.12)]
    yield 'gHudArtLapDigit', 16, 24, [draw(c, (16, 24), (6.2, 13), 3.6, 0, GOLD, rim=0, slant=0.12)
                                      for c in '123456789/0'] + [draw('x', (16, 24), (5, 5), 3, 0, GOLD, rim=0, slant=0)]
    yield 'gHudArtPointer', 16, 24, [pointer((16, 24), RED)]
    yield 'gHudArtPointerSmall', 12, 16, [pointer((12, 16), RED, 1.0)]


def main():
    lines = ['/* Made by tools/port/make_hud_art.py; do not edit. RGBA16 in the N64\'s byte order. */',
             '#include "hud_art.h"', '']
    sheet, y = Image.new('RGB', (530, 270), (90, 130, 80)), 0
    for name, w, h, images in art():
        lines.append(f'const uint8_t {name}[{len(images)}][{w * h * 2}] __attribute__((aligned(8))) = {{')
        for i, im in enumerate(images):
            sheet.paste(im, (i * (w + 1), y), im)
            data = []
            raw = im.tobytes()
            for r, g, b, a in zip(raw[::4], raw[1::4], raw[2::4], raw[3::4]):
                v = (r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | 1 if a else 0
                data += [v >> 8, v & 255]
            lines.append('    {')
            lines += ['        ' + ' '.join(f'{v},' for v in data[k:k + 32]) for k in range(0, len(data), 32)]
            lines.append('    },')
        lines += ['};', '']
        y += h + 2
    (ROOT / 'port/common/hud_art.c').write_text('\n'.join(lines))
    if len(sys.argv) > 1:
        sheet.resize((sheet.width * 4, sheet.height * 4), 0).save(sys.argv[1])


if __name__ == '__main__':
    main()
