# Code and embedded data: differences between the five builds

This page covers everything in the ROM in front of the asset block: CPU code, `.data`, `.rodata` and RSP microcode.
Differences inside the assets (levels, models, textures, text tables, audio) are not covered here; they exist only between
revisions and in Japan, never between the US and Europe.

| Name here | Build | Release | Revision byte |
| --- | --- | --- | --- |
| `us_v77` | 7.7 | USA | 0 |
| `pal_v77` | 7.7 | Europe | 0 |
| `jpn_v79` | 7.9 | Japan | 0 |
| `us_v80` | 8.0 | USA, revision 1 | 1 |
| `pal_v80` | 8.0 | Europe, revision 1 | 1 |

The build stamps order them 7.7, 7.9, 8.0, and the code agrees. Nearly every fix that Japan has over 7.7 is also in 8.0,
while 8.0 has a few changes that Japan lacks.

## How this was checked

`tools/version_diff.py` compares two builds function by function straight from `baseroms/`:

```
tools/version_diff.py us_v77 pal_v77                              # everything that changed
tools/version_diff.py us_v77 us_v80 --function thread0_Main       # one function, instruction by instruction
tools/version_diff.py us_v77 jpn_v79 --sections                   # section sizes only
```

Jump targets and `%hi`/`%lo` pairs are resolved to symbol names first, so code that merely moved is not reported. Addresses
below are virtual (`0x80...`, prefix dropped to eight digits) and come from `symbols/<version>/symbols.txt`; `-` means the
function does not exist in that build. Every behaviour described was read from the instruction diff. It has not been
tested on a running game unless stated. Points that rest on interpretation are marked *(inferred)*.

| Comparison | Changed code | Constants only | Pointee only | Added | Removed |
| --- | --- | --- | --- | --- | --- |
| 7.7 US to 7.7 EU | 1 | 0 | 0 | 0 | 0 |
| 8.0 US to 8.0 EU | 1 | 0 | 0 | 0 | 0 |
| 7.7 US to 7.9 JP | 90 | 10 | 7 | 13 | 2 |
| 7.9 JP to 8.0 US | 77 | 7 | 9 | 2 | 11 |
| 7.7 US to 8.0 US | 34 | 11 | 1 | 2 | 0 |
| 7.7 EU to 8.0 EU | 34 | 11 | 1 | 2 | 0 |

"Constants only" is the same code with a different number in it; "pointee only" is the same code reading data that was
renamed or moved. There are about 1,960 functions per build. No libultra function differs between any two builds.

The two US-to-Europe rows are the main result: **the European code is the US code plus one longer function.** The 7.7 to 8.0
list is the same for both regions.

## Identification

### ROM header

| | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU |
| --- | --- | --- | --- | --- | --- |
| Game code | NDYE | NDYP | NDYJ | NDYE | NDYP |
| Revision byte (0x3F) | 0 | 0 | 0 | 1 | 1 |
| Checksum 1 (0x10) | 53D440E7 | FD73F775 | 7435C9BB | E402430D | 596E145B |
| Checksum 2 (0x14) | 7519B011 | 9724755A | 39763CF4 | D2FCFC9D | F7D9879F |

The internal name is `Diddy Kong Racing` in all five, Japan included. The entry point (80000400) and the boot code
(ROM 0x40-0xFFF) are identical too.

### Build stamps

| Object | 7.7 | 7.9 | 8.0 |
| --- | --- | --- | --- |
| `gBuildString` | `Version 7.7 29/09/97 15.00 L.Schuneman` | `Version 7.9 14/10/97 19.40 L.Schuneman` | `Version 8.0 27/10/97 12.30 L.Schuneman` |
| `sDebugRomBuildInfo` | `1.1605`, `02/10/97 16:03`, `pmountain` | `1.1634`, `17/10/97 11:19`, `pmountain` | `1.1634`, `17/10/97 11:19`, `pmountain` |

- US and Europe carry identical stamps.
- 8.0 still has the second stamp of 7.9, although its own version string is ten days newer. That stamp was not refreshed.
- No code refers to either object in any build.

