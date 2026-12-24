# Asset banks

How the 10 to 11 MB of the ROM that are not code are organised. Everything here was checked by decoding the data of all five
builds with [`tools/assets.py`](../tools/assets.py), which is also the most precise description of each format. Bring your
own ROMs (see `tools/import_rom.py`); the output goes to `assets/<version>/banks/`, which git ignores.

```bash
.venv/bin/python tools/assets.py list us_v77      # banks, sizes, entry counts
.venv/bin/python tools/assets.py extract us_v77   # or `all`
.venv/bin/python tools/assets.py docs             # regenerates docs/data/, needs all five ROMs
```

Generated tables: [levels](data/levels.md), [objects](data/objects.md), [music and sounds](data/audio.md).

## What `extract` writes

One folder per bank, `<NN>_<name>/`. All 50 have an `index.json` with the id, ROM offset, size, decompressed size and, where
something in the ROM names the entry or refers to it by name, the name of every entry.

| Data | Output |
|---|---|
| Textures | PNG, one per animation frame |
| Sprites | assembled PNG per frame, all frames of a sprite on the same canvas; JSON with tiles, positions and anchor |
| Menu pictures made of several textures | assembled PNG and JSON in `18_menu_element_ids/images/` |
| Japanese fonts | PNG sheet; the other fonts are JSON that refers to 2D textures |
| Text boxes, subtitles, menu text, cheats | TXT |
| Level names, level headers, object headers, object maps, ghosts, HUD and menu lists | JSON |
| Audio | the 12 parts and the 66 sequences as BIN, all names as JSON |
| Everything not fully decoded (models, animations, particles, misc, headers, tables) | decompressed BIN, one per entry |

## The lookup table

Directly after the boot segment (`Version.assets` in `tools/versions.py`): a u32 bank count (50), 51 u32 offsets, then the
banks. Offsets are relative to the end of this table. `pi_init` keeps it in RAM; `asset_table_load` loads a whole bank,
`asset_load` a part of one, `asset_rom_offset` returns the ROM address of a part.

Large banks come in pairs: the data and a table of u32 offsets into it. The offset after the last entry is the end of the
data and `FFFFFFFF` ends the table, so a table with N + 1 offsets has N entries.

## Contents

