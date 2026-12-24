#!/usr/bin/env python3
"""Writes levels, a character model and 2D textures of the pal_v80 ROM for gfx_test.c, in the layout of a little-endian
machine, to build/port/test/ (never commit them). usage: gfx_extract.py [level number...]"""
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import assets as A
import models as M

OUT = ROOT / "build/port/test"


def texture(entry):
    """All frames, multi-byte header fields in native order, pixels untouched."""
    data = bytearray(A.inflate(entry, 0x20) if entry[0x1D] else entry)
    pos = 0
    for _ in range(entry[0x12]):
        fields = struct.unpack_from(">3h", data, pos + 6)
        struct.pack_into("<3h", data, pos + 6, *fields)
        size, = struct.unpack_from(">H", data, pos + 0x16)
        count, delay = data[pos + 0x12], data[pos + 0x14]
        struct.pack_into("<3H", data, pos + 0x12, count, delay << 8, size)
        pos += size
    data += bytes(-len(data) % 16)
    return struct.pack("<I", len(data)) + data


def mesh(m, opaque):
    out = struct.pack("<4I", len(m.vertices), len(m.triangles), len(m.batches), opaque)
    out += b"".join(struct.pack("<3h4B", *v) for v in m.vertices)
    out += b"".join(struct.pack("<4B6h", *t) for t in m.triangles)
    for b in m.batches:
        out += struct.pack("<4hIi", b.texture, b.vertex, b.vertex_end - b.vertex, b.triangle, b.flags,
                           b.triangle_end - b.triangle)
    return out


def model(name, refs, meshes, bank, extra=b"\0" * 16):
    out = struct.pack("<2I", len(refs), len(meshes)) + extra
    out += b"".join(texture(bank[n]) for n, _ in refs)
    out += b"".join(mesh(m, n) for m, n in meshes)
    (OUT / name).write_bytes(out)


def A_fonts(a):
    """Texture numbers of each font. A font is 0x400 bytes: name, sizes, then 32 texture numbers at 0x30."""
    data = a["fonts"]
    count, = struct.unpack_from(">I", data)
    for i in range(count):
        ids = struct.unpack_from(">32h", data, 4 + i * 0x400 + 0x40)
        yield [n for n in ids if n >= 0]


def main():
    a = A.Assets("pal_v80")
    OUT.mkdir(parents=True, exist_ok=True)
    bank, bank2d = a.entries("textures_3d"), a.entries("textures_2d")
    headers = [A.level_header(e) for e in a.entries("level_headers")]
    objects = [A.object_header(e) for e in a.entries("object_headers")]
    translation = A.unpack("512h", a["object_translation"])
    for number in map(int, sys.argv[1:] or ["5", "9", "6"]):
        h = headers[number]
        level = M.LevelModel(a.entries("level_models")[h["model"]])
        start = [0, 0, 0]
        for n in h["object_maps"]:
            for ident, x, y, z, rest in A.object_map(a.entries("object_maps")[n]):
                if objects[translation[ident]]["name"].lower().startswith("setuppoint") and start == [0, 0, 0]:
                    start = [x, y, z]
        fog = h["fog"]
        model(f"level{number}.bin", level.textures, list(zip(level.segments, level.opaque)), bank,
              struct.pack("<3h5h", *start, *fog))
        if h["sky_object"] >= 0:
            sky = M.ObjectModel(a.entries("object_models")[objects[h["sky_object"]]["models"][0]])
            model(f"sky{number}.bin", sky.textures, [(sky.mesh, len(sky.mesh.batches))], bank)
        print(number, "start", start, "fog", fog, "segments", len(level.segments), "textures", len(level.textures))
    for n, o in enumerate(objects):
        if o["name"].lower().startswith("diddycar") or n == 1:
            print("object", n, o)
    kart = M.ObjectModel(a.entries("object_models")[objects[1]["models"][0]])
    model("kart.bin", kart.textures, [(kart.mesh, len(kart.mesh.batches))], bank)
    pick = {}
    for n, e in enumerate(bank2d):          # one picture of each format and a wide one
        pick.setdefault((e[2] & 15), n)
        if e[0] > 100 and e[1] > 20:
            pick.setdefault("wide", n)
    fonts = [n for n, e in enumerate(bank2d) if e[2] & 15 == 5 and e[0] >= 60 and e[1] >= 12][:1]
    chosen = list(pick.values()) + fonts
    print("2D textures", pick, fonts)
    model("pictures.bin", [(n, 0) for n in chosen], [], bank2d)
    # Textures with more than a few texels, enough to overflow the texture memory. Pulsing ones hold two pictures.
    big = [n for n, e in enumerate(bank) if e[0] * e[1] >= 1024 and e[0] and e[1]][:250]
    model("many.bin", [(n, 0) for n in big], [], bank)
    pulse = next(l.textures[b.texture][0] for l in map(M.LevelModel, a.entries("level_models"))
                 for s in l.segments for b in s.batches if b.flags & M.PULSING)
    water = next(n for n, e in enumerate(bank) if e[2] & 15 == 1 and e[0] == 32 and e[1] == 32)
    font = next(e for e in A_fonts(a))
    model("special.bin", [(pulse, 0), (water, 0)], [], bank)
    model("font.bin", [(n, 0) for n in font], [], bank2d)


if __name__ == "__main__":
    main()
