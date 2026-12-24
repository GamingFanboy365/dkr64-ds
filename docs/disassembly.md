# Diddy Kong Racing (N64) disassembly

This is the reference the [DSi port](../README.md) is built on. Run the commands below from the repository root.

A matching disassembly of all five retail builds of *Diddy Kong Racing* for the Nintendo 64.
Every build is split into named source files and reassembles to a byte-identical ROM.

| `VERSION` | Release | Build stamp in the ROM | SHA-1 (big-endian `.z64`) |
|---|---|---|---|
| `us_v77` (default) | USA (En,Fr) 1.0 | Version 7.7 29/09/97 15.00 | `0cb115d8716dbbc2922fda38e533b9fe63bb9670` |
| `pal_v77` | Europe (En,Fr,De) 1.0 | Version 7.7 29/09/97 15.00 | `dd5d64dd140cb7aa28404fa35abdcaba33c29260` |
| `jpn_v79` | Japan | Version 7.9 14/10/97 19.40 | `23ba3d302025153d111416e751027cef11213a19` |
| `us_v80` | USA (En,Fr) 1.1 | Version 8.0 27/10/97 12.30 | `6d96743d46f8c0cd0edb0ec5600b003c89b93755` |
| `pal_v80` | Europe (En,Fr,De) 1.1 | Version 8.0 27/10/97 12.30 | `b7f628073237b3d211d40406aa0884ff8fdd70d5` |

## Progress

<!-- progress:begin -->
| Version | Documentation progress | ROM match | Functions named | Functions described | Globals named |
|---|---|---|---|---|---|
| `us_v77` USA (En,Fr) | `████████████████████` **100.0%** | 100% | 100.0% | 100.0% | 100.0% |
| `pal_v77` Europe (En,Fr,De) | `████████████████████` **100.0%** | 100% | 100.0% | 100.0% | 100.0% |
| `jpn_v79` Japan | `████████████████████` **100.0%** | 100% | 100.0% | 100.0% | 100.0% |
| `us_v80` USA (En,Fr) (Rev 1) | `████████████████████` **100.0%** | 100% | 100.0% | 100.0% | 100.0% |
| `pal_v80` Europe (En,Fr,De) (Rev 1) | `████████████████████` **100.0%** | 100% | 100.0% | 100.0% | 100.0% |
<!-- progress:end -->

How these are counted: [docs/progress.md](progress.md).

**No ROM data is included.** The assembly and assets are generated on your machine from your own dump.

## Building

```bash
sudo apt install make python3-venv binutils-mips-linux-gnu
```

Put one or more of your own dumps in `baseroms/` (any name; `.z64`, `.v64`, `.n64` or zipped), then:

```bash
make setup
```

```bash
make VERSION=us_v77
```

`make -j4 check-all` builds and verifies all five versions; `make help` lists the rest.
The disassembly appears in `asm/<version>/`, with the RSP programs in `rsp/` and the boot code in `boot/`.

## Extracting the assets

```bash
make assets VERSION=us_v77
```

unpacks everything in your ROM to `assets/<version>/`, in about ten seconds:

| Folder | Contents |
|---|---|
| `banks/` | textures, sprites and menu pictures assembled from their tiles, and fonts as PNG; all text; levels, objects and tables as JSON |
| `models/` | 55 level models and 390 object models as glTF (`.glb`), textured, with their animations |
| `audio/` | 1,017 sound and instrument samples as WAV, 66 pieces of music as MIDI, and a soundfont to play them with |

The E3 2002 demo of Star Fox Adventures still contains some Diddy Kong Racing files. If you have it, `make demo-assets DEMO=path/to/demo.iso`
extracts [those files](star_fox_adventures_demo.md), and only those. `make early-rom DEMO=path/to/demo.iso` puts the older graphics and menu text
into your own ROM, playable as `build/us_v77_early.z64`.

## Documentation

* [ROM layout](rom_layout.md) and [code map](code_map.md); every function is described in
  [`symbols/functions.tsv`](../symbols/functions.tsv)
* [Unused content](unused_content.md)
* [RSP microcode and boot code](microcode.md): the graphics and audio programs and every display list command
* Formats: [asset banks](assets.md), [models](formats_models.md), [audio](formats_audio.md)
* Differences between the five versions: [code](versions_code.md), [assets](versions_assets.md)
* Tables: [levels](data/levels.md), [objects](data/objects.md), [music and sounds](data/audio.md)
* [Self checks](self_checks.md): how the game detects changes to itself
* [Diddy Kong Racing data in the Star Fox Adventures demo](star_fox_adventures_demo.md): early textures, earlier menu text and
  two level models, with an extractor
* [Debugging](debugging.md): scripted emulator runs with the symbol names

## Thanks

A big thank you to **[DavidSM64/Diddy-Kong-Racing](https://github.com/DavidSM64/Diddy-Kong-Racing)** and everyone
who contributed to it. Their CC0 decompilation is the source of most symbol names, of the file splits and of many
data structures used here, and its comments were the starting point for many function descriptions.

## License

[CC0 1.0](../LICENSE) for the disassembly. The game itself belongs to its respective owners.
