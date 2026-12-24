# Diddy Kong Racing data in the Star Fox Adventures demo

The E3 2002 demo of Star Fox Adventures (GameCube, build date on the disc: 17 May 2002) still carries files from Diddy Kong
Racing. This page covers only those; the rest of the disc is outside the scope of this repository, and none of its files are
included. Everything below was measured on the files with the tools here.

| File | From Diddy Kong Racing? |
| --- | --- |
| `TEX.bin`, `TEX.tab` | **Yes.** A complete, early texture bank |
| `FRONTTEXT.bin`, `FRONTTEXT.tab` | **Yes.** The menu text in a wording of its own, probably an earlier one |
| `TRACKS.bin`, `TRACKS.tab` | **Two of four models, yes:** the Dragon Forest hub and the "Front End" room. The other two are in no version of the game |
| `PARTICLES.bin`, `PARTICLES.tab` | **Yes.** The particle table with nine entries more than the game |
| `TRIGGERS.bin`, `TRIGGERS.tab` | **Yes.** The particle behaviours, 120 instead of 75 |
| `WEATHERTEX.bin` | **Yes, the list, with other numbers.** The six pictures for weather effects |
| `DB_TEXTURES`, `DB_TEXTAB`, `DB_PALETTES` | **No link found.** Pictures for some racing game, but no picture and no format in common |

How the disc was searched:

- All files apart from audio streams and video, and also the 4,513 different data blocks that are compressed on the disc with zlib or with
  the N64 game's own format, for 16-byte runs that also occur in the unpacked banks of the five ROMs.
- Small files in the root folder for 12-byte runs, which is how the particle tables turned up.
- All files except the largest streams and videos for names from the game, and the space between the files. Neither gave anything.
- The 6,440 blocks compressed with LZO, for 16-byte runs, and everything together for the shapes of the levels and the positions of their objects.

