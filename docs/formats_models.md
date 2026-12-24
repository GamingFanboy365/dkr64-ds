# 3D models

How level models (bank 27), object models (bank 29) and object animations (bank 32) are stored, and how
[`tools/models.py`](../tools/models.py) turns them into glTF. Bring your own ROM; git ignores the output.

```bash
.venv/bin/python tools/models.py extract us_v77                      # everything, a few seconds, about 36 MB
.venv/bin/python tools/models.py extract us_v77 --levels --id 5      # one level model
.venv/bin/python tools/models.py extract us_v77 --objects --id 19    # one object model
```

**How this was checked.** "Layout" statements were tested over whole banks: `us_v77` and `us_v80` by one-off scripts, and all
five builds by [`tests/test_models.py`](../tests/test_models.py) for index ranges, batch limits, level bounds, object radius and
animation sizes. "Drawing" statements were read from the assembly of `us_v77`; the functions named here have the same
instructions in all five builds, apart from addresses, unless noted. Exported models were also rendered and looked at.

All numbers are big-endian and all offsets are hexadecimal, relative to the start of the decompressed entry.

## Bank contents

| | Entries | Differences between builds |
|---|---|---|
| Level models | 55 | `pal_v77` = `us_v77`. In 7.9 and 8.0, models 4, 11, 12, 18 and 34 differ; 18 differs again between 7.9 and 8.0 |
| Object models | 390 | none |
| Animations | 470, for 183 object models | none |

[versions_assets.md](versions_assets.md) says what changed in the five level models.

### Level models no level uses

No level header in any build refers to these. The tool names them `unreferenced_NN`. The descriptions are of the rendered models;
what they were made for is not known from the ROM.

| Model | What it shows |
|---|---|
| 10 | A closed circuit over grass, through a stone temple, water and rock canyons with waterfalls |
| 43 | A lagoon: open water with three small islands inside a broken ring of cliffs |
| 44 | Two craters with lava around and between them |
| 45 | A snowy mountain with a track spiralling up to the top |

### Object models no object uses

34 models appear in no object header: 18, 74, 200, 201, 238, 243, 262, 263, 265-276, 278-281, 284, 285, 303, 346, 352-355, 374 and
379. The menu element table uses five of them: 346 and 352-354 are picture frames, 355 is a sheet of parchment. That leaves 29 without
a user in either table. Code that loads a model by a fixed number was not searched for. The rendered models show:

| Models | What they show |
|---|---|
| 18 | "1ST" in thick letters |
| 74 | A mouse with a red bow in a pink hovercraft |
| 200, 201 | A yellow and red plane and a yellow hovercraft, both without a driver |
| 238 | A snowball |
| 243 | A wooden block |
| 262, 263 | A strip of arrows and a six-sided ring, both semi-transparent |
| 265-269 | Framed portraits of five racers |
| 270-276 | Balloons in seven colours, each with the face of a character |
| 278-281 | Four balloons, white above and green below, with the numbers 1 to 4 |
| 284 | A turtle |
| 285 | A plaque with the Rare logo |
| 303 | A lightning bolt |
| 374 | A yellow balloon with a basket |
| 379 | Part of a starry sky |

## Shared structures

**Vertex, 0A bytes:** s16 x, y, z; u8 red, green, blue, alpha.

**Triangle, 10 bytes:** u8 flags; 3 x u8 vertex, counted from the first vertex of the batch; 3 x (s16 u, s16 v). The only flag in use is
40, "draw the back face too": the microcode turns on back-face culling for every triangle without it. Texture coordinates belong to
the triangle, not to the vertex; the microcode writes them into its vertex buffer before drawing.

**Batch, 0C bytes.** A run of triangles with one material. At most 24 vertices and 16 triangles in every batch of the game.

| Offset | Type | Meaning |
|---|---|---|
| 0 | u8 | Index into the texture list of the model, FF = untextured |
| 1 | s8 | Racer models: vertices from this one on follow the head. Leftover data in level models |
| 2 | s16 | First vertex |
| 4 | s16 | First triangle |
| 6 | u8 | FF = use the stored vertex colours; FE = one normal per vertex; else a smoothing group. 0 in all level models |
| 7 | u8 | Texture frame x 4 |
| 8 | u32 | Flags |

Each list has one extra batch at the end, whose first vertex and triangle are the totals (true for every list).

