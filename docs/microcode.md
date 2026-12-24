# RSP microcode and boot code

The programs in the ROM that do not run as part of the game's CPU code: six programs for the RSP, the vector processor that
does audio and geometry, and IPL3, the boot code. [`tools/rsp.py`](../tools/rsp.py) disassembles them from your own ROM:

```bash
.venv/bin/python tools/rsp.py us_v77          # or "all"; writes asm/<version>/rsp/*.s and asm/<version>/boot/ipl3.s
```

The assembler does not know the RSP's vector instructions, so each line is a `.word` with the instruction as a comment. The files
reassemble to the bytes of the ROM, which the tool checks each time. `make split` deletes `asm/<version>`, so run the tool again
after it.

**How this was checked.** Everything here was read from the instructions and tables in the ROM, unless it is marked *probable*.
Display lists were also read from RAM in the emulator: 13 frames of `us_v77`, from the logos to a race on Ancient Lake
("the sampled frames"). Numbers are hexadecimal unless they count something. IMEM and DMEM are the RSP's 4 KiB of instruction and data
memory; w0 and w1 are the two words of a command.

## Overview

| Program | Code, bytes used | Data | What it is | Used |
|---|---|---|---|---|
| `aspMain` | EB8 | 2D0 | Audio: ADPCM, resampling, volume, mixing | yes |
| `rspboot` | CC | - | Loads the data and code of a task | yes |
| `f3ddkr_dram` | 11FC | 800 | Graphics, RDP commands to RAM | no |
| `f3ddkr_fifo` | 11DC, 8.0: 11E4 | 800 | Graphics, RDP commands through a ring buffer in RAM | no |
| `f3ddkr_xbus` | 11F4 | 800 | Graphics, RDP commands straight from DMEM | yes |
| `ucode_unknown_2` | AB8 | BC0 | A second graphics microcode for simple objects, see [below](#ucode_unknown_2) | no |

None of the programs contains a name or a version string. F3DDKR is a customary name for this variant of Nintendo's F3D ("Fast3D").

* The only graphics function the game calls is `gfxtask_run_xbus`. `gfxtask_run_xbus_2`, `gfxtask_run_fifo` and
  `gfxtask_run_fifo_2` are complete but have no caller.
* `f3ddkr_dram` and `ucode_unknown_2` are not even referred to: no instruction or pointer in any build has an address inside
  them, except that the first address of `f3ddkr_dram` serves as the end of `rspboot`.

### ROM offsets

| Part | `us_v77` | `pal_v77` | `jpn_v79` | `us_v80` | `pal_v80` |
|---|---|---|---|---|---|
| `aspMain` code | D8200 | D8290 | D9B90 | D8760 | D87F0 |
| `rspboot` code | D90C0 | D9150 | DAA50 | D9620 | D96B0 |
| `f3ddkr_dram` code | D9190 | D9220 | DAB20 | D96F0 | D9780 |
| `f3ddkr_fifo` code | DA390 | DA420 | DBD20 | DA8F0 | DA980 |
| `f3ddkr_xbus` code | DB570 | DB600 | DCF00 | DBAE0 | DBB70 |
| `ucode_unknown_2` code | DC770 | DC800 | DE100 | DCCE0 | DCD70 |
| `aspMain` data | EA4D0 | EA560 | EBF40 | EAA50 | EAAE0 |
| `f3ddkr_dram` data | EA7A0 | EA830 | EC210 | EAD20 | EADB0 |
| `f3ddkr_fifo` data | EAFA0 | EB030 | ECA10 | EB520 | EB5B0 |
| `f3ddkr_xbus` data | EB7A0 | EB830 | ED210 | EBD20 | EBDB0 |
| `ucode_unknown_2` data | EBFA0 | EC030 | EDA10 | EC520 | EC5B0 |

### Differences between builds

`aspMain`, `rspboot` and `ucode_unknown_2` are identical in all five. The graphics microcode exists in two editions: one in 7.7 and 7.9, one
in 8.0. The edit is the same in all three variants and sits in the vertex command:

* Reading the number of base vertices (DMEM 14C) moved out of the delay slot of a jump, and a `nop` was added.
* In `dram` and `xbus` a `nop` in the vertex loop was removed in return, so nothing after it moves and the data is unchanged. `fifo` had no
  `nop` to spare there and got one more for alignment instead, so its later code and the addresses in its data are 8 higher.

The calculations are the same. *Probable:* it avoids a timing problem of the RSP with a load in that place.

## How a task starts

`rspboot` is copied to IMEM 1000 by the CPU, together with the task header at DMEM FC0. It

1. waits until the RDP has finished its DMA, if bit 1 of the task flags is set (the game sets it),
2. loads the data to DMEM 0,
3. loads F80 bytes of code to IMEM 1080 and jumps there.

If the CPU has already asked for a yield (signal 0), it sets signals 1 and 2 and stops instead.

## F3DDKR

### Code and overlays

The table at DMEM 0 has 8 bytes per part: offset in the code, size - 1, IMEM address. Each part is loaded by `load_overlay`.

| Part | IMEM | Size | Contents |
|---|---|---|---|
| main | 1080 | EE8 (`xbus`), EE0 (`dram`), ED0 or ED8 (`fifo`) | Commands, vertices, triangle setup |
| 1 | 1000 | 88 | Reciprocal, command reader. Replaces `rspboot` |
| 2 | 17D8, `fifo`: 17C8 or 17D0 | 220 | Clipping. Loaded for the first triangle that needs it, over the start-up code |
| 3 | same as 2 | 68, `dram`: 78 | Yield and end of the task |
| 4 | same as 2 | none | Empty entry. *Probable:* where F3D had its lighting code |

Between 18C8 and 19F7 (`xbus`) there is only filler, room for overlay 2.

### DMEM

| Address | Contents |
|---|---|
| 0 | Overlay table |
| 28 | Limits for screen coordinates: -4090 to 4090 in quarter pixels, depth 0 to 7FFF |
| 70 | Four clip planes, 8 bytes each: left, bottom, right, top. After them far and near |
| BC | Handlers for the four command groups, then the command tables |
| 108 | Address of the yield buffer |
| 110 | Depth of the display list stack x 4; 112 perspective scale; 114 geometry mode; 118, 11C other modes |
| 120 | The two words of the last texture command |
| 144 | Billboard switch |
| 148 | Offset of the current matrix |
| 14C | Number of vertices of the last load without append |
| 160 | 16 segment addresses |
| 1D0 | Viewport |
| 1E0 | Fog: factor, offset |
| 1E6 | Display list stack, 10 addresses |
| 210 | Three matrices, 40 bytes each |
| 2D0 | Vertices, 28 bytes each. 25 fit |
| 6D0 | Display list, 140 bytes at a time |
| 810 | Data loaded for the current command, up to 200 bytes |
| A10 | RDP commands, 400 bytes |
| E10 | Scratch: triangle, new vertices from clipping |

A transformed vertex:

| Offset | Contents |
|---|---|
| 0, 8 | Clip coordinates x, y, z, w: integer parts, fractions |
| 10 | Red, green, blue, alpha or fog |
| 14 | Texture coordinates, written by the triangle command |
| 18 | Screen x, y (quarter pixels), z (16.16) |
| 20 | 1/w |
| 24 | Outside flags for the clip planes |

### Which commands exist

The top two bits of the command byte select the group:

| Group | Handling |
|---|---|
| 00-3F | (w0 & 1FF) + 1 bytes, rounded up to 8, are loaded from w1 to DMEM 810, then the handler is called. The table has entries for 0-9 only |
| 40-7F | Ignored |
| 80-BF | Handler from a table with entries for B1-BF |
| C0-FF | Copied to the RDP. FD, FE and FF (texture, depth and colour image) first get their address translated |

| Byte | Name | Handled | In the sampled frames |
|---|---|---|---|
| 00 | no operation | does nothing | no |
| 01 | matrix | **changed** | yes |
| 02, 08, 09 | - | ignored | no |
| 03 | movemem | reduced | viewport only |
| 04 | vertices | **changed** | yes |
| 05 | triangles | **new** | yes |
| 06 | display list | as F3D | yes |
| 07 | RDP command list | **new** | yes |
| B1 | send half, continue | as B2, without a yield check after it | no |
| B2 | second half of a raw RDP command | as F3D | yes, texture rectangles |
| B3 | first half | as F3D | yes, texture rectangles |
| B4 | perspective scale | as F3D | yes |
| B5 | - (line) | ignored | no |
| B6, B7 | clear, set geometry mode | as F3D, fewer flags work | yes |
| B8 | end of list | as F3D | yes |
| B9, BA | set other mode, low and high | as F3D | yes |
| BB | texture | tile number only | only in `rsp_init`, with zeros |
| BC | moveword | two new indexes | yes |
| BD | pop matrix | ignored | no |
| BE | cull list | ignored | no |
| BF | single triangle | **ignored** | no |

Addresses in w1 are segmented: bits 24-27 select one of 16 base addresses to which the lower 24 bits are added. The game sets segments 0,
1, 2 and 4 each frame. Most of its addresses go through segment 0, whose base is 0.

### 01: matrix

| w0 | w1 |
|---|---|
| `01 SS 0040`, SS = slot x 40 | Address of a matrix, 40 bytes: 16 integer parts, 16 fractions |

Copies the matrix to slot 0, 1 or 2 and makes that slot current. In F3D this byte holds flags for projection or model, multiply or load, and
push. None of that exists here: no matrices are multiplied, and there is no matrix stack. The CPU multiplies model, view and projection
(`mtx_cam_push` and others in `camera`) and sends the product. A matrix multiplication routine of F3D is still in the code
(`mtx_multiply_unused`), without a caller.

Use by the game: slot 0 for the world and for menus, 1 for objects, 2 for sprites and the heads of racers.

### 04: vertices

| w0 | w1 |
|---|---|
| `04 PP LLLL`: bits 3-7 of PP = number - 1, bits 1-2 = address & 6, bit 0 = append; LLLL = number x 18 + 8 (decimal) | Address |

* A vertex takes 0A bytes instead of 10: s16 x, y, z; u8 red, green, blue, alpha. It has no texture coordinates and no normal; there is no
  lighting. Vertices need not start at a multiple of 8, which DMA requires: the two address bits in PP tell the RSP where the data begins.
* Each vertex is multiplied with the current matrix, tested against the clip planes, divided by w and put through the viewport at once.
* **Without append**, the vertices go to the start of the buffer and their number is stored. **With append**, they go behind that stored number.
  An append does not change the number, so a second append overwrites the first.
* There is no other choice of position, unlike in F3D. Up to 25 vertices fit; the game never loads more than 24. The length the game
  gives is larger than needed (10 bytes per vertex would do) and stays harmless.

Append lets one batch of triangles use two matrices. `render_mesh` loads the body of a racer with slot 1, selects slot 2 and
appends the head.

### Billboards

BC index 2 is the switch: w0 = `BC000002`, w1 = 1 or 0. While it is on, the transformed **vertex 0** is added to each new vertex, in
clip coordinates: after the matrix, before the division by w. `render_sprite_billboard` uses it like this:

1. Load one vertex, the position of the object, with the normal matrix. It becomes vertex 0.
2. Load a small matrix into slot 2 that only scales and turns (`mtxf_billboard`), without camera or projection.
3. Switch billboards on, append the corners of the sprite, draw, switch off.

The corners are offsets from a point on the screen, so the sprite always faces the camera; the division by the w of vertex 0 makes it smaller
with distance.

### 05: triangles

| w0 | w1 |
|---|---|
| `05 PP LLLL`: upper half of PP = number - 1, bit 0 = textured; LLLL = number x 10 | Address, a multiple of 8 |

Up to 16 triangles of 10 bytes: u8 flags, 3 x u8 vertex, 3 x (s16 u, s16 v). For each one the RSP

1. sets back-face culling in the geometry mode, unless flag 40 is set. No other flag is looked at;
2. writes the three pairs of texture coordinates into the vertices, so corners that share a vertex may have different ones;
3. draws it.

Bit 0 of PP sets or clears the texture bit of the geometry mode. This replaces the texture command of F3D, which switches texturing
and scales the coordinates. That scale is still loaded but never applied. The RSP can yield between the triangles of a batch.

### 07: RDP command list

| w0 | w1 |
|---|---|
| `07 NN LLLL`: NN = number of commands, LLLL = NN x 8 | Address |

Loads up to 64 commands in one go and sends them to the RDP unread. That is faster than calling a display list with 06, but
only RDP commands work, and image addresses inside must be physical. The game uses it for render modes (2 commands: combiner and
other modes) and for the texture loads built by `material_init` (7 commands in the sampled frames). 5436 triangle batches in the sample
came with 6297 of these lists.

There is no command for shifting textures: moving textures are done by the CPU, which changes the coordinates in the triangles.

### 06 and B8: display lists

`06 00 0000` calls the list at w1, `06 01 0000` jumps to it. B8 returns, or ends the task on the lowest level. Calls can be nested 10 deep; a
call beyond that is skipped. The game's deepest nesting in the sample is 2.

### BC: moveword

w0 = `BC OOOO II`: offset, index. w1 is stored at the address for the index plus the offset.

| Index | Address | Meaning |
|---|---|---|
| 0 | 210 | Matrices |
| 2 | 144 | **Billboard switch** (F3D: number of lights) |
| 4 | 70 | Clip planes. `rsp_init` sets offsets 4, C, 14 and 1C to 2, 2, -2, -2: triangles are only cut at the sides if they leave twice the screen size |
| 6 | 160 | Segment, offset = number x 4 |
| 8 | 1E0 | Fog factor and offset |
| A | 148 | **Current matrix**: w1 = slot x 40 (F3D: light colours) |
| C | 2D0 | Vertices |

### 03: movemem

`03 II 0010` copies 10 bytes. Index 80 is the viewport. 96 and 9E still have addresses (138 and the first row of matrix 0). All other indexes lead to
address 0 and would destroy the overlay table.

### Geometry mode

| Bit | Effect |
|---|---|
| 1, 2, 4 | Depth, texture, shading: go into the RDP's triangle command. 2 is set by command 05 |
| 200 | Smooth shading. Without it the colour of the first vertex is used |
| 1000 | Swaps the culled side: single-sided triangles now lose their front face. Double-sided ones stay double-sided |
| 2000 | Cull back faces. Overwritten by every triangle |
| 10000 | Fog: vertex alpha becomes depth x factor + offset, limited to 0-FF |

Other bits have no effect, for example lighting (20000) and texture generation (40000). The game sets bit 1000 for mirrored tracks,
where the viewport has a negative width and all triangles turn around (`render_scene`).

### Triangles on the RSP

A triangle is dropped if all corners are outside the same side of the screen, or if it is culled or has no area. If one is behind the near or
beyond the far plane, or beyond the widened sides, overlay 2 cuts it plane by plane and draws the rest as a fan.

### The three variants

| Variant | Output |
|---|---|
| `xbus` | The RDP reads its commands from the ring at DMEM A10. Nothing goes through RAM, but the RSP waits when the RDP is slow |
| `fifo` | Each command or triangle is copied to a ring in RAM. Its end is taken from the "output size" field of the task, which `gfxtask_run_fifo` sets to the end of `gGfxTaskOutputBuffer` (1800 bytes) |
| `dram` | All commands are collected in RAM. At the end the number of bytes is written to the address in the "output size" field |

The yield data is 930 bytes of DMEM.

## aspMain

The audio library's microcode. DMEM 0 has constants, 10 the command table, D0 a resampling filter with 64 x 4 coefficients. The
filter table for ADPCM is loaded to 4C0. Buffer addresses in the commands count from DMEM 5C0. All commands but 0 occurred in a run from the
logos to a race.

| Byte | Command | Layout |
|---|---|---|
| 0 | no operation | |
| 1 | ADPCM decoder | flags (1 start, 2 loop) in bits 16-23 of w0; w1 = state |
| 2 | clear | w0 = buffer, w1 = size |
| 3 | volume envelope | flags (1 start, 8 effect outputs); w1 = state |
| 4, 6 | load, save buffer | w1 = address; buffer and size from command 8 |
| 5 | resample | flags (1 start; 2 also exists, not seen in use); w0 = pitch; w1 = state |
| 7 | segment | w1 = number, address |
| 8 | set buffers | flag 8: effect buffers; w0 = input; w1 = output, size |
| 9 | set volume | flags 8 dry and wet, 4 volume, else target and rate; 2 left |
| A | move | w0 = from; w1 = to, size |
| B | load ADPCM table | w0 = size; w1 = address |
| C | mix | w0 = gain; w1 = input, output |
| D | interleave | w1 = left, right |
| E | pole filter | w0 = gain; w1 = state |
| F | set loop | w1 = state for flag 2 of command 1 |

## ucode_unknown_2

A graphics microcode with another kind of input. It is not a display list but an array of objects, 10 bytes each: the addresses of a
global state, an object state, vertices and triangles. An object without a state ends the task.

| Structure | Contents |
|---|---|
| Global state, 68 bytes loaded | 0 perspective scale, 8 other modes, 10 segments, 50 viewport, 60 address of RDP commands |
| Object state, 18 bytes | 0 render state, 7 tile, 8 number of vertices, 9 first vertex, A number of triangles, B flags, C address of RDP commands, 10 other modes. A matrix follows |
| Vertex, 10 bytes | As in F3D: position, flag, texture coordinates, colour |
| Triangle, 4 bytes | 3 x u8 vertex, u8 vertex that gives the colour of a flat triangle |

Flags: 1 keeps the previous matrix, 2 the vertices are already transformed, 4 transform only, without drawing. It does no clipping, no lighting and
no perspective correction of textures, and holds up to 64 vertices and 64 triangles. RDP commands go out as in `xbus`.

*Probable:* this is Turbo3D, the fast and imprecise microcode of Nintendo's development kit, in its XBUS version. The structures agree with
what is known of it. A cut-down matrix, vertex and triangle format and the missing clipping make it unsuitable for the game's tracks; nothing in the ROM uses it.

One instruction looks like a mistake: when flag 4 writes the vertices back to RAM, the source is the constant 16 (hexadecimal; 22 in decimal) and
not register 22, which holds their address.

## IPL3

The FC0 bytes after the header, ROM 40-1000, are the same in all five builds. The console's PIF boot code copies them to DMEM and
runs them at A4000040. They belong to the CIC 6103: the code itself stores the number 6103 (17D7) in RAM, and only the start value of that
chip gives the right checksum.

| ROM | Runs at | Contents |
|---|---|---|
| 40-4BF | A4000040 | Sets up RDRAM and caches, copies the next part |
| 4C0-767 | 80000000 | Loads and checks the game, starts it |
| 768-B6F | A4000768 | Finds the right output current for each RDRAM chip |
| B70-C3B | - | A copy of `rspboot`, without its first instruction (which has no effect). Never run |
| C3C-FEA | - | A font: A-Z, 0-9 and `! " # ' *`, 13 x 14 pixels, 23 bytes each. Never used |

Step by step:

1. If the RDRAM interface is already on, as after a reset, only the caches are cleared.
2. Otherwise each RDRAM chip is found, calibrated and given its address, and the size of the memory is stored at 80000318.
3. The second part is copied to 80000000, since the RSP memory is cleared later.
4. The PI copies 1 MiB from ROM 1000 to the entry point in the header minus 100000. The header says 80100400, so the game starts at 80000400.
   The offset is a feature of this chip's boot code. All code and data of the game (up to ROM ECB60 in `us_v77`) are in this first MiB.
5. The checksum is computed and compared. If it is wrong, the CPU stays in an endless loop.
6. The RSP is stopped, interrupts are cleared and masked.
7. Values for the operating system are stored: 80000300 TV system, 304 cartridge or disk, 308 ROM address, 30C reset type, 310 CIC (6103),
   314 version.
8. DMEM and IMEM are filled with FF, 6103 is written to the first word of IMEM, and the game is started.

The game looks for the results of steps 3, 7 and 8 and for two halfwords of this code to find out whether it runs on the
right boot chip, see [self_checks.md](self_checks.md).

### Checksum

It covers ROM 1000-100FFF: a changed byte in that range needs new checksums at ROM 10 and 14. All sums are 32 bits wide. The six
variables start with 78 x 6C078965 + 1 = A3886759, where 78 is the number that belongs to the chip. For each word v:

| Variable | Step |
|---|---|
| total, carries | total += v; carries += 1 if that overflowed |
| xored | xored ^= v |
| rotated | r = v rotated left by its lowest 5 bits; rotated += r |
| mixed | mixed ^= total ^ v if mixed < v (unsigned), else mixed ^= r |
| combined | combined += v ^ rotated |

First word: (total ^ carries) + xored. Second word: (rotated ^ mixed) + combined. `rsp.py` computes both; they agree with the headers of all
five ROMs.
