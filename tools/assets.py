#!/usr/bin/env python3
"""List, extract and document the asset banks of a DKR ROM. See docs/assets.md for the formats.

usage: assets.py list <version>       one line per bank
       assets.py extract <version>    write assets/<version>/banks/<NN_name>/ (never commit it);
                                      `all` takes every version that is in baseroms/
       assets.py docs                 regenerate docs/data/*.md (needs all five ROMs)

Every bank gets a folder with an index.json (id, name, ROM offset and sizes of each entry). Banks
without a decoder are written as decompressed .bin files, one per entry.
"""
import json
import re
import shutil
import struct
import sys
import zlib
from collections import Counter
from pathlib import Path

from versions import VERSIONS

ROOT = Path(__file__).resolve().parent.parent
END = 0xFFFFFFFF

# index: (name, index of the offset table bank or None)
BANKS = dict(enumerate((
    ("ai_behaviour", 1), ("ai_behaviour_table", None),
    ("textures_3d", 3), ("textures_3d_table", None),
    ("textures_2d", 5), ("textures_2d_table", None),
    ("game_text", 7), ("game_text_table", None),
    ("menu_text", 9), ("menu_text_table", None),
    ("screens", 11), ("screens_table", None),
    ("sprites", 13), ("sprites_table", None),
    ("palettes", None),
    ("misc", 16), ("misc_table", None),
    ("hud_element_ids", None), ("menu_element_ids", None), ("weather_ids", None),
    ("object_maps_table", None), ("object_maps", 20),
    ("level_headers_table", None), ("level_headers", 22),
    ("level_names_table", None), ("level_names", 24),
    ("level_models_table", None), ("level_models", 26),
    ("object_models_table", None), ("object_models", 28),
    ("animation_ids", None), ("animations_table", None), ("animations", 31),
    ("object_headers_table", None), ("object_headers", 33),
    ("object_translation", None),
    ("unused_table", None), ("unused", 36),
    ("audio_table", None), ("audio", 38),
    ("particles_table", None), ("particles", 40),
    ("particle_behaviours_table", None), ("particle_behaviours", 42),
    ("fonts", None),
    ("japanese_fonts_table", None), ("japanese_fonts", None),
    ("particle_sprite_ids", None),
    ("ghosts_table", None), ("ghosts", None),
)))
COMPRESSED = {"object_maps", "level_models", "object_models", "animations"}
LANGUAGES = ("en", "de", "fr", "jp")
AUDIO_PARTS = ("sequence_ctl", "sequence_tbl", "sound_ctl", "sound_tbl", "sample_names", "sequences",
               "sequence_mix", "sound_table", "vehicle_sounds", "reverb", "sound_names", "sequence_names")
TEXTURE_FORMATS = ("RGBA32", "RGBA16", "I8", "I4", "IA16", "IA8", "IA4", "CI4", "CI8")
WORLDS = {-1: "none", 0: "Central Area", 1: "Dino Domain", 2: "Sherbet Island", 3: "Snowflake Mountain",
          4: "Dragon Forest", 5: "Future Fun Land"}
RACE_TYPES = {0: "race", 3: "horseshoe gulch", 5: "hub", 6: "cutscene", 7: "cutscene 2", 8: "boss",
              0x40: "battle", 0x41: "banana challenge", 0x42: "egg challenge"}
VEHICLES = ("car", "hover", "plane")

# Our own descriptive labels for ObjectHeader byte 0x54; "" where the purpose is not settled.
BEHAVIOURS = """none,racer,scenery,fish,texture animator,weapon,smoke,exit,audio,audio line,camera control,
setup point,dino/whale,checkpoint,door,fog changer,AI node,weapon balloon,weapon 2,audio line 2,,,bomb explosion,
balloon pop,,,sky control,audio reverb,torch/mist,texture scroll,mode change,stopwatch man,banana,RGBA light,,,
buoy/pirate ship,weather,bridge/ramp,ramp switch,sea monster,bonus,,lens flare,lens flare switch,egg,egg creator,
character flag,,animation path,animated object,camera animation,info point,car animation,character select,trigger,
vehicle animation,air zipper,time trial ghost,wave generator,wave power,butterfly,park warden,,world key,
banana creator,treasure sucker,log,lava spurt,position arrow,hit tester,MIDI fade,hit tester 2,effect box,
trophy cabinet,bubbler,flying coin,golden balloon,laser bolt,laser gun,park warden 2,animated object 2,
ground zipper,override position,Wizpig ship,animated object 3,animated object 4,Taj telepoint,silver coin,boost,
warden smoke,,,water zipper,,dynamic light 2,snowball,snowball 2,teleport,rocket signpost,rocket signpost 2,
snowball 3,snowball 4,hit tester 3,hit tester 4,range trigger,,boss hazard trigger,fireball/octopus weapon,frog,
silver coin 2,T.T. door,MIDI fade point,door opener,,pig rocketeer,fireball/octopus weapon 2,level name,
MIDI channel set,Wizpig ghosts""".replace("\n", "").split(",")

# Glyph order of the Japanese fonts, checked against the glyph images of jpn_v79.
KANA = (
    " 、$()・%「」’”<>&〜 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ!\"#'*+,ー./:=?@。゛゜"
    "ァィゥェォッャュョヲンアイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワ"
    "ガギグゲゴザジズゼゾダヂヅデドバビブベボパピプペポabcdefghijklmnopqrstuvwxyz"
    "ぁぃぅぇぉっゃゅょをんあいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわ"
    "がぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽヴ")


# ---------------------------------------------------------------- containers

def unpack(fmt, data, offset=0):
    return struct.unpack_from(">" + fmt, data, offset)


