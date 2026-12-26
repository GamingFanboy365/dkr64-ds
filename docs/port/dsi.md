# The DSi program

    make -f port/nds/Makefile -j3        # build/port/nds/dkr64ds.nds
    make -f port/nds/test/Makefile       # build/port/nds-test/ndstest.nds, a test of the platform layer

`port/nds/build.mk` has the rules and describes its variables; the two makefiles only list sources. Files in `port/nds/` are
compiled against libnds, all others with the game's flags. Only the former use short enums, so no struct that both sides use may
contain an enum.

| File | Contents |
|---|---|
| `port/nds/arm9/platform_nds.c` | `plat_*` from `port.h`: buttons, clock, assets, save data, log, panic screen |
| `port/nds/arm9/coro_nds.c` | Stacks and switching for the game's threads |
| `port/nds/arm7/main.c` | ARM7: input, power button, SD card; calls `audio7_init` once and `audio7_update` every vertical blank |
| `port/nds/test/` | Test program: 3D, asset file, RAM, cache, threads, save file, sound, buttons |

## Buttons

There are no touch controls. The buttons are those of Mario Kart DS where both games have the function. The table in `platform_nds.c` is the only place to change this.

| DSi | N64 | Use |
|---|---|---|
| D-pad | Stick at 80 (the game limits it to 70) | Steer, menus |
| A | A | Accelerate, confirm |
| B | B | Brake, back |
| R | R | Hop, drift |
| L, X | Z | Use item |
| Y | C right | Map on or off in multiplayer; nothing with one player, where the map is always shown |
| SELECT | C up, C down | Before the start: camera distance. After it: course arrows; in multiplayer the position display |
| START | START | Pause |

The N64's L, C left and D-pad do nothing in the finished game. Steering is all or nothing; if that proves
too coarse in play, ramp the stick value in `plat_pad`.

## Memory

| Address | Size | Contents |
|---|---|---|
| `0x01FF0000` | 32 KB | ITCM: `*.itcm.c`, `ITCM_CODE`. Never misses the cache |
| `0x02000000` | below 4 MB | Code and static data |
| up to `0x02E80000` | the rest | C heap: game pool, asset cache, thread stacks |
| `0x02FF4000` | 16 KB | DTCM: 4 KB for `DTCM_DATA` and `DTCM_BSS` (`DTCM_DATA_SIZE`), the rest is the stack of `main` |
| `0x0C000000` | 16 MB | The same main RAM, uncached (`memUncached`) |

- The program must end below `0x02400000`, because loaders put the DSi part of the program there. `build.mk` checks it. Take large
  buffers from the heap or mark them `TWL_BSS`.
- The game's main thread has its stack in DTCM, in the space of `main`'s. It may go on in the 8 KB below, which `coro_nds.c`
  takes from the end of the heap. The other threads have 24 KB in main RAM. An overflow is detected at the next vertical blank
  (`stack overflow in thread N`), and `nds_stack_unused()` tells how much was never used.
- DMA and the ARM7 see neither TCM nor the data cache.
- libnds has one handler per interrupt. Use `nds_set_vblank_hook()` instead of `irqSet(IRQ_VBLANK, ...)`.
- `VRAM_H` belongs to the text console on the bottom screen.
- Timer 3 of both CPUs is libnds's clock, timer 2 its task system.
- libnds handles messages from the ARM7 in a cooperative thread, which only runs when the main thread yields.
  `plat_wait_vblank` and `plat_pad` do. A loop that waits for the ARM7 must call `cothread_yield()`.
- Do not create files, or call `time()`, before the ARM7 has set the date (`initClockIRQSystemTask`): libnds crashes otherwise.

### Speed

- `port/nds/itcm.txt` lists the game and maths functions that are moved to ITCM; `ITCM_LIBGCC` in `port/nds/Makefile` does the
  same for gcc's float routines. The link fails when the 32 KB are full. The game's code is Thumb (`GAME_MODE`), as cache misses
  cost more than the additional instructions.
- The game may be one vertical blank ahead of the screen (`PLAT_VBLANK_LEAD`, `thread_block()` in `port/common/os.c`), so a frame
  that takes a little longer than two does not cost a third one. `gx_nds.c` shows each picture for two at least.
- `make -f port/nds/Makefile "ARM9_OPT=-O2 -DDKR_FPS_LOG"` logs the pictures drawn in each second.
- After a change that is only about speed, `tests/port/regress.py` must find the upper screen unchanged in the Linux build.
  Before `DEBUG_SCRIPT='4000:bot:1'` had the game's AI drive, measurements were too good: the kart stood at a wall.