| Object | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU |
| --- | --- | --- | --- | --- | --- |
| `gBuildString` | 800DD34C | 800DD3DC | 800DECEC | 800DD8BC | 800DD94C |
| `sDebugRomBuildInfo` | 800DD340 | 800DD3D0 | 800DECE0 | 800DD8B0 | 800DD940 |

## Section sizes

| Section | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU |
| --- | --- | --- | --- | --- | --- |
| CPU text | 0xD7200 | 0xD7290 | 0xD8B90 | 0xD7760 | 0xD77F0 |
| RSP text | 0x5030 | 0x5030 | 0x5030 | 0x5040 | 0x5040 |
| `.data` | 0x8320 | 0x8320 | 0x84F0 | 0x8340 | 0x8340 |
| `.rodata` | 0x4F80 | 0x4F80 | 0x4E90 | 0x4F70 | 0x4F70 |
| RSP data | 0x2690 | 0x2690 | 0x2690 | 0x2690 | 0x2690 |
| `.bss` | 0x41490 | 0x41490 | 0x41500 | 0x414D0 | 0x414D0 |
| Assets | 0x9DCAD0 | 0x9DCAD0 | 0xA9FF10 | 0xA9FEF0 | 0xA9FEF0 |

- Europe's extra 0x90 bytes of code are the language menu alone.
- Japan's extra code is mostly the two-byte font system. Its `.rodata` shrinks and `.data` grows because many strings became
  static arrays of Japanese text.
- 8.0 has the larger asset block that first appears in 7.9.

- The US and European ROMs of the same revision have a **byte-identical asset block**, so every US/Europe difference is on this
  page.

## Regional differences

### Europe (compared with the US build of the same revision)

One function differs, in both 7.7 and 8.0.

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `menu_options_loop` | 8008435C | 8008435C | 8008486C | 80084794 | 80084794 | The language row of the options menu. US: left and right both toggle English and French. Europe: right goes English, French, German, English; left goes the other way. 246 instructions against 283 (7.7). |

The rest of the German support (`set_language`, `get_language`, `load_menu_text`) is identical in the US builds; German just
cannot be selected there.

In European builds the addresses equal the US ones up to `menu_options_loop`, then run 0x94 higher to the end of the
menu file and 0x90 higher after it.

#### 50 Hz and picture height are decided at run time

There is no separate PAL code. **All five builds** test `osTvType` (0x80000300, set by the boot ROM) at the same 108 places
in 81 functions, and the PAL branches are present even in the US and Japanese ROMs. When the console reports PAL:

| Where | Address (7.7 US) | PAL behaviour |
| --- | --- | --- |
| `video_init` | 8007A310 | refresh 50 instead of 60; every resolution table entry gets 24 more lines (240 becomes 264); aspect 320/264; height ratio 1.1 |
| `fb_init_vi` | 8007A550 | PAL video mode tables, with the active area enlarged to fit the 24 lines |
| `main_game_loop` | 8006C60C | frame copy of 0x29400 bytes instead of 0x25800 (264 lines, not 240) |
| `viewport_main` | 80066CDC | viewport centres adjusted for the taller picture |
| `trackbg_render_gradient` | 800289B8 | background gradient spans -180 to 180 instead of -150 to 150 |
| `update_player_racer`, `racerfx_update`, `obj_animate_path`, `npc_follow_ainodes`, `obj_loop_stopwatchman` | 8004DE38, 8000BADC, 8001F460, 8001C6C4, 800361E0 | time step multiplied by 1.2, so racers and animated objects keep their real speed at 50 Hz |
| `normalise_time` | 8000C8B4 | converts a 60 Hz tick count to 50 Hz (times 5, divided by 6) |
| `timetrial_ghost_read` | 80059E40 | playback of ghost slot 2 (the staff ghost) sped up by 1.2; the recorded data is on a 60 Hz clock |
| `race_transition_adventure` | 8001A8F4 | balloon cutscene ends after 415 ticks instead of 540 |
| `hud_balloons` | 800A718C | balloon counter timer 646 instead of 840 |
| `rain_set` | 800AD2C4 | fade length uses 50 ticks per second instead of 60 |
| `hud_init_element` | 8009F034 | HUD y positions times 1.2, x positions 4 to the left |
| `get_controller_pak_file_list`, `get_file_number`, `write_controller_pak_file` | 80075E60, 800764E8, 800766D4 | Controller Pak game code `NDYP` instead of `NDYE` |

