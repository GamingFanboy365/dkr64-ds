#!/usr/bin/env python3
"""Tests of tools/port/convert_assets.py. Needs baseroms/pal_v80.z64 or us_v80.z64, gcc -m32 and readelf.

usage: python3 tests/port/test_convert_assets.py

1. Layouts: the struct layouts come from the compiler's debug information for the game's headers, not from the
   tables in the converter. Every bank is converted a second time with them and must be identical.
2. Values: dump_assets.c reads the image through the game's structs, with the loaders' in-place unpacking. Its
   output must equal what tools/assets.py and tools/models.py decode from the ROM.
3. Ranges: plausible values, offsets and ids in range, alignment.
"""
import math
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from array import array
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tools/port")]

import assets as A  # noqa: E402
import convert_assets as C  # noqa: E402
import models as M  # noqa: E402

GAME = ROOT / "game"
PORT_GZIP = ROOT / "port/common/asm_replacements/gzip_asm.c"
FLAGS = """-m32 -malign-double -funsigned-char -std=gnu11 -w -g -O1 -fno-strict-aliasing -DNON_MATCHING=1 -DAVOID_UB=1
-DDKR_PORT -D_FINALROM -DNDEBUG -DTARGET_N64 -DF3DDKR_GBI -DVERSION_pal_v80 -DCIC_ID=6103 -DBUILD_VERSION=VERSION_G
-D_MIPS_SZLONG=32 -D_LANGUAGE_C""".split() + [
    f"-I{GAME / d}" for d in ("include", "include/PR", "include/PRinternal", "include/libc", "src", ".")]
ROMS = [v for v in C.SUPPORTED if (ROOT / f"baseroms/{v}.z64").exists()]
u32 = lambda data, offset: struct.unpack_from(">I", data, offset)[0]
s16 = lambda data, offset: struct.unpack_from(">h", data, offset)[0]
s8 = lambda data, offset: struct.unpack_from("b", data, offset)[0]


# ---------------------------------------------------------------- struct layouts from debug information

class Debug:
    """The types in the DWARF information of an executable."""

    def __init__(self, path):
        text = subprocess.run(["readelf", "--debug-dump=info", path], capture_output=True, text=True, check=True).stdout
        self.dies, self.names, self.enums, stack = {}, {}, {}, []
        for line in text.splitlines():
            if m := re.match(r" <(\w+)><(\w+)>: Abbrev Number: \d+ \(DW_TAG_(\w+)\)", line):
                die = {"tag": m[3], "children": []}
                depth = int(m[1], 16)
                self.dies[int(m[2], 16)] = die
                del stack[depth:]
                if stack:
                    stack[-1]["children"].append(die)
                stack.append(die)
            elif m := re.match(r"\s+<\w+>\s+DW_AT_(\w+)\s*:\s*(.*)", line):
                value = m[2].strip()
                if m[1] == "name":
                    value = value.split("): ")[-1]
                elif value.startswith("<0x"):
                    value = int(value[1:-1], 16)
                elif re.match(r"-?\w+", value):
                    try:
                        value = int(value.split()[0], 0)
                    except ValueError:
                        pass
                stack[-1][m[1]] = value
        for die in self.dies.values():
            if die["tag"] == "typedef" and "type" in die:
                self.names.setdefault(die["name"], die["type"])
            elif die["tag"] == "enumerator":
                self.enums[die["name"]] = die["const_value"]

    def leaves(self, ref, base=0):
        """(offset, size, big-endian) of every scalar."""
        die = self.dies[ref]
        tag = die["tag"]
        if tag in ("typedef", "const_type", "volatile_type"):
            yield from self.leaves(die["type"], base)
        elif tag in ("structure_type", "union_type"):
            for member in die["children"]:
                if member["tag"] == "member":
                    if "data_bit_offset" in member:      # a bitfield: the unit it is in
                        size = self.size(member["type"])
                        yield base + member["data_bit_offset"] // (8 * size) * size, size, False
                    else:
                        yield from self.leaves(member["type"], base + member.get("data_member_location", 0))
        elif tag == "array_type":
            count = 1
            for sub in die["children"]:
                count *= sub.get("upper_bound", -1) + 1
            size = self.size(die["type"])
            for i in range(count):
                yield from self.leaves(die["type"], base + i * size)
        else:
            yield base, die.get("byte_size", 4), die.get("endianity") == 1 or "big" in str(die.get("endianity"))

    def size(self, ref):
        die = self.dies[ref]
        if die["tag"] == "array_type":
            count = 1
            for sub in die["children"]:
                count *= sub.get("upper_bound", -1) + 1
            return count * self.size(die["type"])
        if "byte_size" in die:
            return die["byte_size"]
        return self.size(die["type"]) if die["tag"] in ("typedef", "const_type", "volatile_type") else 4

    def layout(self, name, as_bytes=()):
        """(size, [(offset, width)]) of the fields to convert. Where a union offers several widths the smallest
        counts: the ROM data is in the order of its smallest parts. as_bytes: offsets of words that are read as bytes."""
        ref = self.names[name]
        size = self.size(ref)
        width = [99] * size
        for offset, w, big in self.leaves(ref):
            for i in range(offset, offset + w):
                width[i] = min(width[i], 1 if big or offset in as_bytes else w)
        fields, i = [], 0
        while i < size:
            w = width[i] if width[i] != 99 else 1
            if w > 1:
                assert i % w == 0 and width[i:i + w] == [w] * w, (name, i)
                fields.append((i, w))
            i += w
        return size, fields


