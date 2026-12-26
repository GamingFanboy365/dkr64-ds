#!/usr/bin/env python3
"""Convert the asset banks of a DKR ROM for a little-endian machine. See docs/port/assets.md.

usage: convert_assets.py [<rom>] [<image>]      defaults: the first supported ROM in baseroms/, build/port/assets.bin

The image is the asset lookup table (u32 count, count + 1 u32 offsets) followed by the 50 banks. Every
field that the game reads as a 16 or 32-bit value is little-endian; bytes, strings, colours and pixels
stay as they are. Compressed entries are compressed again, so sizes and offsets differ from the ROM.

Layouts are written like struct format strings without alignment: B 1 byte, H 2 bytes, I 4 bytes.
"""
import hashlib
import re
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools"), str(Path(__file__).resolve().parent)]

from assets import BANKS, END, inflate, read_table, split_banks  # noqa: E402
from versions import BY_SHA1  # noqa: E402

SUPPORTED = ("pal_v80", "us_v80")
WIDTH = {"B": 1, "H": 2, "I": 4}

# ---------------------------------------------------------------- layouts (structs of game/include and game/src)

TEXTURE_HEADER = "6B3HI2B3H8B"
SPRITE = "4HI"
AI_BEHAVIOUR = "2I16B"
LEVEL_HEADER = "8BI40B8H16BH4BH2B6H4BH4B7I2H2B3H8BI2HIH8BH12B"  # 20: a table of bytes, see aitable_init
OBJECT_HEADER = "12IH4H4B10H38B"
OBJECT_LIGHT = "6BH4B6H"        # ObjectHeader24; the union at 8 is read as bytes
OBJECT_PARTICLE = "2I"
LEVEL_MODEL = "6I4HI2H2I4HI6HI"
SEGMENT = "7I3H6BH2BI2HIH2BI4B"
OBJECT_MODEL = "6I2HI5H2BI2H4B4I2HI2H4B"
TEXTURE_INFO = "I4B"
VERTEX = "3H4B"
TRIANGLE = "4B6H"
BATCH = "2B2H2BI"
BSP_NODE = "2H2BH"
PARTICLE = "2B5H2BHI4B"
PARTICLE_BEHAVIOUR = "5I14H4I8H3I2I6H4I6H3I4BI"
FONT = "32B4H24B32H64H" "768B"
JAPANESE_FONT = "8B2I"

BOOST = "27I2H4B3I"
LIGHT_LOOP = "4I4B"             # LevelHeader_70, MiscAssetObjectHeader24, ColorLoopEntry: the same data
# Misc entries by number. A pair is a head and the layout of the items that fill the rest. All others are bytes.
MISC = {
    **{n: "I" for n in (4, 8, 9, 10, 11, 17, 18, 22, *range(32, 46), *range(51, 57))},    # f32
    **{n: "H" for n in (19, 23, 24)},
    20: BOOST, 21: "4H2I",
    **{n: (LIGHT_LOOP, "4BI") for n in range(57, 64)},
    64: ("4HI", "2H"),          # PulsatingLightData
}
CHEATS = 65

# Parameters of object map entries that are wider than a byte, by behaviour: offsets of 16-bit fields.
ENTRY_FIELDS = {
    0x01: (0x8, 0xA, 0xC, 0xE),                     # racer
    0x03: (0x8,),                                   # fish
    0x08: (0x8, 0xA),                               # audio
    0x09: (0xA, 0xE), 0x13: (0xA, 0xE),             # audio line
    0x0F: (0xC, 0xE, 0x10),                         # fog changer
    0x1D: (0x8,),                                   # texture scroll
    0x21: (0xE, 0x10, 0x12, 0x14, 0x16, 0x18, 0x1A),  # RGBA light
    0x25: (0x8, 0xA, 0xC, 0xE, 0x12),               # weather
    0x2B: (0x8, 0xA),                               # lens flare
    0x2C: (0x8,),                                   # lens flare switch
    0x2F: (0x8, 0xA, 0xC, 0xE),                     # character flag
    0x31: (0xC, 0xE, 0x24),                         # animation path
    0x3B: (0xA, 0xC, 0xE),                          # wave generator
    0x3C: (0x8, 0xA, 0xC),                          # wave power
    0x3D: (0x8,),                                   # butterfly
    0x4B: (0xA,),                                   # bubbler
    0x69: (0x8, 0xA),                               # range trigger
    0x6D: (0x8,),                                   # frog
    0x70: (0x8, 0xA),                               # MIDI fade point
    0x76: (0x8,),                                   # MIDI channel set
}