The remaining tests are layout offsets in the menus, HUD, subtitles and screen transitions, and the matching speed factors
in object and wave code. The Controller Pak code follows the *console*, not the cartridge, except that the
Japanese language always selects `NDYJ`.

### Japan (7.9)

Items here are found only in `jpn_v79`: 8.0 has the 7.7 behaviour again.

#### Font system

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `load_fonts` | 800C3C00 | 800C3C90 | 800C4230 | 800C4160 | 800C41F0 | Sets up the Japanese glyph caches in addition to the normal fonts. |
| `load_font` | 800C4170 | 800C4200 | - | 800C46D0 | 800C4760 | Removed. The other builds load and free individual fonts per menu. |
| `unload_font` | 800C422C | 800C42BC | - | 800C478C | 800C481C | Removed, as above. |
| `set_text_font` | 800C42EC | 800C437C | 800C4798 | 800C484C | 800C48DC | No longer looks up whether the font is loaded. |
| `get_loaded_font` | 800C4318 | 800C43A8 | 800C47B4 | 800C4878 | 800C4908 | Reduced to a stub. |
| `render_text_string` | 800C45A4 | 800C4634 | 800C49E4 | 800C4B04 | 800C4B94 | Largely rewritten: converts the string to 0x80xx codes and draws glyphs from the cache. |
| `get_text_width` | 800C4DA0 | 800C4E30 | 800C5260 | 800C5300 | 800C5390 | Rewritten for two-byte text. |
| `set_dialogue_font` | 800C4F7C | 800C500C | 800C5398 | 800C54DC | 800C556C | Simplified for the new font handling. |
| `parse_string_with_number` | 800C5F60 | 800C5FF0 | 800C635C | 800C64C0 | 800C6550 | Also accepts the two-byte code 0x800E as the "insert number here" marker. |
| `main_game_loop` | 8006C60C | 8006C60C | 8006C6DC | 8006C84C | 8006C84C | One extra call per frame that ages the glyph cache. |

The Japanese ROM streams its glyphs. Characters are stored as two bytes (0x80 plus a glyph index), and plain ASCII is
converted to that form through a 96-entry table. The code sits directly after `parse_string_with_number`:

| Address (7.9 JP) | Role |
| --- | --- |
| `jpfont_init` (800C6464) | start-up: allocates caches of 0x6C00, 0x400 and 0x9000 bytes, loads four font headers and 4 x 256 spacing values |
| `jpfont_alloc_second_cache` (800C663C) | allocate the second glyph cache |
| `jpfont_free_second_cache` (800C67F4) | free it |
| `jpfont_select_cache` (800C6870) | switch between caches |
| `jpfont_load_glyph` (800C68CC) | look up a glyph, loading it if needed (128 slots) |
| `jpfont_draw_glyph` (800C7744) | emit one glyph |
| `jpfont_mark_glyph_used` (800C7804) | mark a glyph as used |
| `jpfont_age_caches` (800C78E0) | per-frame ageing of cached glyphs |

Nearly every menu `_init` and `_free` function shows up as changed for this reason only: it allocates and frees the second
glyph cache where the other builds load and unload the large font.

