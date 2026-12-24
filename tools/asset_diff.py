#!/usr/bin/env python3
"""Compare the asset banks of the five builds entry by entry. See docs/versions_assets.md.

usage: asset_diff.py                   bank hashes for every ROM, then 7.7 -> 7.9 and 7.9 -> 8.0
       asset_diff.py <old> <new>       the same report for one pair, e.g. us_v77 us_v80

Entries are compared after decompression. An entry that changed is first looked for elsewhere in the
other build (it may only have been renumbered); what is left is matched by id and described.
"""
import hashlib
import struct
import sys
import zlib
from collections import Counter
from pathlib import Path

from versions import VERSIONS

ROOT = Path(__file__).resolve().parent.parent
END = 0xFFFFFFFF
# data bank -> (offset table bank, name)
PAIRS = {0: (1, "AI behaviour"), 2: (3, "3D textures"), 4: (5, "2D textures"), 6: (7, "game text"),
         8: (9, "menu text"), 12: (13, "sprites"), 15: (16, "misc"), 21: (20, "object maps"),
         23: (22, "level headers"), 25: (24, "level names"), 27: (26, "level models"),
         29: (28, "object models"), 32: (31, "animations"), 34: (33, "object headers"),
         39: (38, "audio"), 41: (40, "particles"), 43: (42, "particle behaviours")}
ZIPPED = {21, 27, 29, 32}
TEXTURES = {2, 4}
FORMATS = ("RGBA32", "RGBA16", "I8", "I4", "IA16", "IA8", "IA4", "CI4", "CI8")


def unpack(fmt, data, offset=0):
    return struct.unpack_from(">" + fmt, data, offset)


def inflate(data, offset=0):
    size, = struct.unpack_from("<I", data, offset)
    out = zlib.decompressobj(-15).decompress(data[offset + 5:])
    if len(out) != size:
        raise ValueError(f"expected {size:#x} bytes, got {len(out):#x}")
    return out


class Rom:
    def __init__(self, key):
        v = VERSIONS[key]
        data = (ROOT / "baseroms" / f"{key}.z64").read_bytes()
        count, = unpack("I", data, v.assets)
        base = v.assets + 4 * (count + 2)
        offs = unpack(f"{count + 1}I", data, v.assets + 4)
        self.key = key
        self.block = data[v.assets:v.end]
        self.banks = [data[base + a:base + b] for a, b in zip(offs, offs[1:])]

    def table(self, bank):
        words = unpack(f"{len(self.banks[bank]) // 4}I", self.banks[bank])
        return words[:words.index(END)] if END in words else words

    def entries(self, bank):
        table = self.table(PAIRS[bank][0])
        if bank == 6:
            table = [x & 0xFFFFFF for x in table]       # the top byte is the text type
        if bank == 15:
            table = [x * 4 for x in table]
        out = []
        for a, b in zip(table, table[1:]):
            entry = self.banks[bank][a:b]
            if entry and bank in ZIPPED:
                entry = inflate(entry)
            elif bank in TEXTURES and entry[0x1D]:
                entry = inflate(entry, 0x20)
            out.append(entry)
        return out

    def object_name(self, object_id):
        header = self.headers[unpack("H", self.banks[35], object_id * 2)[0]]
        return header[0x60:0x70].split(b"\0")[0].decode("latin1")

    @property
    def headers(self):
        if not hasattr(self, "_headers"):
            self._headers = self.entries(34)
        return self._headers


# ---------------------------------------------------------------- descriptions of changed entries

def texture(data):
    return f"{data[0]}x{data[1]} {FORMATS[data[2] & 15]}, {max(1, data[0x12])} frame(s)"


def map_objects(rom, data):
    out, pos, end = [], 16, 16 + unpack("I", data)[0]
    while pos < end:
        object_id, size = data[pos] | (data[pos + 1] >> 7) << 8, data[pos + 1] & 0x3F
        out.append((rom.object_name(object_id), unpack("3h", data, pos + 2), data[pos + 8:pos + size].hex()))
        pos += size
    return Counter(out)