# ---------------------------------------------------------------- swapping


def layout(text, cache={}):
    """(size, [(offset, width) of every field wider than a byte])"""
    if text not in cache:
        fields, pos = [], 0
        for count, kind in re.findall(r"(\d*)([BHI])", text):
            for _ in range(int(count or 1)):
                if WIDTH[kind] > 1:
                    fields.append((pos, WIDTH[kind]))
                pos += WIDTH[kind]
        cache[text] = pos, fields
    return cache[text]


class Swapper:
    """A block of big-endian data that is converted field by field. Values are read from the original."""

    def __init__(self, data):
        self.src, self.out, self.done = data, bytearray(data), bytearray(len(data))

    def u32(self, offset):
        return struct.unpack_from(">I", self.src, offset)[0]

    def s16(self, offset):
        return struct.unpack_from(">h", self.src, offset)[0]

    def array(self, start, count, text):
        """Convert `count` structs. Every byte may belong to one struct only."""
        size, fields = layout(text)
        end = start + size * count
        if start < 0 or count < 0 or end > len(self.src):
            raise ValueError(f"{count} x {text} at {start:#x} do not fit into {len(self.src):#x} bytes")
        if any(self.done[start:end]):
            raise ValueError(f"{count} x {text} at {start:#x} overlap other data")
        self.done[start:end] = b"\1" * (end - start)
        for offset, width in fields:
            for i in range(width):
                self.out[start + offset + i:end:size] = self.src[start + offset + width - 1 - i:end:size]
        return self

    def fill(self, start, text):
        """Convert as many structs as there are up to the end."""
        size = layout(text)[0]
        if (len(self.src) - start) % size:
            raise ValueError(f"{len(self.src) - start:#x} bytes are not a multiple of {text}")
        return self.array(start, (len(self.src) - start) // size, text)

    def result(self):
        return bytes(self.out)


def filled(data, text):
    return Swapper(data).fill(0, text).result()


# ---------------------------------------------------------------- compression

class InPlaceError(Exception):
    pass


def margin(stream, size, start):
    """The loaders put the compressed data at the end of the output buffer and unpack over it. With the
    stream at `start` relative to the output, return the smallest distance between the end of the output
    and the first unread input byte. Negative: input is overwritten before it is read.

    After feeding k input bytes zlib has produced everything those bytes define, so a decoder that has
    written that much has read at least k bytes. Checked in steps, and byte by byte where it is close."""
    def walk(step):
        z, out, worst = zlib.decompressobj(-15), 0, size
        for k in range(0, len(stream), step):
            out += len(z.decompress(stream[k:k + step]))
            if step == 1 and k + 1 == len(stream):
                break                                   # nothing left to read
            unread = k + 1 if step == 1 else k          # which byte of a longer chunk was needed is not known
            worst = min(worst, start + unread - out)
        return worst
    worst = walk(64)
    return worst if worst >= 256 else walk(1)      # exact where it matters


def deflate(data, level):
    z = zlib.compressobj(level, zlib.DEFLATED, -15, 9)
    return z.compress(data) + z.flush()


def rzip(data, start_of, align=4):
    """Compress `data` as rzip: u32 LE size, 09, raw deflate, zeros up to a multiple of `align` bytes.
    `start_of(length)` gives the worst position of the stream relative to the output for an entry of that length."""
    for level in range(9, 0, -1):
        stream = deflate(data, level)
        entry = struct.pack("<IB", len(data), 9) + stream
        entry += bytes(-len(entry) % align)
        gap = margin(stream, len(data), start_of(len(entry)) + 5)
        if gap >= 0:
            return entry, gap, level
    raise InPlaceError(f"no compression level is safe to unpack in place ({len(data):#x} bytes)")


# Position of a compressed entry relative to the output, from the loader in each case.
LEVEL_MODEL_MAX_SIZE = 0x82A00  # tracks.c


def model_start(unpacked):
    return lambda length: unpacked + 0x80 - length                  # object_model_init and model_anim_init


def map_start(unpacked):
    return lambda length: unpacked - length + 0x20                  # track_spawn_objects


def level_start(unpacked):
    return lambda length: LEVEL_MODEL_MAX_SIZE - length - 15        # generate_track rounds down to 16


def texture_start(unpacked):
    # load_texture: 0x20 more than the output, the entry has 0x20 bytes before the stream, rounded down to 16
    return lambda length: unpacked + 0x20 - (length + 0x20) - 15 + 0x20


# ---------------------------------------------------------------- entries

def texture_block(data):
    """All frames of an unpacked texture: only the headers are converted, pixels keep the N64 byte order."""
    s, pos, count = Swapper(data), 0, data[0x12]
    for _ in range(count):
        s.array(pos, 1, TEXTURE_HEADER)
        size = s.s16(pos + 0x16)
        if not size and count == 1:     # many single images do not state their size
            size = len(data)
        pos += size
    if pos - len(data) not in range(0, 16):     # sizes are multiples of 16, the pixels may end before that
        raise ValueError(f"frames of {pos} bytes in a texture of {len(data)}")
    return s.result()


def texture(entry, stats):
    if not entry[0x1D]:
        return texture_block(entry)
    head = Swapper(entry[:0x20]).fill(0, TEXTURE_HEADER).result()
    data = texture_block(inflate(entry, 0x20))
    return head + pack(data, texture_start, stats)


def pack(data, start, stats):
    entry, gap, level = rzip(data, start(len(data)))
    stats["margins"].append(gap)
    stats["levels"][level] = stats["levels"].get(level, 0) + 1
    return entry


def sprite(data):
    return Swapper(data).array(0, 1, SPRITE).result()


def menu_text(data, count):
    return Swapper(data).array(0, count, "I").result()


def object_header(data):
    s = Swapper(data).array(0, 1, OBJECT_HEADER)
    for pointer, count, text in ((0x10, 0x55, "I"), (0x14, 0x56, "I"), (0x18, 0x56, "B"),
                                 (0x1C, 0x57, OBJECT_PARTICLE), (0x24, 0x5A, OBJECT_LIGHT)):
        count = struct.unpack_from("b", data, count)[0]
        if count > 0:
            s.array(s.u32(pointer), count, text)
    return s.result()


def object_map(data, behaviour):
    if not data:
        return data
    s = Swapper(data).array(0, 1, "4I")
    pos, end = 0x10, 0x10 + s.u32(0)
    while pos < end:
        length = data[pos + 1] & 0x3F
        if length < 8:
            raise ValueError(f"object map entry of {length} bytes")
        s.array(pos + 2, 3, "H")
        for field in ENTRY_FIELDS.get(behaviour[data[pos] | (data[pos + 1] & 0x80) << 1], ()):
            if field + 2 <= length:
                s.array(pos + field, 1, "H")
        pos += length
    return s.result()


def mesh(s, vertices, triangles, batches, counts):
    for start, count, text in zip((vertices, triangles, batches), (*counts[:2], counts[2] + 1),
                                  (VERTEX, TRIANGLE, BATCH)):
        s.array(start, count, text)


def level_model(data):
    s = Swapper(data).array(0, 1, LEVEL_MODEL)
    textures, segments, boxes, _, _, bsp = (s.u32(4 * i) for i in range(6))
    count = s.s16(0x1A)
    s.array(textures, s.s16(0x18), TEXTURE_INFO).array(segments, count, SEGMENT)
    s.array(boxes, count, "6H").array(bsp, count - 1, BSP_NODE)
    for o in range(segments, segments + 0x44 * count, 0x44):
        counts = [s.s16(o + x) for x in (0x1C, 0x1E, 0x20)]
        mesh(s, s.u32(o), s.u32(o + 4), s.u32(o + 0xC), counts)
        s.array(s.u32(o + 0x14), counts[1], "4H")
    return s.result()


def object_model(data):
    s = Swapper(data).array(0, 1, OBJECT_MODEL)
    counts = [s.s16(o) for o in (0x24, 0x26, 0x28)]
    s.array(s.u32(0), s.s16(0x22), TEXTURE_INFO)
    mesh(s, s.u32(4), s.u32(8), s.u32(0x38), counts)
    for pointer, count in ((0x14, 0x18), (0x1C, 0x20)):
        if s.s16(count):
            s.array(s.u32(pointer), s.s16(count), "H")
    if s.s16(0x4A):
        s.array(s.u32(0x4C), counts[0], "H")
    return s.result()


def animation(data, vertices):
    """The first keyframe holds s16 offsets, the others s8. The 12-byte heads of later keyframes may start at
    an odd address, which is why obj_animate assembles them from bytes; here they are little-endian."""
    s = Swapper(data).array(0, 1, "I6H").array(16, vertices * 3, "H")
    pos = 16 + vertices * 6
    for _ in range(s.u32(0) - 1):
        s.array(pos, 6, "H")
        pos += 12 + vertices * 3
    if pos > len(data):
        raise ValueError("keyframes do not fit into the animation")
    return s.result()


def misc(entry, number):
    if number == CHEATS:
        return cheats(entry)
    text = MISC.get(number)
    if text is None:
        return entry
    if isinstance(text, tuple):
        return Swapper(entry).array(0, 1, text[0]).fill(layout(text[0])[0], text[1]).result()
    return filled(entry, text)


# Cheats: the bit pairs of every 4 bytes are transposed and each pair is swapped (decrypt_magic_codes).
def decrypt(data):
    out = bytearray()
    for i in range(0, len(data), 4):
        for shift in (6, 4, 2, 0):
            v = 0
            for b in data[i:i + 4]:
                v = v << 2 | b >> shift & 3
            out.append((v & 0xAA) >> 1 | (v & 0x55) << 1)
    return bytes(out)


def encrypt(data):
    """Transposing and swapping pairs are both their own inverse and do not depend on the order."""
    return decrypt(data)


def cheats(entry):
    """decrypt_magic_codes works on bytes, so the converted table is encrypted the same way: u16 count, u16
    offsets of code, name and Japanese name, strings."""
    clear = decrypt(entry)
    if encrypt(clear) != entry:
        raise ValueError("cheat table")
    first, = struct.unpack_from(">H", clear, 2)     # the strings follow the offsets
    count, = struct.unpack_from(">H", clear)
    if first % 2 or (first - 2) % (2 * count):
        raise ValueError("cheat table")
    return encrypt(Swapper(clear).array(0, first // 2, "H").result())


def japanese_fonts(table, data):
    s = Swapper(data)
    starts = [struct.unpack_from(">2I", table, i + 8) for i in range(0, len(table), 16)]
    for (start, stride), end in zip(starts, [x for x, _ in starts[1:]] + [len(data)]):
        for glyph in range(start, end - stride + 1, stride):
            s.array(glyph, 1, "2I")
    return s.result()


# ---------------------------------------------------------------- banks

def audio(banks):
    """Banks 38 and 39 are converted by convert_audio.py."""
    try:
        from convert_audio import convert_audio
    except ModuleNotFoundError as e:
        if e.name != "convert_audio":
            raise
        print("warning: no tools/port/convert_audio.py, the audio bank stays big-endian", file=sys.stderr)
        return filled(banks[38], "I"), banks[39]
    table, data = convert_audio(banks[38], banks[39])
    return bytes(table), bytes(data)


def convert(banks):
    """[bank] big-endian -> ([bank] converted, statistics per compressed bank)"""
    number = {name: i for i, (name, _) in BANKS.items()}
    out, stats = list(banks), {}
    raw = lambda name: banks[number[name]]

    def entries(name, unit=1):
        table = read_table(raw(name + "_table"))
        table = [x & 0xFFFFFF for x in table]
        return [raw(name)[a * unit:b * unit] for a, b in zip(table, table[1:])]

    def put(name, parts):
        """Entries whose size did not change: the table stays valid."""
        data = b"".join(parts)
        if [len(p) for p in parts] != [len(p) for p in entries(name, 4 if name == "misc" else 1)]:
            raise ValueError(f"{name}: sizes changed")
        out[number[name]] = data + raw(name)[len(data):]

    def put_packed(name, parts):
        """Compressed entries: write a new table."""
        table, data = [0], bytearray()
        for p in parts:
            data += p
            table.append(len(data))
        out[number[name]] = bytes(data) + bytes(-len(data) % 16)
        words = struct.pack(f"<{len(table) + 1}I", *table, END)
        old = raw(name + "_table")
        if len(words) > len(old):
            raise ValueError(f"{name}: table too long")
        out[number[name + "_table"]] = words + filled(old[len(words):], "I")

    def new(name):
        return stats.setdefault(name, {"margins": [], "levels": {}})

    for i, (name, _) in BANKS.items():      # tables of offsets; the special ones have the same layout
        if name.endswith("_table") and name not in ("japanese_fonts_table", "ghosts_table", "audio_table"):
            out[i] = filled(banks[i], "I")
    for name in ("hud_element_ids", "menu_element_ids", "animation_ids", "object_translation", "particle_sprite_ids"):
        out[number[name]] = filled(raw(name), "H")
    out[number["weather_ids"]] = filled(raw("weather_ids"), "I")

    put("ai_behaviour", [filled(e, AI_BEHAVIOUR) for e in entries("ai_behaviour")])
    put("sprites", [sprite(e) for e in entries("sprites")])
    put("misc", [misc(e, n) for n, e in enumerate(entries("misc", 4))])
    put("level_headers", [filled(e, LEVEL_HEADER) for e in entries("level_headers")])
    headers = entries("object_headers")
    put("object_headers", [object_header(e) for e in headers])
    put("particles", [filled(e, PARTICLE) for e in entries("particles")])
    put("particle_behaviours", [filled(e, PARTICLE_BEHAVIOUR) for e in entries("particle_behaviours")])

    # Bank 9 starts with the number of strings per language, then the offsets of the languages.
    count, *offsets = read_table(raw("menu_text_table"))
    text = b"".join(menu_text(raw("menu_text")[a:b], count) for a, b in zip(offsets, offsets[1:]))
    out[number["menu_text"]] = text + raw("menu_text")[len(text):]

    fonts = Swapper(raw("fonts")).array(0, 1, "I")
    out[number["fonts"]] = fonts.array(4, fonts.u32(0), FONT).result()
    out[number["japanese_fonts_table"]] = filled(raw("japanese_fonts_table"), JAPANESE_FONT)
    out[number["japanese_fonts"]] = japanese_fonts(raw("japanese_fonts_table"), raw("japanese_fonts"))

    ghosts = raw("ghosts_table")
    out[number["ghosts_table"]] = filled(ghosts, "4BI")
    used = [struct.unpack_from(">I", ghosts, i + 4)[0] for i in range(0, len(ghosts), 8)]
    data = b"".join(Swapper(raw("ghosts")[a:b]).array(0, 1, "4B2H").fill(8, "H").result()
                    for a, b in zip(used, used[1:]) if b != END)
    out[number["ghosts"]] = data + raw("ghosts")[len(data):]

    for name in ("textures_3d", "textures_2d"):
        put_packed(name, [texture(e, new(name)) for e in entries(name)])

    translation = struct.unpack(f">{len(raw('object_translation')) // 2}h", raw("object_translation"))
    behaviour = [headers[t][0x54] if 0 <= t < len(headers) else None for t in translation]
    put_packed("object_maps", [pack(object_map(inflate(e), behaviour), map_start, new("object_maps")) if e else b""
                               for e in entries("object_maps")])
    put_packed("level_models", [pack(level_model(inflate(e)), level_start, new("level_models"))
                                for e in entries("level_models")])

    models = [inflate(e) for e in entries("object_models")]
    put_packed("object_models", [pack(object_model(m), model_start, new("object_models")) for m in models])
    first = struct.unpack(f">{len(raw('animation_ids')) // 2}h", raw("animation_ids"))
    vertices = {n: struct.unpack_from(">h", m, 0x4A)[0]
                for m, a, b in zip(models, first, first[1:]) for n in range(a, b)}
    put_packed("animations", [pack(animation(inflate(e), vertices[n]), model_start, new("animations"))
                              for n, e in enumerate(entries("animations"))])

    out[number["audio_table"]], out[number["audio"]] = audio(banks)
    return out, stats


def build(banks):
    """The image: lookup table and banks, each bank a multiple of 16 bytes long like in the ROM."""
    offsets, data = [0], bytearray()
    for bank in banks:
        data += bank + bytes(-len(bank) % 16)
        offsets.append(len(data))
    return struct.pack(f"<{len(offsets) + 1}I", len(banks), *offsets) + data


def load(path):
    """The big-endian banks of a supported ROM."""
    rom = Path(path).read_bytes()
    version = BY_SHA1.get(hashlib.sha1(rom).hexdigest())
    if version is None or version.key not in SUPPORTED:
        sys.exit(f"{path}: {'unknown ROM' if version is None else version.key}; need one of {', '.join(SUPPORTED)} "
                 "as a big-endian .z64, see README.md")
    return split_banks(rom, version.assets)


def supported_rom():
    found = [p for p in (ROOT / "baseroms" / f"{v}.z64" for v in SUPPORTED) if p.exists()]
    if not found:
        sys.exit(f"no {' or '.join(f'{v}.z64' for v in SUPPORTED)} in baseroms/; run 'make roms' after adding your dump")
    return found[0]


def main():
    if len(sys.argv) > 3 or "-h" in sys.argv or "--help" in sys.argv:
        sys.exit(__doc__.strip())
    rom = sys.argv[1] if len(sys.argv) > 1 else supported_rom()
    image = Path(sys.argv[2] if len(sys.argv) > 2 else ROOT / "build/port/assets.bin")
    banks, stats = convert(load(rom))
    data = build(banks)
    image.parent.mkdir(parents=True, exist_ok=True)
    image.write_bytes(data)
    for name, s in stats.items():
        print(f"{name:14} {len(s['margins']):5} compressed entries, in-place margin at least {min(s['margins'])} bytes, "
              f"zlib levels {s['levels']}")
    print(f"{image}: {len(data)} bytes")


if __name__ == "__main__":
    main()