#### Language and text

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `get_language` | 8009EB20 | 8009EBB4 | 8009F214 | 8009F064 | 8009F0F8 | Returns the constant 3 (Japanese). |
| `set_language` | 8009EB94 | 8009EC28 | 8009F21C | 8009F0D8 | 8009F16C | Empty. |
| `menu_options_loop` | 8008435C | 8008435C | 8008486C | 80084794 | 80084794 | No language row; the cursor starts at the row below. |
| `optionscreen_render` | 800841B8 | 800841B8 | 800846C8 | 800845F0 | 800845F0 | Draws the menu without that row, 12 pixels lower. |
| `read_eeprom_settings` | 80074874 | 80074874 | 8007496C | 80074ACC | 80074ACC | Default settings also set the two language bits (0xC). |
| `draw_text_with_shadow` | - | - | 80082BC8 | - | - | New helper that draws a string with a drop shadow; used for "OK?" prompts and results. |
| `titlescreen_render_names` | 80083098 | 80083098 | 80083558 | 800834E8 | 800834E8 | Title cinematic: draws the Japanese track name above the English one (`gTitleCinematicTextJpn`, 800E142C). |
| `hud_main_time_trial` | 800A277C | 800A280C | 800A2D3C | 800A2CBC | 800A2D4C | Ghost and Controller Pak messages come from Japanese strings (`gHudTimeTrialJp_*`, from 800E42C8). |
| `hud_finish_position` | 800A5F18 | 800A5FA8 | 800A64E0 | 800A6460 | 800A64F0 | Japanese "did not finish" text with its own offset. |
| `trackmenu_render_2D` | 8008FA54 | 8008FAE8 | 8009005C | 8008FF0C | 8008FFA0 | Shadowed track names. |
| `obj_loop_levelname` | 80042A90 | 80042A90 | 80042A90 | 80042AD0 | 80042AD0 | Level names in the hub use a smaller font and another colour. |
| `cheatmenu_render` | 800896A4 | 80089738 | 80089C84 | 80089B40 | 80089BD4 | Coloured letters. The cheat list shows the Japanese column of the cheat table. |

- Code and name entry show `BS` for the delete key; the other builds show `DEL`.
- Places are written `1st` to `8th`; the other builds use `1ST` to `8TH`.
- The title logo uses eleven other tiles (texture ids 0x5B-0x65 instead of 0x50-0x5A).
- "TT CAM" and the closing messages of the credits ("THE END?" and so on) are Japanese strings.

#### Controller Pak file names

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `get_controller_pak_file_list` | 80075E60 | 80075E60 | 80075F58 | 800760B8 | 800760B8 | 48 bytes per file instead of 24 (name 0x24 instead of 0x12, extension 12 instead of 6), for two-byte characters. |
| `font_codes_to_string` | 8007698C | 8007698C | 80076A84 | 80076BE4 | 80076BE4 | Pak characters above code 65 become two-byte glyph codes. Elsewhere they become `-`. |
| `string_to_font_codes` | 80076A38 | 80076A38 | 80076B38 | 80076C90 | 80076C90 | Accepts two-byte characters when writing a name. |

#### Credits

`gCreditsArray` (7.7 US 800E1938, 7.9 JP 800E3398, 8.0 US 800E1EB8):

- only in Japan: "Y.Sakai", a second "NCL Thank You's" and "Super Mario Club"; the Treehouse credits read "Tree House" and
  "Tree Branch";
- only in US and Europe: "NOE Thank You's" with "J.Kraft" and "J.Bardakoff"; the Treehouse credits read "NOA Tree House" and
  "NOA Tree Branch".

#### Layout

Japanese text is taller and wider, so many positions change without any change in behaviour:

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `render_subtitles` | 800C2B00 | 800C2B90 | 800C3104 | 800C3020 | 800C30B0 | Text window x 24-296 instead of 32-288, 16-pixel lines. |
| `savemenu_render_element` | 800853D0 | 80085464 | 80085844 | 80085810 | 800858A4 | Save tiles 208 wide instead of 160. |
| `savemenu_render` | 80085B9C | 80085C30 | 800860DC | 80085FDC | 80086070 | Tile spacing 212 instead of 164. |
| `savemenu_render_error` | 800871D8 | 8008726C | 80087748 | 80087648 | 800876DC | Error box x 28-292 instead of 40-280. |
| `pakmenu_render` | 80088938 | 800889CC | 80088EB8 | 80088DB8 | 80088E4C | Other fonts and column positions. |
| `tt_menu_loop` | 8009DB3C | 8009DBD0 | 8009E1C8 | 8009E080 | 8009E114 | Other box sizes and positions. |
| `taj_menu_loop` | 8009D360 | 8009D3F4 | 8009D9EC | 8009D8A4 | 8009D938 | Dialogue box x 22-210 instead of 24-184. |
| `pausemenu_render` | 80093D40 | 80093DD4 | 80094408 | 80094244 | 800942D8 | Box at least 232 wide for the trophy race quit prompt. |
| `results_render` | 80096978 | 80096A0C | 8009706C | 80096E7C | 80096F10 | Row and column spacing (52 instead of 56). |
| `charselect_render_text` | 8008B20C | 8008B2A0 | 8008B80C | 8008B6C4 | 8008B758 | Shadowed "OK?" prompt. |
| `ghostmenu_render` | 80099E8C | 80099F20 | 8009A500 | 8009A3C8 | 8009A45C | Ghost names copied as two-byte text, without conversion to upper case. |

