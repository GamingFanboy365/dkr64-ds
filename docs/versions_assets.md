# Assets: differences between the five builds

The asset block (50 banks: textures, levels, models, text, sound) exists in **three** variants, not five.

| Build | Block size | SHA-1 of the whole block, offset table included |
| --- | --- | --- |
| `us_v77`, `pal_v77` | 0x9DCAD0 | `4a7c41f78fde0d95428be3185565215816f0c563` |
| `jpn_v79` | 0xA9FF10 | `958b43ed546ddf50c869272c32c21631e5fdc0ac` |
| `us_v80`, `pal_v80` | 0xA9FEF0 | `7c3b1d346c29774e9c30e4cb897b525f3833b1b5` |

- **USA and Europe of the same revision are byte-identical here.** Everything that differs between them is code
  (see [versions_code.md](versions_code.md)).
- Almost every asset change was made between 7.7 and 7.9.
- 7.9 and 8.0 differ in only two entries: the Spaceport Alpha model and one object map of Horseshoe Gulch.
- The Japanese text, fonts and title logo first appear in 7.9 and are **still in both 8.0 ROMs**, unused.

## How this was checked

`tools/asset_diff.py` reproduces the comparison in about a second (it needs all five ROMs in `baseroms/`):

```bash
.venv/bin/python tools/asset_diff.py
```

- Banks are compared by hash, then entry by entry after decompression. Entries are matched by content first, so a renumbered
  entry is not reported as a change, and then by id.
- Object names are the internal names stored in the object headers. Coordinates are the game's own units.
- Level models were compared triangle by triangle: position, vertex colour, texture coordinates, texture and flags.
- Changed textures were decoded to images and looked at. Changed parts of level models were drawn with a small software
  renderer (scratch code, not in this repository) from the same camera position for each build, and compared by eye.
  No emulator was used, so remarks about how something looks or behaves in play are marked as such.

Bank numbers and level ids are decimal. `7.7` means both 7.7 ROMs, `8.0` both 8.0 ROMs.

| Bank | Contents | 7.7 -> 7.9 | 7.9 -> 8.0 |
| --- | --- | --- | --- |
| 2 / 3 | 3D textures | 5 changed, 15 added (1401 -> 1416) | same |
| 4 / 5 | 2D textures | 10 inserted at 394 (906 -> 916) | same |
| 6 / 7 | in-game text | 85 Japanese slots added (255 -> 340), padding in 4 entries | same |
| 8 / 9 | menu text | 6 strings per language added, Japanese filled in | same |
| 12 / 13 | sprites | texture ids moved by 10, nothing else | same |
| 15 / 16 | misc | entry 65 (cheat table) gains a Japanese column | same |
| 18 | menu element ids | 11 inserted for the Japanese logo | same |
| 21 / 20 | object maps | 6, 18, 87, 129, 131 | 88 |
| 23 / 22 | level headers | meaningless bytes only | same |
| 25 / 24 | level names | Japanese names replace a placeholder | same |
| 27 / 26 | level models | 4, 11, 12, 18, 34 | 18 |
| 39 | audio | 2 bytes in the sound table | same |
| 43 | particle behaviours | meaningless bytes only | same |
| 44 | fonts | meaningless bytes only | same |
| 45 / 46 | Japanese fonts | replaced completely | same |

The other banks are identical in all five ROMs: AI behaviour (0, 1), object models (28, 29), animations (30-32), object headers
and ids (33-35), particles (40, 41), HUD and weather ids (17, 19), audio offsets (38), sprite ids for particles (47) and
ghosts (48, 49). Banks 10, 14 and 37 are empty everywhere.

## Regional differences

### USA and Europe

None. English, German and French text is present in every ROM; the options menu decides what can be selected.

### Japan

Only one asset difference is truly unique to the Japanese ROM: its Spaceport Alpha model (bank 27, entry 18) is an
intermediate version with two mistakes that 8.0 repaired.

| | 7.7 | 7.9 Japan | 8.0 |
| --- | --- | --- | --- |
| Blue wall texture (3D texture 211) | 16x64 | 16x32 | 16x32 |
| Size the model expects for it | 16x64 | **16x64** | 16x32 |
| Tops of four blue wall housings | 3 closed, 1 open | **all 4 open** | all 4 closed |

