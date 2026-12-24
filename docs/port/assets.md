# The converted asset image

`game` runs on little-endian machines and never swaps ROM data itself. [`tools/port/convert_assets.py`](../../tools/port/convert_assets.py)
does it once, at build time:

```bash
python3 tools/port/convert_assets.py [baseroms/pal_v80.z64 [build/port/assets.bin]]   # about 8 s; us_v80 gives the same image
python3 tools/port/lut_size.py build/port/assets.bin                                  # size of the lookup table, 208
python3 tests/port/test_convert_assets.py                                             # needs a ROM, gcc -m32 and readelf
```

The formats are those of [assets.md](../assets.md) and [formats_models.md](../formats_models.md). This page has the differences.
The image contains game data, so it stays in `build/`.

## Layout

The lookup table (u32 count, 51 u32 offsets relative to its end), then the 50 banks, each aligned to 16 bytes. The table is
at offset 0 because the game takes its address as `__ASSETS_LUT_START` = 0. Compressed entries are packed again, so sizes and
the offset tables differ from the ROM. Entries start at multiples of 4.

## Byte order

Everything that C reads as a 16 or 32-bit value is little-endian, floats and file offsets that become pointers included.
These stay in N64 order:

* Pixels. Only the 0x20-byte header of each frame changes, both the uncompressed copy and the one in the stream.
* `ColourRGBA`: four bytes r, g, b, a. `word` is declared big-endian for GCC, so red is its top byte.
* `Triangle` flags and vertex numbers, `Vertex` colours: bytes. Texture coordinates are s16 and are swapped.
* `LevelHeader` 0x20 (`AILevelTable`, read through an `s8 *`) and 0x70 (a word or two bytes, read as bytes).
* `ObjectHeader24` 0x08: four bytes. `lights.c` read the first through a u32.
* `FontData` 0x00 to 0x1F (the name) and all texts.
* Object map entries of behaviour 0x5C and 0x6B, which have byte parameters only.
* The unused block that `LevelModel` 0x0C points to. Nothing reads it.

Easy to get wrong:

* **Animations: the 6 x s16 at the start of each key frame are little-endian too**, at odd addresses in general. The N64's
  `obj_animate.s` puts them together from bytes, high byte first; the C version must do it low byte first.
* `ParticleDescriptor` 0x0A holds bitfields. The value is swapped as a u16 and `particles.h` declares the fields in reverse
  order for the port.
* The parameters of object map entries depend on the behaviour, so the converter follows entry -> bank 35 -> bank 34.
* Misc 65 (cheats) is encrypted bytewise. The converter decrypts it, swaps the u16 offsets and encrypts it again.
* Misc 57 to 63 are read through three structs (`LevelHeader_70`, `MiscAssetObjectHeader24`, `ColorLoopEntry`), which agree.
* Banks 38 and 39 come from `tools/port/convert_audio.py`.

## Compression

`u32 LE size, 09, raw deflate`. The loaders put the packed data at the end of the destination buffer and unpack over it.
The converter follows every stream with the slack of its loader and requires that no write goes beyond the byte that is read
next. If level 9 fails it tries lower levels; at the moment no entry needs that. Smallest distances:

| Textures 3D / 2D | Object maps | Level models | Object models, animations |
|---|---|---|---|
| 7 / 6 bytes | 16 | 804 | 123 |

A decoder may therefore read ahead, but must not write ahead: no 4-byte copies past the end of a match.
`gzip_init` has room for 1280 Huffman table entries; the streams need up to 1034.

## Test

1. The struct layouts are read from the debug information of the compiled game headers, and the behaviour of each entry type
   from `run_object_init_func`. A second conversion made with them has to equal the image.
2. `dump_assets.c` loads the image with the game's structs and `gzip.c` in the loaders' way. Its values have to equal those that
   `tools/assets.py` and `tools/models.py` read from the ROM. Once more with the port's `gzip_asm.c`.
3. Ids and offsets are in range, vertices within the bounds of their level, objects near their track, floats plausible.