SCALARS = {"u8": (1, []), "u16": (2, [(0, 2)]), "u32": (4, [(0, 4)])}
# Words of the ROM data that no C declaration shows to be bytes.
BYTE_WORDS = {"LevelHeader": (0x20, 0x70), "FontData": (0,)}


class Expected:
    """The second, independent converter: a copy of the ROM data in which structs are swapped."""

    def __init__(self, debug, data):
        self.debug, self.src, self.out = debug, data, bytearray(data)

    def put(self, name, start, count=1, limit=None):
        size, fields = SCALARS.get(name) or self.debug.layout(name, BYTE_WORDS.get(name, ()))
        for item in range(start, start + size * count, size):
            for offset, w in fields:
                if limit is None or offset + w <= limit:
                    a = item + offset
                    self.out[a:a + w] = self.src[a:a + w][::-1]
        return self


def compile_dump(folder):
    source = (GAME / "src/objects.c").read_text()
    body = re.search(r"^void decrypt_magic_codes\(.*?^}\n", source, re.M | re.S)[0]
    (folder / "decrypt_magic_codes.inc").write_text(body)
    out = folder / "dump_assets"
    build = ["gcc", *FLAGS, f"-I{folder}", str(ROOT / "tests/port/dump_assets.c"), str(GAME / "src/gzip.c"), "-lm"]
    subprocess.run([*build, "-o", str(out)], check=True)
    if PORT_GZIP.exists():      # the same with the decoder of the port
        subprocess.run([*build, "-O2", "-DPORT_INFLATE", f"-I{ROOT / 'port/include'}", str(PORT_GZIP),
                        "-o", f"{out}_port"], check=True)
    return out


def bits(value):
    return struct.unpack("<i", struct.pack("<f", value))[0]


def signed(value):
    return value - (1 << 32) if value >= 1 << 31 else value


def padded(data):
    data = bytes(data)
    return array("i", data + bytes(-len(data) % 4))


