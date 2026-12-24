# Self checks

The game checks itself for tampering in nine places. None of them stops the game with a message. Each one spoils a
different part of play instead, so a modified copy looks as if it had bugs. All five builds contain the same nine checks;
only the expected sums differ, because the code they cover does.

| # | What is checked | Where | Effect of a failure |
| --- | --- | --- | --- |
| 1 | First word of RSP instruction memory, left there by the boot code | `init_game` | Start counts as pressed all the time, so the game pauses again and again |
| 2 | First word of RSP data memory is FFFFFFFF | `init_game` | A loop counting to 10,000,000 runs on every pass of the main loop |
| 3 | Byte sum of `viewport_rsp_set` | level table setup (`level_global_init`) | Newly pressed and released buttons are masked out |
| 4 | Byte sum of `render_scene` | `allocate_object_model_pools` | Traction on the default surface becomes 0.05 |
| 5 | Byte sum of `race_check_finish` | `amCreateAudioMgr` | The audio output rate is raised by a random 0-10,000 Hz for each audio frame |
| 6 | Byte sum of `obj_loop_goldenballoon` | `skydome_spawn` | Racers' heads keep turning |
| 7 | Halfword 8965 at ROM 57A, read from the cartridge | `cam_init` | The picture is mirrored in both directions |
| 8 | Halfword 6C07 at ROM 576, read from the cartridge | race finish code in `objects.c` | A win gives no golden balloon and no award scene. The track is still marked as cleared, so winning it again does not give the balloon either |
| 9 | CIC id (6103), and two words of low RAM the boot code leaves behind (200, 284) | `render_3d_model`, `render_scene`, `obj_loop_goldenballoon` | The sprites fixed to a model are not drawn: vehicles lose their wheels, fans and propellers, the model itself stays; the level is drawn as if mirrored; golden balloons cannot be collected |

Checks 7 and 8 look at the boot code in the cartridge, so together with 1, 2 and 9 they detect a replaced boot chip or boot
code. Checks 3 to 6 detect patched functions, and each covers a function a cheat or a hack is likely to change.

## Expected sums

`python3 tools/self_checks.py` recomputes checks 3 to 8 from the ROMs in `baseroms/`; all of them pass.

| Function (bytes covered) | `us_v77` | `pal_v77` | `jpn_v79` | `us_v80` | `pal_v80` |
| --- | --- | --- | --- | --- | --- |
| `viewport_rsp_set` (154) | 585E | 59E5 | 592D | 5881 | 580A |
| `render_scene` (7BC) | 1C65B | 1C38F | 1C9EC | 1CA13 | 1CE40 |
| `race_check_finish` (FD0) | 35281 | 34E72 | 34EA6 | 34B94 | 3507C |
| `obj_loop_goldenballoon` (310) | A597 | A6FF | A7C5 | A745 | A6AF |

Anyone who changes the game has to update these sums as well as the two checksums in the ROM header.

## Tested in the emulator

With `us_v77`, one expected sum at a time was changed by one bit and the header checksums were recomputed:

* **3:** `drm_disable_input` is called before the first frame and `gButtonMask` becomes 0. The title screen can still be left,
  since it does not go through the masked value, but then `gControllerButtonsPressed` stays 0 and the character select
  screen ignores A.
* **4:** the first entry of `gSurfaceTractionTable` changes from 0.004 to 0.05.
* **5:** `gAntiPiracyAudioFreq` becomes 1.
* **6:** (expected sum changed in RAM instead) `gAntiPiracyHeadroll` becomes 0x800 when the first level loads.
* **7:** (flag set in RAM instead) both scale factors of the viewport become negative.
* **9:** (1788 written over the CIC id at 80000310 during a race) the wheels of the car vanish, everything else is still drawn.

The effects of 1, 2 and 8, and those of the two low RAM words in 9, were read from the code only.