| Flag | Meaning |
|---|---|
| 1, 2 | Antialiasing, depth compare |
| 4 | Semi-transparent |
| 10 | Cut-out: texels are either drawn or not |
| 40, 80 | In texture headers: clamp horizontally, vertically |
| 100 | Hidden: never drawn. Mostly invisible walls |
| 200 | No collision |
| 800 | Decal |
| 2000 | Water |
| 4000 | Receives no shadows |
| 8000, 20000 | Environment map; the second selects a variant |
| 10000 | Animated texture |
| 40000 | Pulsing light: the texture holds two pictures above each other that are blended. Only in Spaceport Alpha |
| 800000, 2000000, 4000000 | Texture animation: random blinking, back and forth, currently backwards |
| 8000000 | Uses vertex alpha. Set when a level is loaded |
| 70000000 | Index of a colour cycle |
| 80000000 | Finer frame counter for the texture animation |

Flags 4000000 and 70000000 are handled by the code but no batch of `us_v77` has them. The names of flags 1, 2, 800, 2000 and 4000 follow how the drawing code selects render modes and were not tested in the emulator.

**Texture reference, 8 bytes:** u32 entry of the 3D texture bank; u8 width; u8 height; u8 format; u8 surface type (level models:
what the wheels touch, for example 1 grass, 2 sand, 3 zipper, 4 stone, 0A ice, 0D snow, 11 invisible wall). Width and height match the
texture except in three references (level 33 no. 9, level 52 no. 22, object 329 no. 2). The format byte often does not match, so the
exporter only uses the texture header.

## Level model

| Offset | Type | Meaning |
|---|---|---|
| 00 | u32 | Offset of the texture references |
| 04 | u32 | Offset of the segments |
| 08 | u32 | Offset of the segment bounding boxes |
| 0C | u32 | Offset of a block of unknown use |
| 10 | u32 | Offset of the visibility table |
| 14 | u32 | Offset of the BSP tree |
| 18 | s16 | Number of textures |
| 1A | s16 | Number of segments |
| 1C | s16 | 0 or 1; 0 only in some models with a single segment. Unknown |
| 1E | s16 | Number of batches with animated textures. Exact in 47 of 55 models, otherwise 1 to 3 too high |
| 20 | u32 | Minimap sprite |
| 24 | u16 | Minimap rotation |
| 26 | u16 | 9 in 50 models, FFFF in four, 303 in one. Unknown |
| 28, 2C | f32 | Minimap scale |
| 30-36 | 4 x s16 | Minimap offsets, two per adventure |
| 38 | u32 | Minimap colour |
| 3C | 6 x s16 | Smallest and largest x, y, z. Equal to the extent of the vertices in every model |
| 48 | u32 | Size of the entry |

**Bounding boxes, 0C bytes:** smallest x, y, z, largest x, y, z. The largest y is one unit above the vertices in 276 of 2292 boxes,
all of them flat segments.

**Visibility table:** one row per segment, (segments + 7) / 8 bytes long, lowest bit first. A set bit means that the segment of that
number may be visible from this one. Every segment sees itself.

**BSP tree, 8 bytes per node:** s16 left, s16 right (-1 = leaf), u8 axis (0 x, 1 y, 2 z), u8 segment, s16 split coordinate. There is one
node less than there are segments, and walking the tree reaches each segment exactly once.

**Segment, 44 bytes**

| Offset | Type | Meaning |
|---|---|---|
| 00 | u32 | Offset of the vertices |
| 04 | u32 | Offset of the triangles |
| 0C | u32 | Offset of the batches |
| 14 | u32 | Offset of the collision facets |
| 1C, 1E, 20 | s16 | Number of vertices, triangles, batches |
| 2B | u8 | 0 or FF. Unknown |
| 40 | u8 | Number of batches in the first drawing pass |

The other fields are filled in at run time and hold leftovers in the ROM.

**Collision facets, 8 bytes per triangle:** u16 triangle, then 3 x u16 for its edges. The facets of all segments follow each other
and end exactly at the end of the file.

**Drawing** (`render_level_segment`): the batches of the first pass, then the others, always skipping hidden ones. One batch is never
drawn although it is not hidden: segment 5, batch 6 of the unused model 44. It has no texture.

**Loading** (`generate_track`): a vertex whose red and green are both 1 becomes grey (80, 80, 80) with its blue value as alpha, and
its batch gets flag 8000000. Blue is 0 in all 719 such vertices of `us_v77` (in 14 models), so water and fog fade out completely
there. All other alpha values are FF.

