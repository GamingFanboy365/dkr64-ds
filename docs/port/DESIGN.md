# DSi port: design

The game's own C (`game/`, from DavidSM64's CC0 decompilation, `VERSION_pal_v80`) is compiled natively for the DSi's ARM9.
The N64 disassembly in this repository (`asm/` after `make VERSION=pal_v80`, `docs/`, `symbols/`) is the reference for formats,
microcode and behaviour. Everything the N64 did in hardware, libultra or RSP microcode is replaced by `port/`.

Target: DSi mode (16 MB RAM, ARM9 at 134 MHz, no FPU), BlocksDS. A second target, `host`, is a 32-bit little-endian Linux build
(`gcc -m32`) of the same code, for debugging. ARM and host share struct layout: use `-malign-double` on x86, `-fno-short-enums`
for game code on ARM, and unsigned plain `char` on both.

| Path | Contents |
|---|---|
| `game/` | Decompiled game code. Port changes go inside `#ifdef DKR_PORT`; keep them few |
| `port/include/` | Interfaces between the parts below |
| `port/common/` | Shared by both targets: OS layer, C versions of the handwritten assembly, display list interpreter, audio |
| `port/host/` | Linux: software model of the DS 3D hardware, WAV output, input scripts |
| `port/nds/arm9`, `arm7` | DSi hardware back ends |
| `tools/port/` | Build-time tools: asset conversion, test harnesses |

## Decisions

* `osTvType` = NTSC: 320x240 at 60 Hz, scaled to the 256x192 top screen. The DS refreshes at 59.83 Hz.
* No touch controls. The bottom screen is free for a HUD, to be designed later.
* Assets are converted at build time from the user's own ROM: every multi-byte field becomes little-endian, so game code
  reads its structs directly. The bank table keeps its layout. Compressed entries stay rzip (size, `09`, raw deflate).
  Texture *pixels* stay in N64 byte order; only the 0x20-byte headers are swapped. `game` never sees big-endian data.
* No ROM data in git. `baseroms/`, `build/`, `asm/`, `assets/` are ignored.
* Threads are coroutines with their own stacks (`port/common/os.c`); there is no preemption.
* Graphics: the F3DDKR display list is interpreted on the CPU at task start and sent to the DS 3D engine.
* Audio: the sequence and sound players run unchanged; the synthesizer and RSP mixer below them are replaced by the
  16 hardware channels.

## Interfaces

`port/include/port.h` is the contract.