def model_triangles(data):
    """Counter of (texture id, batch flags, ((position, colour, uv) x 3)) plus the texture table."""
    textures, segments = unpack("2I", data)
    n_tex, n_seg = unpack("2h", data, 0x18)
    table = [unpack("IBBBb", data, textures + 8 * i) for i in range(n_tex)]
    out = Counter()
    for s in range(n_seg):
        o = segments + 0x44 * s
        verts, tris, _, batches = unpack("4I", data, o)
        n_batch, = unpack("h", data, o + 0x20)
        for b in range(n_batch):
            tex, _, v0, f0, _, _, flags = unpack("BbhhBBI", data, batches + 12 * b)
            f1, = unpack("h", data, batches + 12 * b + 16)
            for f in range(f0, f1):
                tri = data[tris + 16 * f:tris + 16 * f + 16]
                uvs = unpack("6h", tri, 4)
                corners = []
                for k in range(3):
                    vert = unpack("3h4B", data, verts + 10 * (v0 + tri[1 + k]))
                    corners.append((vert[:3], vert[3:], uvs[2 * k:2 * k + 2]))
                out[(None if tex == 0xFF else table[tex][0], flags, tuple(corners))] += 1
    return out, table


def describe_model(old, new):
    (a, ta), (b, tb) = model_triangles(old), model_triangles(new)
    print(f"      triangles {sum(a.values())} -> {sum(b.values())}, textures {len(ta)} -> {len(tb)}, "
          f"size {len(old):#x} -> {len(new):#x}")
    if a == b:
        print("      drawn geometry identical")
    place = [Counter(tuple(sorted(c[0] for c in t[2])) for t in x.elements()) for x in (a, b)]
    print(f"      triangle positions: {sum((place[0] - place[1]).values())} removed, "
          f"{sum((place[1] - place[0]).values())} added")
    use = [Counter(t[0] for t in x.elements()) for x in (a, b)]
    for tex in sorted((t for t in {*use[0], *use[1]} if t is not None and use[0][t] != use[1][t])):
        print(f"      texture {tex}: {use[0][tex]} -> {use[1][tex]} triangles")
    if old[0x28:0x3C] != new[0x28:0x3C]:
        show = [f"scale {x:.2f},{y:.2f} offsets {r}" for x, y, *r in (unpack("2f4h", m, 0x28) for m in (old, new))]
        print(f"      minimap: {show[0]} -> {show[1]}")


def strings(data, count):
    return [None if p == END else data[p:data.index(b"\0", p)].decode("latin1") for p in unpack(f"{count}I", data)]


def describe(bank, i, old, new, x, y):
    print(f"    {i}: {len(x):#x} -> {len(y):#x} bytes")
    if bank in TEXTURES:
        print(f"      {texture(x)} -> {texture(y)}")
    elif bank == 21:
        a, b = map_objects(old, x), map_objects(new, y)
        for sign, only in (("-", a - b), ("+", b - a)):
            for name, pos, rest in sorted(only.elements()):
                print(f"      {sign} {name} {pos} {rest}")
    elif bank == 27:
        describe_model(x, y)
    elif bank == 8:
        counts = old.table(9)[0], new.table(9)[0]
        if i == 0 or not x:
            return
        a, b = strings(x, counts[0]), strings(y, counts[1])
        print(f"      strings {sum(s is not None for s in a)} -> {sum(s is not None for s in b)}")
        if any(a):
            for n in range(max(counts)):
                p, q = (s[n] if n < len(s) else None for s in (a, b))
                if p != q:
                    print(f"      {n}: {p!r} -> {q!r}")
    elif bank == 39 and i == 6:
        for n in range(0, len(x), 10):
            if x[n:n + 10] != y[n:n + 10]:
                print(f"      sound table entry {n // 10}: {x[n:n + 10].hex()} -> {y[n:n + 10].hex()}")
    elif len(x) == len(y):
        diff = [o for o in range(len(x)) if x[o] != y[o]]
        print(f"      {len(diff)} byte(s) differ: {', '.join(hex(o) for o in diff[:12])}{' ...' if diff[12:] else ''}")