- **Walls.** The texture was cut to half height for 7.9, but this model was not updated. All 96 triangles that use it
  still have the old coordinates, so the picture repeats twice as often from top to bottom and a dark seam crosses the
  middle of the walls. In 8.0 the vertical coordinates of exactly those 96 triangles are halved. Star City uses the same
  texture and was already correct in 7.9.
- **Housings.** They stand along the hall between z 5600 and 6430, at about x -840, -475, 400 and 2035. The missing lids are eight triangles facing up.

The remaining Japanese content was made for this ROM but is not exclusive to it, because 8.0 kept it:

| Content | Where (7.9 and 8.0) | 7.7 |
| --- | --- | --- |
| Title logo ディディーコングレーシング, ten 16x64 tiles | bank 4, 394-403 | absent; the English logo is 384-393 in every ROM |
| 65 in-game texts | bank 6, 255-339, 20 slots empty | absent |
| 188 menu strings | bank 8, entry 4 | table present, all entries empty |
| 30 level names | bank 25, 4th name | the word `Japanese`, or a copy of the English name |
| Cheat names | bank 15, entry 65 | absent |
| Four fonts | banks 45, 46 | a different font, see below |

Only the code of `jpn_v79` loads banks 45 and 46 (searched for in the disassembly of all five builds), so the 8.0 ROMs have no
font that could show the Japanese strings.

#### Japanese fonts

Each of the four fonts has 256 glyphs in the same order: symbols, digits, Latin letters, katakana, hiragana. No kanji.
A character in the text is the byte 0x80 followed by the glyph number.

| Font | Glyph | Format | Look |
| --- | --- | --- | --- |
| 0 | 16x14 | RGBA16 + 4-bit mask | red to pink gradient, white outline |
| 1 | 16x16 | IA8 | white, rounded |
| 2 | 32x28 | RGBA16 + 4-bit mask | large, yellow with blue shadow |
| 3 | 16x12 | 4-bit | thin, for small text |

7.7 has an earlier font in the same banks: one sheet of 976 cells of 12x12 one-colour pixels, 966 of them used, **mostly
kanji**, plus kana, Latin letters and symbols. It was stored upside down and no 7.7 code loads it. It is gone from 7.9 and 8.0.

#### Japanese level names

Read with the glyph order above. Several tracks have a name of their own instead of a translation:

| Id | English | Japanese | Meaning |
| --- | --- | --- | --- |
| 3 | Fossil Canyon | ゆうやけキャニオン | Sunset Canyon |
| 4 | Pirate Lagoon | かいぞくじま | Pirate Island |
| 5 | Ancient Lake | サンシャインレイク | Sunshine Lake |
| 6 | Walrus Cove | スノーコースター | Snow Coaster |
| 9 | Snowball Valley | ゆきだるまランド | Snowman Land |
| 13 | EverFrost Peak | フローズンマウンテン | Frozen Mountain |
| 14 | Sherbet Island | トロピカルゾーン | Tropical Zone |
| 19 | Boulder Canyon | リバーパレス | River Palace |
| 25 | Smokey Castle | バナナンキャッスル | Bananan Castle |
| 28 | Frosty Village | クリスマスむら | Christmas Village |
| 30 | Treasure Caves | トレジャードーム | Treasure Dome |
| 32 | DarkMoon Caverns | ダークムーントンネル | Dark Moon Tunnel |

The rest stay close to the English: ドラゴンゾーン (2), マグマかざん (7), くじらビーチ (8), みかづきアイランド (10), ファイアーマウンテン
(11), ザウルスゾーン (12), スペースポートA (15), スターダストアレイ (17), グリーンウッドむら (18), ふうしゃカントリー (20), スノーゾーン (24),
ダークビーチ (26), アイスピラミッド (27), ジャングルフォール (29), ゴーストウッズ (31), スターシティ (33), トロフィーレース (34),
フューチャーゾーン (35).

The Central Area, cutscenes, boss levels and test levels have an empty Japanese name.

#### Japanese cheat names