## Revision differences

### First in 7.9 (Japan) and kept in 8.0

#### Asset loading is now locked

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `pi_init` | 80076BA0 | 80076BA0 | 80076CC0 | 80076E00 | 80076E00 | Creates a one-entry message queue used as a lock. |
| `asset_table_load` | 80076C58 | 80076C58 | 80076DA4 | 80076EE4 | 80076EE4 | Takes the lock around the load. |
| `asset_table_load_zipped` | 80076CF0 | 80076CF0 | 80076E70 | 80076FB0 | 80076FB0 | As above. |
| `asset_table_load_addr` | 80076DFC | 80076DFC | 80076FA8 | 800770E8 | 800770E8 | As above. |
| `asset_load` | 80076E68 | 80076E68 | 80077050 | 80077190 | 80077190 | As above. |
| `asset_rom_offset` | 80076EE8 | 80076EE8 | 80077100 | 80077240 | 80077240 | As above. |
| `asset_table_size` | 80076F30 | 80076F30 | 8007719C | 800772DC | 800772DC | As above. |
| `dmacopy` | 80076F78 | 80076F78 | 80077230 | 80077370 | 80077370 | Now only takes the lock and calls `dmacopy_v1`. |
| `dmacopy_v1` | - | - | 80077294 | 800773D4 | 800773D4 | The old `dmacopy` body, for callers that already hold the lock. |

In 7.7 two threads could load assets at the same time and disturb each other *(the purpose is inferred)*. The new code has a
flaw of its own: when the requested index is out of range, or memory runs out, the functions return without
releasing the lock (checked in `asset_table_load`, `asset_table_load_addr` and `asset_load`). The next load would then
wait for ever.

#### Rumble Pak

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `rumble_enable` | - | - | 80072378 | 800724D8 | 800724D8 | New: switches rumble handling on or off through `gRumbleEnable` (7.9 JP 800DFE30, 8.0 US 800DEA00; on by default). |
| `rumble_update` | 80072718 | 80072718 | 80072804 | 80072964 | 80072964 | Does not poll the Rumble Pak while the switch is off. |
| `menu_save_options_init` | 80085270 | 80085304 | 800856DC | 800856A8 | 8008573C | Switches rumble off. |
| `savemenu_free` | 80087EB8 | 80087F4C | 80088428 | 80088328 | 800883BC | Switches it on again. |
| `bootscreen_init_cpak` | 800887E8 | 8008887C | 80088D60 | 80088C60 | 80088CF4 | Switches rumble off for the Controller Pak menu shown at start-up. |
| `pakmenu_free` | 800895A4 | 80089638 | 80089B7C | 80089A38 | 80089ACC | Switches it on again. |

The effect is that rumble polling no longer runs while a menu is using the Controller Pak.

#### Racing and time trial

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `racer_update_path_progress` | 80059208 | 80059208 | 80059208 | 80059248 | 80059248 | The wrong-way check no longer counts for a racer who has finished. |
| `timetrial_ghost_read` | 80059E40 | 80059E40 | 80059E50 | 80059E90 | 80059E90 | A ghost fades out when its recording ends. |
| `hud_time_trial_message` | 800A6DB4 | 800A6E44 | 800A73A4 | 800A72FC | 800A738C | The "race record" voice (sound 0x145) plays only on normal race tracks; other level types get "finish" (0x102). |
| `hud_main_time_trial` | 800A277C | 800A280C | 800A2D3C | 800A2CBC | 800A2D4C | The message pointers are cleared when no message applies. 7.7 left them uninitialised. |
| `object_model_init` | 8005F99C | 8005F99C | 8005F9CC | 8005FB3C | 8005FB3C | When a model fails to load, the cache counters are put back. |

