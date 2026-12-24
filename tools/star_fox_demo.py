#!/usr/bin/env python3
"""Extract the Diddy Kong Racing leftovers from your own copy of the E3 2002 demo of Star Fox Adventures.

usage: star_fox_demo.py SOURCE [--version us_v77]

SOURCE is a GameCube disc image (.iso/.gcm) or a folder with the files TEX, TRACKS and FRONTTEXT (.bin and .tab each) and,
if you have them, PARTICLES, TRIGGERS (.bin and .tab each) and WEATHERTEX.bin.
Everything goes to assets/star_fox_demo/, which git ignores. Only what belongs to Diddy Kong Racing is extracted:

  textures/2d, textures/3d   TEX.bin as PNG
  menu_text                  FRONTTEXT.bin as text
  models                     the level models of TRACKS.bin that the game also has, as glTF
  particles                  PARTICLES.bin, TRIGGERS.bin and WEATHERTEX.bin as JSON, compared with the ROM
  raw                        the files themselves, for compare_textures.py and compare_tracks.py

With the ROM of --version in baseroms/, the models get their textures from it and menu_text/differences.txt lists the
strings that were changed for the release. See docs/star_fox_adventures_demo.md.
"""
import argparse
import json
import shutil
import struct
import sys
from pathlib import Path

import assets as A
import models
from compare_tracks import Track, match, offsets, retail_models
from versions import VERSIONS

NAMES = [f"{name}.{kind}" for name in ("TEX", "TRACKS", "FRONTTEXT") for kind in ("bin", "tab")]
OPTIONAL = ["PARTICLES.bin", "PARTICLES.tab", "TRIGGERS.bin", "TRIGGERS.tab", "WEATHERTEX.bin"]
TEXTURES_2D = 452       # entries before this one are 2D textures, the others 3D textures
GAMECUBE = 0xC2339F3D


def disc_files(path, wanted):
    """{name: data} of files in the root folder of a GameCube disc image."""
    out = {}
    with path.open("rb") as disc:
        header = disc.read(0x440)
        if len(header) < 0x440 or struct.unpack_from(">I", header, 0x1C)[0] != GAMECUBE:
            raise SystemExit(f"{path} is not a GameCube disc image")
        start, size = struct.unpack_from(">2I", header, 0x424)
        disc.seek(start)
        table = disc.read(size)
        count, = struct.unpack_from(">I", table, 8)
        i = 1
        while i < count:
            kind, offset, length = struct.unpack_from(">3I", table, 12 * i)
            if kind >> 24:      # a folder; length is the number of the first entry after it
                i = max(length, i + 1)
                continue
            name = A.cstring(table, 12 * count + (kind & 0xFFFFFF)).decode("latin-1")
            if name in wanted:
                disc.seek(offset)
                out[name] = disc.read(length)
            i += 1
    return out


def read_source(path):
    if path.is_dir():
        files = {n: (path / n).read_bytes() for n in NAMES + OPTIONAL if (path / n).is_file()}
    elif path.is_file():
        files = disc_files(path, NAMES + OPTIONAL)
    else:
        raise SystemExit(f"{path} does not exist")
    if missing := [n for n in NAMES if n not in files]:
        raise SystemExit(f"not found in {path}: {', '.join(missing)}")
    return files


def menu_text(data, table):
    """{language: [string or None]}. Same layout as the menu text bank of the ROM."""
    count, *starts = struct.unpack(">6I", table[:24])
    out = {}
    for lang, a, b in zip(("en", "fr", "de", "jp"), starts, starts[1:]):
        part = data[a:b]
        out[lang] = [None if p == A.END else A.text(A.cstring(part, p)) for p in struct.unpack_from(f">{count}I", part)]
    return out


def differences(old, new):
    lines = []
    for lang, strings in old.items():
        for n, (a, b) in enumerate(zip(strings, new[lang])):
            if a != b:
                lines.append(f"{lang} {n:3}  demo:     {a}\n        released: {b}\n")
    return lines


# Fields of the two particle tables: format, names. "color_loop" is the number of a misc asset.
PARTICLE = (">2BH4h2Bhf4B", "kind movement flags texture frame_step life life_range opacity opacity_change opacity_delay "
            "scale red green blue alpha".split())
BEHAVIOUR = (">I4f3hh3h3hh3h4f2h3h3h3f2i3h3hi3i3h3h3i4Bi", """flags x y z distance source_rx source_ry source_rz max_same_source
    source_vx source_vy source_vz emit_rx emit_ry emit_rz max_same_direction emit_vx emit_vy emit_vz mod_x mod_y mod_z speed
    interval burst rx ry rz vx vy vz scale scale_change movement random_flags random_distance random_source_rx
    random_source_ry random_source_rz random_emit_rx random_emit_ry random_emit_rz random_speed random_mod_x random_mod_y
    random_mod_z random_rx random_ry random_rz random_vx random_vy random_vz random_scale random_scale_change
    random_movement random_red random_green random_blue random_alpha color_loop""".split())


