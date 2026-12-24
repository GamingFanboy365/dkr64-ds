# Code map

Where things are in the CPU code. One line for every function is in [`symbols/functions.tsv`](../symbols/functions.tsv).
Addresses are virtual and belong to `us_v77`; the other builds have the same files in the same order, shifted by up to a few
thousand bytes (`config/<version>.splits`). What changes between builds is described in [versions_code.md](versions_code.md)
and only mentioned here where it alters the picture.

Unless a line says otherwise, statements were checked against the `us_v77` disassembly. File names, and most function
and variable names, are labels chosen for this project and not Rare's. Nothing here was tested in a running game.

## Game files

*Functions* counts the text symbols. *Unused* counts those that no code and no data in `us_v77` refers to.

| File | Addresses | Functions | Unused | Purpose | Main globals |
| --- | --- | --- | --- | --- | --- |
| `entrypoint` | 80000400-80000450 | 1 | - | Start of the program: clears `.bss`, sets the stack pointer and jumps to `mainproc`. | `entrypointThreadStack` |
| `audio` | 80000450-80002660 | 71 | 13 | High level sound: music and jingle sequences (volume, tempo, fades, channel masks), sound effects, volume groups, delayed sounds. | `gMusicPlayer`, `gJinglePlayer`, `gCurrentSequenceID`, `gMusicBaseVolume`, `gSoundBank`, `gSoundTable` |
| `audiomgr` | 80002660-80003160 | 9 | - | The audio thread. Builds one audio command list per frame, sends it to the scheduler and streams samples from ROM through a DMA buffer cache. | `__am`, `dmaState`, `audDMAMessageQ`, `gAudioSched`, `frameSize` |
| `audiosfx` | 80003160-80004B40 | 24 | 4 | Sound effect player: an event queue with voice allocation, priorities, fades and volume groups. | `gSoundPlayerPtr`, `gSoundStateLists`, `gSoundGroupVolume`, `gNumActiveSounds` |
| `audio_vehicle` | 80004B40-80008040 | 12 | 4 | Engine, brake and spin-out sounds of cars, hovercraft and planes, with Doppler shift. | `gRacerSound`, `gVehicleSounds`, `gSoundRacerObj`, `gBackgroundRacerSounds` |
| `audio_spatial` | 80008040-8000A710 | 21 | 1 | Sounds with a place in the level: point and line sources, reverb lines, panning and jingles that fade with distance. | `gAudioPoints`, `gAudioLines`, `gReverbLines`, `gFreeAudioPoints` |
| `objects` | 8000B020-800245F0 | 221 | 23 | Object system: loading object headers, spawning, updating, drawing and freeing objects, object maps. It also holds race setup and results, checkpoints, AI nodes, cutscene paths and object collision. | `gObjPtrList`, `gObjectCount`, `gRacers`, `gNumRacers`, `gTrackCheckpoints`, `gAINodes`, `gCutsceneID`, `gObjectMap` |
| `obj_shade_fast` | 800245F0-800249E0 | 2 | - | Vertex lighting of object models, written in assembly. | - |
| `tracks` | 800249E0-80031130 | 71 | 6 | Level model: loading, visibility by segment, drawing, sky domes, fog, shadows, water effects and the drawing of the void outside a level. `render_scene` draws a whole frame of a level. | `gCurrentLevelModel`, `gTrackDL`, `gFogData`, `gSceneActiveCamera`, `gWaveBlockCount`, `gCollisionCandidates` |
| `collision` | 80031130-80031B60 | 3 | - | Collision of moving points with level and object triangles, written in assembly. | - |
| `lights` | 80031B60-80033CC0 | 17 | 5 | Dynamic light sources of the level and of objects. | `gActiveLights`, `gNumActiveLights`, `gMaxLights`, `gShadeBuffer` |
| `object_functions` | 80033CC0-80042D20 | 170 | 3 | The init and loop functions of nearly all object behaviours: scenery, pickups, doors, zippers, Taj, T.T., triggers, weapons. | `gNPCPosY`, `gTajSoundID`, `gTTSoundMask`, `gCharacterSelectMainActorIDs` |
| `racer` | 80042D20-8005C2F0 | 83 | - | Players and computer racers: car, hovercraft, plane, loop and carpet physics, AI, cameras, items, bananas, time trial ghosts. | `gCurrentRacerInput`, `gCurrentStickX`, `gCurrentPlayerIndex`, `gRaceStartTimer`, `gCameraObject`, `gSurfaceTractionTable` |
| `vehicle_tricky` | 8005C2F0-8005D0D0 | 7 | - | Tricky the triceratops, plus the helpers all bosses share (hitbox, voice clips, end of a boss race). | `gTrickyVoiceTable`, `gBossSoundIDOffset` |
| `vehicle_bluey` | 8005D0D0-8005D820 | 1 | - | Bluey the walrus. | `gBlueyVoiceTable`, `gBlueyCutsceneTimer` |
| `vehicle_smokey` | 8005D820-8005E4C0 | 2 | - | Smokey the dragon. The same code drives vehicle id 8. | `gSmokeyVoiceTable`, `gSmokeyCutsceneTimer` |
| `vehicle_bubbler` | 8005E4C0-8005EA90 | 1 | - | Bubbler the octopus. | `gBubblerVoiceTable`, `gBubblerCutsceneTimer` |
| `vehicle_wizpig` | 8005EA90-8005F310 | 1 | - | Wizpig on foot (first race). | `gWizpigVoiceTable`, `gWizpigCutsceneTimer` |
| `vehicle_rocket` | 8005F310-8005F850 | 1 | - | Wizpig on his rocket (second race). | `gRocketVoiceTable`, `gRocketCutsceneTimer` |
| `object_models` | 8005F850-80061D30 | 13 | - | Loading, caching and freeing of object models, their collision planes, normals and animations. | `gModelCache`, `gModelCacheCount`, `gObjectModelTable`, `gAnimationTable` |
| `obj_animate` | 80061D30-80062290 | 1 | - | Vertex animation of object models. | - |
| `main` | 80065D40-80065EA0 | 3 | - | `mainproc` (called by the entry point), the idle thread and the stack check of the game thread. | `gThread1`, `gThread3`, `gThread3Stack` |
| `camera` | 80065EA0-8006A100 | 59 | 10 | Cameras, viewports for one to four players, projection and the model matrix stack, billboards. | `gCameras`, `gActiveCameraID`, `gViewportLayout`, `gScreenViewports`, `gModelMatrixStackPos` |
| `joypad` | 8006A100-8006A6B0 | 14 | - | Controller reading and the assignment of controllers to players. `input_update` also carries out pending save data requests. | `sPlayerID`, `gControllerCurrData`, `gControllerButtonsPressed`, `gButtonMask` |
| `game` | 8006A6B0-8006C330 | 30 | 6 | Level table and level headers, loading and freeing a level, AI behaviour tables, the stack of levels to return to. | `gGlobalLevelTable`, `gCurrentLevelHeader`, `gNumberOfLevelHeaders`, `gMapId`, `gLevelPropertyStack` |
| `thread3_main` | 8006C330-8006F510 | 59 | 6 | The game thread: start-up, main loop, game modes, level changes, save request flags, game settings. | `gGameMode`, `gSettingsPtr`, `gCurrDisplayList`, `gPlayableMapId`, `gSaveDataFlags`, `gLevelLoadTimer` |
| `math_util` | 8006F510-80070B30 | 46 | 11 | Fixed and floating point matrices, vectors, sine and arctangent tables, random numbers, interrupt switch. Written in assembly. | `gSineTable`, `gArcTanTable`, `gCurrentRNGSeed`, `gIntDisFlag` |
| `memory` | 80070B30-80071D30 | 29 | 9 | Memory pools with colour tags and a queue that delays freeing by some frames. | `gMemoryPools`, `gNumberOfMemoryPools`, `gFreeQueue`, `gFreeQueueTimer` |
| `save_data` | 80072250-80076BA0 | 56 | 3 | Rumble Pak, EEPROM saves, Controller Pak files and the packing of save data into bits. | `sControllerMesgQueue`, `gRumble`, `gPakFileList`, `gN64FontCodes` |
| `asset_loading` | 80076BA0-80077050 | 8 | 2 | Reads assets from ROM by bank number. | `gAssetsLookupTable`, `gDmaMesgQueue` |
| `borders` | 80077050-80077450 | 2 | - | Black borders between the viewports in multiplayer. | - |
| `rcp_dkr` | 80077450-80079350 | 20 | 6 | Graphics tasks for the RSP, waiting for them, and screen clearing. Only `gfxtask_run_xbus` is in use. | `gRCPMesgQueue`, `gGfxTaskMesgQueue`, `osScInterruptQ`, `gDramStack` |
| `set_rsp_segment` | 8007A2D0-8007A310 | 1 | - | One function that sets an RSP segment address. | - |
| `video` | 8007A310-8007AC70 | 13 | 3 | Video modes, framebuffers and frame timing. | `gVideoCurrFramebuffer`, `gVideoRefreshRate`, `gVideoModeIndex`, `gVideoDeltaTime` |
| `textures_sprites` | 8007AC70-8007F640 | 37 | 8 | Texture and sprite caches, material and render mode set-up, animated textures and colour cycles. | `gTextureCache`, `gSpriteCache`, `gCurrentTextureHeader`, `gCurrentRenderFlags` |
| `screen_asset` | 8007F640-8007F900 | 2 | 2 | Loads and draws a full-screen 320x240 image. Unused. | - |
| `menu` | 8007F900-8009ECF0 | 226 | 9 | All menus, menu text, the results and trophy screens, credits and the magic codes. | `gCurrentMenuId`, `gMenuStage`, `gMenuDelay`, `gMenuText`, `gActiveMagicCodes`, `sEepromSettings`, `gNumberOfActivePlayers` |
| `game_ui` | 8009ECF0-800AB1F0 | 54 | 3 | Everything drawn over a race: position, laps, bananas, weapon, timers, minimap, plus the race start. | `gCurrentHud`, `gHudDL`, `gAssetHudElements`, `gHUDNumPlayers`, `gMinimapOpacity` |
| `weather` | 800AB1F0-800AE270 | 28 | 3 | Snow, rain, lightning and the lens flare. | `gWeatherType`, `gWeather`, `gSnowGfx`, `gRainOpacity`, `gLensFlare` |
| `particles` | 800AE270-800B4710 | 51 | 8 | Particle emitters and the four kinds of particle (triangle, rectangle, sprite, point). | `gParticlesAssetTable`, `gParticleBehavioursAssetTable`, `gTriangleParticleBuffer` |
| `unused_string` | 800B4710-800B4940 | 5 | 5 | `strcpy`, `strcat`, `strcasecmp`, `strncasecmp`, `memset`. None is called. | - |
| `printf` | 800B4940-800B6F40 | 19 | 5 | Text formatting and the debug text drawn with `render_printf`. | `gDebugPrintBufferStart`, `gDebugPrintBufferEnd`, `gDebugTextX`, `gDebugTextY` |
| `thread0_epc` | 800B6F50-800B7D10 | 10 | - | Crash handler, see [below](#crash-handler). | `gEPCThread`, `gEpcInfo`, `gObjectStackTrace`, `sLockupPage` |
| `get_stack_pointer` | 800B7D10-800B7D20 | 1 | - | Returns the stack pointer. | - |
| `waves` | 800B7D20-800C0170 | 30 | 2 | Animated water: height tables, wave generators, water height at a position. | `gWaveController`, `gWaveModel`, `gWaveGenList`, `gWaveHeightTable` |
| `fade_transition` | 800C0170-800C29F0 | 22 | - | Screen transitions. | `sTransitionStatus`, `sTransitionFadeTimer`, `gCurFadeRed` |
| `game_text` | 800C29F0-800C3C00 | 16 | - | Text boxes and subtitles shown during play. | `gGameTextTable`, `gShowSubtitles`, `gCurrentMessageText` |
| `font` | 800C3C00-800C6000 | 37 | 12 | Fonts, text drawing and dialogue boxes. | `gFonts`, `gNumberOfFonts`, `gDialogueBoxBackground` |
| `gzip` | 800C6170-800C68C0 | 5 | - | Decompression set-up and Huffman table builder. | `gzip_inflate_input`, `gzip_inflate_output`, `gHuftTable` |
| `gzip_asm` | 800C68C0-800C7340 | 5 | - | The deflate decoder, written in assembly. | `gzip_bit_buffer`, `gzip_num_bits` |
| `thread30_bgload` | 800C7350-800C7560 | 7 | 1 | Thread that loads a level behind a menu. | `gThread30NeedToLoadLevel`, `gThread30LevelIdToLoad`, `gThread30MesgQueue` |

Together 1,627 functions, 173 of them unused. The unused ones are marked `(unused)` in `functions.tsv`.

Another 166 files with 325 functions belong to libultra: audio 126, controller and other I/O 93, OS 48, C library 31, scheduler 17,
matrix functions 9, debug 1. Part of it lies between
the game files: audio code after `audio_spatial` and `obj_animate`, single files after `memory`, `rcp_dkr`, `printf`, `font` and
`gzip_asm`. The other 148 files follow `thread30_bgload`.
A last symbol, `__NOPS_NEEDED`, is only padding after the code.

## Threads

| Id | Priority | Entry | Created by | Task |
| --- | --- | --- | --- | --- |
| 1 | 0 | `thread1_main` | `mainproc` | Creates threads 0 and 3, then loops for ever as the idle thread |
| 3 | 10 | `thread3_main` | `thread1_main` | The game |
| 30 | 8 | `thread30_bgload` | `bgload_init` | Loads the level behind a menu while the menu keeps running |
| 4 | 12 | `__amMain` | `amCreateAudioMgr` | Audio |
| 5 | 13 | `__scMain` | `osCreateScheduler` | Hands graphics and audio tasks to the RSP and RDP |
| 0 | 255 | `thread0_Main` | `thread0_create` | Crash handler |
| 0 | 150 | `__osDevMgrMain` | `osCreatePiManager` | Cartridge access |
| 0 | 254 | `viMgrMain` | `osCreateViManager` | Video interrupts |

A higher number means a higher priority. Thread 30 is used by the track select screen (`trackmenu_track_view`) and by the credits.
The PI manager is asked for twice, by `thread0_Main` and by `pi_init`; the library ignores the second call.

## Main loop

`thread3_main` calls `init_game` once and then `main_game_loop` for every frame. If the reset button has been pressed, it
stops rumble, audio, the loader thread, the RSP and the RDP and waits for the reset.

`main_game_loop` works on one frame while the RSP draws the one before:

1. `gfxtask_run_xbus` starts the display list built in the previous pass. There are two sets of buffers, `gSPTaskNum` selects one.
2. The new display list begins with segment addresses, `rsp_init`, `rdp_init` and `bgdraw_render`.
3. `input_update` reads the controllers and carries out the save data requests collected in `gSaveDataFlags`.
4. The function of the current `gGameMode` runs (table below).
5. `sound_update_queue`, `debug_text_print`, `render_dialogue_boxes`, then the screen transition, then the "no controller" message.
6. `gfxtask_wait` waits for the RSP and RDP, `mempool_free_queue_clear` frees memory that is no longer in use.
7. `fb_update` swaps the framebuffers and returns how many video frames the pass took. The value, at most 6, is the
   `updateRate` that nearly every update function receives in the next pass.

| `gGameMode` | Function | |
| --- | --- | --- |
| -1 | `mode_intro` | First frames after power-on. START held here opens the Controller Pak menu |
| 0 | `mode_game` | Playing a level, including the pause and post-race menus |
| 1 | `mode_menu` | Menus, with a level behind them |
| 5 | `mode_lockup` | Shows a stored crash report |

In play, `mode_game` calls `obj_update` (all objects) and `render_scene` (the level and its objects), then draws text boxes and the HUD.

Save requests in `gSaveDataFlags`: bits 0-1 read lap and course times, 2 read one save file, 3 read all, 4-5 write times,
6 write a file, 7 erase a file, 8 and 9 read and write the settings, 10-11 number of the file for writing and erasing. The number of the file to
read is stored in bits 8-9 as well, so `mark_read_save_file` for file 1 or 2 also asks for the settings to be read or written.

## Objects and behaviours

An object map lists what to place in a level. `spawn_object` takes a 9-bit object number (one byte plus the top bit of the
size byte), turns it into a header number with `gAssetsLvlObjTranslationTable` and builds the object from its header: position, models or
sprites, shadow, collision data. Pointers to all objects are in `gObjPtrList`, 512 entries long.

The header holds a behaviour id. It selects

- the init function, called once by `run_object_init_func` (jump table for ids 1-118), and
- the loop function, called for every update by `run_object_loop_func` (jump table for ids 2-119).

`obj_update` does this in a fixed order: platforms and other solid objects, ordinary objects, racers (through
`update_player_racer`, not the jump table), weapons and fog changers, particles, lights. Then come the checkpoints, cutscene cameras and the
check for the end of the race. `obj_init_property_flags` decides by behaviour whether an object gets a shadow, shading, collision and so on.

The labels are ours. `-` means that the table entry does nothing. Ids left out have no function and no object uses them. Which object has which
behaviour is listed in [data/objects.md](data/objects.md).

| Id | Label | Init | Loop |
| --- | --- | --- | --- |
| 1 | racer | `obj_init_racer` | `update_player_racer` |
| 2 | scenery | `obj_init_scenery` | `obj_loop_scenery` |
| 3 | fish | `obj_init_fish` | `obj_loop_fish` |
| 4 | texture animator | `obj_init_animator` | `obj_loop_animator` |
| 5 | weapon | `obj_init_weapon` | `obj_loop_weapon` |
| 6 | smoke | `obj_init_smoke` | `obj_loop_smoke` |
| 7 | exit | `obj_init_exit` | `obj_loop_exit` |
| 8 | audio | `obj_init_audio` | - |
| 9 | audio line | `obj_init_audioline` | - |
| 10 | camera control | `obj_init_cameracontrol` | `obj_loop_cameracontrol` |
| 11 | setup point | `obj_init_setuppoint` | `obj_loop_setuppoint` |
| 12 | dino/whale | `obj_init_dino_whale` | `obj_loop_dino_whale` |
| 13 | checkpoint | `obj_init_checkpoint` | `obj_loop_checkpoint` |
| 14 | door | `obj_init_door` | `obj_loop_door` |
| 15 | fog changer | `obj_init_fogchanger` | `obj_loop_fogchanger` |
| 16 | AI node | `obj_init_ainode` | `obj_loop_ainode` |
| 17 | weapon balloon | `obj_init_weaponballoon` | `obj_loop_weaponballoon` |
| 18 | weapon 2 | `obj_init_weapon` | `obj_loop_weapon` |
| 19 | audio line 2 | `obj_init_audioline` | - |
| 22 | bomb explosion | `obj_init_bombexplosion` | `obj_loop_bombexplosion` |
| 23 | balloon pop | `obj_init_wballoonpop` | `obj_loop_wballoonpop` |
| 25 | - | `obj_init_unknown25` | `obj_loop_unknown25` |
| 26 | sky control | `obj_init_skycontrol` | `obj_loop_skycontrol` |
| 27 | audio reverb | `obj_init_audioreverb` | - |
| 28 | torch/mist | `obj_init_torch_mist` | `obj_loop_torch_mist` |
| 29 | texture scroll | `obj_init_texscroll` | `obj_loop_texscroll` |
| 30 | mode change | `obj_init_modechange` | `obj_loop_modechange` |
| 31 | stopwatch man | `obj_init_stopwatchman` | `obj_loop_stopwatchman` |
| 32 | banana | `obj_init_banana` | `obj_loop_banana` |
| 33 | RGBA light | `obj_init_rgbalight` | - |
| 36 | buoy/pirate ship | `obj_init_buoy_pirateship` | `obj_loop_buoy_pirateship` |
| 37 | weather | `obj_init_weather` | `obj_loop_weather` |
| 38 | bridge/ramp | `obj_init_bridge_whaleramp` | `obj_loop_bridge_whaleramp` |
| 39 | ramp switch | `obj_init_rampswitch` | `obj_loop_rampswitch` |
| 40 | sea monster | `obj_init_seamonster` | `obj_loop_seamonster` |
| 41 | bonus | `obj_init_bonus` | `obj_loop_bonus` |
| 43 | lens flare | `obj_init_lensflare` | - |
| 44 | lens flare switch | `obj_init_lensflareswitch` | - |
| 45 | egg | `obj_init_collectegg` | `obj_loop_collectegg` |
| 46 | egg creator | `obj_init_eggcreator` | `obj_loop_eggcreator` |
| 47 | character flag | `obj_init_characterflag` | `obj_loop_characterflag` |
| 49 | animation path | `obj_init_animation` | - |
| 50 | animated object | - | `obj_loop_animobject` |
| 51 | camera animation | - | `obj_loop_animcamera` |
| 52 | info point | `obj_init_infopoint` | `obj_loop_infopoint` |
| 53 | car animation | - | `obj_loop_animcar` |
| 54 | character select | - | `obj_loop_char_select` |
| 55 | trigger | `obj_init_trigger` | `obj_loop_trigger` |
| 56 | vehicle animation | - | `obj_loop_vehicleanim` |
| 57 | air zipper | `obj_init_airzippers_waterzippers` | `obj_loop_airzippers_waterzippers` |
| 58 | - | `obj_init_timetrialghost` | `obj_loop_timetrialghost` |
| 59 | wave generator | `obj_init_wavegenerator` | - |
| 60 | wave power | - | `obj_loop_wavepower` |
| 61 | butterfly | `obj_init_butterfly` | `obj_loop_butterfly` |
| 62 | park warden | `obj_init_parkwarden` | `obj_loop_parkwarden` |
| 64 | world key | `obj_init_worldkey` | `obj_loop_worldkey` |
| 65 | banana creator | `obj_init_bananacreator` | `obj_loop_bananacreator` |
| 66 | treasure sucker | `obj_init_treasuresucker` | `obj_loop_treasuresucker` |
| 67 | log | `obj_init_log` | `obj_loop_log` |
| 68 | lava spurt | `obj_init_lavaspurt` | `obj_loop_lavaspurt` |
| 69 | position arrow | `obj_init_posarrow` | `obj_loop_posarrow` |
| 70 | hit tester | `obj_init_hittester` | `obj_loop_hittester` |
| 71 | MIDI fade | `obj_init_midifade` | - |
| 72 | hit tester 2 | `obj_init_dynamic_lighting_object` | `obj_loop_hittester` |
| 73 | effect box | `obj_init_effectbox` | `obj_loop_effectbox` |
| 74 | trophy cabinet | `obj_init_trophycab` | `obj_loop_trophycab` |
| 75 | bubbler | `obj_init_bubbler` | `obj_loop_bubbler` |
| 76 | flying coin | `obj_init_flycoin` | `obj_loop_flycoin` |
| 77 | golden balloon | `obj_init_goldenballoon` | `obj_loop_goldenballoon` |
| 78 | laser bolt | `obj_init_laserbolt` | `obj_loop_laserbolt` |
| 79 | laser gun | `obj_init_lasergun` | `obj_loop_lasergun` |
| 80 | park warden 2 | - | `obj_loop_gbparkwarden` |
| 81 | animated object 2 | - | `obj_loop_animobject` |
| 82 | ground zipper | `obj_init_groundzipper` | `obj_loop_groundzipper` |
| 83 | override position | `obj_init_overridepos` | - |
| 84 | Wizpig ship | `obj_init_wizpigship` | `obj_loop_wizpigship` |
| 85 | animated object 3 | - | `obj_loop_animobject` |
| 86 | - | - | `obj_loop_animobject` |
| 87 | Taj telepoint | - | - |
| 88 | silver coin | `obj_init_silvercoin` | `obj_loop_silvercoin` |
| 89 | boost | `obj_init_boost` | - |
| 90 | warden smoke | `obj_init_wardensmoke` | `obj_loop_wardensmoke` |
| 93 | water zipper | `obj_init_airzippers_waterzippers` | `obj_loop_airzippers_waterzippers` |
| 94 | - | `obj_init_unknown94` | `obj_loop_unknown94` |
| 95 | dynamic light 2 | `obj_init_dynamic_lighting_object` | - |
| 96 | - | `obj_init_unknown96` | `obj_loop_snowball` |
| 97 | snowball 2 | `obj_init_snowball` | `obj_loop_snowball` |
| 98 | teleport | `obj_init_teleport` | `obj_loop_teleport` |
| 99 | rocket signpost | `obj_init_lighthouse_rocketsignpost` | - |
| 100 | rocket signpost 2 | `obj_init_lighthouse_rocketsignpost` | `obj_loop_rocketsignpost` |
| 101 | - | `obj_init_unknown96` | `obj_loop_snowball` |
| 102 | - | `obj_init_snowball` | `obj_loop_snowball` |
| 103 | - | `obj_init_hittester` | `obj_loop_hittester` |
| 104 | hit tester 4 | `obj_init_dynamic_lighting_object` | `obj_loop_hittester` |
| 105 | range trigger | `obj_init_rangetrigger` | `obj_loop_rangetrigger` |
| 107 | boss hazard trigger | - | - |
| 108 | fireball/octopus weapon | `obj_init_fireball_octoweapon` | `obj_loop_fireball_octoweapon` |
| 109 | frog | `obj_init_frog` | `obj_loop_frog` |
| 110 | silver coin 2 | `obj_init_silvercoin_adv2` | `obj_loop_silvercoin` |
| 111 | T.T. door | `obj_init_ttdoor` | `obj_loop_ttdoor` |
| 112 | MIDI fade point | `obj_init_midifadepoint` | - |
| 113 | door opener | - | `obj_loop_dooropener` |
| 115 | pig rocketeer | - | `obj_loop_pigrocketeer` |
| 116 | fireball/octopus weapon 2 | `obj_init_fireball_octoweapon` | `obj_loop_fireball_octoweapon` |
| 117 | level name | `obj_init_levelname` | `obj_loop_levelname` |
| 118 | MIDI channel set | `obj_init_midichset` | - |
| 119 | Wizpig ghosts | - | `obj_loop_wizghosts` |

The other builds have the same two tables, with moved addresses.

## Vehicle ids

`update_player_racer` and `update_AI_racer` have the same 14-way switch on `vehicleID`. The object column is the name stored in the ROM of the object
that `gRacerObjectTable` gives for the id.

| Id | Vehicle | Function | Object |
| --- | --- | --- | --- |
| 0 | Car | `update_car` | ten, from `KremCar` to `diddycar` |
| 1 | Hovercraft | `update_hovercraft` | ten, from `KremlinHover` to `diddyhover` |
| 2 | Plane | `update_plane` | ten, from `KremPlane` to `diddyplane` |
| 3 | Floating car, unused | `update_carpet` | same as car |
| 4 | Car in a loop | `update_loop_the_loop` | same as car |
| 5 | Tricky | `update_tricky` | `Trickytops` |
| 6 | Bluey | `update_bluey` | `Walrus` |
| 7 | Smokey | `update_smokey` | `Dragonboss` |
| 8 | Pterodactyl, unused boss | `update_smokey` | `Terryboss` |
| 9 | Snowball, unused boss | none | `SnowballBoss` |
| 10 | Taj's carpet | `update_carpet` | `FlyingCarpet` |
| 11 | Bubbler | `update_bubbler` | `octopus` |
| 12 | Wizpig on foot | `update_wizpig` | `Wizpig` |
| 13 | Wizpig on the rocket | `update_rocket` | `WizpigRocket` |

- `gBossVehicles` lists the ten boss races as pairs of player and boss vehicle: Tricky, Bluey, Smokey, Tricky, Bluey, Bubbler, Bubbler, Smokey,
  Wizpig, rocket. Ids 8 and 9 are not in it, although they have objects. `Terryboss` is driven by Smokey's code and can
  race in a test, while `SnowballBoss` has no update function and stays at the start; see [unused_content.md](unused_content.md#unused-numbers).
- Object `modechange` puts a racer into vehicle 4 at the start of a loop, and a second one restores the old vehicle. There are three of each.
- For id 3, `render_3d_model` has a test of its own. No level header has it as default,
  no `modechange` object carries it, and we found no code that sets it. Set by hand it works: the usual cars, floating without wheels. So it is probably a dropped vehicle.
- Several boss functions call the function of an ordinary vehicle with a changed `vehicleID` and put the old id back afterwards.
- Which of car, hovercraft and plane can be chosen is a 3-bit mask in the level header (`leveltable_vehicle_usable`; bit 0 car, 1 hovercraft, 2 plane).
  From version 7.9 on, two tracks lose one vehicle in multiplayer, see [versions_code.md](versions_code.md).

## Menu ids

`gCurrentMenuId` selects a pair of functions in `menu_init` and `menu_loop`. Ids 2, 4, 7, 8, 9, 16, 18, 22 and 27 do nothing.

| Id | Menu | Init | Loop |
| --- | --- | --- | --- |
| 0 | Title screen | `menu_title_screen_init` | `menu_title_screen_loop` |
| 1 | Logos | `menu_logos_screen_init` | `menu_logo_screen_loop` |
| 3 | Character select | `menu_character_select_init` | `menu_character_select_loop` |
| 5 | Track preview in adventure mode | `menu_adventure_track_init` | `menu_adventure_track_loop` |
| 6 | File select | `menu_file_select_init` | `menu_file_select_loop` |
| 10 | Magic codes | `menu_magic_codes_init` | `menu_magic_codes_loop` |
| 11 | List of entered codes | `menu_magic_codes_list_init` | `menu_magic_codes_list_loop` |
| 12 | Options | `menu_options_init` | `menu_options_loop` |
| 13 | Audio options | `menu_audio_options_init` | `menu_audio_options_loop` |
| 14 | Save options and Controller Pak | `menu_save_options_init` | `menu_save_options_loop` |
| 15 | Track select | `menu_track_select_init` | `menu_track_select_loop` |
| 17 | Results | `menu_results_init` | `menu_results_loop` |
| 19 | Game select | `menu_game_select_init` | `menu_game_select_loop` |
| 20 | Trophy race: next round | `menu_trophy_race_round_init` | `menu_trophy_race_round_loop` |
| 21 | Trophy race: rankings | `menu_trophy_race_rankings_init` | `menu_trophy_race_rankings_loop` |
| 23 | Story cinematic | `menu_cinematic_init` | `menu_cinematic_loop` |
| 24 | Ghost data | `menu_ghost_data_init` | `menu_ghost_data_loop` |
| 25 | Credits | `menu_credits_init` | `menu_credits_loop` |
| 26 | Boot (first menu) | `menu_boot_init` | `menu_boot_loop` |
| 28 | Caution screen | `menu_caution_init` | `menu_caution_loop` |

## Save data

The game uses a 512-byte EEPROM (64 blocks of 8 bytes) and the Controller Pak. Values are packed bit by bit, highest bit first, by
`savedata_write_bits` and read back by `savedata_read_bits`.

| EEPROM blocks | Content |
| --- | --- |
| 00-04, 05-09, 0A-0E | Three adventure files, 40 bytes each |
| 0F | Settings, 8 bytes |
| 10-27 | Lap records, 192 bytes |
| 28-3F | Course records, 192 bytes |

**Adventure file** (written by `populate_save_data_from_settings`, read by `populate_settings_from_save_data`):

| Bits | Content |
| --- | --- |
| 16 | Checksum: 5 plus the sum of bytes 2-39 |
| 68 | 2 bits for each race, challenge and boss level, in level order: how many of visited, won and silver coins done are set (0-3) |
| 6 | Taj's challenges: unlocked (3) and won (3) |
| 10 | Trophies, 2 bits for each of five worlds |
| 12 | Beaten bosses |
| 42 | Balloons: total and five worlds, 7 bits each |
| 3 + 3 | Pieces of the T.T. amulet and of the Wizpig amulet |
| 96 | 16 door and balloon flags for each of the six worlds |
| 8 | Boss keys |
| 32 | Cutscenes already seen, and similar flags |
| 16 | File name |
| 8 | Zero |

**Settings** (64 bits, bit 0 is the lowest):

| Bit | Content |
| --- | --- |
| 0 | Adventure Two unlocked |
| 1 | Drumstick unlocked |
| 2-3 | Language: 0 English, 1 German, 2 French, 3 Japanese |
| 4-23 | T.T. beaten, one bit for each of 20 tracks. All 20 set unlocks T.T. |
| 24 | Set by default, purpose not known |
| 25 | Subtitles |
| 56-63 | Checksum: 5 plus the sum of the lowest 14 hexadecimal digits |

If the checksum is wrong, only bits 24 and 25 are set, plus bits 2 and 3 in `jpn_v79`.

**Records**: a 16-bit checksum (again 5 plus the sum of the other bytes), then 4 bytes for every track and usable vehicle in level order: the time
and the initials.

**Controller Pak files**:

| Name | Begins with | Size | Content |
| --- | --- | --- | --- |
| `DKRACING-ADV` | `GAMD` | 256 bytes | One adventure file |
| `DKRACING-TIMES` | `TIMD` | 512 bytes | Lap and course records |
| `DKRACING-GHOSTS` | `GHSS` | 0x6700 bytes | Header of 0x100 bytes and up to six ghosts of 0x1100 bytes |
| `CORE` | - | 0x800 bytes | Crash report |

Adventure and time files get a letter from A to Z as extension, so there can be several. The Japanese build uses other file names, see
[versions_code.md](versions_code.md).

## Magic codes

The table of codes is entry 65 of the misc asset bank. `decrypt_magic_codes` unscrambles it when the game starts. Its order gives the bit of each code in
`gUnlockedMagicCodes` (entered) and `gActiveMagicCodes` (switched on). Neither is saved; bits 0 and 1 are
set again from the settings when T.T. and Drumstick have been unlocked.

Most of the code asks `get_filtered_cheats`, which takes some codes out:

- In adventure mode and in time trials only 0, 1, 4, 5, 8, 22, 24, 25, 27 and 28 stay.
- In challenge levels 7, 11, 12 and 15-19 are taken out.
- Bit 2 (mirrored tracks) is taken out where there is no race, and always set for races in Adventure Two.

| Bit | Code | Description in the game | Read by |
| --- | --- | --- | --- |
| 0 | `1058732594` | Control T.T. | `is_tt_unlocked` |
| 1 | `8649305321` | Control Drumstick | `is_drumstick_unlocked` |
| 2 | `0986754321` | Mirrored tracks | `viewport_rsp_set`, `render_scene`, HUD, steering, sound panning |
| 3 | `1234567890` | High Speed Racing | nothing |
| 4 | `ARNOLD` | Big Characters | `track_setup_racers`, `transform_player_vehicle`, `shadow_generate` |
| 5 | `TEENYWEENIES` | Small Characters | same as 4 |
| 6 | `JUKEBOX` | Music Menu | `menu_audio_options_init` |
| 7 | `FREEFRUIT` | Start With 10 Bananas | `track_setup_racers`, `drop_bananas` |
| 8 | `BLABBERMOUTH` | Horn Cheat | `play_char_horn_sound` |
| 9 | `8846325012` | Print coords | `update_player_racer` |
| 10 | `WHODIDTHIS` | Display Credits | `menu_magic_codes_loop` |
| 11 | `BYEBYEBALLOONS` | Disable Weapons | `obj_init_weaponballoon` |
| 12 | `NOYELLOWSTUFF` | Disable Bananas | `obj_init_banana` |
| 13 | `BOGUSBANANAS` | Bananas Reduce Speed | `handle_racer_top_speed` |
| 14 | `VITAMINB` | No Limit To Bananas | `handle_racer_top_speed` |
| 15 | `BOMBSAWAY` | All Balloons are Red | `obj_init_weaponballoon` |
| 16 | `TOXICOFFENDER` | All Balloons are Green | same |
| 17 | `ROCKETFUEL` | All Balloons are Blue | same |
| 18 | `BODYARMOR` | All Balloons are Yellow | same |
| 19 | `OPPOSITESATTRACT` | All Balloons are Rainbow | same |
| 20 | `FREEFORALL` | Maximum Power Up | `obj_loop_weaponballoon` |
| 21 | `ZAPTHEZIPPERS` | Turn Off Zippers | init functions of the zippers |
| 22 | `DOUBLEVISION` | Select Same Player | `charselect_move` |
| 23 | `OFFROAD` | Four Wheel Drive | `update_player_car_velocity_ground` |
| 24 | `JOINTVENTURE` | Two Player Adventure | `charselect_pick`, `menu_character_select_loop`, `menu_track_select_loop` |
| 25 | `TIMETOLOSE` | Ultimate AI | `aitable_init` |
| 26 | `EOLAOBFENRLONE` | Free Balloon | `menu_file_select_loop`, which then removes the code |
| 27 | `EPC` | EPC Lock Up Display | crash handler |
| 28 | `DODGYROMMER` | ROM checksum | `cheatmenu_render` |

`High Speed Racing` can be entered and switched on, but no function in any of the five builds reads its bit, so it has no effect.

## Crash handler

`thread0_Main` waits for a CPU fault or a `break`. In versions 7.7 and 7.9 it then does something only if the code `EPC` is active; in 8.0 it always does.
It stops the other threads, and `write_epc_data_to_cpak` writes a file called `CORE` to the Controller Pak in the first controller and halts:

- 0x200 bytes with the state of the thread that failed,
- 0x200 bytes from its stack,
- 0x400 bytes with the numbers of the objects processed last. `add_object_history` keeps them in a ring buffer.

`mempool_alloc_safe` does something similar when it is asked for zero bytes or finds no room. It calls `dump_memory_to_cpak`, which needs the `EPC` code in all five builds.

At the next start `get_lockup_status` finds the file, loads it and deletes it. The game then stays in mode 5, and
`render_epc_lock_up_display` shows one page after another, changing every 60 frames: the registers (or, for memory, the size and colour tag),
three pages of stack and one page of object numbers. The first page also says which object was being set up, updated ("control") or drawn ("print").

## Self checks

Nine checks look for a changed ROM or boot code and spoil the game if they fail. See [self_checks.md](self_checks.md).
