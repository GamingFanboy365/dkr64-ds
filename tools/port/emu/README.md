# dsi-run

A headless Nintendo DSi for running, testing and measuring the port. It is a small front end (`dsi_run.cpp`) on the
core of [melonDS](https://github.com/melonDS-emu/melonDS), with changes to that core in `melonds.patch`.

**Licence: everything in this directory is derived from melonDS and is under the GNU GPL, version 3 or later**, unlike
the rest of the port. It is a development tool. Nothing from here is linked into or shipped with the game.

    tools/port/emu/build.sh                  # downloads the melonDS revision the patch is for
    tools/port/emu/build.sh path/to/melonDS  # or uses a copy of that revision; the copy is not modified

Result: `build/port/emu/dsi-run`. Needs cmake, a C++17 compiler, `patch` and `curl`.

No BIOS, firmware or NAND dump is used. The BIOSes are the open replacements that melonDS includes, the firmware
settings are generated, and there is no NAND.

Usage, accuracy and limits: `docs/port/emulator.md`.
