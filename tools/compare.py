#!/usr/bin/env python3
"""Compare build/<version>/<version>.z64 with the original ROM. usage: compare.py <version>"""
import hashlib
import sys
from pathlib import Path

from versions import VERSIONS

ROOT = Path(__file__).resolve().parent.parent


def main():
    ver = VERSIONS[sys.argv[1]]
    built = (ROOT / "build" / ver.key / f"{ver.key}.z64").read_bytes()
    if hashlib.sha1(built).hexdigest() == ver.sha1:
        print(f"{ver.key}: OK - matches {ver.sha1}")
        return
    orig = (ROOT / "baseroms" / f"{ver.key}.z64").read_bytes()
    print(f"{ver.key}: MISMATCH (built {len(built):#x} bytes, expected {len(orig):#x})")
    shown = 0
    for off in range(0, min(len(built), len(orig)), 4):
        a, b = orig[off:off + 4], built[off:off + 4]
        if a != b:
            print(f"  rom {off:#08x} vram {ver.vram(off):#010x}: expected {a.hex()} built {b.hex()}")
            shown += 1
            if shown == 10:
                break
    sys.exit(1)


if __name__ == "__main__":
    main()
