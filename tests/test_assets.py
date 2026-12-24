"""Run with: .venv/bin/python -m unittest discover tests"""
import struct
import sys
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import assets
from versions import VERSIONS


class Synthetic(unittest.TestCase):
    def test_rare_zip_round_trip(self):
        for data in (b"", b"a", bytes(range(256)) * 300, b"\0" * 70000):
            packed = assets.deflate(data)
            self.assertEqual(packed[:5], struct.pack("<IB", len(data), 9))
            self.assertEqual(assets.inflate(b"junk" + packed + b"\0" * 9, 4), data)

    def test_rare_zip_size_mismatch(self):
        with self.assertRaises(ValueError):
            assets.inflate(struct.pack("<IB", 5, 9) + assets.deflate(b"abc")[5:])

    def test_banks_and_tables(self):
        lut = struct.pack(">4I", 2, 0, 3, 5)
        self.assertEqual(assets.split_banks(b"XX" + lut + b"abcde", 2), [b"abc", b"de"])
        self.assertEqual(assets.read_table(struct.pack(">4I", 0, 8, assets.END, 7)), [0, 8])

    def test_text(self):
        self.assertEqual(len(assets.KANA), 256)
        self.assertEqual(assets.text(b"A\x80\x5a\x80\x4f"), "Aサン")
        self.assertEqual(assets.textbox_text(b"\x03\x01HI\0\x01BYE\0\x02"), "[font 1]\nHI\n[page]\nBYE\n")
        line = b"\x01\xff\xff\xff\xff\x01\x04"
        self.assertEqual(assets.dialogue_text(line + b"\x14Go\0\x0c" + line + b"\x05on\0\0"), "[2s] Go\n[0.5s] on\n")

    def test_texture_formats(self):
        self.assertEqual(assets.to_rgba(b"\xf8\x01\x07\xc0", "RGBA16", 2, 1), b"\xff\0\0\xff\0\xff\0\0")
        self.assertEqual(assets.to_rgba(b"\xf0", "I4", 2, 1), b"\xff\xff\xff\xff\0\0\0\xff")
        self.assertEqual(assets.to_rgba(b"\xf1", "IA4", 2, 1), b"\xff\xff\xff\xff\0\0\0\xff")
        # Only odd lines are swapped, in units of 2 x 4 bytes.
        swapped = assets.to_rgba(b"\x01" * 8 + b"\x02" * 4 + b"\x03" * 4, "I8", 8, 2, True)
        self.assertEqual(swapped[::4], b"\x01" * 8 + b"\x03" * 4 + b"\x02" * 4)

    def test_png(self):
        image = assets.png(1, 2, b"\1\2\3\4\5\6\7\x08")
        body = image[image.index(b"IDAT") + 4:image.index(b"IEND") - 8]
        self.assertEqual(zlib.decompress(body), b"\0\1\2\3\4\0\5\6\7\x08")
        self.assertEqual(assets.flip(b"aaaabbbb", 1), b"bbbbaaaa")

    def test_compose(self):
        a, b = b"\1" * 4, b"\2" * 4
        # Two 2x2 tiles that share a row: the later tile wins there.
        self.assertEqual(assets.compose([(-1, 0, 2, 2, a * 4), (-1, 1, 2, 2, b * 4)]), (-1, 0, 2, 3, a * 2 + b * 4))
        self.assertEqual(assets.compose([(1, 0, 1, 1, a)], (0, 0, 2, 1))[4], bytes(4) + a)

    def test_element_ids(self):
        self.assertEqual(assets.element_ids(bytes.fromhex("0005400280a0c001ffff0000")),
                         [("object_model", 5), ("object", 2), ("sprite", 0xA0), ("texture_2d", 1)])

    def test_object_map(self):
        entries = struct.pack(">BB3h", 5, 8, 1, -2, 3) + struct.pack(">BB3h2B", 1, 0x80 | 10, 0, 0, 0, 7, 8)
        data = struct.pack(">I12x", len(entries)) + entries
        self.assertEqual(assets.object_map(data), [(5, 1, -2, 3, b""), (0x101, 0, 0, 0, b"\7\x08")])