- Single long frames are felt more than a low rate. Textures are converted when they are first drawn (`gfx_tex.c`), and one with
  many colours takes a while. So `port_hud_words_prepare()` draws GET READY, GO!, LAP 2 and the other large words outside of the
  screen in the first, black frame of a race, and reads the song that starts after GO!. The touch screen draws everything in that
  frame too. The game's memory pool is 4 MB (at most 2.6 MB are used), which leaves enough for the converted textures (0.6 MB):
  when they do not fit, they are dropped and converted again during the race. To find such frames, look for a high number of
  instructions with few `icache_misses` in the emulator's `--csv`, and pass these frames to `--profile`.

## Assets

`build/port/assets.bin` (11 MB) is `nitro:/assets.bin` inside the `.nds`. The game opens the `.nds` itself, because NitroFS
cannot read a file in more than 255 fragments; NitroFS remains for a cartridge. It does not fit into RAM next to the
game, so `plat_asset_read` keeps the most recently used 16 KB blocks, 5 MB in all (`NDS_ASSET_CACHE_KB`), and reads the rest
from the file. Reads of whole blocks go straight to their destination. If the cache does not fit, it is halved.

## Save data

`<name of the .nds>.sav` next to the `.nds`, or else `sd:/dkr64ds.sav`:

| Offset | Bytes | Content |
|---|---|---|
| 0 | 512 | The N64's 4 Kbit EEPROM: three saved games (40 bytes each), settings, best times of Time Trials |
| 512 | 60 x 4608 | Time trial ghosts, the fastest for each track and vehicle (`port/common/ghosts.c`). The N64 keeps up to six on a Controller Pak. One of these places, the first that was free, holds the best times of Tracks (392 bytes) |

The file is as short as its last ghost allows: 512 bytes without any, so files from earlier builds still work. Only the
sectors that changed are written, in place. A ghost has a checksum, and one that was cut off counts as missing. Without a
writable card the game runs and forgets its progress at power-off; the log says so. A failed write is tried again at the
next save.

"Erase" in the file selection erases one saved game. Best times (of both modes) and ghosts belong to all three and are erased with "Erase
Best Times" in the options, which has the place of the N64's Save Options.
The file is written once per save, a few pictures after the game changed its data, so that "Saving... Do not turn off the
power." is on the top screen by then; a level change or closing the lid writes it at once. Golden balloons are saved when
they are collected (the N64 game waits until the player leaves the place).

## Starting it on a console

The `.nds` has to learn its own path to find the assets.

| Loader | How it tells | Notes |
|---|---|---|
| TWiLight Menu++ | `argv` | Recognises BlocksDS programs as homebrew by their startup code and starts them directly, without nds-bootstrap. Set the per-game option to DSi mode if it is not the default |
| nds-hb-menu | `argv` | |
| Unlaunch | DSi device list | Short path: 8.3 names, 64 characters at most |
| hiyaCFW, installed titles | DSi device list | The NAND is read-only for us, so the save goes to the SD card |
| nds-bootstrap | | Not needed. For retail ROMs and old homebrew |
| DS flashcards | | Start in DS mode: not supported |

Header: unit code 3 (DSi only), title ID `00030004` (BlocksDS's default since 1.14.2), game code `####` (homebrew), and BlocksDS's
default access flags, which include the SD card. The clock is set to 134 MHz at start whatever the loader left.

The game has been started on a DSi. The table itself comes from BlocksDS's documentation and from the source of libnds and
TWiLight Menu++; not every line of it has been tried.

The icon is Diddy's portrait. `tools/port/make_icon.py` takes it from your ROM during the build, so it is not in the repository.

## Trying it on a console

See the [hardware checklist](hardware_checklist.md) for what to try, what is known and what a report needs.

## Lid

libnds's own sleep mode is off (`inputSetLidSleepDuration(0)`): the ARM9 did not wait long enough in it. `plat_pad` sees the lid
closed for 20 vertical blanks, waits until the picture is done, halts the ARM9 and tells the ARM7 through IPCSYNC, which then
stops the clock until the lid opens. So the console does not go to sleep while the game loads, only once it reads the controller.

## Power button

The ARM7 has its own handler for the button instead of libnds's. A tap restarts the console and holding it switches it off, both only when
the ARM9 is not writing a save, which it says through IPCSYNC (`NDS_SYNC_SAVING`). The program never returns to a loader's bootstub. The
reasons are in the [hardware checklist](hardware_checklist.md#why-the-power-button-is-on-the-list).