All 29 codes and English descriptions are the same in every build. The table gained a third column with Japanese names, for
example ビッグキャラクター for `ARNOLD`. `Mirrored tracks` and `High Speed Racing` only have a dash there. The table is
stored scrambled (bit pairs are transposed in every group of four bytes); it was decoded for this comparison.

## Revision differences (7.7 -> 7.9 -> 8.0)

### Tracks, 7.7 -> 7.9

These changes are in 7.9 and 8.0 unless noted.

#### Spaceport Alpha (level 15; model 18, object maps 18 and 87)

- **Three of the six laser guns were removed** (object `lasergun`, map 18). The ones that are gone stood at
  (-870, 414, 5806), (2007, 227, 5753) and (3437, 43, 5779). The three around x -3070 stayed.
- **Two large extraction fans were removed**: a round opening with a grille and yellow lights in the wall near
  (-2540, 335, 1340), and one at the foot of the ramp near (3930, -515, 1170). They used textures 703, 785 and 882. Plain wall
  replaces the first. The second became a floor plate with the pulsing-light flag, in the shape of the old opening.
- **A one-way wall was added** at z 974 (x 3693 to 4172, y -406 to -151), where the low tunnel meets the foot of the ramp with
  the yellow chevrons. Its two triangles face the ramp, so it cannot be seen when driving the normal way. It hides the tunnel from
  someone who turns round. Whether it also blocks a racer was not tested.
- The floor of the landing pad with the big "64" shows the same picture, redrawn from twelve 44x44 tiles (84-95) to twelve
  32x32 tiles (1402-1413).