class Rom(unittest.TestCase):
    def test_every_version(self):
        for version in VERSIONS:
            with self.subTest(version):
                if not (ROOT / "baseroms" / f"{version}.z64").exists():
                    self.skipTest(f"no {version} ROM")
                self.check(assets.Assets(version))

    def check(self, a):
        old = a.version.endswith("v77")
        self.assertEqual(len(a.banks), len(assets.BANKS))
        # Offsets never decrease and never leave their bank. (inflate() checks the sizes.)
        for name, _ in assets.BANKS.values():
            offsets = a.offsets(name)
            self.assertEqual(offsets, sorted(offsets), name)
            self.assertLessEqual(offsets[-1], len(a[name]), name)
        for name in assets.COMPRESSED:
            a.entries(name)
        for name in ("level_models", "object_models"):   # the header repeats the decompressed size
            where = 0x48 if name == "level_models" else 0x2C
            self.assertTrue(all(assets.unpack("I", e, where)[0] == len(e) for e in a.entries(name)))
        self.assertEqual(len(a.entries("textures_2d")), 906 if old else 916)
        self.assertEqual(len(a.entries("textures_3d")), 1401 if old else 1416)
        for name in ("textures_2d", "textures_3d"):
            for entry in a.entries(name)[::25]:
                for info, rgba in assets.texture_frames(entry):
                    self.assertEqual(len(rgba), info["width"] * info["height"] * 4)
        self.check_sprites(a)
        for number in assets.BANKS:   # the index points at the raw bytes in the ROM and covers the bank
            index = assets.bank_index(a, number)
            at = [(int(e["rom_offset"], 16), e["size"]) for e in index["entries"]]
            self.assertEqual([a.rom[o:o + n] for o, n in at][:20], self.raw(a, number)[:20])
        names = assets.level_names(a)
        self.assertEqual((len(names), names[5]["en"]), (65, "Ancient Lake"))
        self.assertEqual(names[5]["jp"], "Japanese" if old else "サンシャインレイク")
        self.assertEqual(len(assets.game_text(a)), 255 if old else 340)
        self.assertEqual(assets.menu_text(a)["en"][0], "STEREO")
        self.assertEqual(assets.cheat_codes(a)[4][:2], ("ARNOLD", "Big Characters"))
        sounds, tunes, samples = assets.audio_names(a)
        self.assertEqual((len(sounds), len(tunes), len(samples)), (640, 66, 784))
        self.assertEqual((sounds[4], samples[assets.sound_table(a)[4][0] - 1]), ("KIDS_LAUGH", "kids_laugh_snd"))
        self.assertEqual(assets.object_header(a.entries("object_headers")[0])["name"], "diddycar")

    def raw(self, a, number):
        data, offsets = a.banks[number], a.offsets(assets.BANKS[number][0])
        return [data[x:y] for x, y in zip(offsets, offsets[1:])] if data else []

    def check_sprites(self, a):
        # Pixels covered by two tiles of a frame must agree, or the tile positions are wrong.
        textures, shared = a.entries("textures_2d"), 0
        for sprite in assets.sprites(a):
            for frame in (f for f in sprite["frames"] if len(f) > 1):
                seen = {}
                for t in frame:
                    rgba = assets.texture_frames(textures[t["texture"]])[0][1]
                    for i in range(t["width"] * t["height"]):
                        at = (t["x"] + i % t["width"], t["y"] + i // t["width"])
                        shared += at in seen
                        self.assertEqual(seen.setdefault(at, rgba[i * 4:i * 4 + 4]), rgba[i * 4:i * 4 + 4])
        self.assertEqual(shared, 5523)
        pictures = dict(assets.menu_images(a))
        self.assertEqual(len(pictures), 11 if a.version.endswith("v77") else 12)
        japanese = 394 if a.version == "jpn_v79" else 384
        self.assertEqual(pictures["title_logo"][0], (japanese, -75, -32))


if __name__ == "__main__":
    unittest.main()
