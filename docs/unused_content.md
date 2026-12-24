# Unused and leftover content

What is in the five ROMs but cannot be seen, heard or reached in normal play. Unless an entry says otherwise it holds for
**all five builds** (`us_v77`, `pal_v77`, `jpn_v79`, `us_v80`, `pal_v80`).

The USA and Europe ROMs of one revision carry the same assets, and `jpn_v79` differs from 8.0 in one object map and one level
model, so there are three asset sets to compare: 7.7, 7.9 and 8.0.

Confidence:

- **Proven**: every way the game can select the item was checked in data *and* code, and none does.
- **No reference found**: nothing in data points at it and no constant in code matches, but some value is computed at run
  time, so a rare path could have been missed.
- **Probable**: the evidence is indirect.

## Highlights

| Build | What stands out |
| --- | --- |
| 7.7 only | A looping "PigRocketeer" in the unreachable level (also 7.9); placeholder text "Japanese" instead of level names; no Japanese text yet |
| 7.7 used, 7.9/8.0 left over | Older landing markings of Spaceport Alpha, the "KI" logo and sun sign of Star City |
| 7.9 and 8.0 | Japanese text, fonts, cheat names and title logo sit unused in the USA and Europe 8.0 ROMs; the English title logo is unused in the Japanese ROM |
| 8.0 | The crash screen works without its cheat; object map 88 was emptied |
| All | An unreachable level, four spare level models, 38 object types, eight portraits with stand-ins, signs for "Twilight City", a "PRO AM 64" logo, early dialogue, 21 cutscenes |

Different early artwork that is *not* in these ROMs is described in [star_fox_adventures_demo.md](star_fox_adventures_demo.md).

## How this was checked

- **Levels**: exit objects in all 138 object maps, the level lists in the miscellaneous tables (bank 15), and the constants
  passed to every level-loading function in the disassembly.
- **Objects**: placements in all object maps used by a level, objects spawned by `Animation` points, sky dome fields,
  HUD and menu tables, the racer and boss tables, vehicle part lists, and the id in every spawn call.
- **Models, sprites, textures**: a graph from object headers, level models, HUD, menu, particle and font tables and
  constants in code down to single textures. Everything described by its looks was decoded and viewed.
- **Sounds**: level headers, sound and `Animation` objects, engine tables, sound chains inside the bank, and named ids in code,
  including the ranges reached by adding a character or a counter.
- **Text**: message numbers in doors, triggers and `Animation` points, every call of `set_current_text` and
  `set_delayed_text`, and every load through the menu text pointer.
- **Code**: a function counts as unreferenced if no live function calls it, no code builds its address and no
  word in the data sections points to it.

- **Cutscenes**: the cutscene number of every `Animation` point, against every place that picks a number: the calls that load a
  level or a menu background, exits, the tables in bank 15 and the points that chain to another cutscene.

This is reading of data and code. Level 0x10, most of the unused cutscenes and the hidden exit of Hot Top Volcano were also run in
an emulator, see below.

## Levels

| Item | What it is | Evidence | Confidence |
| --- | --- | --- | --- |
| Level 0x10 "Horseshoe Gulch" | A horseshoe-shaped canyon of sand and grass (level model 19). The start points are there, but no checkpoints, balloons or zippers. No world, no music, car only | No exit, table or constant names it. The only level with race type 3, which race and HUD code still test for | Proven |
| Object map 88 (second map of 0x10) | Eight `Animation` points that fly a "PigRocketeer" round a loop. **7.7 and 7.9 only**: empty in 8.0 | Only level 0x10 uses the map | Proven |
| Level model 10 | Grassland with a dirt road, a yellow brick temple, orange cliffs, waterfalls and pools; 1852 triangles. Its outline is minimap sprite 11 | In no level header. Headers are the only source of model numbers | Proven |
| Level model 43 | Sea inside a ring of rock with three sandy islands; 884 triangles | as above | Proven |
| Level model 44 | Course through a lake of lava with three volcano cones; 1040 triangles | as above | Proven |
| Level model 45 | Snow-covered spiral mountain, a lower winter version of the first boss course (model 39): 392 of its 516 corner points are the same, but its top is at height 5216 instead of 8030; 1016 triangles | as above | Proven |
| Object map 57 | 35 checkpoints, 16 fir trees, 9 zippers, one start point. 60 of 61 positions fit the ground of the first Wizpig race (model 42) and 20 are shared with its map 38: an older layout of that race | In no level header | Proven unused; purpose Probable |
| Object map 63 | 22 checkpoints and a start point. Shares 18 positions with the Bubbler races (maps 43, 54) | In no level header | Proven unused; purpose Probable |
| Object map 69 | One `Animation` point that would spawn the walrus boss | In no level header | Proven |
| Object maps 10, 127, 133 (no objects), 81, 99 (0 bytes) | Empty slots | In no level header | Proven |
| Minimap sprites 7, 9, 11 | Three finished course outlines without the chequered start mark | In no level model header | Proven |

These look unused but are not: 0x15 "Front End" (its sky and objects are seen behind the logos), 0x24 "Sequence Area" (the opening of a new game),
and the trophy scenes 0x2F-0x33.

**A room that is never seen.** Level model 16, a box whose sides are grids in different colours, belongs to levels 0x15 "Front End", 0x27 "Options
Background", 0x2B "Ammy Seq" and 0x2C "Stopwatch Ammy". All four have race type 7, and for that type `render_scene` clears
`gDrawLevelSegments`, so the level itself is skipped and only sky and objects are drawn. Proven, all builds.