- Windows of the white wall: texture 899 was replaced by 1401, with a partly transparent window pane.
- The walls around the pad use texture 72 instead of 1399 (19 triangles). Texture 730 went from 64x32 to 32x32.
- Object map 87: the `texscroll` object points to texture 0x2E instead of 0x30, because the model now lists two textures fewer.
- 7.9 has the texture mistake and the open housings described under [Japan](#japan).

#### Star City (level 33; model 34)

- **"KI" sign removed.** 7.7 has large "KI" letters as a decal on three towers (texture 721; three triangles, first corners at
  (-509, 543, -53), (1717, 539, -403) and (3275, 539, -1610)). Probably a reference to Killer Instinct.
- **Sunrise sign replaced.** A neon sun above water (texture 748) was on two buildings. On the one near (2060, 670, -2300) it became the
  **Nintendo 64 logo** (texture 747); on the one near (5130, 650, -2900) it became ordinary lit windows (texture 905).
- **Rocket and moon sign no longer blinks.** The neon rocket with a crescent moon was an animated texture of three frames (4: off,
  rocket lit, all lit). It is now texture 1414, which is pixel for pixel the third frame. Six triangles on three buildings.
- Sixteen triangles use texture 1415 instead of 808. The two images are identical.
- Textures 211, 799 and 847 were reduced (16x64 to 16x32, and twice 32x64 to 16x32) with matching coordinates. No shape changed.

#### Smaller changes

| Level | Entry | Change |
| --- | --- | --- |
| Crescent Island (10) | model 11 | Three corners of a step in the wooden ship deck near (-1390, -1897, 170) moved by 5 to 42 units. 13 triangles touched. |
| Fire Mountain (11) | model 12 | Minimap scale 0.86 to 0.74, vertical offset -4 to -7. Geometry identical. |
| Walrus Cove (6) | object map 6 | The `modechange` object that turns racers back into a car after the loop moved from (2671, 25, -4123) to (2670, -3, -4118); radius 201 to 255. |
| TrickyTops Anim 1 (57), Walrus Boss Anim 1 (59) | object maps 129, 131 | Sound cues moved, see below. |
| Pirate Lagoon (4) | model 4 | Recompiled only: drawn geometry, bounding boxes and visibility data are identical. |

In both cutscenes 7.7 plays sound 0x29 with the first camera node and sound 0x22 (`COIN_COLLECT` in the sound name table) at the
second node of a `sparklything` path. 7.9 and 8.0 drop both cues and play sound 0x29 at the third node of that path. Sound 0x29 is a line
spoken by Taj (sample `more_warden13`): in 7.7 he talks as soon as the scene starts, later builds wait for the sparkles.

#### Memory

The smaller textures look like a memory saving: the decompressed textures of Spaceport Alpha go from 212,000 to 183,264 bytes and those of
Star City from 133,472 to 115,936.

### Tracks, 7.9 -> 8.0

- **Spaceport Alpha**: wall coordinates and housing lids fixed, see [Japan](#japan).
- **Horseshoe Gulch** (level 16, object map 88): the map is now empty. It held eight `Animation` objects, one path for a
  `PigRocketeer`. The other object map of the level (19) is unchanged.

Levels that are not named in this section, Hot Top Volcano included, have the same model and object maps in all five
ROMs. If they behave differently, the cause is code or what is left in memory. One case is known: the exit hidden under the start of Hot Top
Volcano ends in a black screen in 7.7 and in the Central Area in 7.9 and 8.0, see
[unused_content.md](unused_content.md#objects-out-of-reach).

### Textures

- 3D texture 897 (16x16) is a small sign reading "U TURN" in 7.7. In 7.9 and 8.0 it is fully transparent. No level model, object
  model, HUD or menu list refers to it in any build.
- Textures that only the old Spaceport Alpha and Star City used are **still in 7.9 and 8.0 without a user** among the level and
  object models: 4, 84-95, 703, 721 (the "KI" sign), 748 (the sunrise sign), 785, 899 and 1399.
- 2D textures from 394 up are 10 higher from 7.9 on. The images are identical. The first one is the "TM" mark (394, then 404).

### Text

English, French and German changes from 7.7 to 7.9 (unchanged in 8.0), bank 8:

| String | 7.7 | 7.9 and 8.0 |
| --- | --- | --- |
| 159-162, 186, 187 (English) | one sentence for both paks: "If you wish to use / the Controller Pak / the Rumble Pak / insert it now!" | two sentences, one per pak |
| 151 (French) | MANETTE 1 DEBRANCHEE | MANETTE DEBRANCHEE |
| 151 (German) | CONTROLLER 1 NICHT GEFUNDEN! | KEINE CONTROLLER |
| 169-173 (German) | "... zu speichern oder laden. Sollte das Controller Pak ..." | shortened and re-wrapped, with a typing error: "Solite". The same text is in the [Star Fox Adventures demo](star_fox_adventures_demo.md#fronttextbin-menu-text), so it may be the older one |
| 188-191 (English) | - | GAME SELECT, OPTIONS, OPTIONS, CHALLENGE |

- Strings 159-162 were split in French and German in the same way, and 188-191 exist there too.
- The language order differs between the two text banks: menu text is English, French, German, Japanese; in-game text is English,
  German, French, Japanese.
- English, French and German level names and all in-game texts are the same in every ROM. Entries 0, 50, 52 and 69 of bank 6 differ
  only in the padding after the end of the text.
- 15 of the 85 French in-game slots are empty in every build.

### Audio

Music, instruments, samples, reverb and vehicle sounds are identical in all five ROMs. One byte (offset 8, the priority) changed in
two entries of the sound table (bank 39, part 6), from 0x40 in 7.7 to 0x64 in 7.9 and 8.0:

| Sound | Internal name |
| --- | --- |
| 80 (0x50) | `KEV_TRIG43` (sample `stopwatch_yippee_snd`) |
| 587 (0x24B) | `TT_BEATMYTIME` (sample `new_tt_stuff1_snd`) |

### Changes without meaning

Rebuilding the assets also changed bytes that were never set by the tools and hold whatever was in memory. This makes banks look
different when nothing was changed:

- **Level headers** (bank 23): bytes 0x53, 0x72-0x73, 0xA8-0xAB, 0xB9 and 0xC4-0xC7 of nearly all 65 entries. Within one build they
  hardly change from level to level (at most three different values), so they are not level data.
- **Level models**: byte 1 of the triangle batches, the last word of the header, and unused fields of the segment headers.
- **Particle behaviours** (bank 43): the word at 0x3C of entries 0 and 1 is 0x1006FCDC in 7.7 and 0x1006FDAC later. Read as
  the float it should be, it is practically zero in both.
- **Fonts** (bank 44): unused bytes of "BigFont" and "SubtitleFont" contain leftover text from the build tools, such as
  `$DEFAULTCAR`, `$SKYDOME` and `$ZBDRAW` with other neighbours in each version. All glyph data is the same.