@unittest.skipUnless(ROMS, "no v80 ROM in baseroms/")
class ConvertAssets(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        folder = Path(cls.temp.name)
        cls.rom = A.Assets(ROMS[0])
        cls.banks, cls.stats = C.convert(C.load(ROOT / f"baseroms/{ROMS[0]}.z64"))
        cls.image = C.build(cls.banks)
        cls.path = folder / "assets.bin"
        cls.path.write_bytes(cls.image)
        cls.program = compile_dump(folder)
        cls.debug = Debug(cls.program)
        cls.number = {name: i for i, (name, _) in A.BANKS.items()}

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    # ------------------------------------------------------------ helpers

    def table(self, name):
        data = self.banks[self.number[name + "_table"]]
        words = struct.unpack(f"<{len(data) // 4}I", data)
        return list(words[:words.index(A.END)])

    def converted(self, name, unit=1):
        """Entries of a converted bank, found through the converted table and unpacked where the ROM is packed."""
        data, table = self.banks[self.number[name]], [(x & 0xFFFFFF) * unit for x in self.table(name)]
        parts = [data[a:b] for a, b in zip(table, table[1:])]
        return [A.inflate(p) if p else p for p in parts] if name in A.COMPRESSED else parts

    def expect(self, data):
        return Expected(self.debug, data)

    def same(self, name, number, expected, got):
        expected = bytes(expected.out if isinstance(expected, Expected) else expected)
        if expected != got:
            where = next((i for i, (a, b) in enumerate(zip(expected, got)) if a != b), min(len(expected), len(got)))
            self.fail(f"{name} {number}: differs at {where:#x} (sizes {len(expected):#x}, {len(got):#x})")

    def all_same(self, name, convert, unit=1):
        old, new = self.rom.entries(name), self.converted(name, unit)
        self.assertEqual(len(old), len(new))
        for i, (a, b) in enumerate(zip(old, new)):
            self.same(name, i, convert(a, i), b)

    def dump(self, section):
        run = subprocess.run([self.program, self.path, section], capture_output=True)
        self.assertEqual(run.returncode, 0, run.stderr.decode())
        hufts, limit, gap = map(int, run.stderr.split())
        self.assertLessEqual(hufts, limit, f"{section}: gzip_init's Huffman table is too small")
        self.assertGreaterEqual(gap, 0, f"{section}: output overtakes input")
        port = Path(f"{self.program}_port")
        if port.exists():
            other = subprocess.run([port, self.path, section], capture_output=True)
            self.assertTrue(other.stdout == run.stdout, f"{section}: the port's gzip_asm.c gives other data")
        return array("i", run.stdout)

    def compare(self, section, expected):
        got = self.dump(section)
        if got != expected:
            where = next((i for i, (a, b) in enumerate(zip(expected, got)) if a != b), min(len(expected), len(got)))
            self.fail(f"{section}: value {where} of {len(expected)}/{len(got)}: "
                      f"expected {expected[where:where + 6].tolist()}, got {got[where:where + 6].tolist()}")

    # ------------------------------------------------------------ container

    def test_versions_agree(self):
        for version in ROMS[1:]:
            self.assertEqual(C.build(C.convert(C.load(ROOT / f"baseroms/{version}.z64"))[0]), self.image)

    def test_lookup_table(self):
        count, *offsets = struct.unpack_from("<52I", self.image)
        self.assertEqual((count, offsets[0]), (50, 0))
        self.assertEqual(offsets[-1] + 0xD0, len(self.image))
        self.assertTrue(all(a <= b and not a % 16 for a, b in zip(offsets, offsets[1:])))
        lut = subprocess.run([sys.executable, ROOT / "tools/port/lut_size.py", self.path], capture_output=True, text=True)
        self.assertEqual(lut.stdout.strip(), str(0xD0))

    def test_tables(self):
        for i, (name, table) in A.BANKS.items():
            if table is None or name in ("audio", "japanese_fonts"):
                continue
            old = A.read_table(self.rom.banks[table])
            data = self.banks[table]
            words = struct.unpack(f"<{len(data) // 4}I", data)
            if name == "ghosts":
                continue
            new = self.table(name)
            self.assertEqual(len(new), len(old), name)
            if name in A.COMPRESSED or name.startswith("textures"):
                self.assertEqual(new[0], 0)
                self.assertTrue(all(a <= b and not b % 4 for a, b in zip(new, new[1:])), name)
                self.assertLessEqual(new[-1], len(self.banks[i]))
            else:
                self.assertEqual(new, old, name)
            self.assertEqual(words[len(new)], A.END)
        for name in ("game_text", "level_names"):
            self.assertEqual(self.banks[self.number[name]], self.rom[name])

    # ------------------------------------------------------------ 1. layouts

    def test_flat_banks(self):
        for name, kind in (("hud_element_ids", "u16"), ("menu_element_ids", "u16"), ("animation_ids", "u16"),
                           ("object_translation", "u16"), ("particle_sprite_ids", "u16"), ("weather_ids", "u32")):
            data = self.rom[name]
            self.same(name, "", self.expect(data).put(kind, 0, len(data) // SCALARS[kind][0]), self.banks[self.number[name]])
        for name, kind in (("ai_behaviour", "AIBehaviourTable"), ("particles", "ParticleDescriptor"),
                           ("particle_behaviours", "ParticleBehaviour"), ("level_headers", "LevelHeader")):
            self.all_same(name, lambda data, _: self.expect(data).put(kind, 0))
        self.all_same("sprites", lambda data, _: self.expect(data).put("SpriteAsset", 0, limit=12))

    def test_fonts(self):
        data = self.rom["fonts"]
        fonts = self.expect(data).put("u32", 0).put("FontData", 4, u32(data, 0))
        # texturePointers are filled in at run time, so the converter leaves them alone; they are 0 in the ROM
        self.same("fonts", "", fonts, self.banks[self.number["fonts"]])
        table, data = self.rom["japanese_fonts_table"], self.rom["japanese_fonts"]
        self.same("japanese_fonts_table", "", self.expect(table).put("u32", 8, 2).put("u32", 0x18, 2).put("u32", 0x28, 2)
                  .put("u32", 0x38, 2), self.banks[self.number["japanese_fonts_table"]])
        glyphs = self.expect(data)
        for font in range(4):
            start, stride = u32(table, font * 16 + 8), u32(table, font * 16 + 12)
            for glyph in range(256):
                glyphs.put("u32", start + glyph * stride, 2)
        self.same("japanese_fonts", "", glyphs, self.banks[self.number["japanese_fonts"]])

    def test_menu_text(self):
        count = u32(self.rom["menu_text_table"], 0)
        starts = self.rom.offsets("menu_text")
        expected = self.expect(self.rom["menu_text"])
        for start in starts[:-1]:
            expected.put("u32", start, count)
        self.same("menu_text", "", expected, self.banks[self.number["menu_text"]])

    def test_ghosts(self):
        table = self.rom["ghosts_table"]
        self.same("ghosts_table", "", self.expect(table).put("TTGhostTable", 0, len(table) // 8),
                  self.banks[self.number["ghosts_table"]])
        expected = self.expect(self.rom["ghosts"])
        for a, b in zip(self.rom.offsets("ghosts"), self.rom.offsets("ghosts")[1:]):
            expected.put("GhostHeader", a).put("GhostNode", a + 8, (b - a - 8) // 12)
            self.assertEqual((b - a - 8) // 12 * 12 // 12 >= s16(expected.src, a + 6), True)
            # the fourth byte of the header is unused, and checksum and time overlay bytes that the ROM data uses
            for field in (4, 6):
                expected.out[a + field:a + field + 2] = expected.src[a + field:a + field + 2][::-1]
        got = self.banks[self.number["ghosts"]]
        for a, b in zip(self.rom.offsets("ghosts"), self.rom.offsets("ghosts")[1:]):
            nodes = 8 + s16(expected.src, a + 6) * 12
            self.same("ghosts", a, expected.out[a:a + nodes], got[a:a + nodes])

    def test_misc(self):
        types = {**{n: "u32" for n in (4, 8, 9, 10, 11, 17, 18, 22, *range(32, 46), *range(51, 57))},
                 19: "u16", 23: "u16", 24: "u16", 20: "Object_Boost", 21: "RacerShieldGfx"}

        def convert(data, n):
            e = self.expect(data)
            if n in types:
                size = SCALARS[types[n]][0] if types[n] in SCALARS else self.debug.layout(types[n])[0]
                self.assertEqual(len(data) % size, 0)
                e.put(types[n], 0, len(data) // size)
            elif 57 <= n <= 63:
                # read as LevelHeader_70, MiscAssetObjectHeader24 and ColorLoopEntry; all three must agree
                e.put("LevelHeader_70", 0).put("LevelHeader_70_18", 0x18, u32(data, 0))
                other = self.expect(data).put("u32", 0).put("SubMiscAssetObjectHeader24", 0x14, u32(data, 0))
                self.assertEqual(e.out[0x14:], other.out[0x14:])
                self.assertEqual(e.out[:4], other.out[:4])
                loop = self.expect(data).put("ColorLoopEntry", 0, len(data) // 8)
                self.assertEqual([loop.out[i:i + 4] for i in range(0x14, len(data), 8)],
                                 [e.out[i:i + 4] for i in range(0x14, len(data), 8)])
            elif n == 64:
                e.put("PulsatingLightData", 0).put("PulsatingLightDataFrame", 0x10, struct.unpack_from(">H", data)[0] - 1)
            elif n == 65:
                return self.converted("misc", 4)[65]        # see test_cheats
            return e
        self.all_same("misc", convert, 4)

    def test_object_headers(self):
        def convert(h, _):
            e = self.expect(h).put("ObjectHeader", 0)
            e.put("u32", u32(h, 0x10), max(0, s8(h, 0x55))).put("u32", u32(h, 0x14), max(0, s8(h, 0x56)))
            e.put("ObjHeaderParticleEntry", u32(h, 0x1C), max(0, s8(h, 0x57)))
            return e.put("ObjectHeader24", u32(h, 0x24), max(0, s8(h, 0x5A)))
        self.all_same("object_headers", convert)

    def test_object_maps(self):
        """The struct of an entry is the type that run_object_init_func casts it to for its behaviour."""
        source = (GAME / "src/objects.c").read_text()
        body = source[source.index("void run_object_init_func("):]
        types, cases = {}, []
        for m in re.finditer(r"case (BHV_\w+):|\((LevelObjectEntry_\w+) \*\) entry|^}", body, re.M):
            if m[1]:
                cases.append(self.debug.enums[m[1]])
            elif m[2]:
                types.update(dict.fromkeys(cases, m[2]))
                cases = []
            else:
                break
        self.assertGreater(len(types), 80)
        types[self.debug.enums["BHV_WAVE_POWER"]] = "LevelObjectEntry_WavePower"    # read by waves.c, no init function
        translation = struct.unpack(">512h", self.rom["object_translation"])
        behaviours = [h[0x54] for h in self.rom.entries("object_headers")]
        untyped = {}

        def convert(data, _):
            e = self.expect(data)
            if data:
                e.put("u32", 0)
                pos, end = 0x10, 0x10 + u32(data, 0)
                while pos < end:
                    b = behaviours[translation[data[pos] | (data[pos + 1] & 0x80) << 1]]
                    length = data[pos + 1] & 0x3F
                    if b not in types and length > 8:
                        untyped.setdefault(b, set()).add(length)
                    e.put(types.get(b, "LevelObjectEntryCommon"), pos, limit=length)
                    pos += length
                self.assertEqual(pos, end)
            return e
        self.all_same("object_maps", convert)
        print("behaviours in object maps without init function, bytes kept as they are:",
              {f"{b:#x}": sorted(s) for b, s in sorted(untyped.items())}, file=sys.stderr)

    def mesh(self, e, d, vertices, triangles, batches, counts):
        e.put("Vertex", vertices, counts[0]).put("Triangle", triangles, counts[1])
        e.put("TriangleBatchInfo", batches, counts[2] + 1)

    def test_level_models(self):
        def convert(d, _):
            e = self.expect(d).put("LevelModel", 0)
            n = s16(d, 0x1A)
            e.put("TextureInfo", u32(d, 0), s16(d, 0x18)).put("LevelModelSegment", u32(d, 4), n)
            e.put("LevelModelSegmentBoundingBox", u32(d, 8), n).put("BspTreeNode", u32(d, 0x14), n - 1)
            for o in range(u32(d, 4), u32(d, 4) + n * 0x44, 0x44):
                self.mesh(e, d, u32(d, o), u32(d, o + 4), u32(d, o + 0xC), [s16(d, o + x) for x in (0x1C, 0x1E, 0x20)])
                e.put("CollisionFacetPlanes", u32(d, o + 0x14), s16(d, o + 0x1E))
            return e
        self.all_same("level_models", convert)

    def test_object_models(self):
        def convert(d, _):
            e = self.expect(d).put("ObjectModel", 0, limit=0x58)
            e.put("TextureInfo", u32(d, 0), s16(d, 0x22))
            self.mesh(e, d, u32(d, 4), u32(d, 8), u32(d, 0x38), [s16(d, x) for x in (0x24, 0x26, 0x28)])
            e.put("u16", u32(d, 0x14), s16(d, 0x18)).put("u16", u32(d, 0x1C), s16(d, 0x20))
            return e.put("u16", u32(d, 0x4C), s16(d, 0x24) if s16(d, 0x4A) else 0)
        self.all_same("object_models", convert)

    # ------------------------------------------------------------ 2. values

    def expect_textures(self, name):
        out, entries = array("i"), self.rom.entries(name)
        out.append(len(entries))
        for entry in entries:
            data = A.inflate(entry, 0x20) if entry[0x1D] else entry
            frames, pos = A.texture_frames(entry), 0
            out.extend((len(frames), len(data)))
            for i, (info, _) in enumerate(frames):
                size = s16(data, pos + 0x16)
                step = size if i + 1 < len(frames) else len(data) - pos
                out.extend((info["width"], info["height"], A.TEXTURE_FORMATS.index(info["format"]), info["render_mode"],
                            s8(data, pos + 3), s8(data, pos + 4), info["flags"], info["frame_delay"],
                            data[pos + 0x12], size))
                out.extend(padded(data[pos + 0x20:pos + step]))
                pos += step
        return out

    def test_texture_values(self):
        for name in ("textures_3d", "textures_2d"):
            self.compare(name, self.expect_textures(name))

    def test_level_header_values(self):
        entries = self.rom.entries("level_headers")
        out = array("i", [len(entries)])
        for h in map(A.level_header, entries):
            out.extend((h["world"], h["race_type"], h["laps"], h["default_vehicle"], h["vehicles"], h["model"],
                        *h["object_maps"], h["sky_object"], h["music"], h["music_channels"], *h["fog"], h["weather"],
                        h["fov"], h["boss_race"]))
        self.compare("level_headers", out)

    def test_object_header_values(self):
        entries = self.rom.entries("object_headers")
        out = array("i", [len(entries)])
        for data in entries:
            h = A.object_header(data)
            self.assertAlmostEqual(h["scale"], A.unpack("f", data, 0xC)[0], places=4)
            out.extend((s8(data, 0x54), h["model_type"], signed(u32(data, 0xC)), h["draw_distance"], len(h["models"]),
                        *h["models"]))
        self.compare("object_headers", out)

    def test_object_map_values(self):
        entries = self.rom.entries("object_maps")
        out = array("i", [len(entries)])
        for data in entries:
            if not data:
                out.append(-1)
                continue
            out.append(u32(data, 0))
            for number, x, y, z, rest in A.object_map(data):
                out.extend((number, len(rest) + 8, x, y, z))
        self.compare("object_maps", out)

    def expect_mesh(self, out, mesh):
        out.append(len(mesh.vertices))
        for v in mesh.vertices:
            out.extend(v)
        out.append(len(mesh.triangles))
        for t in mesh.triangles:
            out.extend(t)
        out.append(len(mesh.batches))
        for b in mesh.batches:
            out.extend((b.texture, b.head, b.vertex, b.vertex_end, b.triangle, b.triangle_end, b.group, b.frame,
                        signed(b.flags)))

    def test_level_model_values(self):
        entries = self.rom.entries("level_models")
        out = array("i", [len(entries)])
        for data in entries:
            m = M.LevelModel(data)
            out.append(len(m.textures))
            for number, surface in m.textures:
                out.extend((number, (surface ^ 0x80) - 0x80))
            scale = A.unpack("2f", data, 0x28)
            self.assertEqual([round(x, 4) for x in scale], m.minimap["scale"])
            out.extend((m.minimap["sprite"], m.minimap["rotation"], *map(bits, scale), *m.minimap["offset"],
                        *m.minimap["offset_adventure_2"], signed(int(m.minimap["colour"], 16)), *m.bounds, len(m.segments)))
            for box, opaque, mesh in zip(m.boxes, m.opaque, m.segments):
                out.extend((*box, opaque))
                self.expect_mesh(out, mesh)
        self.compare("level_models", out)

    def test_object_model_values(self):
        entries = self.rom.entries("object_models")
        out = array("i", [len(entries)])
        for data in entries:
            m = M.ObjectModel(data)
            out.append(len(m.textures))
            for number, surface in m.textures:
                out.extend((number, (surface ^ 0x80) - 0x80))
            self.expect_mesh(out, m.mesh)
            out.append(bits(m.radius))
            out.extend((len(m.attach_points), *m.attach_points, len(m.spheres) * 2))
            for sphere in m.spheres:
                out.extend(sphere)
            out.append(m.animated_count)
            if m.animated_count:
                out.extend(m.animated)
        self.compare("object_models", out)

    def test_animation_values(self):
        entries, out = self.rom.entries("animations"), array("i")
        first = struct.unpack(f">{len(self.rom['animation_ids']) // 2}h", self.rom["animation_ids"])
        for model, a, b in zip(self.rom.entries("object_models"), first, first[1:]):
            for n in range(a, b):
                frames, heads = M.animation(entries[n], s16(model, 0x4A))
                out.append(len(frames))
                for frame, head in zip(frames, heads):
                    out.extend(head)
                    out.extend(frame)
        self.compare("animations", out)

    def test_particle_bitfields(self):
        out = array("i")
        for d in self.rom.entries("particles"):
            field, = struct.unpack_from(">H", d, 0xA)
            out.extend((d[0], struct.unpack_from(">H", d, 2)[0], s16(d, 0xA), field >> 10, field >> 4 & 63, field >> 10,
                        signed(u32(d, 0x14)), d[0x14]))
        self.compare("particles", out)

    def test_cheats(self):
        data = self.dump("cheats").tobytes()
        count, = struct.unpack_from("<i", data)
        strings, pos = [], 4
        for _ in range(count * 3):
            size, = struct.unpack_from("<i", data, pos)
            strings.append(A.text(data[pos + 4:pos + 4 + size]))
            pos += 4 + size + -size % 4
        self.assertEqual([tuple(strings[i:i + 3]) for i in range(0, len(strings), 3)], A.cheat_codes(self.rom))

    # ------------------------------------------------------------ 3. ranges

    def finite(self, value, limit, what):
        self.assertTrue(math.isfinite(value) and abs(value) < limit and (value == 0 or abs(value) > 1e-7), (what, value))

    def test_ranges(self):
        le = lambda fmt, data, offset=0: struct.unpack_from("<" + fmt, data, offset)
        headers, models = self.converted("object_headers"), self.converted("object_models")
        levels, textures = self.converted("level_models"), len(self.converted("textures_3d"))
        textures_2d, sprites = len(self.converted("textures_2d")), len(self.converted("sprites"))
        maps, misc = self.converted("object_maps"), self.converted("misc", 4)

        for i, h in enumerate(self.converted("level_headers")):
            model, map2, sky = le("3h", h, 0x34)
            self.assertIn(model, range(len(levels)), i)
            self.assertIn(map2, range(-1, len(maps)), i)
            self.assertIn(sky, range(-1, 512), i)
            self.finite(le("f", h, 8)[0], 1e5, "course height")
            for n in (*le("7i", h, 0x74), *le("i", h, 0xAC)):
                self.assertIn(n, range(-1, len(misc)), i)
            self.assertLessEqual(h[0x9C], 90)
            low_x, high_x, _, _, low_z, high_z = le("6h", levels[model], 0x3C)
            for m in {map2, le("h", h, 0xBA)[0]}:
                objects = A.object_map(self.rom.entries("object_maps")[m]) if m >= 0 else []
                spots, pos = [], 0x10
                for _ in objects:
                    spots.append(le("3h", maps[m], pos + 2))
                    pos += maps[m][pos + 1] & 0x3F
                inside = sum(low_x - 2000 <= x <= high_x + 2000 and low_z - 2000 <= z <= high_z + 2000 for x, _, z in spots)
                self.assertGreaterEqual(inside, 0.8 * len(spots), f"level {i}: objects far outside of the track")
        for i, h in enumerate(headers):
            for offset in (4, 8, 0xC, 0x28, 0x2C):
                self.finite(le("f", h, offset)[0], 1e6, f"object header {i}")
            limit = {0: len(models), 1: sprites, 2: sprites, 4: textures_2d}.get(h[0x53], 1 << 15)
            for n in le(f"{h[0x55]}i", h, le("I", h, 0x10)[0]):
                self.assertIn(n, range(-1, limit), f"object header {i}")
            for pointer in (0x10, 0x14, 0x1C, 0x24):
                self.assertEqual(le("I", h, pointer)[0] % 4, 0)
        translation = le("512h", self.banks[self.number["object_translation"]])
        self.assertTrue(all(-1 <= t < len(headers) or t == 512 for t in translation))
        for n in C.MISC:
            if C.MISC[n] == "I":
                for (value,) in struct.iter_unpack("<f", misc[n]):
                    self.finite(value, 1e5, f"misc {n}")

        def check_mesh(d, vertices, triangles, batches, counts, ntex, bounds=None):
            self.assertEqual((vertices % 2, triangles % 4, batches % 4), (0, 0, 0))
            for x, y, z in ((v[0], v[1], v[2]) for v in struct.iter_unpack("<3h4B", d[vertices:vertices + counts[0] * 10])):
                if bounds:
                    self.assertTrue(bounds[0] <= x <= bounds[1] and bounds[2] <= y <= bounds[3] and bounds[4] <= z <= bounds[5])
            last = (0, 0)
            for b in range(counts[2] + 1):
                tex, _, v, t, *_ = le("Bb2hBBI", d, batches + b * 12)
                self.assertTrue(last[0] <= v <= counts[0] and last[1] <= t <= counts[1])
                self.assertTrue(tex == 0xFF or tex < ntex or b == counts[2])
                last = v, t

        for d in levels:
            ntex, n = le("2h", d, 0x18)
            for t in range(ntex):
                self.assertLess(le("I", d, le("I", d)[0] + t * 8)[0], textures)
            self.assertEqual(le("I", d, 0x48)[0], len(d))
            for o in range(le("I", d, 4)[0], le("I", d, 4)[0] + n * 0x44, 0x44):
                v, t, _, b, _, facets = le("6I", d, o)
                counts = le("3h", d, o + 0x1C)
                check_mesh(d, v, t, b, counts, ntex, le("6h", d, 0x3C))
                self.assertTrue(all(x < 8 * counts[1] for x in le(f"{counts[1]}H", d, facets)))
            nodes, reached = le("I", d, 0x14)[0], [0]
            while reached and n > 1:
                left, right, axis, _, _ = le("2h2Bh", d, nodes + 8 * reached.pop())
                self.assertTrue(axis < 3 and max(left, right) < n - 1)
                reached += [x for x in (left, right) if x != -1]
        animations, first = self.converted("animations"), le("391h", self.banks[self.number["animation_ids"]])
        for i, d in enumerate(models):
            ntex, *counts = le("4h", d, 0x22)
            for t in range(ntex):
                self.assertLess(le("I", d, le("I", d)[0] + t * 8)[0], textures)
            v, t = le("2I", d, 4)
            check_mesh(d, v, t, le("I", d, 0x38)[0], counts, ntex)
            self.finite(le("f", d, 0x3C)[0], 1e5, "radius")
            slots, = le("h", d, 0x4A)
            if slots:
                self.assertTrue(all(-1 <= s < slots for s in le(f"{counts[0]}h", d, le("I", d, 0x4C)[0])))
            for n in range(first[i], first[i + 1]):
                self.assertIn(le("I", animations[n])[0], range(1, 1000))
        for i, d in enumerate(self.converted("particle_behaviours")):
            for offset in (4, 8, 0xC, 0x10, 0x30, 0x34, 0x38, 0x3C, 0x50, 0x54, 0x58):
                if offset == 0x3C and i < 2:
                    continue        # these two hold 2.7e-29 in the ROM, as good as 0
                self.finite(le("f", d, offset)[0], 1e5, f"particle behaviour {i}")
            self.assertIn(le("i", d, 0x9C)[0], range(-1, len(misc)))
        for i, d in enumerate(self.converted("particles")):
            self.finite(le("f", d, 0x10)[0], 1e4, f"particle {i}")
        for d in self.converted("ai_behaviour"):
            self.finite(le("f", d)[0], 1e5, "ai")
            self.finite(le("f", d, 4)[0], 1e5, "ai")

    def test_margins(self):
        for name, s in self.stats.items():
            self.assertGreaterEqual(min(s["margins"]), 0, name)


if __name__ == "__main__":
    unittest.main()
