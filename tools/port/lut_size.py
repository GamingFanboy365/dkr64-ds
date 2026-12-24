#!/usr/bin/env python3
"""Print the size in bytes of the lookup table at the start of a converted asset image, in decimal.
The first bank follows directly after it.

usage: lut_size.py <image>
"""
import struct
import sys

if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__.strip())
    with open(sys.argv[1], "rb") as f:
        count, = struct.unpack("<I", f.read(4))
    if not 0 < count < 256:
        sys.exit(f"{sys.argv[1]}: not a converted asset image")
    print(4 * (count + 2))      # the count, then count + 1 offsets
