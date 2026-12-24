"""Tests for tools/rsp.py. Those that need a ROM are skipped when baseroms/<version>.z64 is missing."""
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

try:
    import rsp  # noqa: E402
except ImportError:
    raise unittest.SkipTest("rabbitizer is not installed")
from versions import VERSIONS  # noqa: E402

AS, OBJCOPY = (shutil.which("mips-linux-gnu-" + tool) for tool in ("as", "objcopy"))


def assemble(text, section):
    with tempfile.TemporaryDirectory() as tmp:
        src, obj, out = (Path(tmp) / name for name in ("a.s", "a.o", "a.bin"))
        src.write_text(text)
        subprocess.run([AS, "-EB", "-mips3", "-mabi=32", "-o", obj, src], check=True)
        subprocess.run([OBJCOPY, "-O", "binary", "-j", section, obj, out], check=True)
        return out.read_bytes()


class Synthetic(unittest.TestCase):
    def test_labels_and_bytes(self):
        words = 0x09000402, 0, 0x1000FFFD, 0x4B1FF947, 0x3FC00700      # j 1008; nop; b 1000; a vector op; not code
        rom = struct.pack(">5I", *words)
        block = rsp.Block(0, len(rom), 0x1000, {0x1008: "loop"})
        rsp.add_labels(rom, [block])
        text = "\n".join(rsp.code(rom, block, [block]))
        self.assertIn("# j loop\n", text)
        self.assertIn("\nloop:\n", text)
        self.assertIn("# b .L1000\n", text)
        self.assertIn("vmudh", text)
        self.assertEqual(rsp.bytes_of(text), rom)


def rom_tests(version):
    class RomTests(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.rom = (ROOT / "baseroms" / f"{version}.z64").read_bytes()
            cls.files = rsp.files(VERSIONS[version], cls.rom)

        def test_bytes(self):
            for name, (start, end, *_) in rsp.microcodes(VERSIONS[version]).items():
                text = self.files[f"rsp/{name}.s"].split(".data\n")[0]
                self.assertEqual(rsp.bytes_of(text), self.rom[start:end], name)
            self.assertEqual(rsp.bytes_of(self.files["boot/ipl3.s"]), self.rom[0x40:0x1000])

        @unittest.skipUnless(AS and OBJCOPY, "no MIPS binutils")
        def test_assembles(self):
            for name, at in rsp.microcodes(VERSIONS[version]).items():
                for section, start, end in zip((".text", ".data"), at[::2], at[1::2]):
                    self.assertEqual(assemble(self.files[f"rsp/{name}.s"], section), self.rom[start:end], name)
            self.assertEqual(assemble(self.files["boot/ipl3.s"], ".text"), self.rom[0x40:0x1000])

        def test_command_handlers(self):
            for variant in "dram", "fifo", "xbus":
                text = self.files[f"rsp/f3ddkr_{variant}.s"]
                for command in [*rsp.F3D_DMA.values(), *rsp.F3D_IMM.values()]:
                    self.assertEqual(text.count(f"\ncmd_{command}:\n"), 1, command)

        def test_header_checksum(self):
            self.assertEqual(rsp.checksum(self.rom), struct.unpack_from(">2I", self.rom, 0x10))
    return unittest.skipUnless((ROOT / "baseroms" / f"{version}.z64").exists(), "no ROM")(RomTests)


for _version in VERSIONS:
    globals()[f"Rom_{_version}"] = rom_tests(_version)


if __name__ == "__main__":
    unittest.main()