#### Menus

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `trackmenu_setup_render` | 80090F30 | 80090FC4 | 8009157C | 800913E8 | 8009147C | With two or more players the hovercraft is no longer offered on Spaceport Alpha (level 15), nor the plane on Frosty Village (level 28). |
| `trackmenu_setup_input` | 80092188 | 8009221C | 80092850 | 800926A4 | 80092738 | The same rule in the later vehicle selection step. |
| `savemenu_write` | 80086AFC | 80086B90 | 8008703C | 80086F3C | 80086FD0 | Erasing the cartridge save also removes the unlocked T.T. cheat. Times copied from a Controller Pak are now marked for saving to the cartridge. |
| `results_render` | 80096978 | 80096A0C | 8009706C | 80096E7C | 80096F10 | Four-player columns moved closer together: 56 pixels apart in 8.0 and 52 in Japan, 64 before. |
| `render_subtitles` | 800C2B00 | 800C2B90 | 800C3104 | 800C3020 | 800C30B0 | The box grows upwards when there are two lines. |
| `adventuretrack_render` | 80092E94 | 80092F28 | 80093584 | 800933DC | 80093470 | The best time and best lap block is laid out again (label from x 88 centred to x 56 left-aligned). |
| `pakmenu_render` | 80088938 | 800889CC | 80088EB8 | 80088DB8 | 80088E4C | Kerning is switched on while the file rows are drawn. |
| `menu_magic_codes_loop` | 80089CD8 | 80089D6C | 8008A2C8 | 8008A174 | 8008A208 | Cheat table entries now have three fields (code, English name, Japanese name) instead of two. |
| `cheatlist_render` | 8008A56C | 8008A600 | 8008AB6C | 8008AA1C | 8008AAB0 | As above. |
| `menu_credits_init` | 8009AF48 | 8009AFDC | 8009B580 | 8009B484 | 8009B518 | As above. |
| `init_save_data` | 80081218 | 80081218 | 80081528 | 80081668 | 80081668 | Menu text buffer 0x1400 bytes instead of 0x1000. |
| `load_menu_text` | 8007F900 | 8007F900 | 8007FC10 | 8007FD50 | 8007FD50 | Four cached menu strings come from other text entries (161, 162, 186 and 187). |
| `fileselect_render` | 8008CD74 | 8008CE08 | 8008D384 | 8008D22C | 8008D2C0 | Uses its own text entry instead of a shared one. |
| `taj_menu_loop` | 8009D360 | 8009D3F4 | 8009D9EC | 8009D8A4 | 8009D938 | As above, for the menu title. |
| `tt_menu_loop` | 8009DB3C | 8009DBD0 | 8009E1C8 | 8009E080 | 8009E114 | As above, for the menu title and options. |
| `trackmenu_assets` | 8008F00C | 8008F0A0 | 8008F614 | 8008F4C4 | 8008F558 | Texture ids moved up by 0xB, because the Japanese logo tiles were inserted before them. |
| `menu_adventure_track_init` | 80092C84 | 80092D18 | 80093378 | 800931CC | 80093260 | As above. |

The same id shift appears in `sMenuImageProperties`, `gTrackSelectPreviewObjectIndices`, `gAdvTrackInitObjectIndices` and
`gGameStatusObjectIndices`. The credits spelling "Liason" is corrected to "Liaison". 8.0 keeps the three-field cheat table
and the shifted ids although it has no Japanese text on screen, which shows that it was built from the Japanese source.

### First in 8.0

