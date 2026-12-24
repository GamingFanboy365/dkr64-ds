"""Run with: .venv/bin/python -m unittest discover tests. Uses made-up data only, no disc image needed."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import assets
import compare_tracks
import early_rom
import star_fox_demo as demo
from versions import VERSIONS


def disc(files):
    """A minimal GameCube image: folder "sub" with a decoy of every file, then the real files in the root."""
    names, rows, body = b"\0sub\0", [], b""
    data_at = 0x2000
    listed = [(n, b"decoy") for n in files] + list(files.items())
    for name, data in listed:
        rows.append(struct.pack(">3I", len(names), data_at + len(body), len(data)))
        names += name.encode() + b"\0"
        body += data
    count = len(rows) + 2
    table = struct.pack(">3I", 1 << 24, 0, count) + struct.pack(">3I", 1 << 24 | 1, 0, 2 + len(files)) + b"".join(rows)
    table += names
    header = bytearray(0x440)
    struct.pack_into(">I", header, 0x1C, demo.GAMECUBE)
    struct.pack_into(">2I", header, 0x424, 0x440, len(table))
    return (bytes(header) + table).ljust(data_at, b"\0") + body


def strings(rows):
    body, pointers = b"", []
    for row in rows:
        pointers.append(assets.END if row is None else 4 * len(rows) + len(body))
        body += b"" if row is None else row + b"\0"
    return struct.pack(f">{len(rows)}I", *pointers) + body


def track():
    """One segment with one triangle in one batch."""
    header = struct.pack(">6I2h", 0x30, 0x38, 0, 0, 0, 0, 1, 1).ljust(0x30, b"\0")
    segment = struct.pack(">4I", 0x9C, 0xBC, 0, 0xCC).ljust(0x1C, b"\0") + struct.pack(">3h", 3, 1, 1)
    vertices = b"".join(struct.pack(">3h4B", x, 0, z, 10, 20, 30, 255) for x, z in ((0, 0), (100, 0), (0, 100)))
    batches = struct.pack(">B5x2H2xI", 0, 0, 0, 0x28) + struct.pack(">B5x2H2xI", 255, 3, 1, 0)
    return (header + struct.pack(">I4B", 7, 32, 32, 1, 0) + segment.ljust(0x64, b"\0") + vertices.ljust(0x20, b"\0")
            + struct.pack(">4B6h", 0x40, 0, 1, 2, *range(6)) + batches)


def sample():
    texture = bytearray(0x20) + struct.pack(">H", 0xF801) * 16
    texture[0:3] = 4, 4, 1
    texture[0x12] = 1
    parts = [strings([b"NO", None]), strings([b"NON", None]), strings([None, None]), strings([None, None])]
    ends = [sum(map(len, parts[:i])) for i in range(5)]
    packed = assets.deflate(track())
    return {"TEX.bin": bytes(texture), "TEX.tab": struct.pack(">3I", 0, len(texture), assets.END),
            "TRACKS.bin": packed * 2, "TRACKS.tab": struct.pack(">4I", 0, len(packed), 2 * len(packed), assets.END),
            "FRONTTEXT.bin": b"".join(parts), "FRONTTEXT.tab": struct.pack(">7I", 2, *ends, assets.END)}


class Demo(unittest.TestCase):
    def test_disc_and_folder(self):
        files = sample()
        with tempfile.TemporaryDirectory() as tmp:
            image, folder = Path(tmp) / "demo.iso", Path(tmp) / "files"
            image.write_bytes(disc(files))
            folder.mkdir()
            for name, data in files.items():
                (folder / name).write_bytes(data)
            self.assertEqual(demo.read_source(image), files)
            self.assertEqual(demo.read_source(folder), files)
            (folder / "TEX.tab").unlink()
            with self.assertRaises(SystemExit):
                demo.read_source(folder)
            with self.assertRaises(SystemExit):
                demo.read_source(folder / "TEX.bin")

    def test_text(self):
        files = sample()
        text = demo.menu_text(files["FRONTTEXT.bin"], files["FRONTTEXT.tab"])
        self.assertEqual(text, {"en": ["NO", None], "fr": ["NON", None], "de": [None] * 2, "jp": [None] * 2})
        self.assertEqual(len(demo.differences(text, text | {"en": ["YES", None]})), 1)

    def test_track(self):
        t = compare_tracks.Track(track())
        self.assertEqual((len(t.vertices), t.triangles, t.textures),
                         (3, [(0x40, 0, 1, 2, 0, 1, 2, 3, 4, 5)], [(7, 32, 32, 1, 0)]))
        batch, = t.meshes[0].batches
        self.assertEqual((batch.vertex_end, batch.triangle_end, batch.flags), (3, 1, 0x28))
        self.assertEqual(compare_tracks.match(t, [(4, [], []), (9, t.vertices, t.triangles)]), (9, 3, True))

    def test_extract_without_rom(self):
        with tempfile.TemporaryDirectory() as tmp:
            demo.extract(sample(), Path(tmp) / "out")
            made = {str(p.relative_to(Path(tmp) / "out")) for p in (Path(tmp) / "out").rglob("*") if p.is_file()}
        self.assertEqual(made - {f"raw/{n}" for n in demo.NAMES}, {
            "textures/2d/000.png", "textures/index.json", "menu_text/en.txt", "menu_text/fr.txt",
            "models/00_dragon_forest.glb", "models/01_front_end.glb"})


class Particles(unittest.TestCase):
    def test_layouts_and_comparison(self):
        self.assertEqual([struct.calcsize(x[0]) for x in (demo.PARTICLE, demo.BEHAVIOUR)], [24, 160])
        for form, names in (demo.PARTICLE, demo.BEHAVIOUR):
            self.assertEqual(len(struct.unpack(form, bytes(struct.calcsize(form)))), len(set(names)))
        a, b = bytes(24), struct.pack(">2BH", 1, 2, 3) + bytes(20)
        rows = demo.records([a, b, b], demo.PARTICLE, [b, a])
        self.assertEqual(rows[0]["same_as_released"], [1])
        rows = demo.records([a], demo.PARTICLE, [b])
        self.assertEqual(rows[0]["released_values"], {"kind": 1, "movement": 2, "flags": 3})


class EarlyRom(unittest.TestCase):
    def test_rebuild_without_changes(self):
        """Taking a ROM apart and putting it together again gives the same ROM, header checksums included."""
        present = [v for v in VERSIONS if (ROOT / "baseroms" / f"{v}.z64").exists()]
        if not present:
            self.skipTest("no ROMs in baseroms/")
        for version in present:
            with self.subTest(version):
                rom = assets.Assets(version)
                for name in ("textures_2d", "textures_3d", "sprites"):
                    for bank, data in early_rom.replace_entries(rom, name, {}).items():
                        self.assertEqual(data, rom[bank])
                self.assertEqual(early_rom.with_banks(rom.rom, VERSIONS[version].assets, rom.banks), rom.rom)


if __name__ == "__main__":
    unittest.main()
