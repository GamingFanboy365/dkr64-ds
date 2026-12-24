#!/usr/bin/env python3
"""Compare the level models in the TRACKS.bin of the Star Fox Adventures demo with those of a Diddy Kong Racing ROM.

usage: compare_tracks.py TRACKS.bin TRACKS.tab [--version us_v77]

Both games use the same compression, vertices and triangles. The demo has a shorter header (0x30 bytes, bounds at 0x20),
0x64 bytes per segment and 0x10 per batch. See docs/star_fox_adventures_demo.md.
"""
import argparse
import struct
from pathlib import Path
from types import SimpleNamespace

import assets
import models


class Track:
    """One level model of the demo. The meshes have the same attributes as models.Mesh."""

    def __init__(self, data):
        textures, segments = struct.unpack_from(">2I", data)
        count, parts = struct.unpack_from(">2h", data, 0x18)
        self.textures = [struct.unpack_from(">I4B", data, textures + 8 * i) for i in range(count)]
        self.meshes = []
        for at in range(segments, segments + 0x64 * parts, 0x64):
            vertices, triangles, _, batches = struct.unpack_from(">4I", data, at)
            nv, nt, nb = struct.unpack_from(">3h", data, at + 0x1C)
            rows = []
            for i in range(nb + 1):     # the last one only marks the end
                texture, vertex, triangle, flags = struct.unpack_from(">B5x2H2xI", data, batches + 0x10 * i)
                rows.append(SimpleNamespace(texture=texture, head=0, vertex=vertex, triangle=triangle, group=0, frame=0,
                                            flags=flags))
            for batch, following in zip(rows, rows[1:]):
                batch.vertex_end, batch.triangle_end = following.vertex, following.triangle
            self.meshes.append(SimpleNamespace(
                vertices=list(struct.iter_unpack(">3h4B", data[vertices:vertices + nv * 10])),
                triangles=list(struct.iter_unpack(">4B6h", data[triangles:triangles + nt * 16])), batches=rows[:-1]))
        self.vertices = [v for m in self.meshes for v in m.vertices]
        self.triangles = [t for m in self.meshes for t in m.triangles]


def offsets(table):
    words = struct.unpack(f">{len(table) // 4}I", table[:len(table) & ~3])
    return [x for x in words if x != 0xFFFFFFFF]


def retail_models(rom):
    """[(number, vertices, triangles)], as stored: LevelModel edits the colours of some vertices."""
    out = []
    for number, data in enumerate(rom.entries("level_models")):
        segments, count = struct.unpack_from(">I", data, 4)[0], struct.unpack_from(">h", data, 0x1A)[0]
        vertices, triangles = [], []
        for at in range(segments, segments + 0x44 * count, 0x44):
            (v, t), (nv, nt) = struct.unpack_from(">2I", data, at), struct.unpack_from(">2h", data, at + 0x1C)
            vertices += struct.iter_unpack(">3h4B", data[v:v + nv * 10])
            triangles += struct.iter_unpack(">4B6h", data[t:t + nt * 16])
        out.append((number, vertices, triangles))
    return out


def match(track, known):
    """(level model with the most vertex positions in common, how many, whether all vertices and triangles are equal)"""
    spots = {v[:3] for v in track.vertices}
    shared, number, vertices, triangles = max(
        ((len(spots & {v[:3] for v in vertices}), number, vertices, triangles) for number, vertices, triangles in known),
        key=lambda x: x[0])
    return number, shared, vertices == track.vertices and triangles == track.triangles


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("bin", type=Path)
    p.add_argument("tab", type=Path)
    p.add_argument("--version", default="us_v77")
    a = p.parse_args()
    data, rom, starts = a.bin.read_bytes(), assets.Assets(a.version), offsets(a.tab.read_bytes())
    names = {}
    for header, name in zip(rom.entries("level_headers"), assets.level_names(rom)):
        names.setdefault(assets.level_header(header)["model"], name["en"])
    known = retail_models(rom)
    for i, (start, end) in enumerate(zip(starts, starts[1:])):
        track = Track(assets.inflate(data[start:end]))
        positions = len({v[:3] for v in track.vertices})
        print(f"track {i}: {len(track.meshes)} segments, {len(track.vertices)} vertices, {len(track.triangles)} triangles, "
              f"{len(track.textures)} textures")
        number, shared, same = match(track, known)
        if shared:
            print(f"  level model {number} ({names.get(number, 'unreferenced')}): {shared} of {positions} positions in "
                  f"common, vertices and triangles {'identical' if same else 'differ'}")
        else:
            print("  no vertex position in common with any level model")


if __name__ == "__main__":
    main()