def records(entries, layout, released=None):
    """The entries of a particle table as dicts. With the released table: which released entries are identical, or else
    how the one with the same number differs."""
    fields = [dict(zip(layout[1], struct.unpack(layout[0], e))) for e in entries]
    out = []
    for n, (entry, record) in enumerate(zip(entries, fields)):
        row = {"number": n, **record}
        if released:
            if same := [i for i, e in enumerate(released) if e == entry]:
                row["same_as_released"] = same
            elif n < len(released):
                other = dict(zip(layout[1], struct.unpack(layout[0], released[n])))
                row["released_values"] = {k: v for k, v in other.items() if v != record[k]}
        out.append(row)
    return out


def table_entries(files, name):
    starts = offsets(files[f"{name}.tab"])
    return [files[f"{name}.bin"][a:b] for a, b in zip(starts, starts[1:])]


def model(track, exporter, number):
    """glTF of a track. The texture numbers belong to a bank that is not on the disc, so the ones of the identical
    level model are used."""
    textures = models.Textures(exporter.assets) if exporter else None
    refs = models.LevelModel(exporter.levels[number]).textures if exporter else []
    gltf = models.Gltf(textures, {"demo_track": True})
    root, hidden = gltf.node(name="track"), []
    for i, mesh in enumerate(track.meshes):
        if not exporter:
            for batch in mesh.batches:
                batch.texture = models.NO_TEXTURE
        shown, unseen = gltf.meshes(mesh, refs, f"segment_{i:03}")
        if shown is not None:
            gltf.node(root, name=f"segment_{i:03}", mesh=shown)
        if unseen is not None:
            hidden.append((f"segment_{i:03}_hidden", unseen))
    gltf.hidden(hidden)
    return gltf.glb()


# The two tracks that are level models of the game: track number, level model, file name
TRACKS = ((0, 2, "00_dragon_forest"), (1, 16, "01_front_end"))


def extract(files, base, version=None):
    shutil.rmtree(base, ignore_errors=True)
    count = {}

    def write(path, data):
        path = base / path
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))
        count[path.parent.name] = count.get(path.parent.name, 0) + 1

    for name, data in files.items():
        write(f"raw/{name}", data)

    index, starts = [], offsets(files["TEX.tab"])
    for n, (a, b) in enumerate(zip(starts, starts[1:])):
        folder, frames = "2d" if n < TEXTURES_2D else "3d", A.texture_frames(files["TEX.bin"][a:b])
        index.append({"file": f"{folder}/{n:03}", "frames": len(frames), **frames[0][0]})
        for f, (info, rgba) in enumerate(frames):
            if folder == "3d":      # stored bottom row first
                rgba = A.flip(rgba, info["width"])
            write(f"textures/{folder}/{n:03}{f'_{f:02}' if len(frames) > 1 else ''}.png",
                  A.png(info["width"], info["height"], rgba))
    (base / "textures/index.json").write_text(json.dumps(index, indent=1) + "\n")

    text = menu_text(files["FRONTTEXT.bin"], files["FRONTTEXT.tab"])
    for lang, strings in text.items():
        if any(s is not None for s in strings):
            write(f"menu_text/{lang}.txt", "".join(f"{n:3} {s}\n" for n, s in enumerate(strings) if s is not None))

    exporter = models.Exporter(version) if version else None
    if exporter:
        write("menu_text/differences.txt", "".join(differences(text, A.menu_text(exporter.assets))))
        known = retail_models(exporter.assets)
    for file, bank, layout in (("PARTICLES", "particles", PARTICLE), ("TRIGGERS", "particle_behaviours", BEHAVIOUR)):
        if f"{file}.bin" in files and f"{file}.tab" in files:
            rows = records(table_entries(files, file), layout, exporter and exporter.assets.entries(bank))
            write(f"particles/{bank}.json", "[\n" + ",\n".join(map(json.dumps, rows)) + "\n]\n")
    if weather := files.get("WEATHERTEX.bin"):
        write("particles/weather_ids.json", json.dumps(struct.unpack(f">{len(weather) // 4}i", weather)) + "\n")

    starts = offsets(files["TRACKS.tab"])
    for n, number, name in TRACKS:
        track = Track(A.inflate(files["TRACKS.bin"][starts[n]:starts[n + 1]]))
        if exporter:
            found, _, same = match(track, known)
            if found != number or not same:
                raise SystemExit(f"track {n} is not level model {number}; is this another build of the demo?")
        write(f"models/{name}.glb", model(track, exporter, number))
    return count


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("source", type=Path)
    p.add_argument("--version", choices=list(VERSIONS), default="us_v77")
    a = p.parse_args()
    files = read_source(a.source)
    version = a.version if (A.ROOT / "baseroms" / f"{a.version}.z64").exists() else None
    if not version:
        print(f"no ROM for {a.version} in baseroms/: models get no textures, text is not compared", file=sys.stderr)
    base = A.ROOT / "assets" / "star_fox_demo"
    count = extract(files, base, version)
    print(f"{base.relative_to(A.ROOT)}: " + ", ".join(f"{k} {v}" for k, v in count.items()))


if __name__ == "__main__":
    main()
