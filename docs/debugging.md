# Running the game under a debugger

`tools/emu.py` runs a ROM in mupen64plus without a visible window and uses the symbol names of this repository. It serves
to check what the code really does: it can press buttons, watch and change memory, trace calls and take screenshots.

```
sudo apt-get install mupen64plus-ui-console mupen64plus-video-rice mupen64plus-audio-sdl \
    mupen64plus-input-sdl mupen64plus-rsp-hle libmupen64plus-dev xvfb
xvfb-run -a python3 tools/emu.py us_v77 --frames 1300 \
    --press start@650,start@800,a@950,a@1100 --watch gCurrentMenuId --shot 640,1290 --shot-dir shots
```

| Option | Meaning |
| --- | --- |
| `--frames N` | stop after N video frames |
| `--press BUTTON@FRAME[-FRAME],...` | hold a button; `a b z l r start`, `up down left right` (stick), `du dd dl dr`, `cu cd cl cr` |
| `--watch SYMBOL[:SIZE]` | print the value each time it changes |
| `--peek SYMBOL[:SIZE]` | print the value at the end |
| `--poke SYMBOL=HEX[@FIRST[-LAST]]` | write memory, once or on each frame of a range |
| `--trace FUNCTION` | print every call with its first four arguments and return address |
| `--shot FRAMES`, `--shot-dir DIR` | screenshots |
| `--rom FILE` | run a modified ROM with the symbols of the given version |

Addresses can be given instead of names. A run of 1,000 frames takes a few seconds.

Things to know:

* A ROM with a change in its first megabyte hangs at boot unless both header checksums are recomputed. The game also has
  its own checks, see [self_checks.md](self_checks.md).
* Memory is written between frames. Code that runs before the first frame cannot be influenced this way.
* The video plugins imitate the graphics hardware. They ignore a negative viewport scale, for example, and text in the
  Japanese build is garbled in the Rice plugin. Compare memory, not only pictures.

## Start-up sequence of `us_v77`

| Frame | `gCurrentMenuId` | `gMapId` | |
| --- | --- | --- | --- |
| 9 | 1A | 27 | boot |
| 86 | 1 | 15 | logos |
| 565 | 0 | 17 | title screen |
| after Start | 3 | 16 | character select |
| after A, A | 1C | 27 | Controller Pak notice |
| after A | 13 | 27 | game select |
| Tracks | F | 5 | track select, with Ancient Lake as the preview |

With these presses a race on Ancient Lake starts at frame 2071:

```
--press start@650,start@800,a@950,a@1100,a@1310,down@1400-1406,a@1440,a@1640,a@1800,a@1950,a@2050
```