| Function | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU | Effect |
| --- | --- | --- | --- | --- | --- | --- |
| `thread0_Main` | 800B6FC4 | 800B7054 | 800B75C4 | 800B7524 | 800B75B4 | The crash handler acts on every CPU fault or `break`. Up to 7.9 it did nothing unless the crash-display cheat (bit 27, 0x8000000) was on. It stops the other threads and writes a crash record to the Controller Pak. |
| `write_epc_data_to_cpak` | 800B71B0 | 800B7240 | 800B77B0 | 800B76EC | 800B777C | Same code; seven padding instructions after it are gone. |
| `obj_collide_radius` | 800159C8 | 800159C8 | 800159C8 | 800159C8 | 800159C8 | Object collision: returns early when the distance is greater than 4000 in either direction. |
| `update_offscreen_AI_racer` | 8005B818 | 8005B818 | 8005B844 | 8005B884 | 8005B884 | Computer racers that follow the spline are kept inside the level bounds: 1000 units of margin sideways, 3000 above and 500 below. |
| `hud_init_element` | 8009F034 | 8009F0C4 | 8009F5F4 | 8009F574 | 8009F604 | Minimap opacity target 51 instead of 50 (61 instead of 60 on PAL). |
| `ghostmenu_render` | 80099E8C | 80099F20 | 8009A500 | 8009A3C8 | 8009A45C | The "erase ghost" box is wider: x 92-228 instead of 104-216. |
| `hud_finish_position` | 800A5F18 | 800A5FA8 | 800A64E0 | 800A6460 | 800A64F0 | "DID NOT FINISH" moved to a static array. No visible change. |
| `savemenu_render_element` | 800853D0 | 80085464 | 80085844 | 80085810 | 800858A4 | The small third line of a save tile sits one pixel further right. Japan has its own layout here, but arranges the instructions like 8.0, so the edit may date from 7.9. |

The order of the menu file's `.bss` variables also changes in 8.0, without any effect on behaviour.

#### RSP microcode

The block starts at ROM 0xD8200 (7.7 US), 0xD8290 (7.7 EU), 0xD9B90 (7.9 JP), 0xD8760 (8.0 US) and 0xD87F0 (8.0 EU). All
of it is identical in 7.7 and 7.9. In 8.0:

| Part | 8.0 against 7.7 and 7.9 |
| --- | --- |
| `aspMain`, `rspboot`, `ucode_unknown_2` | identical |
| `f3ddkr_dram`, `f3ddkr_xbus` | same size; two spots changed |
| `f3ddkr_fifo` | same two spots, two instructions longer; later jump targets and the address tables in its data shift by 8 |

The change is the same in all three graphics variants and is in the vertex-loading command. Around offsets 0x420 and 0x494
(`dram`) the instructions are only rearranged: a load that sat in the delay slot of a jump now comes before the jump, with
a `nop` in the slot, and another `nop` moved or was added. The calculations are the same, so no
visible difference is expected; the reason for the change is unknown.

`f3ddkr_dram` and `ucode_unknown_2` are not used by the CPU code of any build, and the functions that would start `f3ddkr_fifo` have no caller. What the
programs do and what the edit changes: [microcode.md](microcode.md).

## Changed in every build: the tamper checksums

Four functions add up the bytes of other functions and compare the sum with a stored value. Any address change
alters the sums, so all five builds have their own:

| Object | Guards | 7.7 US | 7.7 EU | 7.9 JP | 8.0 US | 8.0 EU |
| --- | --- | --- | --- | --- | --- | --- |
| `gRaceCheckFinishChecksum` | race finish check | 0x35281 | 0x34E72 | 0x34EA6 | 0x34B94 | 0x3507C |
| `gObjLoopGoldenBalloonChecksum` | golden balloon object | 0xA597 | 0xA6FF | 0xA7C5 | 0xA745 | 0xA6AF |
| `gRenderSceneChecksum` | scene drawing | 0x1C65B | 0x1C38F | 0x1C9EC | 0x1CA13 | 0x1CE40 |
| `gViewportFuncChecksum` | viewport code | 0x585E | 0x59E5 | 0x592D | 0x5881 | 0x580A |

`cheatmenu_checksum` differs as well, but only in the end-of-ROM address it uses.

## Summary by build

| Change | 7.7 | 7.9 JP | 8.0 |
| --- | --- | --- | --- |
| Asset loading lock | no | yes | yes |
| Rumble off in Controller Pak menus | no | yes | yes |
| Ghost fades out at its end | no | yes | yes |
| Multiplayer vehicle limits on two tracks | no | yes | yes |
| Three-field cheat table | no | yes | yes |
| Two-byte font system | no | yes | no |
| Japanese language fixed | no | yes | no |
| Crash record written on every fault | no | no | yes |
| Spline-following racers kept in bounds | no | no | yes |
| Collision distance limit | no | no | yes |
| Rearranged graphics microcode | no | no | yes |
| German selectable | Europe only | no | Europe only |