**Level 0x10 still works.** In `us_v77`, writing 0x10 to `gTrackIdToLoad` before a race starts loads it (tested with
[`tools/emu.py`](debugging.md)). The car can be driven, a minimap is drawn, there is a clock but no lap counter, and the
PigRocketeer flies its loop overhead. White patches in the canyon wall are not holes: 86 of the 469 triangles of the model have no texture and white
corner colours. The model is the same in all builds.

### Older versions of the island

Some cutscenes play on copies of the Central Area (model 0) that were made before it was finished. Same models in all builds; that they are older is
Probable, the differences are Proven.

| Model, level | Corner points shared | Differences from model 0 |
| --- | --- | --- |
| 37, 0x24 "Sequence Area" | 924 of 1101 with model 0 | The land beyond the tunnel to Snowflake Mountain is a plain green field instead of a walled snow area. The rim near (0, 520, -1250) has a gap that is closed in model 0. The tunnel to Dino Domain bends another way and ends in orange rock |
| 40, 0x2A "WizPig Mouth Seq" | 655 of 666 with model 37, only 592 with model 0 | The same tunnel to Dino Domain as in 37, and the [older pad of Taj](#older-pad). Probably the oldest of the three |

Object map 37 of level 0x24 has an `exit` to Dragon Forest at (-581, 218, 4756), beyond the end of the model (z 4044). In the Central Area
this exit is at (609, 592, 4137). With 0x24 written to `gTrackIdToLoad` before a race (`us_v77`), the level loads and the car can be driven.

### Working names

Level names that never appear on screen: 0x16 "Character Select Test", 0x17 "RC Car Sequence", 0x24 "Sequence Area", 0x2A "WizPig Mouth Seq",
0x2B "Ammy Seq", 0x2C "Stopwatch Ammy", 0x2D "Rocket Sequence", 0x38 "Party Seq 1", 0x3E "Wizspacenim", 0x3F "Lastbit", 0x40
"Lastbitb". The bosses are called "Walrus Boss", "Sherbet Boss" and "Dragon Boss" there; their return races "Walrus 2",
"Sherbet 2" and "Dragon 2".

In 7.7 the fourth (Japanese) name is the word "Japanese" for 44 of the 65 levels; the rest repeat a Latin name. 7.9 and 8.0 share one list with real
names for 30 levels and nothing for the other 35.

### Objects out of reach

Same positions in all builds.

- **Hot Top Volcano (0x07), object map 75: an exit under the start.** An `exit` of radius 64 at (-1517, 158, -2354), about 110 below the
  racers on the grid. It has no destination (-1), and a racer who touches it makes the main loop ask for menu 8, which does not
  exist. `menu_loop` then returns a word of its stack that nothing has set. The code is the same in every build, but the leftover
  is not. In the emulator, with the racer moved onto the exit in a Tracks mode race: **`us_v77` and `pal_v77` stay on a black
  screen; `jpn_v79`, `us_v80` and `pal_v80` load the Central Area**, which can then be driven in. As the value is a leftover, another
  way of getting there may end elsewhere. How a racer can fall there in normal play was not tested.
- **Dragon Boss and Dragon 2 (0x29, 0x36), object maps 44 and 55**: a golden balloon at (173, 164, -47) and a spare start point at
  (-340, 188, 212). The lowest surface of the level above them is at 484 and 367, with nothing below.

### Unused cutscenes

A cutscene is the set of `Animation` points of a level that share a number. Twenty-one of them are never asked for. They are the same
in all builds. Confidence: Proven.

| Level, cutscene | What it shows |
| --- | --- |
| 0x24 "Sequence Area", 14 | Six points: dialogue message 6, "The sorcerer Wizpig has cast a wicked spell over Timber's Island...", in front of the sky. It then chains to 15, the real opening of a new game. Nothing else uses message 6 |
| 0x00 Central Area, 15 | An earlier opening (30 points) in the ordinary hub, in daylight, with other camera positions and a magic carpet. The real opening in 0x24 has 84 points and shares none |
| 0x00 Central Area, 1 and 0x24, 1 | The same camera flight over the island, eight points |
| 0x01 Walrus Boss, 1 and 0x34 Walrus 2, 1 | The same flight along the course, 33 points |
| 0x26 TrickyTops 1, 1 and 0x2E TrickyTops 2, 1 | The same flight along the course, 14 points. Number 1 is the preview the track menu shows, and boss courses are not in that menu |
| 0x26 and 0x2E, 21 | One point that places a car |
| 0x15 "Front End", 1 | The Rareware logo standing in the sky |
| 0x15 "Front End", 2 | Diddy flying past in a plane |
| 0x27 "Options Background", 1 | A small trophy turning in the sky |
| 0x07 Hot Top Volcano, 0x08 Whale Bay, 0x13 Boulder Canyon, 0x1E Treasure Caves, 11 | An older award scene: Taj, as the object `GBParkwarden`, next to the winner. No other scene uses this object |
| The same four levels, 12 | Sparkles, a white flash, and a golden balloon appears. The game plays number 10 after a win |

All but the four boss course flights, number 21 and the award scenes of the last three levels were seen in the emulator (`us_v77`), by changing the
table of title screen demos.

## Objects

38 of the 304 object types are never placed or spawned. Numbers are header id and, in brackets, the id object maps use; names are
the ones in the ROM. Confidence: No reference found (all spawn calls were read, but some take their id from tables).

| Object | Looks like / behaviour |
| --- | --- |
| 38 [154] EmptyHover | Hovercraft without a driver |
| 54 [226] SpaceTree | Green alien plant |
| 57 [34] Reeds | Bulrushes |
| 58 [16] smoke | Smoke source; only user of behaviour 6 |
| 59 [23] Dinosaur1 | Yellow dinosaur with green stripes |
| 61 [104] Dinosaur3 | Head and neck of a long-necked dinosaur. The start point marker, object 97 `setuppoint`, uses the same model (241) |
| 219 [179] AnimDinosaur2 | Animated version of a dinosaur |
| 64 [33] Signs | Four wooden signs: a balloon, "30", "60" and "100" |
| 66 [62] Mist | Mist sprite |
| 71 [279] piglog | Log |
| 72 [79] boulder | Boulder |
| 76 [281] KeithPigDoor | Octagonal purple and gold door with Wizpig's face |
| 83 [157] NoentryDoor | Wooden door |
| 85 [115] SeaMonster | Striped neck and head; only user of behaviour 40 |
| 86 [48] Dinoisle | Small brown island |
| 87 [53] skycontrol | Editor icon, sun and cloud; behaviour 26 |
| 95 [117] bonus | Flat blue "BONUS" panel; behaviour 41 |
| 100 [105] rgbalight | Plain light-blue shapes; behaviour 33 |
| 101 [119] introcam | Behaviour 42 |
| 105 [304] InfoPoint | Shows a message when a racer comes near; behaviour 52. See [dialogue](#dialogue) |
| 107 [196] wavepower | Behaviour 60 |
| 114 [45] wballoonpop | Pop of a balloon; behaviour 23 |
| 129 [116] BonusGem | Spinning purple gem |
| 158 [202] SpaceShip2 | Green cargo ship with the number 14 |
| 164 [171] SelectionHill | Piece of ground with a plank fence. Named in a cutscene, but never spawned, see below |
| 165 [172] Widescreen | Black bar |
| 186 [37] audioseq | Editor icon, music notes; behaviour 20 |
| 194 [167] Leefan | Steel fan |
| 199 [59] dome3, 201 [47] dome5, 213 [273] dome17 | Sky domes: blue sky with a sun and green hills; planets; plain blue to purple |
| 214 [142] selectionshadow | Shadow |
| 218 [270] DoorOpener | Behaviour 113 |
| 260 [169] GoldBaloonSprit | Flat golden balloon |
| 261 [259], 262 [230], 263 [231] SpaceColumn1-3 | Temple columns with a different figure on each |
| 277 [8] hittester | Behaviour 70 |

"SelectionHill" is named by one `Animation` point, in object map 131 (level 0x3B, "Walrus Boss Anim 1"). But that point is the second of its path, and
the game spawns only what the first point (order 0) names, here "sparklything" (`animation_spawn_actors`, `obj_init_animation`; all
builds). Its name suggests an older character selection (a reading). Its texture list also has 318, a white rail fence, which no triangle uses.

271 [283] "MagnetFX" is not on the list: code spawns it with its id split over two bytes.

Behaviour numbers with no object type at all: 21, 24, 25, 34, 35, 48, 86, 94, 96, 101-103, 114 and 120-127. Number 58 has none
either, but code gives it to ghosts.

## Models

No object header, HUD table or menu table names these, and no code loads a model by a constant number. Confidence: Proven.

| Model | Picture |
| --- | --- |
| 18 | Flat "1ST" sign |
| 74 | Pipsy in a pink hovercraft |
| 200, 201 | Plane and hovercraft without driver, red/yellow and yellow |
| 238, 243 | White faceted ball; flat wooden block with a green top |
| 262, 263 | Red and yellow chevron strip; six-sided ring in the same colours |
| 265-269 | Portrait cards of Bumper, Drumstick, Krunch, Pipsy and Tiptup |
| 270-276 | Seven shiny balloons, each with the face of a character on the front: Krunch (orange), Bumper (yellow), Tiptup (blue), Timber (green), Banjo (turquoise), Drumstick (red), Pipsy (magenta). None for Diddy, Conker or T.T. |
| 278-281 | Four white and green balloons with the numbers 1 to 4 on the front |
| 284 | Turtle figure (reading: Tiptup) |
| 285 | Solid Rare logo |
| 303 | Forked lightning |
| 374 | Red and yellow hot-air balloon with three logos in turn around it, each three times: **"PRO AM 64"**, "Nintendo" and the Rare "R" |
| 379 | Blue dome with stars |

## Sprites

193 sprites, same numbers in all builds. Referenced by nothing; confidence: Proven unless noted.

| Sprite | Picture |
| --- | --- |
| 7, 9, 11 | Minimaps, see [Levels](#levels) |
| 54 | Rainbow |
| 58 | Pair of eyes in a dark ball |
| 65, 66, 68 | "LAP", "/", and position digits 1-8: an older race display |
| 88 | Eight early character portraits. Krunch, Bumper, Tiptup, Drumstick and Pipsy are drawn. The other three are only the words "Squirrel", "TIGER" and "BANJO" where Conker, Timber and Banjo belong |
| 95 | **"PRO AM 64"** over chequered flags. It is in the HUD table (entry 40), but no code draws that entry. No reference found |
| 99 | Balloon string, 20 frames |
| 124, 131, 132 | Water lily; torch with eyes; red ball |
| 134 | Wooden sign "ANCIENT LAKE"; the sign in the game is 3D texture 144 |
| 139, 140 | "EXIT" and traffic light icons |
| 152, 153 | Red and blue star balloons on a gift box |
| 159, 160 | Spinning gold coin with the Rare "R", 11 frames; silver coin seen from the side |
| 175, 178 | Splash, 17 frames; small pop |
| 187 | Tiles with the letters R, A, E |

Sprites 118, 125-127, 137, 145, 154, 164, 173 and 176 are used only by the objects above, and 43, 51 and 103 only by
unused particles. Of 71 particle descriptions, 5-7, 9, 12, 19-21, 30-32, 36, 46, 48, 49, 54, 64, 65 and 70 are never requested (No
reference found).

## Textures

### 2D (bank 4)

125 textures in every build are part of no used or unused sprite, font, HUD or menu entry other than the sprites above. Numbers
from 394 up are 10 higher in 7.9 and 8.0; the list gives the 7.7 numbers.

3-7, 24, 26, 28, 53, 60, 68, 71, 72, 105, 210, 211, 229, 242, 243, 245-252, 328-335, 364-383, 490, 491, 509, 510, 512-516, 521, 522,
545-550, 585-596, 685-708, 735-748, 877-879.

Single pictures among them: 3, 4, 5 are three **crosshairs** (square, circle, X), 6 a shadow outline, 68 a waterfall, 71 a red and
green lattice, 72 a shoal of fish.

**Title logo.** 7.9 added a Japanese logo in ten tiles (textures 394-403, menu entries 91-100). Only the Japanese title screen lists
them; `us_v80` and `pal_v80` list entries 80-90, the English logo, as 7.7 does. So the Japanese logo is unused in both 8.0 ROMs
and the English one in `jpn_v79`. Proven: `sGameTitleTileTextures` was read in each ROM.

### 3D (bank 2)

Referenced by no level or object model: 168 of 1401 in 7.7, 187 of 1416 in 7.9 and 8.0. Proven. The most telling ones:

| Texture | Picture |
| --- | --- |
| 36 | Small early "DIDDY KONG RACING" logo |
| 1061 | "PRO AM 64" logo (on the unused balloon, model 374) |
| **1288** | Sign **"TWILIGHT CITY"**. No level has this name. It is an older name of Star City (Proven, all builds): the voice for that level has this name too, see [below](#old-track-names). The sign lies among those of Future Fun Land (1285-1289), where Star City is the missing one |
| 1187-1190 | Plain signs "WHALE BAY", "TREASURE CAVES", "CRESCENT ISLAND" and "PIRATE LAGOON"; the finished ones are 1267-1270 (level model 15) |
| 97, 98; 758-761 | N64 logo in two halves; "Nintendo" outline logo |
| 361-364, 393-396, 462-465, 488-491, 515-518, 631-634, 647-650 | Faces for balloons: Banjo, Drumstick, Bumper, Krunch, Pipsy, Timber, Tiptup |
| 536-551 | Balloon faces with the numbers 1 to 4 |
| 906, 936, 1008, 1036, 1143 | Portraits of Bumper, Drumstick, Krunch, Pipsy and Tiptup, used by the cards (models 265-269) |
| 423, 424, 582; 616 | Skin and eye of Diddy; eye and mouth of T.T. |
| 933, 934; 1012, 1014, 1015, 1183-1185 | T.T. door; wooden door pieces with a blue balloon, "?" and a red tick |
| 1114-1116, 1119, 1123, 1124, 1298-1301; 1118 | Spaceship panels; a ringed planet |
| 1336-1363 | Exact copies of menu pictures from the 2D bank (vehicles, T.T., ON, OFF, player labels) |
| 13, 53, 194, 460, 595, 727, 746, 1238, 1243, 1245, 1247 | Exact copies of 3D textures that are used |

<a id="older-pad"></a>
**Older pad of Taj.** Texture 594, a sun, is used by level model 40 only ("WizPig Mouth Seq", level 0x2A), a copy of the island for a cutscene. It lies
on the same corner points where the island models 0, 37, 53 and 54 have 248, an elephant's head. So the pad most likely showed a sun first
(Probable). Whether the cutscene ever shows it was not checked.

<a id="old-track-names"></a>
**Old track names.** `gTTVoiceLines` has the sound that the track menu plays for each level number. In all builds three of them still carry another name in the
sound table than the level has now:

| Level | Sound | Name | Sample |
| --- | --- | --- | --- |
| 33 Star City | 0x125 | `TWILIGHTCITY` | `dean_twilight` |
| 31 Haunted Woods | 0x11E | `JEWELMINES` | `dean_jewel` |
| 25 Smokey Castle | 0x12E | `TCHESTCASTLE` | `dean_treasure_chest` |

That the names are old is Proven for Star City (the sign agrees) and Probable for the other two. What the recordings say was not checked.

**Old names of the game and of Krunch.** Two more samples in use keep a name that the game no longer shows. The sound of the title screen, 0x105 `PROAM64`, is
sample `pro_am64`, like the unused "PRO AM 64" logos ([sprite 95](#sprites), texture 1061). Only the name is old: the voice says
"Diddy Kong Racing". Probably the new recording took the place of an older one and kept its name. The voice for choosing Krunch, 0x87 `C1_SELECT`, is `name_krash`, but
says "My name's Krunch"; the other nine are named after the characters as we know them, apart from the spellings "timba" and "ticktock". Names Proven in all builds; that "Krash" was Krunch's
earlier name is Probable.

<details><summary>Full list</summary>

7.7: 7 13 36 53 57 97 98 194 197 257 361-364 379 393-396 412 423 424 460 462-465 488-491 515-518 536-551 561 582 592 595 599 610
616 631-634 647-650 695 727 746 758-761 784 801 897 906 933 934 936 1000 1004 1005 1008 1012 1014 1015 1036 1061 1076 1080 1108
1114-1116 1118 1119 1123 1124 1143 1179 1183-1191 1203 1206 1208-1211 1236 1238 1242-1245 1247 1252 1253 1288 1298-1301
1306-1313 1336-1364 1385.

7.9 and 8.0: the same and 4, 84-95, 703, 721, 748, 785, 899, 1399.

Textures that only the unused models use are in this list; textures of the four spare level models are not counted.
</details>

**Used in 7.7, left over in 7.9 and 8.0** (Proven):

| Textures | Where they were used | Replaced by |
| --- | --- | --- |
| 84-95, 703, 785, 899, 1399 | Spaceport Alpha: landing floor with letters and circles, 44 x 44 pixels | 1401-1413, 32 x 32 pixels |
| 4, 721, 748 | Star City: unlit neon sign, **Killer Instinct "KI" logo**, neon sun | 1414 (lit neon sign), 1415 (red panel) |

The loader supports colour-indexed textures, but no build contains one and the palette bank is empty.

## Fonts

| Item | Builds | Evidence | Confidence |
| --- | --- | --- | --- |
| "SubtitleFont", the fourth font of bank 44 | USA, Europe | `load_font` is only ever called with 0, 1 and 2. The Japanese build uses the number 3, but for its own fonts | No reference found |
| Japanese fonts, 823,296 bytes | `us_v80`, `pal_v80` | The code that reads bank 46 exists only in `jpn_v79` | Proven |
| Early Japanese font, 70,272 bytes | 7.7 | as above | Proven |
| Text " DIBANK ", "dwise/seq_sample", "dsmith/models/darkmoon", "SKYDOME", "FREE dome1" in name fields | all | Memory left over from the build tool | Proven |

## Dialogue

Bank 6 holds 85 messages per language: English, German, French and, from 7.9 on, Japanese. 26 of the 85 are never requested.
Nothing places the InfoPoint object, the one object made to show any message by number. Message 6, the first version of the story, is
not in this count: an `Animation` point asks for it, but only in an [unused cutscene](#unused-cutscenes).

Two facts support the list. The Japanese version leaves 18 of the 26 blank, and the French one 15. The only other blank messages are 6 and 7, in Japanese.
7 is in use: it is the greeting with which the dialogue of Taj starts (`taj_menu_loop`, all builds).

| Message | English text (shortened) |
| --- | --- |
| 1 | "This is the start of some even more crummy text sequence" / "This is the second page of text." |
| 2 | "Welcome to the Racing Kingdom!! This is the Trophy Cabinet Room. You cannot activate it until you collect all the Golden Balloons from this World!!!" |
| 3 | "This will eventually give you information and guidance when you first enter this world" |
| 5 | "WELL DONE! TAKE THIS AS FIRST PRIZE! A GOLDEN BALLOON!" |
| 8 | "HELLO OLD FRIEND! **MY NAME IS PARK WARDEN** YOU CAN CHANGE YOUR VEHICLE HERE BY HONKING YOUR HORN!" - probably an earlier role of Taj, whose sounds are still named "warden" |
| 12 | "You have collected your first Golden Balloon. You can now use this, to enter the DINO DOMAIN!!!" |
| 13-16 | "T.T. Challenge Key. Use this key to enter the Challenge Room in the ... Lobby!", one per world |
| 22, 23, 45 | Introductions to the boss races "TRICKYTOPS", "WALLY WALRUS" and "DRAGON RAVINE". The dragon is called Smokey, the race three laps |
| 32 | "WE HAVE LIFTOFF! THE ROCKET JETS OFF INTO DEEP SPACE! MYSTERIOUSLY HEADING TOWARDS A STRANGE PLANET!" |
| 37, 43 | Door texts "TRICKYTOPS BOSS LEVEL" and "OCTOPUS BOSS LEVEL"; all boss doors use the general message 44 |
| 38-41 | Trophy race door texts for four worlds; the cabinets use message 4 |
| 46-48 | A beaten boss: "Now try the silver coin challenge", "Now try the trophy race" |
| 52, 54 | Subtitles "Collect ALL the SILVER COINS from my world" and "You have earned a PIECE of the AMULET!" |
| 65 | "WELL DONE!! YOU HAVE SAVED THIS WORLD. HAVE YOU TRIED THE TROPHY CABINET OR FOUND THE KEY YET?" |

Confidence: No reference found. The numbers come from object data and from sums in the menu code, and all of them were
followed.

## Menu text

186 strings per language in 7.7, 192 in 7.9 and 8.0. No code of any build loads these (Proven):

| Number | English text |
| --- | --- |
| 12 | GOLD COIN |
| 38 | HELP |
| 92, 101 | REPLACE PAK AND RETRY; RETRY |
| 110 | PAK NOTES |
| 118 | MORE |

The strings 148-150, "CLEAR ALL CODES?", "OK", "CANCEL", are used.

**Languages.** The setting has room for English, German, French and Japanese.

| Build | Selectable | In the ROM but not selectable |
| --- | --- | --- |
| `us_v77` | English, French | German. Japanese is an empty table: all 186 entries missing |
| `pal_v77` | English, German, French | Japanese, as above |
| `jpn_v79` | none, always Japanese | English, German and French. `set_language` is empty and never called |
| `us_v80` | English, French | German; complete Japanese text |
| `pal_v80` | English, German, French | Complete Japanese text |

Proven from the constants passed to `set_language`. The unselectable ones need bits 2 and 3 of the saved settings to be changed by
hand, and only `jpn_v79` has the code that draws Japanese characters.

## Music

66 sequences, identical in all builds. The secret "JUKEBOX" menu can play every number, so "unused" means "not used by the game itself".

| Sequence | What | Confidence |
| --- | --- | --- |
| 12 `sea_2b` | A full, looping piece with 13 playing channels. No level, object or code names it | No reference found |
| 27 `ominous1` | Eleven notes in five channels, no loop | No reference found |
| 26 `slt_dk6`, channel 6 | The character select music gives each character a channel. Channel 6 has 92 notes, belongs to no character, and is switched off in all three menus that start this music. No later code switches it on | Proven for the menus |

Names are the ones stored in the ROM. Channel 14 of the hub music, and channels 10, 11 and 15, are switched on near Taj and are not unused.

## Sound effects

640 sound ids point to 784 samples. 68 named ids and 47 named "UNUSED" have no sample. Ids with a sample that nothing requests (No
reference found):

| Id | Name | Sample |
| --- | --- | --- |
| 0x12 | MISSILE_FIRE | `misle_fr1` |
| 0x24, 0x112, 0x114 | PARKY_CONG, PW_MAGICWORD, PW_SPARKLY | `new_warden2`, `warden_magic1`, `collect_coin1` |
| 0x48, 0x62 | KEV_TRIG35, KEV_TRIG107 | `tricky_start1`, `electric_spark` |
| 0xAB, 0xB0 | JUMP, HOVERSPIN | `what_06`, `land_grass1` |
| 0x103, 0x104 | RC_CARSKID, RC_CARREVS | `drive_past1`, `tiger_drive1` |
| 0x10B, 0x10D, 0x10E | LAND_GRASS, SKID_STONES, SKID_SAND | `land_grass1`, `kids_laugh`, `plane_swoop` |
| 0x224 | DRAGON_FLAP2 | `wing_flap1` |

**A trap that throws racers up.** Sound 0x139 SPRING_TRAP (`spring_trap`) is only played by the handling of attack type 5, for cars and for
hovercraft: the racer stops and is thrown into the air. Nothing sets this type, see [unused numbers](#unused-numbers).

**Two missing characters.** All character voices come in groups of twelve, C1 to C12, but the game has ten characters. C11 and
C12 are silent except for 0x85, 0x86, 0x91, 0x92, 0x9D, 0x9E, 0x220 and 0x221, which hold walrus samples (`wally_*`).

**Samples that no sound id, engine or sample chain reaches** (Proven by following the tables; numbers start at 1):
2 `splashy_waterfall`, 22 `wtrfl_22`, 36 `skid_dst`, 50 `crash_into_wall1`, 82 `what_09`, 88 `select_up_dwn`, 90 `splash_1`, 92 `stream1`,
112 `tyre_inflate`, 126 and 127 `hover_fan1/2`, 160 and 366-368 `dean_hi_there`, 188 `banjo30`, 440 `more_warden16`, 449-453
`firework_pop1-5`, 456 and 457 `dino_foot`, 459 and 460 `tricky1/2`, 498 `windmill`, 619-622 `more_stopwatch6`, 757 `bridge_bell_LINK`, 784
`dactil_hit`. Another 12 are duplicates of samples in use, and 8 are 150-byte blanks.

Sample 78 has no id of its own but plays as part of 0x130; samples 81 and 87 are engine sounds.

## Cheats

29 cheats, the same in all builds. Those that cannot be entered or do nothing:

| Bit | Code | Description in the ROM | State | Confidence |
| --- | --- | --- | --- | --- |
| 0 | 1058732594 | Control T.T. | Set by beating all T.T. times | Proven |
| 1 | 8649305321 | Control Drumstick | Set by finding Drumstick | Proven |
| 2 | 0986754321 | Mirrored tracks | Set by Adventure Two | Proven |
| 3 | 1234567890 | **High Speed Racing** | **No code tests this bit** | Proven |
| 9 | 8846325012 | **Print coords** | Works, but nothing sets it: prints the position of player 1 as three numbers once the race has started | Proven |
| 26 | EOLAOBFENRLONE | Free Balloon | Can be typed; the credits never show it. Opening a save file adds one balloon and removes the cheat from both words below, so it has to be typed again for the next one | Proven |
| 27 | EPC | EPC Lock Up Display | as above, see [debug features](#debug-features) | Proven |
| 28 | DODGYROMMER | ROM checksum | as above; prints the checksum of the ROM | Proven |

The entry screen offers only letters, so the five codes made of digits cannot be typed. The words in RAM:

| | `us_v77` | `pal_v77` | `jpn_v79` | `us_v80` | `pal_v80` |
| --- | --- | --- | --- | --- | --- |
| Active cheats | 800DFD98 | 800DFE28 | 800E17F8 | 800E0318 | 800E03A8 |
| Unlocked cheats | 800DFD9C | 800DFE2C | 800E17FC | 800E031C | 800E03AC |

`us_v80` and `pal_v80` also hold a Japanese description of every cheat and never show it.

## Default records

Bank 15, table 23 holds the best times of a new save. A vehicle that is not allowed on a course has 3:00.00 for the race,
1:00.00 for the lap and the initials **ABC** instead of a real time by "DKR". Checked for all 20 courses: no
allowed combination has the placeholder, so normal play cannot show it. Proven.

## Debug features

| Feature | State | Evidence |
| --- | --- | --- |
| Crash screen | A CPU fault writes a file "CORE" to the Controller Pak in port 1. The next start shows five pages of registers and stack, then deletes it. **In 7.7 and 7.9 only with the EPC cheat; `us_v80` and `pal_v80` dropped the test, so any crash is saved.** The dump for failed memory allocation still asks for the cheat | Code read in all builds |
| Coordinates | See cheat bit 9 | |
| Checkpoint view | `debug_render_checkpoints` and its helper draw the course checkpoints. Nothing calls them | Unreferenced function |
| Sound zones | `audspat_debug_render_lines` draws the lines sounds move along. Nothing calls it | Unreferenced function |
| Memory report | `mempool_print_tags_screen` prints pool use by colour tag; `mempool_print_tags_usb` and `mmSlotPrint` belong to it | Unreferenced functions |
| Matrix printout | `debug_print_fixed_matrix_values`, `debug_print_float_matrix_values` | Unreferenced functions |
| "Duplicate checkpoint" message | Printed on screen if a course has the same checkpoint twice. Not tested whether a course in the ROM does | One `render_printf` call in `objects.c` code |
| "BBB" message | In the main loop behind a counter that stops at 10,000,000 and a test for more than 20,000,000, so never printed | `thread3_main` |
| Invisible geometry | Level triangles with batch flag 0x100 are skipped. The test is at 80029748 in 7.7 and 7.9 and at 80029788 in 8.0 | Not a switch, only a place to patch |
| Editor objects | Start points, cameras, triggers and similar objects have models and icons ("HIT", "EXIT", "MODE", "CHECK", camera, fog, "AI") that are never drawn. Their flags are tested at 80012D70 in every build | as above |

## Unreferenced code

213 functions, about 22.5 KB, cannot be reached from any live code in each build; 37 belong to the N64 library. The list is
the same in the USA and Europe ROMs of both revisions. `jpn_v79` adds `set_language`. The more interesting ones:

| Function | `us_v77` | `pal_v77` | `jpn_v79` | `us_v80` | `pal_v80` |
| --- | --- | --- | --- | --- | --- |
| `debug_render_checkpoints` | 8001BB68 | 8001BB68 | 8001BB68 | 8001BB9C | 8001BB9C |
| `debug_render_checkpoint_node` | 8001BC40 | 8001BC40 | 8001BC40 | 8001BC74 | 8001BC74 |
| `audspat_debug_render_lines` | 8000A184 | 8000A184 | 8000A184 | 8000A184 | 8000A184 |
| `audspat_debug_render_line` | 8000A414 | 8000A414 | 8000A414 | 8000A414 | 8000A414 |
| `mempool_print_tags_screen` | 80071B54 | 80071B54 | 80071C34 | 80071D94 | 80071D94 |
| `mempool_print_tags_usb` | 80071AD8 | 80071AD8 | 80071BB8 | 80071D18 | 80071D18 |
| `mmSlotPrint` | 80071C74 | 80071C74 | 80071D54 | 80071EB4 | 80071EB4 |
| `debug_print_fixed_matrix_values` | 80069F64 | 80069F64 | 8006A034 | 8006A1A4 | 8006A1A4 |
| `debug_print_float_matrix_values` | 8006A03C | 8006A03C | 8006A10C | 8006A27C | 8006A27C |
| `screenimage_load` | 8007F640 | 8007F640 | 8007F950 | 8007FA90 | 8007FA90 |
| `screenimage_draw` | 8007F714 | 8007F714 | 8007FA24 | 8007FB64 | 8007FB64 |
| `music_next` | 80001954 | 80001954 | 80001954 | 80001954 | 80001954 |
| `search_level_properties_forwards` | 8006AC00 | 8006AC00 | 8006ACD0 | 8006AE40 | 8006AE40 |
| `search_level_properties_backwards` | 8006AE2C | 8006AE2C | 8006AEFC | 8006B06C | 8006B06C |
| `leveltable_non_challenge_count` | 8006B018 | 8006B018 | 8006B0E8 | 8006B258 | 8006B258 |
| `leveltable_world_level_count` | 8006B054 | 8006B054 | 8006B124 | 8006B294 | 8006B294 |
| `cam_move` | 80069ACC | 80069ACC | 80069B9C | 80069D0C | 80069D0C |
| `cam_rotate` | 80069CB4 | 80069CB4 | 80069D84 | 80069EF4 | 80069EF4 |
| `set_racer_position_and_angle` | 8001E13C | 8001E13C | 8001E13C | 8001E170 | 8001E170 |
| `lensflare_off` | 800AC850 | 800AC8E0 | 800ACE50 | 800ACDB0 | 800ACE40 |
| `lensflare_on` | 800AC860 | 800AC8F0 | 800ACE60 | 800ACDC0 | 800ACE50 |
| `rain_opacity_set` | 800AD4AC | 800AD53C | 800ADAAC | 800ADA0C | 800ADA9C |
| `light_setup_colour_change` | 80032248 | 80032248 | 80032248 | 80032288 | 80032288 |
| `light_setup_intensity_change` | 80032344 | 80032344 | 80032344 | 80032384 | 80032384 |
| `calc_dyn_lighting_for_level_segment` | 800708D0 | 800708D0 | 800709B0 | 80070B10 | 80070B10 |
| `bgdraw_chequer_on` | 80078778 | 80078778 | 80078A88 | 80078BC8 | 80078BC8 |
| `render_active_particles` | 800B3678 | 800B3708 | 800B3C78 | 800B3BD8 | 800B3C68 |
| `render_global_dialogue_text` | 800C510C | 800C519C | 800C5508 | 800C566C | 800C56FC |
| `asset_table_load_zipped` | 80076CF0 | 80076CF0 | 80076E70 | 80076FB0 | 80076FB0 |
| `vi_refresh_rate` | 8007AB34 | 8007AB34 | 8007AE44 | 8007AF84 | 8007AF84 |
| `gfxtask_run_xbus_2` | 800775B0 | 800775B0 | 800778C0 | 80077A00 | 80077A00 |
| `gfxtask_run_fifo` | 80077734 | 80077734 | 80077A44 | 80077B84 | 80077B84 |
| `gfxtask_run_fifo_2` | 800778C8 | 800778C8 | 80077BD8 | 80077D18 | 80077D18 |
| `gfxtask_run_rdp` | 80077AAC | 80077AAC | 80077DBC | 80077EFC | 80077EFC |

`screenimage_load` and `screenimage_draw` would show full-screen pictures; the bank for them is empty in every build. `music_next` steps through
the sequences.

Strings without any reference include:

- "OH DEAR - No audio DMA buffers left" and "Don't worry - game should cope OK"
- "Particle has been freed twice, this is Super Safe, Honest!"
- "ARGHHHHHHHHH", "BossLev problem" and "Block may be specified using 'P' on water group node."
- "audio manager: RCP audio interface bug caused DMA from bad address - move audiomgr.c in the makelist!"
- Names of interlaced 640 x 480 video modes, and "VERSION XXXXXXXX"
- "CAR", "HOV" and "PLN" with a table that points to them (`sUnusedVehicleNames`), and "Swapping", next to each other: probably a message for
  changing the vehicle
- The build stamp with date, time and the name "L.Schuneman"; see [versions_code.md](versions_code.md)

Most look like the arguments of print calls that were compiled out (Probable).

### RSP programs and boot code

- Three of the four graphics microcodes never run: `f3ddkr_dram`, `f3ddkr_fifo` and `ucode_unknown_2`. The last one draws arrays of simple objects in a format
  the game does not have, and is probably Nintendo's Turbo3D. About 12 KiB of code. See [microcode.md](microcode.md).
- The boot code carries a font (A-Z, 0-9 and five signs) and a copy of `rspboot` that it never uses. This part comes from Nintendo, not from the game.

### Unused numbers

| Item | State | Confidence |
| --- | --- | --- |
| Vehicle 3 (flying car) | The racer table has a row for it that repeats the cars, and two places in the code test for it. No level, trigger or code selects it. It works: with 3 written to `gPlayerSelectVehicle` before a race (`us_v77`), all racers get their own cars, floating above the road without wheels, and the race runs normally | No reference found |
| Vehicles 8 and 9 (bosses) | `Terryboss`, a pterodactyl, and `SnowballBoss`, a snowball. The racer table has both, but nothing selects the numbers and no map or code places the objects. Tested as above: with 8 the race runs and the player can fly, driven by the code of Smokey; with 9 the racers load but never move, as no function belongs to this number. The pterodactyls and snowballs met in levels are other objects (`pterodactyl`, `SnowBall`) | No reference found; test seen in the emulator |
| Vehicle 4 (loop) | **Used**: mode change triggers in Walrus Cove and Darkmoon Caverns select it for the loops. Only its racer table row, again a copy of the cars, is spare | Proven |
| Menus 2, 4, 7, 9, 0x10, 0x12, 0x1B | Never passed to `menu_init` or `load_menu_with_level_background` in any build | Proven |
| Menu 8 | `menu_init` and `menu_loop` have no case for it, but the main loop asks for it when a racer takes an exit without destination. One such exit exists, [under Hot Top Volcano](#objects-out-of-reach) | Seen in the emulator in all builds |
| Menu 0x16 | The main loop still asks for it in one branch, but `menu_init` has no screen for it | Probable: whether the branch can run was not settled |
| Attack type 5 | The attack handlers of cars and hovercraft have a case for it, with a sound of its own (0x139). All 14 instructions that set the type of an attack write 1, 2, 4 or 6 | Proven |
| Screen transition 6 | A blend from the last fade colour to the next, next to the plain fade (0), barn doors (1, 2, 5), circle (3) and waves (4). All fixed transitions are 0 or 3, and in an `Animation` point the value 6 means a coloured flash instead | Proven |
| Three white fades | One fade in and one fade out in the menu data (both 18 frames) and one fade of 20 frames in the main loop's data. All the fades in use there are black | Proven |
| Camera mode 2 | Neither set nor handled | No reference found |