See [How complete the search is](#how-complete-the-search-is) for what was compared and what could still be missed.

What looks related but belongs to the sequel: `MUSIC.bin` reuses 70 of the 233 instrument samples of the ROM unchanged, `FONTS.bin` shares part of the
character table of the font "SubtitleFont", and `STORYBOARD.bin` is compressed in the format of Diddy Kong Racing but holds 92 drawings
for the sequel.

### Dates

The file `out` on the disc is a directory listing made by a developer (in 2000, going by its dates). It has the same sizes as on the
disc for all of these files:

| Date in the listing | Files |
| --- | --- |
| 6 January 1999 | `TEX.bin`, `TRACKS.bin`, `FRONTTEXT.bin`, `WEATHERTEX.bin` |
| 22 February 1999 | `PARTICLES.bin`, `TRIGGERS.bin` |

6 January 1999 is the oldest date in the list and is shared by eight files, so it is probably the day on which old files were copied, not the day on which they
were made. The files have not changed between then and the demo.

## How complete the search is

Every file on the disc was searched except video and streamed sound, including everything in it that is compressed with zlib, with LZO or in the format of the
N64 game. It was compared with all asset banks of `us_v77`, `jpn_v79` and `us_v80`.

| Part of the game | On the disc |
| --- | --- |
| Textures | `TEX.bin`: 850, of which 427 are pixel-identical to released ones |
| Level models | `TRACKS.bin`: 2 of the 55 in `us_v77`, both as released |
| Menu text | `FRONTTEXT.bin`: English, French and German |
| Particle effects and behaviours | `PARTICLES.bin`, `TRIGGERS.bin` |
| Weather texture list | `WEATHERTEX.bin` |
| Instrument samples | 70 of 233 in `MUSIC.bin`. `AMBIENT.bin` has two samples, one of them the crowd cheer |
| Object maps, level headers, object models, animations, object headers, dialogue, music sequences, fonts as a whole, ghosts, computer driver data | Nothing found |
| Program code | Nothing found |

**No unused map of Diddy Kong Racing was found** (Proven within the limits below). Besides the exact comparison, the corner points of every level model and
the positions of every object map were searched as 16-bit and as floating point numbers, moved, or enlarged by 2, 4, 8 or 16, in vertices of any usual size. Only the two known models in
`TRACKS.bin` match; in every other file at most 4 short runs or points of a level agree, which happens by chance. A test copy of a level, moved
and written in another format, was found.

What could still be missed: a level that was turned, shrunk or edited all over, pictures and sounds converted to GameCube formats, and maps that never
were in the released game and are not in one of its formats.

`BLKEXTRA.bin` is only 48 bytes long: 24 16-bit numbers, all multiples of 16. Neither the ROMs nor any other file on the disc explain them. Unknown.

### Whose leftovers?

Star Fox Adventures grew out of Dinosaur Planet, and that game began as a follow-up to Diddy Kong Racing. In the words of its developers, work on it
["began immediately after Diddy Kong Racing was finished"](https://www.timeextension.com/features/the-making-of-star-fox-adventures-nintendo-was-really-trusting-of-our-ability-to-make-a-great-game),
it was meant to be ["a hybrid of Diddy Kong Racing and an adventure game"](https://nintendoeverything.com/tag/dinosaur-planet/) with some kind of track in
every level, and its hero was [first going to be Timber](https://www.videogameschronicle.com/features/opinion/dinosaur-planet-leak/). A racing
theme alone therefore does not make a file part of Diddy Kong Racing. This page uses three groups:

- **Diddy Kong Racing**: the same data, or an earlier state of it, is in the ROMs. The files in the table above.
- **Early successor** (Probable): made with parts of Diddy Kong Racing, but not for it. The other two models in `TRACKS.bin`.
- **Unknown**: `DB_TEXTURES`, `BLKEXTRA.bin`.

Everything else on the disc belongs to the later game and is outside this project.

## Extracting them

From your own disc image, or from a folder with the files:

```bash
make demo-assets DEMO=path/to/demo.iso
```

writes the textures as PNG, the menu text, the particle tables as JSON and the two level models as glTF to `assets/star_fox_demo/`, which git ignores. With a
ROM in `baseroms/`, the models get textures and `menu_text/differences.txt` lists the changed strings, and the
particle tables show the released values next to their own.

## What is in no version of the game

Compared with all five builds, not only one:

| File | Not in any of the five ROMs |
| --- | --- |
| `TEX.bin` | 423 of 850 textures. 191 are 2D: the early race display, player number labels, balloons, explosions and wheels. 232 are 3D: early characters, signs and scenery. See [What differs](#what-differs) |
| `FRONTTEXT.bin` | 8 strings: English 99, 100 and 151, French 151, German 133, 177, 182 and 183. See [the table](#fronttextbin-menu-text) |
| `TRACKS.bin` | Models 2 and 3, most likely made after the game. Models 0 and 1 are in all five |

| `PARTICLES.bin` | 9 particles, 70-78. 22 more have other settings than in the game, and 39 only another picture number |
| `TRIGGERS.bin` | 45 behaviours, 67-111, almost all unfinished. 25 more differ in one or more values |

For textures, "not in" means that no texture of the same size has the same pixels. The unmatched textures were also searched for as pieces of larger
released pictures (sprites, menu pictures, 3D textures), row by row: only three 3D textures (645, 736, 830) turned up
that way, all with tiny changes. 97 textures are too plain or too transparent for that second search. Two of the identical ones, 521 and 783, exist only in
`us_v77` and `pal_v77`; later builds replaced them.

## A playable ROM with the older data

The demo has no program code of Diddy Kong Racing, neither for the N64 nor for the GameCube (the longest stretch of machine code in common is
16 instructions of a number conversion that the compiler inserts everywhere). So the game cannot be built from it alone. But the older data can be
put into your own ROM:

```bash
make early-rom DEMO=path/to/demo.iso          # writes build/us_v77_early.z64
```

This replaces the menu text, the race position numbers, "FINISH", "GO!", and 22 textures of the 3D bank whose older design is known: arrow
signs in pink instead of blue, Bumper in blue around the eyes and on the head, sky, ivy, rock, water and walls. It works with `us_v77` and `pal_v77`,
whose tables have the same layout as the files of the demo. **The result is not a prototype**, only the released game with older
pictures and words. Checked in the emulator with both versions: it starts, passes the menus and runs a race on Ancient Lake up to the finish (the
lap counter was set by hand). "FINISH" only appears at the end of a time trial; other races show the position instead.

Of the 232 early 3D textures, 38 more are [older versions of a released texture](#older-versions), mostly at another size; the tool does not use them. 15 share only a motif
with a released one, and 156 have no counterpart.

# TEX.bin: early textures

## Format of the file

`TEX.tab` is a list of 852 big-endian 32-bit offsets into `TEX.bin`: 850 textures, the end offset (0x225400, the size of
`TEX.bin`), and FFFFFFFF. That is the same kind of table the ROM uses. Every one of the 850 entries has the 32-byte texture
header of the released game and decodes without errors. None is compressed, while the released game compresses some.

The file also has the same two halves as the ROM: entries 0-451 are 2D textures (sprites, text, icons) stored top row
first, 452-849 are 3D textures (levels, characters, objects) stored bottom row first. The ROM keeps them in two banks.

## Comparison with the released game

`python3 tools/compare_textures.py TEX.bin TEX.tab --list` compares the first frame of each entry with every texture of the
same size in a ROM (`us_v77` by default):

| | Entries | Identical pixels | Nearly identical | No close match |
| --- | --- | --- | --- | --- |
| 2D | 452 | 261 | 14 | 177 |
| 3D | 398 | 166 | 11 | 221 |
| Total | 850 | 427 | 25 | 398 |

The identical pictures show that the file belongs to this game, the others that it is from an earlier stage of it.

## What differs

Entry numbers and offsets are decimal and hexadecimal. The descriptions say what the picture shows; which character or
place it belonged to is a reading, and is marked as such.

### 2D

Large pictures are cut into strips, which are put together again here with the positions in their headers.

| Entries | Shows |
| --- | --- |
| 14-18, 19-21 | "FINISH" in plain yellow, "GO!" in purple to red with a yellow edge |
| 22, 34-37 | "LAP", 1, 2, 3 and a slash in dark blue |
| 23-33, 41-44 | Race positions 1 to 8 in dark blue with a yellow edge; ST, ND, RD, TH in yellow |
| 45-46 | A long orange stroke |
| 13, 38-40, 67 | Shiny red, green and blue balls |
| 48-66, 126-129 | Black and white shiny spheres in several sizes |
| 143-150 | Balloons with a string and large stars, in four colour pairs |
| 157-180 | "1 PLAYER", "2 PLAYER" and "4 PLAYER" in green, each with that many yellow karts. There is no "3 PLAYER" |
| 258-307 | Two explosions, frame by frame, the larger one with stars |
| 404-435 | Two sets of 16 views of a turning wheel with red spokes. The game has the same two sets, slightly redrawn |
| 436-451 | 16 views of a red and white barrel shape with a dark opening |

### 3D

| Entries | Offsets | Shows |
| --- | --- | --- |
| 452-459 | D6060-D8F40 | Parts of a character with orange eyes, a purple hood with a yellow stripe and a yellow safety pin on white cloth. Nothing like it is in the released game. |
| 502 | 11BD60 | Wooden sign reading "ICICLE ISLAND", a name no released level has |
| 514-517 | 1242E0-125B40 | Four-part sign reading "DINO PARK" in yellow on green |
| 484-486 | 10E320-110360 | Pink and yellow arrow sign in three parts; blue and yellow in the released game (31, 163-165) |
| 553, 554 | 13E2C0, 13F2E0 | Fence of brown wood on grass; Both are grey in the released game (318), where nothing draws them |
| 504-506 | 11D1A0-11E1E0 | Painted scenery: night sky with stars, green bushes, a window in a cloud |
| 558-563, 565, 566, 680, 681 | 142360-148CC0, 1A2580, 1A2DA0 | Blue character with a red belt, large eyes, a dark nose and yellow goggles: an earlier **Bumper** in blue. Entries 558-570 are the released textures 337-351 of his models in the same order, and six of them (562, 564, 567-570) are identical |
| 669, 670, 682, 726, 763, 769, 773 | 19C020-1E2620 | Further versions of a blue and white face with a dark nose, drawn at different sizes |
| 616-619 | 16F180-1709E0 | Orange and cream face with a small black eye |
| 673-676 | 19E4A0-19FD00 | Pink skin, an oval black eye, nostrils and a small mouth |
| 683 | 1A3DE0 | Yellow C-shaped buckle on blue |
| 689, 691 | 1A76A0, 1A86E0 | Red cloth with a white pocket and three yellow buttons; "64" in blue on a white disc on red |
| 697, 700, 703, 706, 709, 714, 719, 777 | 1AC3A0-1E56A0 | The skin of a dinosaur in brown. The same nostril, stripes and folds are in the released game in yellow (textures 942, 945, 946, 948, 1050; objects `Dinosaur3` and `SeaMonster`), and the yellow set is in this file too |
| 746-758 | 1D4EC0-1DA640 | Red and yellow faces, a snout, a daisy on turquoise cloth |
| 797-800 | 1FF560-200DC0 | Blue backpack with red straps and yellow buckles; the C-shaped buckle on a green and blue belt (Banjo: 797 is the older design of 352, the backpack of his models) |
| 807-810 | 205EA0-208F00 | Horizontal traffic light: green lit, all dark, red lit, yellow lit |
| 737 | 1CDBA0 | Wooden sign reading "GOING DOWN" with an arrow |
| 787 | 1F8C20 | "RAREWARE" in orange letters, for the Rare logo; pale yellow in the released game (1066) |
| 628-639, 647-650, 655-662 | 177500-198940 | Panoramas in four parts each: blue sky, snowy mountains, ice, a pink and grey sky and its water, and water at sunset. That last one mirrors the sunset 651-654, which is in the released game (885-888) |

<a id="older-versions"></a>
**Older versions of released textures.** These entries show the same thing as a texture of the 3D bank (`us_v77` numbers):

| Entries | Released | Change |
| --- | --- | --- |
| 558/680, 559/681, 560/723, 565/724 | 337, 338, 339, 343 | Bumper: blue became grey; the two faces were halved in size |
| 563, 566 | 341, 344 | Bumper: goggles and nose, halved in size |
| 581/715, 582, 583, 585/770, 686, 803, 571/844 | 614, 661, 671, 694, 381, 473, 384 | Parts of vehicles and characters, halved in size |
| 692, 786 | 932, 1063 | Rare logo: 64 pixels wide, now 32 |
| 643, 556, 593 | 123, 324, 83 | Scenery, made smaller |
| 520/780, 826 | 246, 453 | Ivy, redrawn; the same picture with a transparent background |
| 554, 791, 823 | 318, 224, 256 | Recoloured: fence brown to grey, rock grey to orange, stone sand to grey (823 Probable) |
| 526 | 256 | The same stone with sand drawn over all but the top |
| 719 | 1140 | Eye of the dinosaur, brown to yellow |
| 787, 797, 769 | 1066, 352, 346 | Redrawn: "RAREWARE", Banjo's backpack, Bumper's stripes (compared by eye) |
| 711, 712 | 525, 437 | Plain pink and green of the green dinosaur (from their place in the file; Probable) |

Two numbers with a slash are the same picture twice. The pairs were found by comparing brightness at the same size with all 1401 textures, then
by eye. The file keeps the order of the released bank in many places, which confirms several of them.

The development icons are there too (HIT, EXIT, MODE, CHECK, the 2D icons for camera, fog, AI, lights and sound). Most of
those are pixel-identical in the released ROMs, see [unused_content.md](unused_content.md).

# FRONTTEXT.bin: menu text

Same layout as the menu text bank of the ROM: 186 strings each for English, French and German, and an empty Japanese table.
`us_v77` and `pal_v77` also have 186; the later versions have 192. All but 16 strings are the same as in `us_v77`:

| Language | Number | Demo | Released |
| --- | --- | --- | --- |
| English | 99-100 | DOES NOT CONTAIN / THE REQUESTED FILE. | DIFFERENT CONTROLLER / PAK IS INSERTED. |
| English | 151 | NO CONTROLLERS | CONTROLLER 1 NOT CONNECTED |
| French | 151 | NO CONTROLLERS | MANETTE 1 DEBRANCHEE |
| French | 181 | GAME PAK BONUSES | BONUS LOGICIEL |
| German | 133 | PAUSE OPTIONEN | PAUSEMENUE |
| German | 151 | KEINE CONTROLLER | CONTROLLER 1 NICHT GEFUNDEN! |
| German | 169-173, 177 | Ghost data warning, with the typo "Solite" and "konnen" | Reworded: "Sollte", "koennen" |
| German | 181 | GAME PAK BONUSES | GAME PAK BONUSSE |
| German | 182-183 | SUBTITLES AN / SUBTITLES AUS | UNTERTITEL AN / UNTERTITEL AUS |

Eight of these are in no build (see above). The others are found elsewhere: German 151 and 169-173, with the typing error, are exactly the text of
`jpn_v79`, `us_v80` and `pal_v80`.

This is probably older than the first release: it has English words in the French and German text, and
"konnen" for "koennen", which every build has corrected. In that case the later builds went back to the older German warning
and `us_v77` and `pal_v77` have a version of their own. The file has no date, so the order is not proven.

# TRACKS.bin: level models

The file holds four level models, compressed exactly like those in the ROM (little-endian size, 09, raw deflate). Vertices and
triangles have the same layout too. The structures around them differ: the header is 30 bytes long and has no minimap
data, a segment takes 64 bytes instead of 44, a batch 10 instead of 0C (hexadecimal).

`python3 tools/compare_tracks.py TRACKS.bin TRACKS.tab` gives:

| Track | Vertices | Triangles | Textures | Result |
| --- | --- | --- | --- | --- |
| 0 | 1332 | 871 | 46 | **Level model 2, the Dragon Forest hub.** Every vertex, colour, triangle, texture coordinate and drawing flag is identical |
| 1 | 26 | 12 | 2 | **Level model 16, "Front End"**, a plain box. Identical as well |
| 2 | 1581 | 1131 | 29 | Two round clearings joined by a pass, on a flat square. No vertex in common with any level model |
| 3 | 2120 | 1796 | 3 | Three separate winding strips, one of them a canyon wall. No vertex in common with any level model |

So tracks 0 and 1 are not early versions. They are the finished models, repackaged for another engine. Their texture lists
support that: each entry has the same size and surface type as in the released model, but new numbers, which mostly
follow the order of the released 3D bank (1 for 14, 2 for 20, 8 for 64 and so on up to 175). That points to a smaller texture bank made
from the finished game. The bank itself was not found: the numbers fit neither `TEX.bin` nor the ROMs directly.

Track 2 uses the same numbers for 12 of its 29 textures, each with the same size and format as in track 0, so it was
built at least partly with Diddy Kong Racing textures. Track 3 uses 177-179, just past the highest number in track 0. Shapes were also compared
regardless of position, rotation and scale; no level model has more than 6 % of the triangle shapes of either.
They are therefore most likely new models made after the game, for its successor (Probable), and not cut tracks.

Track 3 may be an early block of the successor's levels: it fills one square of 640 units (0 to 640 in x, 4 to 636 in z), and the levels of Star Fox
Adventures are built from such blocks (528 of the 924 that were read are exactly 640 x 640; they store positions times 8). No level model of
Diddy Kong Racing is a single square like that. It is a hint and no more, because the edges of several of its levels lie on multiples of 640 as well,
so both games were built on the same grid. Neither track 2 nor track 3 was found in the finished levels on the disc.

# DB_TEXTURES

29 pictures of up to 32 x 32 pixels in a simpler format: a list of offsets, then an 8-byte header per picture, 16-bit colour, and
for one picture a separate palette file. They show a flame pattern, twice with a white "Q" on it, a wheel hub,
a pipe, a metal grille, skin with an eye, a mouth and an ear, a red and white kerb, and edges between grass, earth, sand and rock.

The theme looks like a kart race (a reading), but nothing ties the set to Diddy Kong Racing. No picture resembles one of the same size in the
ROMs (`us_v77`, `jpn_v79`) or in `TEX.bin`: the closest pairs are plain skin and ground colours. The format is not used by the game either. Whether
it belonged to an early test for Diddy Kong Racing, to its successor, or to something else cannot be told from the
files.

# PARTICLES.bin, TRIGGERS.bin and WEATHERTEX.bin: effects

`PARTICLES.bin` has the format of bank 41 of the ROM (24 bytes per particle), `TRIGGERS.bin` that of bank 43 (160 bytes per behaviour),
`WEATHERTEX.bin` that of the weather list. All five ROMs have the same particles.

**Particles.** The first 70 are those of the game in the same order: 9 are identical, 39 differ only in the number of their picture, and 22 in
other values too, such as a lifetime of 100 instead of 120. Numbers 70-78 are extra: two pictures (122 and 123), each in
dark grey, dark yellow, brown and white, and 122 in white a second time with half the size.

**Behaviours.** The table is that of the game with 45 entries inserted:

| Demo | Game | |
| --- | --- | --- |
| 0-66 | 0-66 | 42 identical, 25 with changed values |
| 67-111 | - | One and the same default behaviour with small changes, so prepared but never filled in |
| 112-119 | 67-74 | Identical |

Entries 12 and 13 still have the values of that default in the demo and finished ones in the game, and 2 and 3 have no random variation yet. This speaks for a state
before the release (Probable). Against it stands the date: the files were changed, or at least copied, in February 1999.

**Weather.** 644, 646, 647, 129, 653, 657, where the game has 51, 52, 53, 34, 61, 68 (snow, two of rain, a sprite, and two more).
None of these numbers fits the pictures in `TEX.bin`: 644 there is a brick wall with snow on it, 653 a sunset. So the list, and
probably the particles too, were made for another state of the texture and sprite banks, which is not on the disc. That is also why
`make early-rom` leaves them out.