def inflate(data, offset=0):
    """Rare zip: little-endian u32 output size, one byte (always 9), raw deflate stream."""
    size, = struct.unpack_from("<I", data, offset)
    out = zlib.decompressobj(-15).decompress(data[offset + 5:])
    if len(out) != size:
        raise ValueError(f"expected {size:#x} bytes, got {len(out):#x}")
    return out


def deflate(data, level=9):
    """Inverse of inflate(). zlib output is valid for the game but not byte-identical to the ROM's."""
    z = zlib.compressobj(level, zlib.DEFLATED, -15)
    return struct.pack("<IB", len(data), 9) + z.compress(data) + z.flush()


def bank_offsets(rom, start):
    """The boot segment is followed by: u32 count, count + 1 u32 offsets, then the bank data."""
    count, = unpack("I", rom, start)
    return [start + 4 * (count + 2) + x for x in unpack(f"{count + 1}I", rom, start + 4)]


def split_banks(rom, start):
    offsets = bank_offsets(rom, start)
    return [rom[a:b] for a, b in zip(offsets, offsets[1:])]


def read_table(data):
    """u32 offsets up to the 0xFFFFFFFF terminator. The last offset is the end of the last entry."""
    words = unpack(f"{len(data) // 4}I", data)
    return list(words[:words.index(END)] if END in words else words)


class Assets:
    def __init__(self, version):
        self.version = version
        self.rom = (ROOT / "baseroms" / f"{version}.z64").read_bytes()
        self.bank_offsets = bank_offsets(self.rom, VERSIONS[version].assets)   # ROM offsets
        self.banks = split_banks(self.rom, VERSIONS[version].assets)
        self.index = {name: i for i, (name, _) in BANKS.items()}

    def __getitem__(self, name):
        return self.banks[self.index[name]]

    def offsets(self, name):
        """Byte offsets of the entries of a bank, plus the end offset."""
        data, table = self[name], BANKS[self.index[name]][1]
        if name == "japanese_fonts":
            return [0, len(data)] if len(self["japanese_fonts_table"]) == 16 else \
                [unpack("I", self["japanese_fonts_table"], i * 16 + 8)[0] for i in range(4)] + [len(data)]
        if name == "ghosts":  # u8 level, u8 vehicle, u16 0, u32 offset; level 0xFF marks the end
            t = self["ghosts_table"]
            n = next(i for i in range(0, len(t), 8) if t[i] == 0xFF)
            return [unpack("I", t, i + 4)[0] for i in range(0, n + 8, 8)]
        if name == "fonts":
            return [4 + i * 0x400 for i in range(unpack("I", data)[0] + 1)]
        if table is None:
            return [0, len(data)]
        t = read_table(self.banks[table])
        if name == "game_text":   # the top byte is a flag, see dialogue_text()
            return [x & 0xFFFFFF for x in t]
        if name == "menu_text":   # the first word is the number of strings per language
            return t[1:]
        if name == "misc":        # counted in words, not bytes
            return [x * 4 for x in t]
        if name == "audio":       # the first part starts at an implied 0
            return [0] + t[:12]
        return t

    def entries(self, name):
        """The entries of a bank, decompressed where the whole entry is compressed."""
        data, offsets = self[name], self.offsets(name)
        parts = [data[a:b] for a, b in zip(offsets, offsets[1:])]
        return [inflate(p) if p else p for p in parts] if name in COMPRESSED else parts


# ---------------------------------------------------------------- text

def text(data):
    """Decode one string: ASCII, or 0x80 | glyph-high-byte followed by glyph-low-byte."""
    out, i = "", 0
    while i < len(data):
        if data[i] & 0x80 and i + 1 < len(data):
            glyph = (data[i] & 0x7F) << 8 | data[i + 1]
            out += KANA[glyph] if glyph < len(KANA) else f"[glyph {glyph:#x}]"
            i += 2
        else:
            out += chr(data[i])
            i += 1
    return out


def cstring(data, start=0):
    return data[start:data.index(0, start)]


def textbox_text(data):
    """Text boxes: 0 ends a line, 1 starts a page, 2 ends the text, 3-12 are layout commands."""
    commands = {3: ("font", 1), 4: ("box", 4), 5: ("colour", 4), 6: ("left-align", 1), 7: ("x", 1),
                8: ("skip", 1), 9: ("line-height", 1), 10: ("timer", 1), 11: ("allow-input", 1), 12: ("cmd12", 1)}
    out, i = [], 0
    while i < len(data) and data[i] != 2:
        c = data[i]
        if c in commands:
            name, n = commands[c]
            out.append(f"[{name} {' '.join(str(x) for x in data[i + 1:i + 1 + n])}]")
            i += 1 + n
        elif c == 1:
            out.append("[page]")
            i += 1
        elif c == 0:
            i += 1
        else:
            line = data[i:].split(b"\0")[0]
            out.append(text(line))
            i += len(line) + 1
    return "\n".join(out) + "\n"


def dialogue_text(data):
    """Subtitles: 8-byte header (colour, position, time in 1/10 s), string, 0, then 10 = same
    screen, 12 = next screen, 0 = end."""
    out, i = [], 0
    while i + 8 < len(data) and data[i]:
        line = cstring(data, i + 8)
        out.append(f"[{data[i + 7] / 10:g}s] {text(line)}")
        i += 8 + len(line) + 1
        if i < len(data) and data[i] in (10, 12):
            i += 1
    return "\n".join(out) + "\n"


