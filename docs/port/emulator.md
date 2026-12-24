# Running the port without a console: dsi-run

`tools/port/emu/build.sh` builds `build/port/emu/dsi-run`. It starts a DSi mode homebrew `.nds` directly and runs it as
fast as possible, without a window. Runs are deterministic: the clock is fixed, so the same input gives the same frames
and the same statistics.

    build/port/emu/dsi-run build/port/nds/dkr64ds.nds --frames 1200 --log --stats \
        --input in.txt --shot 600:a.png --shot 1000:b.png --wav out.wav

| Option | Effect |
|---|---|
| `--frames N` | Stop after N frames (default 600) |
| `--input FILE` | Lines `120 press A`, `130 release A`, `200 tap A+LEFT 5` (press for 5 frames). Buttons: A B SELECT START RIGHT LEFT UP DOWN R L X Y |
| `--shot FRAME:FILE.png` | Both screens after that frame. If the run ends earlier, the last frame |
| `--wav FILE` | Sound output, 48 kHz stereo |
| `--log` | What the guest prints (`plat_log`, or anything else that uses the no$gba registers) with frame number and CPU |
| `--exit-on TEXT` | Stop as soon as a log line contains TEXT; exit code 4 if it never does |
| `--stats`, `--csv FILE` | ARM9 busy, idle and stall shares, cache misses, write buffer stalls: total, or per frame |
| `--profile[=A:B]` | Histogram of the ARM9 PC by function, sampled every 1024 cycles; frames A to B only if given |
| `--elf FILE` | Symbols; default is the `.elf` next to the `.nds` |
| `--sd DIR` | Start from an SD card with the contents of DIR, see below |
| `--jit` | Recompiler. Two to three times as fast, but not for measurements or for finding crashes |
| `--threads` | Draw 3D in a second thread |

Exit codes: 0 finished, 1 setup error, 2 usage, 3 guest crash or `plat_panic()`, 4 `--exit-on` text not seen.

A crash (data abort, prefetch abort, undefined instruction, on either CPU) stops the run and prints the address, the
registers and the return addresses found on the stack, all with function names.

## Where the ROM comes from

| | In the emulator | On a console |
|---|---|---|
| default | The ROM is in the cartridge slot; NitroFS reads it with card commands | Only a flashcard that emulates a cartridge; not a way anyone will use |
| `--sd DIR` | The ROM is copied to DIR, DIR becomes the SD card, `argv[0]` is `sd:/name.nds` and the slot is empty. NitroFS goes through FatFs and the ARM7's SD driver | TWiLight Menu++ or nds-hb-menu from the SD card |
| `--sd DIR --no-argv` | As above without `argv` | A loader that does not say where the program is. The game must fail with a message |

Files the guest writes, such as the save file, are in DIR afterwards, so a second run continues from the first. Use `--sd` for
a final check; the default is enough for daily work.

## How far the timing can be trusted

Not calibrated against a console: nobody has run the test program on one yet. The figures below are from documentation
(GBATEK, ARM946E-S manual). Expect CPU-bound code to come out in the right range, not exact; comparisons between two
versions of the same code are more reliable than absolute numbers. **Leave at least 15 to 20% of a frame free** before
calling something fast enough.

Modelled in the default mode:

- 134 MHz ARM9, 33.5 MHz bus. Caches with the real sizes (8 KB code, 4 KB data, 4 ways, 32 byte lines). A line fill from main
  RAM takes 23 bus cycles, 92 ARM9 cycles. Which line is replaced is pseudo-random, as on the console, but the
  sequence differs.
- The data cache holds data. Code that forgets to flush before a DMA, or before the ARM7 reads, fails here too.
- Write-back with dirty half lines, a 16 entry write buffer that stalls when full, uncached accesses (36 cycles for a word
  of main RAM), TCM, a stall when a loaded register is used at once.
- The geometry engine's cycles per command, its FIFO, the CPU stall when it is full, geometry DMA, the 2048 polygon and
  6144 vertex limits.

The test program measures these inside the emulator, 2.2 cycles of loop included: data cache miss 94.2, hit 2.2, uncached
37.9, DTCM 2.2 cycles.

Not modelled, or roughly:

- **Too optimistic:** the ARM9, the ARM7 and DMA never compete for main RAM. A busy ARM7 slows the ARM9 on the console. Neither do
  writes to VRAM wait for the display.
- **Too optimistic:** the SD card. It delivers over 9 MB/s here with almost no latency; real cards are slower and
  vary. Loading times say nothing. The cartridge path has the timing of the ROM header, about 4 MB/s.
- **Too optimistic:** the renderer never runs out of time. On the console a scanline with too many polygons or too much
  overdraw shows a glitch or an underflow; here it is always drawn.
- **Too pessimistic:** the CPU waits for the whole cache line, and for the whole of a DMA. The console continues earlier in
  some cases.
- Multiplications and coprocessor instructions have melonDS's cycle counts.

"Idle" is time in which the ARM9 is halted waiting for an interrupt. A loop that polls counts as busy.

`--jit` has none of this: every cached access has the same average cost, code runs from a coherent memory, and an access through a
null pointer does not fault. With an early build of the game, without its graphics
back end, it showed 29% busy where the model showed 41%.

## Other differences from a console

- melonDS's replacement BIOS lacks Huffman decompression and has a broken `IntrWait` in DSi mode. libnds does not use
  either. Do not call them through `swi` instructions.
- No NAND: `nand:` cannot be tested, nor can a start from the DSi menu, hiyaCFW or Unlaunch (device list).
- The state left behind by a loader is ideal: SCFG unlocked, RAM cleared. Uninitialised variables read as zero more
  often than on a console.

## Speed

On the machine this was written on: about 120 frames per second for that build with the timing model and 410 with
`--jit`, so a minute of play takes half a minute.
