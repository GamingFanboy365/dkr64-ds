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
* No touch controls. In races with one player the bottom screen holds the HUD: bananas, time, standings and the
  course map (`port/common/bottom_screen.c`, fed by `port_hud_bottom()` in `game/src/game_ui.c`). Only changed parts are
  redrawn. The top screen keeps the place and the laps, with pictures from `tools/port/make_hud_art.py`, the item in
  the lower left corner, and everything that flies through the picture. The words in the middle (GET READY, FINISH...) have
  one texel per pixel. WRONG WAY also comes up after two seconds in reverse; the N64 only looks at where the vehicle points. With more players the HUD is the N64's.
  In the standings each racer has a row that slides when places change. The game's speedometer is left out.
  Time trials show the times of the laps in place of the standings.
* The bottom screen has a palette of 256 colours, filled as a page is drawn. A colour that is close enough to one already there
  shares its entry; what counts as close widens as the palette fills up (`picture_colour()`).
* Before a race the bottom screen holds the best times, the vehicles, T.T. and the balloons, on a background of its own
  (`port_select_*()` in `game/src/menu.c`). The track's name is in the middle of the top screen and moves up for the menus that
  remain there.
* After a race in Tracks or Time Trials the times are on the bottom screen (`port_results()`); the choices stay on the top
  screen. Magic Codes has its letters on the bottom screen.
* Tracks and Time Trials each have their own best times and laps; on the N64 only time trials count. `port_records_use()`
  makes the settings point to one or the other. A race in Tracks shows the finishing order, then the times if one is a record.
* The selected line of a menu has a red arrow instead of the N64's glow.
* The sky behind the menus has no butterflies, which got in the way of the text (`spawn_object()`).
* Time Trials has an entry of its own in Game Select, instead of a switch on the page of each track. The fastest ghost is
  kept without asking, for every track and vehicle, in the save file (`port/common/ghosts.c`). There is no Controller Pak,
  so Save Options is gone; see [Save data](dsi.md#save-data).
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

## Operating system layer

`port/common/os.c` implements the libultra calls the game makes. Threads are coroutines switched by
`coro_switch` (one implementation per target); a display list runs synchronously when it is submitted, and the work
libultra's scheduler did at each vertical blank is caught up on whenever a thread looks at a message queue. Nothing
runs in interrupt context, so interrupt masking is a no-op.

## Byte order conventions

- Assets are converted when the game is built, so ordinary multi-byte fields are native.
- `ColourRGBA` keeps its bytes in N64 order; `BIG_ENDIAN_WORDS` makes `.word` read them as on the N64.
- Code that packs vertex indices or texture coordinates into a word uses `DKR_TRIANGLE` and `DKR_TEXCOORDS`.
- The EEPROM image has the N64's byte order.
- Addresses in display lists are native pointers, never segmented (DS main RAM looks like N64 segment 2).