## Object model

| Offset | Type | Meaning |
|---|---|---|
| 00 | u32 | Offset of the texture references (always 58) |
| 04, 08 | u32 | Offsets of the vertices and triangles |
| 14 | u32 | Offset of the attachment points: s16 vertex numbers |
| 18 | s16 | Number of attachment points |
| 1A | s16 | Always 0 |
| 1C | u32 | Offset of the hit spheres: pairs of s16 vertex number and size |
| 20 | s16 | Number of values in that list, two per sphere |
| 22, 24, 26, 28 | s16 | Number of textures, vertices, triangles, batches |
| 2C | u32 | Size of the entry |
| 38 | u32 | Offset of the batches |
| 3C | f32 | Distance of the farthest vertex from the origin (true for all 390) |
| 4A | s16 | Number of animated vertices |
| 4C | u32 | Offset of one s16 per vertex: its slot in the animations, or -1 |
| 50 | s16 | Number of batches with animated textures. Exact in 380 of 390 models; zero exactly when there are none |

Hit spheres exist only in models 225, 226, 239 and 240. Their radius is size / 64 x 50 x scale of the object, to which the hit radius of
the object is added (`obj_collide_spheres`).

`object_model_init` is 245 instructions long in 7.9 and 8.0 and 205 in 7.7. It calls the same functions in the same order, and the
data is the same; the difference was not studied.

**Lighting.** For batches whose group is not FF, `model_init_normals` adds up the unit normals of all triangles that share a position
and a group. If the behaviour of the object asks for shading (bit 0 of `obj_init_property_flags`), vertex colours are computed
from these normals and the stored ones, often a garish orange, are never seen. 26 behaviours do, the same in all five builds.

## Animations

Bank 30 holds one s16 per object model, the number of its first animation, and the total at the end. Model N owns the animations from
its own value up to the next one.

| Part | Contents |
|---|---|
| u32 | Number of keyframes |
| First keyframe | Head: s16 x, y, z, two unused values (always 0), s16 tilt. Then 3 x s16 per slot: offset from the vertex in the model |
| Every other keyframe | The same head, then 3 x s8 per slot, added to the offsets of the keyframe before |

Entries are padded to 10 bytes. The size computed from these rules is right for all 470. `obj_animate` blends linearly between
keyframes in steps of 1/16. How fast an animation plays is up to the code of each object. For racers, the head values are the pivot
and tilt of the matrix applied to the vertices marked by byte 1 of a batch.

## Textures and coordinates

* Coordinates count 1/32 texel. Images are stored bottom row first, so the glTF values are `u / (32 x width)` and
  `1 - v / (32 x height)`.
* `material_init` clamps an axis if the texture says so or if its size is not a power of two up to 64. It never mirrors.
* It also treats RGBA textures with a translucent render mode, IA16, IA8 and IA4 as semi-transparent. These batches do not write depth.

## What the exporter writes

* One `.glb` per model and an `index.json` with names, users and counts. Units are those of the game, y is up.
* Levels: one node per segment. Hidden batches are kept apart in a second scene called `hidden`. Most viewers show only the first scene.
* One primitive per batch, split by double-sidedness. `extras` holds the batch number, flags and `no_collision`, `decal`, `water` and so on.
* Materials are unlit with the stored colours. Shaded batches have normals and white colours instead and need a light in the viewer.
* Animations are morph targets named `animNN_keyKK` and one glTF animation each. Attachment points are empty child nodes; hit spheres
  are in `extras`.

Not reproduced:

* Animation speed. The files use 2/15 s per keyframe, an arbitrary value.
* Head movement of racers. Pivot and tilt are in `extras`, the vertices are not turned.
* Texture animation and scrolling, pulsing lights, colour cycles, waves and environment mapping. The first or selected frame is shown.
* The half-texel offset between N64 and glTF sampling, visible only as a tiny shift.
* The game's lighting. Shaded models look different from the console, depending on the viewer.

The files of all five builds, 2225 in total, pass the reference glTF validator without errors or warnings.

## Open questions

* Level model: the block at 0C, the value at 1C, and 26. The size of the block differs from model to model (190 bytes for one with 41
  segments, nothing for model 1). `generate_track` relocates its offset; no other use was found.
* Segment: the value at 2B.
* Batch flags 80000 to 200000 choose shadow and brightness behaviour, 400000 and 1000000 are unexplained.
* Why the animated texture counts are sometimes wrong.