def game_text(assets):
    """[(message id, language, text)]; there are 85 messages per language."""
    flags = [x >> 24 for x in read_table(assets["game_text_table"])]
    return [(i % 85, LANGUAGES[i // 85], (dialogue_text if flags[i] else textbox_text)(data))
            for i, data in enumerate(assets.entries("game_text"))]


def menu_text(assets):
    """{language: [string or None]}"""
    count, = unpack("I", assets["menu_text_table"])
    out = {}
    for lang, data in zip(("en", "fr", "de", "jp"), assets.entries("menu_text")):
        out[lang] = [None if p == END else text(cstring(data, p)) for p in unpack(f"{count}I", data)]
    return out


def level_names(assets):
    return [dict(zip(LANGUAGES, map(text, e.split(b"\0")))) for e in assets.entries("level_names")]


# ---------------------------------------------------------------- textures

def _table(convert, size):
    return [bytes(convert(v)) for v in range(size)]


RGBA16 = _table(lambda v: [(v >> s & 31) * 255 // 31 for s in (11, 6, 1)] + [255 * (v & 1)], 65536)
IA8 = _table(lambda v: [(v >> 4) * 17] * 3 + [(v & 15) * 17], 256)
I8 = _table(lambda v: [v, v, v, 255], 256)
I4 = _table(lambda v: [(v >> 4) * 17] * 3 + [255] + [(v & 15) * 17] * 3 + [255], 256)
IA4 = _table(lambda v: [x for n in (v >> 4, v & 15) for x in [(n >> 1) * 255 // 7] * 3 + [255 * (n & 1)]], 256)
BITS = {"RGBA32": 32, "RGBA16": 16, "I8": 8, "I4": 4, "IA16": 16, "IA8": 8, "IA4": 4}


def to_rgba(data, fmt, width, height, interlaced=False):
    size = width * height * BITS[fmt] // 8
    data = data[:size]
    if interlaced:
        # Odd lines are stored with their 32-bit halves swapped, ready for a dxt of 0 (gDPLoadBlock).
        # RGBA32 lines occupy two halves of TMEM, so there the unit is twice as wide.
        half, stride = (8 if fmt == "RGBA32" else 4), size // height
        rows = bytearray(data)
        for y in range(1, height, 2):
            line = data[y * stride:(y + 1) * stride]
            rows[y * stride:(y + 1) * stride] = b"".join(
                line[x + half:x + 2 * half] + line[x:x + half] for x in range(0, stride, 2 * half))
        data = bytes(rows)
    if fmt == "RGBA32":
        return data
    if fmt == "RGBA16":
        return b"".join([RGBA16[v] for v in unpack(f"{size // 2}H", data)])
    if fmt == "IA16":
        return b"".join([bytes((i, i, i, a)) for i, a in zip(data[::2], data[1::2])])
    return b"".join([{"I8": I8, "I4": I4, "IA8": IA8, "IA4": IA4}[fmt][v] for v in data])


def png(width, height, rgba):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    rows = b"".join(b"\0" + rgba[y * width * 4:(y + 1) * width * 4] for y in range(height))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 1)) + chunk(b"IEND", b""))


def flip(rgba, width):
    stride = width * 4
    return b"".join(rgba[i:i + stride] for i in range(len(rgba) - stride, -1, -stride))


def texture_frames(entry):
    """[(info, rgba)] for each frame. 0x20-byte header per frame, pixels follow it."""
    data = inflate(entry, 0x20) if entry[0x1D] else entry
    out, pos = [], 0
    for _ in range(entry[0x12]):
        width, height, fmt = data[pos], data[pos + 1], TEXTURE_FORMATS[data[pos + 2] & 15]
        flags, = unpack("H", data, pos + 6)
        delay, size = unpack("HH", data, pos + 0x14)
        info = {"width": width, "height": height, "format": fmt, "render_mode": data[pos + 2] >> 4,
                "flags": flags, "frame_delay": delay}
        out.append((info, to_rgba(data[pos + 0x20:], fmt, width, height, bool(flags & 0x400))))
        pos += size
    return out


def compose(tiles, box=None):
    """Assemble [(x, y, width, height, rgba)], y pointing down, into (left, top, width, height, rgba)."""
    if box is None:
        box = (min(t[0] for t in tiles), min(t[1] for t in tiles),
               max(t[0] + t[2] for t in tiles), max(t[1] + t[3] for t in tiles))
    left, top, width, height = box[0], box[1], box[2] - box[0], box[3] - box[1]
    out = bytearray(width * height * 4)
    for x, y, w, h, rgba in tiles:
        for row in range(h):
            to = ((y - top + row) * width + x - left) * 4
            out[to:to + w * 4] = rgba[row * w * 4:(row + 1) * w * 4]
    return left, top, width, height, bytes(out)


def sprites(assets):
    """[{anchor, frames: [[tile]]}]. A sprite has no layout table of its own: the position of a tile is
    in the header of its 2D texture. Neighbouring tiles share one row, which is identical in both."""
    textures, out = assets.entries("textures_2d"), []
    for data in assets.entries("sprites"):
        first, count, x, y = unpack("4h", data)
        starts = data[12:12 + count + 1]
        tile = lambda n: {"texture": n, "x": unpack("b", textures[n], 3)[0], "y": unpack("b", textures[n], 4)[0],
                          "width": textures[n][0], "height": textures[n][1]}
        out.append({"anchor": [x, y], "frames": [[tile(first + n) for n in range(a, b)]
                                                 for a, b in zip(starts, starts[1:])]})
    return out


def sprite_images(assets):
    """[(sprite, box, [rgba or None])]. All frames of a sprite share one canvas: box = left, top, right, bottom."""
    textures, cache = assets.entries("textures_2d"), {}

    def pixels(n):
        if n not in cache:
            cache[n] = texture_frames(textures[n])[0][1]
        return cache[n]
    out = []
    for sprite in sprites(assets):
        tiles = [[(t["x"], t["y"], t["width"], t["height"], pixels(t["texture"])) for t in f] for f in sprite["frames"]]
        flat = [t for f in tiles for t in f]
        box = (min(t[0] for t in flat), min(t[1] for t in flat),
               max(t[0] + t[2] for t in flat), max(t[1] + t[3] for t in flat)) if flat else None
        out.append((sprite, box, [compose(f, box)[4] if f else None for f in tiles]))
    return out


def element_ids(data):
    """[(kind, number)] of a HUD or menu element list, which ends with -1. Object numbers are map ids."""
    ids = unpack(f"{len(data) // 2}H", data)
    kinds = ("object_model", "object", "sprite", "texture_2d")
    return [(kinds[i >> 14], i & 0x3FFF) for i in ids[:ids.index(0xFFFF)]]


def menu_images(assets):
    """[(name, [(2D texture, x, y)])] for menu pictures made of several textures. The positions are tables of
    {u32 0, s16 x, s16 y} in the data segment, found by their contents because the address differs per
    build. Only the title logo also has a table of menu elements; for the others the code picks them."""
    version = VERSIONS[assets.version]
    data = assets.rom[version.data:version.rodata]
    ids = [n for _, n in element_ids(assets["menu_element_ids"])]

    def layouts(count, *start):
        pattern, at = b"".join(struct.pack(">Ihh", 0, x, y) for x, y in start), -1
        while (at := data.find(pattern, at + 1)) >= 0:
            yield at, [unpack("2h", data, at + 8 * i + 4) for i in range(count)]
    place = lambda elements, layout: [(ids[e], x, y) for e, (x, y) in zip(elements, layout)]
    at, logo = next(layouts(11, (-75, -32), (-60, -32)))
    used = unpack("11h", data, at - 24)
    out = [("title_logo", place(used, logo))]
    other = range(91, 102) if used[0] == 80 else range(80, 91)   # the logo for the other language
    if other[-1] < len(ids):
        out.append(("title_logo_unused", place(other, logo)))
    worlds = ("dino_domain", "sherbet_island", "snowflake_mountain", "dragon_forest", "future_fun_land")
    for n, (name, (_, layout)) in enumerate(zip(worlds, layouts(10, (0, 0), (64, 0), (128, 0)))):
        # Two textures repeated five times; in two of the worlds they alternate like a chequerboard.
        swap = name in ("sherbet_island", "future_fun_land")
        out.append((f"background_{name}", place([14 + 2 * n + (i // 5 ^ (i % 5 & swap)) for i in range(10)], layout)))
    icons = ("vehicle_car", "vehicle_hover", "vehicle_plane", "time_trial_on", "time_trial_off")
    for name, first, (_, layout) in zip(icons, (24, 26, 28, 36, 38), layouts(2, (0, 0), (0, 32), (0, 0))):
        out.append((name, place((first, first + 1), layout)))
    return out


def sheet(cells, width, height, columns=16):
    """Tile equally sized RGBA images into one PNG."""
    cells += [bytes(width * height * 4)] * (-len(cells) % columns)
    rows = []
    for r in range(0, len(cells), columns):
        rows += [c[y * width * 4:(y + 1) * width * 4] for y in range(height) for c in cells[r:r + columns]]
    return png(width * columns, height * len(cells) // columns, b"".join(rows))


def japanese_fonts(assets):
    """{name: PNG glyph sheet}. The two v77 builds hold a different font format from the later builds."""
    table, data = assets["japanese_fonts_table"], assets["japanese_fonts"]
    if len(table) == 16:
        # One 4-bit image, 192 pixels wide, bottom row first, whose pixels are only ever 0 or 1.
        height = len(data) // 96
        return {"kanji": png(192, height, flip(to_rgba(bytes(b * 15 for b in data), "I4", 192, height), 192))}
    out = {}
    for n in range(4):
        width, height = table[n * 16 + 1], table[n * 16 + 2]
        offset, size = unpack("II", table, n * 16 + 8)
        cells = []
        for g in range(256):
            glyph = data[offset + g * size:offset + (g + 1) * size]
            colour, alpha = unpack("ii", glyph)
            image = to_rgba(glyph[colour:], TEXTURE_FORMATS[glyph[8]], width, height, True)
            if alpha != -1:   # a second I4 image holds the opacity
                mask = to_rgba(glyph[alpha:], "I4", width, height, True)
                image = b"".join(image[i:i + 3] + mask[i:i + 1] for i in range(0, len(image), 4))
            cells.append(image)
        out[f"font_{n}"] = sheet(cells, width, height)
    return out


def ascii_fonts(assets):
    out = []
    for e in assets.entries("fonts"):
        textures = [t for t in unpack("32h", e, 0x40) if t != -1]
        out.append({"name": cstring(e).decode("ascii"), "metrics": list(unpack("4h", e, 0x20)),
                    "textures_2d": textures,
                    "glyphs": {chr(32 + i): list(unpack("8b", e, 0x100 + i * 8)) for i in range(96)}})
    return out


# ---------------------------------------------------------------- records

def level_header(data):
    s16 = lambda o: unpack("h", data, o)[0]
    return {"world": unpack("b", data)[0], "race_type": data[0x4C], "laps": data[0x4B],
            "default_vehicle": data[0x4D], "vehicles": data[0x4E], "model": s16(0x34),
            "object_maps": [s16(0x36), s16(0xBA)], "sky_object": s16(0x38), "music": data[0x52],
            "music_channels": unpack("H", data, 0x54)[0], "fog": list(unpack("5h", data, 0x3A)),
            "weather": s16(0x90), "fov": data[0x9C], "boss_race": unpack("b", data, 0xB8)[0]}


def object_header(data):
    models, = unpack("I", data, 0x10)
    count = data[0x55]
    return {"name": data[0x60:0x70].split(b"\0")[0].decode("ascii"), "behaviour": data[0x54],
            "model_type": data[0x53], "scale": round(unpack("f", data, 0x0C)[0], 4),
            "draw_distance": unpack("h", data, 0x4E)[0], "models": list(unpack(f"{count}i", data, models))}


def object_map(data):
    """[(object id, x, y, z, remaining bytes)]. Header: u32 size of the entries, 12 zero bytes."""
    if not data:
        return []
    out, pos, end = [], 0x10, 0x10 + unpack("I", data)[0]
    while pos < end:
        ident, size = data[pos], data[pos + 1]
        length = size & 0x3F   # bit 7 is bit 8 of the object id
        out.append((ident | (size & 0x80) << 1, *unpack("3h", data, pos + 2), data[pos + 8:pos + length]))
        pos += length
    return out


def audio_names(assets):
    """(sound names, sequence names, sample names), all of them present in the ROM."""
    parts = dict(zip(AUDIO_PARTS, assets.entries("audio")))
    split = lambda data: [s.decode("ascii").strip() for s in data.split(b"\0")]
    count, = unpack("I", parts["sample_names"])
    sequences, = unpack("H", parts["sequences"], 2)
    return (split(parts["sound_names"])[:len(parts["sound_table"]) // 10],
            split(parts["sequence_names"])[:sequences], split(parts["sample_names"][4:])[:count])


def sequences(assets):
    """N64 "S1" sequence file: u16 'S1', u16 count, then u32 offset, u32 length per sequence."""
    data = assets.entries("audio")[AUDIO_PARTS.index("sequences")]
    return [data[o:o + n] for o, n in (unpack("II", data, 4 + 8 * i) for i in range(unpack("H", data, 2)[0]))]


def sound_table(assets):
    """[(sample number or 0, volume, minimum volume, pitch in %, range, priority)] by sound id."""
    data = assets.entries("audio")[AUDIO_PARTS.index("sound_table")]
    return [(e[0], e[1], e[2], e[3], e[5], e[6]) for e in struct.iter_unpack(">HBBBBHBx", data)]


def sample_links(assets):
    """{sample number: next sample}. Echoes and delayed repeats are chained through the key map."""
    data = assets.entries("audio")[AUDIO_PARTS.index("sound_ctl")]
    instrument, = unpack("I", data, unpack("I", data, 4)[0] + 12)
    count, = unpack("H", data, instrument + 14)
    out = {}
    for n, offset in enumerate(unpack(f"{count}I", data, instrument + 16), 1):
        keymap, = unpack("I", data, offset + 4)
        out[n] = data[keymap] + ((data[keymap + 2] & 0xC0) << 2)
    return out


def cheat_codes(assets):
    """[(code, description, Japanese description from jpn_v79 on)] from misc entry 65, whose bits are shuffled within every 4 bytes."""
    data = assets.entries("misc")[65]
    clear = bytearray()
    for block in struct.iter_unpack(">4B", data):
        for shift in (6, 4, 2, 0):      # gather the same bit pair of all four bytes, then swap the pair
            v = sum((b >> shift & 3) << 6 - 2 * i for i, b in enumerate(block))
            clear.append((v & 0xAA) >> 1 | (v & 0x55) << 1)
    count, = unpack("H", clear)
    columns = (unpack("H", clear, 2)[0] - 2) // 2 // count   # the first string follows the offsets
    offsets = unpack(f"{columns * count}H", clear, 2)
    strings = [text(cstring(clear, o)) for o in offsets]
    return [tuple(strings[i:i + columns]) for i in range(0, len(strings), columns)]


# ---------------------------------------------------------------- docs

GENERATED = "<!-- Generated by tools/assets.py docs. Edit the script, not this file. -->\n"


def md_table(head, rows):
    cell = lambda x: str(x).replace("|", "\\|")
    return "\n".join(["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
                     + ["| " + " | ".join(map(cell, r)) + " |" for r in rows]) + "\n"


def vehicle_text(header):
    names = [v for i, v in enumerate(VEHICLES) if header["vehicles"] >> i & 1]
    default = VEHICLES[header["default_vehicle"]]
    return " ".join(f"**{v}**" if v == default else v for v in names) or f"none ({default})"


def docs_levels(builds):
    old, jpn, new = builds["us_v77"], builds["jpn_v79"], builds["us_v80"]
    names, jp_names = level_names(old), [n["jp"] for n in level_names(jpn)]
    headers = [level_header(e) for e in old.entries("level_headers")]
    tunes = audio_names(old)[1]
    maps = {k: b.entries("object_maps") for k, b in builds.items()}
    models = {k: b.entries("level_models") for k, b in builds.items()}
    label = {i: object_header(e)["name"] for i, e in enumerate(old.entries("object_headers"))}
    translation = unpack("512h", old["object_translation"])
    rows, notes = [], []
    for i, (n, h) in enumerate(zip(names, headers)):
        rows.append((i, n["en"], n["de"] if n["de"] != n["en"] else "=", n["fr"] if n["fr"] != n["en"] else "=",
                     jp_names[i] or "-", RACE_TYPES[h["race_type"]], WORLDS[h["world"]], vehicle_text(h), h["laps"],
                     h["model"], " + ".join(map(str, reversed(h["object_maps"]))),
                     f"{h['music']} {tunes[h['music']]}" if h["music"] else "-"))
        for key in ("jpn_v79", "us_v80"):
            if models[key][h["model"]] != models["us_v77"][h["model"]]:
                same = key == "us_v80" and models[key][h["model"]] == models["jpn_v79"][h["model"]]
                notes.append((i, n["en"], key, f"model {h['model']}", "same data as jpn_v79" if same else "differs from us_v77"))
            for m in h["object_maps"]:
                if maps[key][m] == maps["us_v77"][m]:
                    continue
                if key == "us_v80" and maps[key][m] == maps["jpn_v79"][m]:
                    notes.append((i, n["en"], key, f"object map {m}", "same data as jpn_v79"))
                    continue
                a, b = Counter(object_map(maps["us_v77"][m])), Counter(object_map(maps[key][m]))
                gone, come = a - b, b - a
                kinds = Counter(label[translation[o[0]]] for o in gone.elements())
                what = ", ".join(f"{c} {k}" for k, c in kinds.items())
                notes.append((i, n["en"], key, f"object map {m}",
                              f"removed: {what}" if not come else f"parameters or position changed: {what}"))
    used_maps = {m for h in headers for m in h["object_maps"]}
    free = [m for m in range(len(maps["us_v77"])) if m not in used_maps]
    counts = {m: len(object_map(maps["us_v77"][m])) for m in free}
    used_models = {h["model"] for h in headers}
    free_models = [m for m in range(len(models["us_v77"])) if m not in used_models]
    return f"""{GENERATED}
# Levels

All builds have the same {len(headers)} levels in the same order. Names come from bank 25, everything else from the
level headers in bank 23 (us_v77); `=` means the same text as English. The Japanese column is from jpn_v79, us_v80 and
pal_v80, whose name bank is identical; `-` is an empty string there. us_v77 and pal_v77 store the word `Japanese`
as a placeholder in {sum(n['jp'] == 'Japanese' for n in names)} of these slots and repeat the English name in the others.

- **Vehicles**: selectable vehicles, default in bold. `none (car)` means that no bit is set and the default is car.
- **Maps**: main object map (header offset 0xBA) + second object map with the collectables (0x36).
- **Music**: sequence id and name, see [audio.md](audio.md). `-` is id 0, silence.
- The type names are ours. "hub" (5) is also used by most cutscene levels.

{md_table(("Id", "English", "German", "French", "Japanese", "Type", "World", "Vehicles", "Laps", "Model", "Maps", "Music"), rows)}
## Differences between builds

us_v77 and pal_v77 are identical in all level banks, and so are us_v80 and pal_v80. No level header field that the
table shows differs in any build. What does differ from us_v77:

{md_table(("Id", "Level", "Build", "Data", "Difference"), notes)}
## Data no level header refers to

`level_load` takes model and map numbers only from the level header, so these are never loaded (all builds).

- Object maps: {", ".join(f"{m} ({c} placements)" if c else f"{m} (empty)" for m, c in counts.items())}
- Models: {", ".join(map(str, free_models))}
"""


def docs_objects(builds):
    a = builds["us_v77"]
    headers = [object_header(e) for e in a.entries("object_headers")]
    translation = unpack("512h", a["object_translation"])
    ids = {h: i for i, h in enumerate(translation)}
    used = {m for e in a.entries("level_headers") for m in level_header(e)["object_maps"]}
    placed, idle, scripted = Counter(), Counter(), Counter()
    for n, data in enumerate(a.entries("object_maps")):
        (placed if n in used else idle).update(translation[o[0]] for o in object_map(data))
        if n in used:   # the first Animation point of a path (order 0 at 0x11) names the object to spawn at 0x0C
            named = [unpack("h", o[4], 4)[0] for o in object_map(data) if o[0] == ids[133] and not o[4][9]]
            scripted.update(translation[i] for i in named if i != -1)
    rows = []
    for i, h in enumerate(headers):
        b = h["behaviour"]
        name = BEHAVIOURS[b] if b < len(BEHAVIOURS) else ""
        rows.append((i, ids[i], f"`{h['name']}`", b if b != 0xFF else -1, name, ("model", "sprite", "part", "", "texture")[h["model_type"]],
                     placed[i] or "", scripted[i] or "", idle[i] or ""))
    never = sum(not placed[i] and not scripted[i] for i in range(len(headers)))
    return f"""{GENERATED}
# Objects

{len(headers)} object headers (bank 34). The bank is identical in all five builds. The names are the ones stored in the
ROM at header offset 0x60: at most 15 characters, so some are cut off. The behaviour names are our labels.

- **Id**: index of the header. **Map id**: the 9-bit number object maps use, translated by bank 35. Each header has
  exactly one map id; the other {sum(t >= len(headers) for t in translation)} slots hold 512, which `spawn_object` turns into header 0.
- **Placed**: placements in us_v77 over all object maps that a level uses ({sum(placed.values())} in total). jpn_v79, us_v80 and
  pal_v80 differ only by the removals listed in [levels.md](levels.md).
- **Scripted**: number of `Animation` paths in those maps whose first point names the object as the one to spawn and move (cutscenes, props).
- **Spare**: placements in maps no level uses.
- {never} objects are neither placed nor scripted. That is not proof of being unused: racers, weapons, effects, sky domes and
  vehicle parts are spawned by code.

{md_table(("Id", "Map id", "Name", "Behaviour", "Label", "Drawn as", "Placed", "Scripted", "Spare"), rows)}"""


def docs_audio(builds):
    a = builds["us_v77"]
    sounds, tunes, samples = audio_names(a)
    mix = a.entries("audio")[AUDIO_PARTS.index("sequence_mix")]
    levels = {}
    for n, e in zip(level_names(a), a.entries("level_headers")):
        levels.setdefault(level_header(e)["music"], []).append(n["en"])
    seq_rows = [(i, t, len(s), mix[i * 3], mix[i * 3 + 1], ", ".join(levels.get(i, [])) if i else "")
                for i, (t, s) in enumerate(zip(tunes, sequences(a)))]
    table, links = sound_table(a), sample_links(a)
    last = max(i for i, n in enumerate(sounds) if n != "UNUSED")
    sound_rows = [(i, f"0x{i:X}", sounds[i], samples[e[0] - 1].removesuffix("_snd") if e[0] else "-", e[1], e[3], e[4])
                  for i, e in enumerate(table[:last + 1])]
    reached = {e[0] for e in table}
    engines = a.entries("audio")[AUDIO_PARTS.index("vehicle_sounds")]
    for r in range(len(engines) // 76):
        reached.update(unpack("2H", engines, r * 76))
    for n in sorted(reached):
        while n and links[n] not in reached:
            n = links[n]
            reached.add(n)
    spare = [f"{n} {samples[n - 1].removesuffix('_snd')}" for n in range(1, len(samples) + 1) if n not in reached]
    changed = [f"{i} {sounds[i]} ({x[5]} to {y[5]})" for i, (x, y) in
               enumerate(zip(table, sound_table(builds["us_v80"]))) if x != y]
    silent = sum(not e[0] and sounds[i] != "UNUSED" for i, e in enumerate(table))
    return f"""{GENERATED}
# Music and sounds

All names on this page are stored in the ROM (parts 4, 10 and 11 of bank 39, see [../assets.md](../assets.md)); no code
reads them. The audio bank is the same in all five builds except for one byte in each of two sound table entries: the
priority of {" and ".join(changed)} is raised from jpn_v79 on.

## Sequences

Volume (0-127) and tempo (beats per minute, 0 = as stored in the sequence) come from part 6. The tempo is only the base for later speed
changes: a sequence starts at the tempo stored in it. "Levels" lists the
level headers that select the sequence; cutscenes
and menus select theirs from code or objects.

{md_table(("Id", "Name", "Bytes", "Volume", "Tempo", "Levels"), seq_rows)}
## Sounds

{len(table)} sound ids, of which {last + 1} to {len(table) - 1} are named `UNUSED`. Pitch is in percent, range in world units.
A sample of `-` means sample number 0: the id exists but `sound_play` returns without playing anything. {silent} ids that have
a proper name are silent this way. C1 to C12 are the characters; only C1 to C10 exist in the game, and
the few C11 and C12 ids that are not silent play `wally_*` (walrus) samples.

{md_table(("Id", "Hex", "Name", "Sample", "Volume", "Pitch", "Range"), sound_rows)}
## Samples nothing refers to

{len(samples)} samples have a name. These {len(spare)} are not reached from the sound table, from the engine sound table or through the
links that chain echoes to a sample:

{", ".join(spare)}
"""


def cmd_docs():
    builds = {v: Assets(v) for v in VERSIONS}
    out = ROOT / "docs" / "data"
    out.mkdir(parents=True, exist_ok=True)
    for name, build in (("levels", docs_levels), ("objects", docs_objects), ("audio", docs_audio)):
        (out / f"{name}.md").write_text(build(builds), encoding="utf-8")
        print(f"docs/data/{name}.md")


# ---------------------------------------------------------------- commands

def slug(name):
    return re.sub(r"\W+", "_", name).strip("_").lower() or "unnamed"


def cmd_list(version):
    a = Assets(version)
    for i, (name, table) in BANKS.items():
        n = len(a.offsets(name)) - 1
        count = "" if n < 2 and table is None else f"{n} entries"
        print(f"{i:2} {name:26} {len(a.banks[i]):8} bytes  {count}")


def entry_names(assets, name):
    """Names for the entries of a bank, taken from whatever refers to them; {} if nothing does."""
    levels = [n["en"] for n in level_names(assets)]
    if name in ("level_names", "level_headers"):
        return dict(enumerate(levels))
    if name == "audio":
        return dict(enumerate(AUDIO_PARTS))
    if name == "fonts":
        return {i: cstring(e).decode("ascii") for i, e in enumerate(assets.entries(name))}
    if name == "game_text":
        return {n * 85 + i: f"{i} {lang}" for n, lang in enumerate(LANGUAGES) for i in range(85)}
    if name == "menu_text":
        return dict(enumerate(("en", "fr", "de", "jp")))
    if name == "ghosts":
        return {i: f"{levels[e[0]]} {VEHICLES[e[1]]}" for i, e in enumerate(assets.entries(name))}
    out = {}
    if name in ("level_models", "object_maps"):
        for level, e in zip(levels, map(level_header, assets.entries("level_headers"))):
            for n in [e["model"]] if name == "level_models" else e["object_maps"]:
                out.setdefault(n, []).append(level)
    objects = [object_header(e) for e in assets.entries("object_headers")]
    if name == "object_headers":
        return {i: h["name"] for i, h in enumerate(objects)}
    if name in ("object_models", "sprites", "animations"):
        for h in objects:
            if (h["model_type"] in (1, 2)) == (name == "sprites") and h["model_type"] != 4:
                for n in h["models"]:
                    out.setdefault(n, []).append(h["name"])
    if name == "animations":     # model m owns the animations first[m] to first[m + 1]
        count = len(assets.offsets("object_models")) - 1
        first = unpack(f"{count + 1}H", assets["animation_ids"])
        out = {a: [f"{m} #{i}" for m in out.get(n, [f"model {n}"])]
               for n in range(count) for i, a in enumerate(range(first[n], first[n + 1]))}
    return {n: ", ".join(dict.fromkeys(m)) for n, m in out.items()}


def bank_index(assets, number, details=None):
    """Contents of index.json. `details` maps an entry number to extra fields."""
    name = BANKS[number][0]
    data, base, offsets = assets.banks[number], assets.bank_offsets[number], assets.offsets(name)
    names, entries = entry_names(assets, name), []
    for n, (a, b) in enumerate(zip(offsets, offsets[1:]) if data else ()):
        entry = {"id": n, **({"name": names[n]} if n in names else {}), "rom_offset": f"{base + a:#x}", "size": b - a}
        packed = a if name in COMPRESSED else a + 0x20 if name.startswith("textures") and data[a + 0x1D] else None
        if packed is not None and b > a:
            entry["decompressed_size"] = struct.unpack_from("<I", data, packed)[0]
        entries.append({**entry, **(details or {}).get(n, {})})
    return {"bank": number, "name": name, "rom_offset": f"{base:#x}", "size": len(data), "entries": entries}


def extract_textures(a, name, write):
    details = {}
    for n, entry in enumerate(a.entries(name)):
        frames = texture_frames(entry)
        details[n] = {**frames[0][0], "frames": len(frames)}
        for f, (info, rgba) in enumerate(frames):
            if name == "textures_3d":   # stored bottom row first
                rgba = flip(rgba, info["width"])
            write(f"{n:04}{f'_{f:02}' if len(frames) > 1 else ''}.png", png(info["width"], info["height"], rgba))
    return details


def extract_sprites(a, name, write):
    """One picture per frame, all frames of a sprite on the same canvas so that they line up."""
    details = {}
    for n, (sprite, box, images) in enumerate(sprite_images(a)):
        x, y = sprite["anchor"]
        canvas = {"width": box[2] - box[0], "height": box[3] - box[1],
                  "anchor": [x - box[0], y - box[1]]} if box else None
        write(f"{n:03}.json", {"canvas": canvas, **sprite})
        details[n] = {"frames": len(images)}
        for f, image in enumerate(images):
            if image:           # a few sprites have no tiles at all
                write(f"{n:03}{f'_{f:02}' if len(images) > 1 else ''}.png", png(canvas["width"], canvas["height"], image))
    return details


def extract_menu_images(a, write):
    textures = a.entries("textures_2d")
    for name, tiles in menu_images(a):
        parts = [(x, y, textures[n][0], textures[n][1], texture_frames(textures[n])[0][1]) for n, x, y in tiles]
        _, _, width, height, rgba = compose(parts)
        write(f"images/{name}.png", png(width, height, rgba))
        write(f"images/{name}.json", [dict(zip(("texture", "x", "y"), t)) for t in tiles])


def cmd_extract(version):
    a = Assets(version)
    base = ROOT / "assets" / version / "banks"
    shutil.rmtree(base, ignore_errors=True)
    count = 0
    names = level_names(a)
    headers = [object_header(e) for e in a.entries("object_headers")]
    translation = unpack("512h", a["object_translation"])
    for i, (name, _) in BANKS.items():
        folder, raw, suffix, details = base / f"{i:02}_{name}", bool(a.banks[i]), {}, None

        def write(path, data):
            nonlocal count
            count += 1
            path = folder / path
            path.parent.mkdir(parents=True, exist_ok=True)
            if not isinstance(data, (bytes, str)):
                data = json.dumps(data, indent=1, ensure_ascii=False) + "\n"
            path.write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))

        if name in ("textures_2d", "textures_3d"):
            details, raw = extract_textures(a, name, write), False
        elif name == "sprites":
            details = extract_sprites(a, name, write)
        elif name == "game_text":
            raw = False
            for n, lang, body in game_text(a):
                write(f"{n:02}_{lang}.txt", body)
        elif name == "menu_text":
            raw = False
            for lang, strings in menu_text(a).items():
                write(f"{lang}.txt", "".join(f"{n:3} {s}\n" for n, s in enumerate(strings) if s is not None))
        elif name == "level_names":
            raw = False
            write("names.json", names)
        elif name == "japanese_fonts":
            for font, image in japanese_fonts(a).items():
                write(f"{font}.png", image)
        elif name == "fonts":
            write("fonts.json", ascii_fonts(a))
        elif name in ("hud_element_ids", "menu_element_ids"):
            write("elements.json", [{"kind": k, "number": n} for k, n in element_ids(a[name])])
            if name == "menu_element_ids":
                extract_menu_images(a, write)
        elif name == "audio":
            raw = False
            for n, (part, data) in enumerate(zip(AUDIO_PARTS, a.entries(name))):
                write(f"{n:02}_{part}.bin", data)
            for n, (data, label) in enumerate(zip(sequences(a), audio_names(a)[1])):
                write(f"sequences/{n:02}_{label}.bin", data)
            write("names.json", dict(zip(("sounds", "sequences", "samples"), audio_names(a))))
        elif name == "level_headers":
            write("headers.json", [{"name": n["en"], **level_header(e)} for n, e in zip(names, a.entries(name))])
            suffix = {n: "_" + slug(x["en"]) for n, x in enumerate(names)}
        elif name == "object_headers":
            write("headers.json", headers)
            suffix = {n: "_" + slug(h["name"]) for n, h in enumerate(headers)}
        elif name == "object_maps":
            for n, data in enumerate(a.entries(name)):
                write(f"{n:03}.json", [
                    {"object": o, "name": headers[translation[o]]["name"], "pos": pos, "params": rest.hex()}
                    for o, *pos, rest in object_map(data)])
        elif name == "misc":
            write("cheats.txt", "".join(f"{c[0]:16} {' / '.join(c[1:])}\n" for c in cheat_codes(a)))
        elif name == "ghosts":
            write("ghosts.json", [dict(zip(("level", "vehicle", "character", "_", "time_60ths", "nodes"),
                                           unpack("4BhH", e))) for e in a.entries(name)])
        for n, data in enumerate(a.entries(name) if raw else ()):
            write(f"{n:03}{suffix.get(n, '')}.bin", data)
        write("index.json", bank_index(a, i, details))
    print(f"{version}: {count} files in {base.relative_to(ROOT)}")


def main():
    args = sys.argv[1:]
    if args == ["docs"]:
        cmd_docs()
    elif len(args) == 2 and args[0] in ("list", "extract") and args[1] in (*VERSIONS, "all"):
        present = [v for v in VERSIONS if (ROOT / "baseroms" / f"{v}.z64").exists()]
        wanted = present if args[1] == "all" else [args[1]]
        if not wanted or not set(wanted) <= set(present):
            sys.exit(f"no ROM for {args[1]} in baseroms/; see tools/import_rom.py")
        for version in wanted:
            {"list": cmd_list, "extract": cmd_extract}[args[0]](version)
    else:
        sys.exit(f"{__doc__}\nversions: {', '.join(VERSIONS)}")


if __name__ == "__main__":
    main()