def compare(old, new):
    print(f"\n=== {old.key} -> {new.key}")
    if old.block == new.block:
        print("asset blocks are byte-identical")
        return
    tables = {t for t, _ in PAIRS.values()}
    for bank, (p, q) in enumerate(zip(old.banks, new.banks)):
        if p == q or bank in tables:
            continue
        name = PAIRS[bank][1] if bank in PAIRS else "no entry table"
        print(f"\nbank {bank} ({name}): {len(p):#x} -> {len(q):#x} bytes")
        if bank not in PAIRS:
            continue
        a, b = old.entries(bank), new.entries(bank)
        where_a, where_b = {}, {}
        for i, x in enumerate(a):
            where_a.setdefault(x, []).append(i)
        for i, x in enumerate(b):
            where_b.setdefault(x, []).append(i)
        if bank == 12:                  # sprites start with a 2D texture id: compare the rest, then the ids
            steps = Counter(unpack("h", y)[0] - unpack("h", x)[0] for x, y in zip(a, b))
            same = all(x[2:] == y[2:] for x, y in zip(a, b))
            print(f"  entries {len(a)} -> {len(b)}; first texture id moved by {dict(steps)}; rest identical: {same}")
            continue
        moved, step = [], 0
        for i, x in enumerate(a):       # equal entries exist, so prefer the shift of the previous match
            if x and x in where_b and (i >= len(b) or b[i] != x):
                j = min(where_b[x], key=lambda n: abs(n - i - step))
                step = j - i
                moved.append((i, j))
        gone = [i for i, x in enumerate(a) if x not in where_b and (i >= len(b) or b[i] != x)]
        fresh = [i for i, x in enumerate(b) if x not in where_a and (i >= len(a) or a[i] != x)]
        print(f"  entries {len(a)} -> {len(b)}, renumbered {len(moved)}, no match in new {len(gone)}, "
              f"no match in old {len(fresh)}")
        if moved:
            steps = Counter(j - i for i, j in moved)
            print(f"  renumbered from {moved[0][0]} on, by {dict(steps)}")
        both = sorted(set(gone) & set(fresh))
        if not both and len(b) == len(a):
            both = gone
        if bank in (23, 25):        # systematic changes: one line is enough
            diff = Counter(o for i in both if len(a[i]) == len(b[i]) for o in range(len(a[i])) if a[i][o] != b[i][o])
            offsets = ", ".join(f"{o:#x}: {n}" for o, n in sorted(diff.items())[:24])
            print(f"  {len(both)} changed" + (f"; offsets that differ (and in how many entries): {offsets}" if diff else ""))
            continue
        for i in both:
            describe(bank, i, old, new, a[i], b[i])
        added = [i for i in fresh if i not in both and b[i]]
        if added:
            print(f"  only in {new.key}: {added}")
            if bank in TEXTURES:
                for i in added:
                    print(f"    {i}: {texture(b[i])}")


def main(args):
    if args and (len(args) != 2 or any(k not in VERSIONS for k in args)):
        sys.exit(__doc__)
    roms = {k: Rom(k) for k in (args or VERSIONS)}
    print("asset block SHA-1")
    for rom in roms.values():
        print(f"  {rom.key:8} {len(rom.block):#x} {hashlib.sha1(rom.block).hexdigest()}")
    print("bank SHA-1 prefixes (banks that are equal everywhere are left out)")
    for bank, parts in enumerate(zip(*(r.banks for r in roms.values()))):
        if len(set(parts)) > 1:
            print(f"  {bank:2} " + " ".join(f"{len(p):#9x}:{hashlib.sha1(p).hexdigest()[:8]}" for p in parts))
    for old, new in [args] if args else [("us_v77", "pal_v77"), ("us_v80", "pal_v80"),
                                         ("us_v77", "jpn_v79"), ("jpn_v79", "us_v80")]:
        compare(roms[old], roms[new])


if __name__ == "__main__":
    main(sys.argv[1:])
