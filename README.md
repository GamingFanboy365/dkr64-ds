# Diddy Kong Racing 64 for Nintendo DSi

A native port of the Nintendo 64 game *Diddy Kong Racing* to the Nintendo DSi, in progress. The game's own C code is
compiled for the DSi's ARM9 processor; there is no emulation. The hardware-specific parts (graphics, sound, operating
system, controllers and saves) are being rewritten for the DSi. This is not the 2007 DS remake, which serves only as a
reference for how the game can look on the system.

It needs DSi mode for its 16 MB of RAM. It will not run on a DS or DS Lite, or in DS mode on other systems.

## Status

**Not playable yet.** The intro, the menus and driving around Timber's Island work in a Linux test build that models
the DS 3D hardware in software. There is no complete DSi ROM to build at this point.

| Part | State |
|---|---|
| Game code | Compiles for Linux (32-bit) and for the ARM9 |
| Threads, messages, controllers, saves | Written; the game runs on them in the Linux build. Saving is untested |
| Asset conversion from your ROM | Done |
| C versions of the handwritten assembly | Working; being tested and made faster |
| Graphics on the DS 3D hardware | Working in the software model; the DSi driver is in progress |
| Audio on the DS sound channels | Produces sound; being tested |
| DSi startup code | Works in an emulator. Nothing has run on a real DSi |
| Bottom screen | To be designed, perhaps as a HUD. There will be no touch controls |

## You need your own ROM

**No ROM data is included.** Put your own dump of one of these releases in `baseroms/`; the result is the same with
either, because both hold the same game data:

| Release | `VERSION` | SHA-1 (big-endian `.z64`) |
|---|---|---|
| USA (En,Fr) 1.1 (Rev 1) | `us_v80` | `6d96743d46f8c0cd0edb0ec5600b003c89b93755` |
| Europe (En,Fr,De) 1.1 (Rev 1) | `pal_v80` | `b7f628073237b3d211d40406aa0884ff8fdd70d5` |

The first USA and European releases (1.0) and the Japanese release are not supported. The game runs at
the 60 Hz timing of the American release.

## Building

Build instructions for the DSi will be added once there is something to run. The toolchain is
[BlocksDS](https://blocksds.skylyrac.net/). `port/Makefile` is the Linux build used for debugging.

## Layout

| Path | Contents |
|---|---|
| [`game/`](game) | The game's C code, from the decompilation, with the changes the port needs |
| [`port/`](port) | Everything that replaces the Nintendo 64's hardware and system libraries |
| `tools/port/` | Build tools for the port |
| [`docs/port/`](docs/port) | How the port works; start with [DESIGN.md](docs/port/DESIGN.md) |
| [`docs/disassembly.md`](docs/disassembly.md) | The Nintendo 64 disassembly the port is built on |

The rest of the repository belongs to the disassembly: all five retail versions, split, named and described, with asset
extraction. It still builds byte-identical Nintendo 64 ROMs.

## Thanks

* **[DavidSM64/Diddy-Kong-Racing](https://github.com/DavidSM64/Diddy-Kong-Racing)** and everyone who contributed to it.
  Their CC0 decompilation is the game code this port compiles, and the source of most names in the disassembly.
* The [Super Mario 64 port for the DSi](https://github.com/AngelTomkins/sm64-DSi), which showed that this kind of port is possible.

## License

[CC0 1.0](LICENSE) for this project's own work. The decompilation in `game/` was also released under
[CC0 1.0](game/LICENSE.md). Many files there come from the Nintendo 64 system library and still carry Silicon Graphics
copyright notices, so CC0 may not apply to them. `tools/port/emu/` is a test tool based on melonDS, under the GNU GPL
version 3 or later; no part of it goes into the game. The game itself belongs to its respective owners.
