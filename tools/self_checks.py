#!/usr/bin/env python3
"""Recompute the game's anti-tamper checks for every ROM in baseroms/ (see docs/self_checks.md).

usage: self_checks.py [version ...]
"""
import struct
import sys
from pathlib import Path

from emu import Symbols
from versions import VERSIONS

ROOT = Path(__file__).resolve().parent.parent
# checked function, expected byte sum, number of bytes summed
SUMS = (
    ("viewport_rsp_set", "gViewportFuncChecksum", "gViewportFuncLength"),
    ("render_scene", "gRenderSceneChecksum", "gRenderSceneFuncLength"),
    ("race_check_finish", "gRaceCheckFinishChecksum", "gRaceCheckFinishFuncLength"),
    ("obj_loop_goldenballoon", "gObjLoopGoldenBalloonChecksum", "gObjLoopGoldenBalloonLength"),
)
# halfwords of the boot code that the game reads straight from the cartridge
ROM_WORDS = ((0x574, 0x6C07), (0x578, 0x8965))


def check(ver):
    """Yields (what, expected, actual)."""
    rom = (ROOT / "baseroms" / f"{ver.key}.z64").read_bytes()
    sym = Symbols(ver.key)

    def word(name):
        return struct.unpack_from(">I", rom, ver.rom(sym(name)))[0]
    for func, total, length in SUMS:
        start = ver.rom(sym(func))
        yield f"{func} ({word(length):#x} bytes)", word(total), sum(rom[start:start + word(length)])
    for offset, expected in ROM_WORDS:
        yield f"ROM {offset + 2:#x}", expected, struct.unpack_from(">I", rom, offset)[0] & 0xFFFF


def main():
    failed = False
    for key in sys.argv[1:] or VERSIONS:
        if not (ROOT / "baseroms" / f"{key}.z64").exists():
            print(f"{key}: no ROM, skipped")
            continue
        for what, expected, actual in check(VERSIONS[key]):
            ok = expected == actual
            failed |= not ok
            print(f"{key}  {what:42} expected {expected:#07x}  {'OK' if ok else f'MISMATCH ({actual:#x})'}")
    sys.exit(failed)


if __name__ == "__main__":
    main()