`us_v77` and `pal_v77` contain identical assets, and so do `us_v80` and `pal_v80`. `jpn_v79` equals the v80 pair except for
banks 20, 21, 26 and 27 (a few level edits, see [levels](data/levels.md#differences-between-builds)). So two columns are enough
for the entry counts of the five builds. `=` marks banks that are byte-identical in all five.

| Bank | Contents | us_v77, pal_v77 | jpn_v79, us_v80, pal_v80 | Loaded by |
|---|---|---|---|---|
| 0 / 1 | Computer player behaviour, 24 bytes each / table | 10 | = | `aitable_init` |
| 2 / 3 | Textures for models ("3D"), mostly compressed / table | 1401 | 1416 | `load_texture` / `tex_init_textures` |
| 4 / 5 | Textures for sprites, fonts and menus ("2D"), compressed / table | 906 | 916 | `load_texture` / `tex_init_textures` |
| 6 / 7 | Text boxes and subtitles / table | 255 (85 x 3 languages) | 340 (85 x 4) | `set_current_text` |
| 8 / 9 | Menu text / table | 4 languages x 186 strings | 4 languages x 192 | `load_menu_text` |
| 10 / 11 | Full-screen images / table | 0 | = | `screenimage_load` (no call to it) |
| 12 / 13 | Sprites / table | 193 | 193 | `tex_load_sprite` / `tex_init_textures` |
| 14 | Palettes for colour-indexed textures | 0 | = | `load_texture` |
| 15 / 16 | Miscellaneous game data / table, **in 32-bit words** | 70 | 70 | `allocate_object_pools`, read with `get_misc_asset` |
| 17 | HUD element ids | 70 | = | `hud_init` |
| 18 | Menu element ids | 95 | 106 | `menu_asset_load` |
| 19 | Weather texture and sprite ids, s32 up to -1 | 6 | = | `weather_init` |
| 20 / 21 | Table / object maps, compressed | 138 | 138 | `track_spawn_objects` |
| 22 / 23 | Table / level headers | 65 | 65 | `level_load`, `level_global_init` |
| 24 / 25 | Table / level names | 65 | 65 | `level_global_init`, read with `level_name` |
| 26 / 27 | Table / level models, compressed | 55 | 55 | `generate_track` |
| 28 / 29 | Table / object models, compressed | 390 | = | `allocate_object_model_pools` / `object_model_init` |
| 30 | First animation of every object model, u16 | 391 | = | `allocate_object_model_pools` |
| 31 / 32 | Table / animations, compressed | 470 | = | `allocate_object_model_pools` / `model_anim_init` |
| 33 / 34 | Table / object headers | 304 | = | `allocate_object_pools` / `load_object_header` |
| 35 | Map id to object header, s16 | 512 | = | `allocate_object_pools` |
| 36 / 37 | Empty table / nothing | 0 | = | nothing |
| 38 / 39 | Table / audio | 12 parts | 12 parts | `audio_init`, `racer_sound_init`, `amCreateAudioMgr`, `music_sequence_init` |
| 40 / 41 | Table / particle descriptors, 24 bytes | 70 | = | `init_particle_assets` |
| 42 / 43 | Table / particle behaviours, 160 bytes | 75 | 75 | `init_particle_assets` |
| 44 | Fonts | 4 | 4 | `load_fonts` |
| 45 / 46 | Table / Japanese fonts | 1 | 4 | only jpn_v79: `jpfont_init`, `jpfont_load_glyph` |
| 47 | Sprite ids for particles, s16 up to -1 | 12 | = | `init_particle_buffers` |
| 48 / 49 | Table / T.T. ghosts | 20 | = | `timetrial_load_staff_ghost` / `load_tt_ghost` |

The loaders were read off the bank numbers passed to the `asset_*` calls in the disassembly of every build. The pairs of bank and
function are the same in all of them, apart from the Japanese font loader.

## Compression

Rare's "rzip": u32 **little-endian** output size, one byte `09`, then a raw deflate stream. `gzip_inflate` skips the 5 bytes and
`gzip_size_uncompressed` reads the size. Object maps, both kinds of models and animations are compressed as a whole. Textures
keep their first 0x20 bytes uncompressed and the stream starts at 0x20; it unpacks to the *whole* texture, header included.
Eight 3D textures are not compressed.

## Textures (banks 2, 4)

A 0x20-byte header, then the pixels. An animated texture repeats header and pixels for every frame. `load_texture` takes the 3D
bank if bit 15 of the number is set.

| Offset | Type | Meaning |
|---|---|---|
| 0x00, 0x01 | u8 | width, height in pixels |
| 0x02 | u8 | low nibble: 0 RGBA32, 1 RGBA16, 2 I8, 3 I4, 4 IA16, 5 IA8, 6 IA4 (7 and 8 would be CI4 and CI8); high nibble: render mode |
| 0x03, 0x04 | s8 | position of this piece inside a sprite |
| 0x05 | u8 | reference count, 1 in the ROM |
| 0x06 | u16 | flags: 0x40 and 0x80 clamp S and T, 0x400 interlaced |
| 0x12 | u8 | number of frames |
| 0x14 | u16 | delay between frames |
| 0x16 | u16 | size of this frame with its header |
| 0x1D | u8 | 1 = compressed |

- *Interlaced*: in odd lines the two 32-bit halves of each 64-bit word are swapped (64-bit halves of 128 bits for RGBA32), the order
  the RDP wants when a texture is loaded as one block. The tool undoes it.
- Model textures are stored bottom row first, 2D textures top row first. The tool writes both upright.
- Colour-indexed formats are supported by `load_texture`, but no texture in any build uses them and the palette bank is empty.
- From jpn_v79 on, 2D textures 394 to 403 are ten slices of the Japanese title logo and everything after them moved up by 10, so
  the numbers in banks 12, 18 and 44 changed as well. 3D textures 211, 730, 799, 847 and 897 have new contents (the first four are
  smaller versions of the same picture) and 1401 to 1415 were appended.

## Sprites (bank 12)

s16 first 2D texture, s16 frame count, s16 x and y of the anchor, s32 0, then frame count + 1 bytes: frame *i* consists of the
textures from byte *i* up to byte *i* + 1, counted from the first. There is no layout table: each texture header holds the position of
its tile, with y pointing down, and `tex_load_sprite` builds one quad per tile relative to the anchor. 82 frames have more than one tile.
Neighbouring tiles share a row. Those 5523 shared pixels are identical in both tiles, which confirms the positions. Five sprites
have frames without any tile, which draw nothing.

**HUD and menu elements** (banks 17, 18) are s16 numbers up to -1. The top two bits select the kind, the rest is the number: 0xC000 2D
texture, 0x8000 sprite, 0x4000 object (map id), 0 object model (`menu_asset_load`).

**Menu pictures.** The positions of multi-texture menu pictures are tables of {u32 0, s16 x, s16 y} in `.data`; the game fills in the texture
pointer. The tool finds them by content because their address differs per build:

| Picture | Tiles | us_v77 | pal_v77 | jpn_v79 | us_v80 | pal_v80 |
|---|---|---|---|---|---|---|
| Title logo | 11 | 800DF7DC | 800DF86C | 800E118C | 800DFD5C | 800DFDEC |
| Vehicle and time trial icons (5 tables) | 2 | 800E045C | 800E04EC | 800E1EBC | 800E09DC | 800E0A6C |
| World backgrounds of the ghost menu (5 tables) | 10 | 800E153C | 800E15CC | 800E2F9C | 800E1ABC | 800E1B4C |

The menu elements of the logo are listed in the 24 bytes before its table: 80 to 90, or 91 to 101 in jpn_v79. Both logos are present in
jpn_v79, us_v80 and pal_v80, so each of these contains one it does not show. For the other pictures the code chooses the elements.

### Sprites nothing refers to

In us_v77 all 13 calls of `tex_load_sprite` take the number from data: object headers, HUD and menu elements, particle descriptors, bank 47,
weather ids, misc entry 20 (boost flames) or the minimap of a level model. No such data refers to these sprites:

- 7, 9, 11: outlines of three tracks, in the style of the minimaps around them
- 54 rainbow, 58 round black fuzzy creature, 65 "LAP", 66 slash, 68 digits, 88 eight portraits, 99 string of a balloon
- 124 water lily, 131 torch with eyes, 132 red ball, 134 sign "Ancient Lake", 139 sign "EXIT", 140 traffic light
- 152 and 153 red and blue balloon with a present, 159 gold coin with the Rare logo, 187 tiles with the letters R, A, E
- 160 blue strip, 175 burst of spray, 178 green burst (descriptions of these three are guesses)

Sprite 95 is a "PRO-AM 64" logo on a chequered flag. It is HUD element 40; whether it is ever drawn was not examined here.

## Text

Strings end with 0. Bytes below 0x80 are ASCII. A byte with bit 7 set starts a two-byte glyph number (`(a & 0x7F) << 8 | b`) for the
Japanese fonts of jpn_v79. The 256 glyphs are digits, capitals and punctuation, both kana sets and lower case letters; there are no
kanji. The table in the tool was checked against the glyph images.

**Level names** (bank 25): four strings per level in the order English, German, French, Japanese.

**Menu text** (bank 8). Bank 9 holds the number of strings, then the offsets of English, French, German and Japanese. Each language starts
with a table of u32 offsets relative to itself, `FFFFFFFF` for a missing string. In us_v77 and pal_v77 all Japanese entries are missing.
us_v80 and pal_v80 contain the complete Japanese text of jpn_v79 in all three text banks, but not the code that loads the Japanese fonts.

**Text boxes and subtitles** (bank 6). Message *n* of a language is entry *n* + 85 x (0 English, 1 German, 2 French, 3 Japanese). The top
byte of the offset in bank 7 is 0x80 for subtitles and 0 for text boxes.

- Subtitle line: u8 number + 1, RGB, u8 opacity, u8 font, u8 flags, u8 time in 1/10 s, string. Then 0x0A continues with a second line on
  the same screen, 0x0C starts the next screen and 0 ends the message. All subtitles of us_v77 begin with `01 FF FF FF FF 01 04`.
- Text box: strings, and commands below 0x20. 1 new page; 2 end; 3 font; 4 box (left, top, right, bottom); 5 colour RGBA; 6 alignment (0
  centred, else left); 7 x position; 8 vertical skip; 9 line height; 10 close after so many seconds; 11 allow (1) or ignore (0) buttons;
  12 with a nonzero value pauses the game while the box is shown (`gTextPausesGame`); no message of the five builds uses it. Commands 3 to 12 are handled by `parse_text_commands` (us_v77).

**Fonts** (bank 44): u32 count, then 0x400 bytes per font: name (0x00), fixed width, line height, width of a space, tab width (s16 from
0x20), up to 32 2D texture ids (s16 from 0x40), and from 0x100 eight bytes for each of the 96 ASCII characters: texture index, advance, x and
y offset, u, v, width, height. The fonts are FunFont, SmallFont, BigFont and SubtitleFont. The 24 bytes at 0x28 hold scraps of unrelated
text, for example `dwise/seq_sample`, `dsmith/models/darkmoon` and `$SKYDOME FREE dome1`, probably left in the memory of the build tool; the
scraps of the last two fonts differ from jpn_v79 on.

**Japanese fonts** (banks 45, 46) exist in two incompatible forms:

- jpn_v79, us_v80, pal_v80: four fonts. 16 bytes each in bank 45: cell width at 1, cell height at 2, u32 offset at 8, u32 bytes per glyph at
  12. A glyph is s32 offset of the image, s32 offset of an I4 opacity image or -1, two texture formats (u8), four margins, spacing and a pad
  byte. Cells are 16x14, 16x16, 32x28 and 16x12 pixels.
- us_v77, pal_v77: one 192-pixel wide 4-bit image that uses only the values 0 and 1, 976 cells of 12x12, stored bottom row first. It includes a
  large set of kanji. No code in these builds loads it. The kanji read like military briefings, which suggests a set prepared for a
  different game; that is a guess.

## Levels

**Header** (bank 23, 0xC8 bytes)

| Offset | Type | Meaning |
|---|---|---|
| 0x00 | s8 | world |
| 0x34, 0x38 | s16 | level model, sky object (map id) |
| 0xBA, 0x36 | s16 | main object map, second object map |
| 0x3A | 5 x s16 | fog near, far, red, green, blue |
| 0x4B, 0x4C | u8 | laps, race type |
| 0x4D, 0x4E | u8 | default vehicle, selectable vehicles (1 car, 2 hovercraft, 4 plane) |
| 0x52, 0x54 | u8, u16 | sequence, mask of its channels |
| 0x74 | 7 x s32 | misc entries or -1 |
| 0x90 | s16 | first of the weather settings |
| 0x9C | s8 | field of view |
| 0xB8 | s8 | boss race |

Nearly every header differs between v77 and the later builds, but only in the bytes 0x53, 0x72, 0x73, 0xA8 to 0xAB, 0xB9 and 0xC4 to 0xC7. They
look like padding that was never cleared (`level_load` zeroes 0xA8 and 0xAA).

**Object map** (bank 21): u32 size of the entries, 12 zero bytes, then the entries. Entry: u8 object id, u8 size, s16 x, y, z, then
parameters that depend on the behaviour. The low 6 bits of the size are the length in bytes, its top bit is bit 8 of the object id.
`spawn_object` translates the id with bank 35. Entries 81 and 99 have no data at all. An `Animation` entry names the object to spawn at 0x0C (s16).

**Model** (bank 27): u32 offsets of textures 0x00, segments 0x04, bounding boxes 0x08, visibility bits 0x10, BSP tree 0x14; s16 texture count
0x18, s16 segment count 0x1A, s32 minimap sprite 0x20, file size 0x48. A segment (0x44 bytes) has the offsets of vertices 0x00, triangles 0x04
and batches 0x0C and their s16 counts at 0x1C, 0x1E and 0x20. The meaning of 0x10 and 0x14 is taken from how the code uses them, not verified here.

Parts common to both kinds of models: texture reference 8 bytes (s32 3D texture, u8 width, height, format, surface type); vertex 10 bytes
(s16 x, y, z, RGBA); triangle 16 bytes (flags, three vertex numbers, three pairs of s16 texture coordinates); batch 12 bytes (u8 texture or
0xFF, u8, s16 first vertex, s16 first triangle, u8, u8, u32 flags), with one extra batch that marks the end of the last one.

## Objects

**Header** (bank 34): f32 scale 0x0C, u32 offset of the s32 model ids 0x10, s16 draw distance 0x4E, u8 kind 0x53, u8 behaviour 0x54, u8 number of
model ids 0x55, name 0x60 (16 bytes). The kind says what the ids are: 0 object models, 1 and 2 sprites (2 for wheels, fans and other vehicle
parts), 4 2D textures.

**Model** (bank 29): u32 offsets of textures 0x00, vertices 0x04, triangles 0x08, batches 0x38; s16 counts of textures 0x22, vertices 0x24,
triangles 0x26, batches 0x28; file size 0x2C; s16 number of animated vertices 0x4A.

**Animation** (bank 32): u32 number of frames; per frame a 12-byte header and one offset per animated vertex, three s16 in the first frame and
three s8 in all others; padded to 16 bytes at the end. Model *m* owns the animations `ids[m]` up to `ids[m + 1]` of bank 30. The sizes this
gives match all 470 animations.

**T.T. ghosts** (bank 49): u8 level, u8 vehicle, u8 character (always 9), u8 0, s16 time in 1/60 s, s16 number of points; then 12 bytes per
point: s16 x, y, z and three rotations. Bank 48: u8 level, u8 vehicle, u16 0, u32 offset; level 0xFF ends it.

**Misc** (bank 15): entry 65 is the cheat table, whose bits are shuffled within every group of four bytes; `decrypt_magic_codes` restores
them. It holds a u16 count and, per cheat, u16 offsets of the code and its English description, plus a Japanese description from jpn_v79
on. The 29 codes and their English descriptions are the same in every build. It is the only misc entry that differs between builds.

## Audio (bank 39)

Bank 38 has 13 offsets; the first part starts at an implied 0 and the last one is empty.

| Part | Contents |
|---|---|
| 0, 1 | Instrument bank (`B1`) and wave data for sequences |
| 2, 3 | Sound bank (`B1`) and wave data: one instrument with 784 sounds |
| 4 | u32 784, then the name of every sample. Not read by any code |
| 5 | Sequence file (`S1`): 66 sequences |
| 6 | Per sequence: u8 volume, u8 tempo, u8 reverb |
| 7 | Sound table, 10 bytes per sound id: u16 sample (from 1, 0 = silent), volume, minimum volume, pitch in percent, u8, u16 range, u8 priority, u8 |
| 8 | Engine sounds, 76 bytes for each of 3 vehicles x 10 characters |
| 9 | Parameters of the custom reverb |
| 10 | 640 names for the sound ids. Not read by any code |
| 11 | 66 names for the sequences. Not read by any code |

Sounds can be chained: the key map holds the number of the next sample (its first byte plus bits 6 and 7 of its third byte). The names
show what this is for: `_ECHO1`, `_DELAY1`, `_LINK`, `_PART2`.
