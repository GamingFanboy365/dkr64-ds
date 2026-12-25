# Graphics: from F3DDKR display lists to the DS 3D engine

| File | Contents |
|---|---|
| `port/common/gfx_dkr.c` | Interprets the display list (`docs/microcode.md`), integers only |
| `port/common/gfx_tex.c` | Texture cache: conversion, texture and palette memory |
| `port/include/gx.h` | The 3D engine: register writes on the DSi, functions on the host |
| `port/nds/arm9/gx_nds.c` | Set-up, uploads and frame hand-over in the vertical blank |
| `port/host/gx_soft.c` | Software model of the engine for the host |
| `tests/port/gfx_test.sh` | Test lists and Ancient Lake; run `gfx_extract.py` first. Pictures go to `build/port/test/` |

## Use

- `gfx_init()` once, after `plat_init()`. `gfx_run(list)` for each frame; it waits until the frame before is on the screen.
- `gfx_texture_invalidate(start, size)` whenever memory that held a texture gets new contents (`load_texture()`,
  `screen_asset.c`). Without it, old textures appear on new models after a level change.
- Addresses in lists are plain pointers. There is no segment translation.
- On the DSi the layer owns VRAM banks A to G, DMA channel 0 and the hook of `nds_set_vblank_hook()`.

## Matrices and viewport

The game's matrices are complete transformations. They go into the projection matrix, with x, y, z, w scaled by 256; model
units are the raw values of the 4.12 vertices. The DS viewport is the scissor rectangle, scaled from 320x240 to 256x192, and
the difference between it and the N64's viewport is worked into the matrix. That gives scissoring, mirrored tracks
(negative width) and split screen. Vertices remember the matrix they were loaded with; it is changed inside a triangle if
necessary. For billboards the transformed vertex 0 is added to the translation row.

## Depth

The DS cannot switch the depth test off. The z column of the matrix is replaced, so that no vertex needs CPU work:

| Drawn | z / w (1/16384) |
|---|---|
| without depth, before anything with depth in that part of the screen | constant, from 16380 downwards |
| with depth | the N64's value, scaled to -14746..16056 |
| without depth, afterwards; rectangles | constant, from -14746 to -16382 |

- The near plane is at about 25 units instead of 10, which leaves more precision for the rest.
- Decals come forward by the depth difference between neighbouring pixels (at most 100 steps) plus 3, because the DS snaps
  vertices to whole pixels. Translucent polygons that do not write depth are treated in the same way: shadows lie so close to
  the ground that they would vanish in it.

## Combiner and render modes

The combiner is evaluated once for each combination of combine mode, render mode, colours and geometry mode, as a function
that is linear in the shade colour and shade alpha, and kept in a table of 256.

| N64 | DS | Lost |
|---|---|---|
| texture * shade (`MODULATE`) | modulation | - |
| primitive or environment colour * shade | worked into the vertex colours | - |
| texture blended towards the environment colour | vertex colour, computed for a texture of medium grey | exact only for I and IA textures |
| blend between two colours by an I or IA texture (fonts, particles) | A3I5, A5I3 or 16-colour texture with a colour ramp as its palette | 8 or 32 levels |
| two textures blended by primitive alpha (blinking lights) | second pass at equal depth | twice the polygons |
| waves with a second texture | first texture, second as a constant | the movement of the second layer |
| shade alpha | average of the corners, one alpha per triangle | gradients on textured triangles |
| shade alpha without texture | a row of texels from clear to solid | - |
| fog | fog table; one setting per frame, the first one used | other settings in the same frame |
| alpha compare, cut-out edges | transparent palette entry | soft edges |
| translucent, order as drawn | manual sorting, a new polygon ID for each batch | overlaps inside one batch are not blended |
| bilinear filter | nearest texel | smoothness |

Alpha has 5 bits. A polygon with alpha 0 is left out, as the DS would draw it as wire frame.

## Textures

Entries are found by address, format, size and tile settings; a texture list (`07`) is remembered by its pointer. RGBA
textures get a palette of 4, 16 or 256 colours (median cut), or A3I5 / A5I3 if they have partial alpha. Pictures shown at one
texel per N64 pixel are reduced to 4/5 with a box filter.

There are 512 KB for textures and 96 KB for palettes, of which 8 KB hold colour ramps. **Palettes of 4-colour textures must lie in the
first 64 KB**: PLTT_BASE has 13 bits and counts in units of 8 bytes for them. What the frame on the screen or the
one being built uses is never evicted.

## Frames on the DSi

VRAM can be written only while it is not mapped to the 3D engine, that is from line 192 to about 213. Uploads are queued; the
interrupt handler copies about 40 KB in each vertical blank. A frame that needs more is held back, and the one before stays on
the screen. The largest upload seen is 158 KB, on entering a scene: 4 frames.

## Measurements

Attract mode, menus and a race, on the host: at most 1476 of 2048 polygons and 4488 of 6144 vertices, no polygon dropped, at
most 208 KB of textures in one frame.

The tunnel from the Dino Domain lobby to Timber's Island is the worst place known, with about 2200 polygons. The game draws
the scenery first, then the objects from far to near, then smoke, lamps and the HUD, so without further measures the player's
own car would be missing. Therefore:

- The renderer keeps room for as many pictures without depth (the HUD) as the previous frame had, and leaves out batches with
  depth when only that is left.
- `gDkrPortScenery` in the display list marks what may be missing: the scenery, nearest first, and objects far away. That
  stops earlier, so that everything drawn after it in the previous frame fits.
- `gfx_crowded()` tells the game that a batch was left out within the last 30 frames. It then draws the objects in three
  groups, the nearest first.

In `dsi-run`, an ordinary triangle costs about 215 ARM9 cycles, some 185 of them register writes and the cache miss for its
data. GBATEK says that an STM to the geometry FIFO must not hold more than one command. Colour, texture coordinates and
vertex in one burst would be much cheaper; that needs a test on a console first.
