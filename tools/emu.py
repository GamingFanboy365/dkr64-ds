#!/usr/bin/env python3
"""Scriptable, headless Nintendo 64 emulator runs for checking what the game really does.

Drives libmupen64plus through ctypes. Debian/Ubuntu packages: mupen64plus-ui-console
mupen64plus-video-all mupen64plus-rsp-all mupen64plus-input-all mupen64plus-audio-all xvfb
Without a display, run it under:  xvfb-run -a

  emu.py us_v77 --frames 900 --shot 600,900
  emu.py us_v77 --poke gActiveMagicCodes=FFFFFFFF@300 --peek gActiveMagicCodes:4
  emu.py us_v77 --press start@400,a@500-520 --trace music_play
  emu.py jpn_v79 --rom build/jpn_v79/jpn_v79.z64 --frames 600

Addresses are hex or a name from symbols/<version>/symbols.txt, with an optional +hex offset.
Values are hex; the number of digits gives the width (00, 0000 or 00000000).
@N acts at video frame N, @N-M on every frame in the range.
"""
import argparse
import ctypes as C
import re
import shutil
import sys
import tempfile
from pathlib import Path

from versions import VERSIONS

ROOT = Path(__file__).resolve().parent.parent
PLUGINS = ("/usr/lib/x86_64-linux-gnu/mupen64plus", "/usr/lib/mupen64plus", "/usr/local/lib/mupen64plus")
CMD = dict(ROM_OPEN=1, ROM_CLOSE=2, EXECUTE=5, STOP=6, KEYDOWN=13, KEYUP=14, FRAME_CB=15, SHOT=16,
           STATE_SET=17)
CORE_SPEED_LIMITER = 5
# default keyboard layout of the SDL input plugin, as SDL2 scancodes
KEYS = dict(start=40, a=225, b=224, z=29, l=27, r=6, up=82, down=81, right=79, left=80,
            du=26, dd=22, dl=4, dr=7, cu=12, cd=14, cl=13, cr=15)
FRAME_CB = C.CFUNCTYPE(None, C.c_uint)
MSG_CB = C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.c_char_p)
DBG_INIT = C.CFUNCTYPE(None)
DBG_UPDATE = C.CFUNCTYPE(None, C.c_uint)
RUNNING, EXEC_BREAK = 2, 0x01 | 0x08


class Breakpoint(C.Structure):
    _fields_ = [("address", C.c_uint32), ("endaddr", C.c_uint32), ("flags", C.c_uint)]


class Symbols:
    def __init__(self, key):
        self.by_name = {}
        for path in sorted((ROOT / "symbols" / key).glob("*.txt")):
            for m in re.finditer(r"^(\w+)\s*=\s*0x([0-9A-Fa-f]+)", path.read_text(), re.M):
                self.by_name[m[1]] = int(m[2], 16)

    def __call__(self, text):
        name, _, off = text.partition("+")
        if name in self.by_name:
            base = self.by_name[name]
        elif re.fullmatch(r"(0x)?[0-9A-Fa-f]{8}", name):
            base = int(name, 16)
        else:
            sys.exit(f"unknown symbol: {name}")
        return (base + int(off or "0", 16)) & 0xFFFFFFFF


class Emulator:
    def __init__(self, rom, video="rice", shot_dir=None, verbose=False, debug=False):
        self.core = C.CDLL("libmupen64plus.so.2")
        self.core.DebugMemGetPointer.restype = C.c_void_p
        self.core.DebugGetCPUDataPtr.restype = C.c_void_p
        self.dir = Path(tempfile.mkdtemp(prefix="dkremu"))
        self.shots = Path(shot_dir or self.dir)
        self.shots.mkdir(parents=True, exist_ok=True)
        self.frame, self.hooks, self.breaks, self.calls = 0, [], {}, []
        self._msg = MSG_CB(lambda _, lvl, m: (verbose or lvl == 1) and print("core:", m.decode(), file=sys.stderr))
        self._check(self.core.CoreStartup(0x20001, str(self.dir).encode(), None, None, self._msg, None, None))
        self._config("Core", R4300Emulator=0 if debug else 2, OnScreenDisplay=0, EnableDebugger=int(debug),
                     ScreenshotPath=str(self.shots), SaveSRAMPath=str(self.dir), SaveStatePath=str(self.dir))
        self._config("Video-General", ScreenWidth=640, ScreenHeight=480, Fullscreen=0)
        self.debug, self.video = debug, video
        rom = Path(rom).read_bytes()
        self._check(self._do("ROM_OPEN", len(rom), C.create_string_buffer(rom, len(rom))))

    @staticmethod
    def _check(rc):
        if rc:
            raise RuntimeError(f"mupen64plus error {rc}")

    def _do(self, cmd, param=0, ptr=None):
        return self.core.CoreDoCommand(CMD[cmd], C.c_int(param), ptr)

    def _config(self, section, **values):
        h = C.c_void_p()
        self._check(self.core.ConfigOpenSection(section.encode(), C.byref(h)))
        for k, v in values.items():
            is_str = isinstance(v, str)
            ref = C.c_char_p(v.encode()) if is_str else C.byref(C.c_int(v))
            self._check(self.core.ConfigSetParameter(h, k.encode(), 4 if is_str else 1, ref))

    def _plugins(self):
        base = next(Path(p) for p in PLUGINS if Path(p).is_dir())
        names = [(2, f"video-{self.video}" if self.video else None), (3, None), (4, "input-sdl"), (1, "rsp-hle")]
        self._libs = []
        for kind, name in names:
            lib = None
            if name:
                lib = C.CDLL(str(base / f"mupen64plus-{name}.so"))
                self._check(lib.PluginStartup(C.c_void_p(self.core._handle), None, self._msg))
            self._libs.append(lib)
            self._check(self.core.CoreAttachPlugin(kind, C.c_void_p(lib._handle if lib else None)))

    # --- memory: RDRAM is kept as host-order 32-bit words, hence the address swizzling
    def read(self, addr, size=4):
        a = addr & 0x7FFFFF
        return bytes(self.ram[(a + i) ^ 3] for i in range(size))

    def write(self, addr, data):
        a = addr & 0x7FFFFF
        for i, b in enumerate(data):
            self.ram[(a + i) ^ 3] = b

    def u32(self, addr):
        return int.from_bytes(self.read(addr), "big")

    def reg(self, n):  # general purpose register, valid inside a trace callback
        return C.cast(self.core.DebugGetCPUDataPtr(2), C.POINTER(C.c_uint64))[n] & 0xFFFFFFFF

    def key(self, name, down):
        self._do("KEYDOWN" if down else "KEYUP", KEYS[name])

    def screenshot(self):
        self._do("SHOT")

    def _on_frame(self, _):
        self.frame += 1
        if self.frame == 1:  # RDRAM is not allocated before emulation starts
            self.ram = C.cast(self.core.DebugMemGetPointer(1), C.POINTER(C.c_ubyte))
        try:
            for hook in self.hooks:
                hook(self)
        except Exception as err:  # ctypes would swallow it and carry on
            print(f"frame {self.frame}: {err!r}", file=sys.stderr)
            self.hooks.clear()
            self._do("STOP")

    def _on_break(self, pc):
        if pc in self.breaks:
            self.breaks[pc](self)
        self.core.DebugSetRunState(RUNNING)
        self.core.DebugStep()

    def _on_debug_init(self):
        for addr in self.breaks:
            bp = Breakpoint(addr, addr, EXEC_BREAK)
            self.core.DebugBreakpointCommand(2, 0, C.byref(bp))
        self.core.DebugSetRunState(RUNNING)

    def run(self, frames):
        self._plugins()
        self.hooks.append(lambda e: e.frame >= frames and e._do("STOP"))
        self._fcb = FRAME_CB(self._on_frame)
        self._check(self.core.CoreDoCommand(CMD["FRAME_CB"], 0, self._fcb))
        if self.debug:
            self._dbg = DBG_INIT(self._on_debug_init), DBG_UPDATE(self._on_break), DBG_INIT(lambda: None)
            self._check(self.core.DebugSetCallbacks(*self._dbg))
        self._do("STATE_SET", CORE_SPEED_LIMITER, C.byref(C.c_int(0)))
        self._check(self._do("EXECUTE"))

    def close(self):
        self._do("ROM_CLOSE")
        shutil.rmtree(self.dir, ignore_errors=True)


def when(text):
    """'...@N' or '...@N-M' -> (text, first, last); without @ it applies from frame 1 on."""
    text, _, at = text.partition("@")
    lo, _, hi = at.partition("-")
    return text, int(lo or 1), int(hi or lo or 1 << 30)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("version", choices=VERSIONS)
    p.add_argument("--rom", help="default: baseroms/<version>.z64")
    p.add_argument("--frames", type=int, default=600)
    p.add_argument("--video", default="rice", help="rice or glide64mk2")
    p.add_argument("--shot", default="", help="frames to capture, e.g. 300,600")
    p.add_argument("--shot-dir", default=str(ROOT / "build" / "screenshots"))
    p.add_argument("--poke", action="append", default=[], metavar="ADDR=HEX[@N[-M]]")
    p.add_argument("--peek", action="append", default=[], metavar="ADDR[:SIZE]", help="print at the end")
    p.add_argument("--watch", action="append", default=[], metavar="ADDR[:SIZE]", help="print on every change")
    p.add_argument("--press", default="", metavar="KEY@N[-M],...", help=" ".join(KEYS))
    p.add_argument("--trace", action="append", default=[], metavar="FUNC", help="log calls (slow: interpreter)")
    p.add_argument("--verbose", action="store_true")
    a = p.parse_args()

    sym = Symbols(a.version)
    shots = {int(x) for x in a.shot.split(",") if x}
    pokes = []
    for spec in a.poke:
        body, lo, hi = when(spec)
        addr, value = body.split("=")
        pokes.append((sym(addr), bytes.fromhex(value), lo, hi))
    keys = [when(x) for x in a.press.split(",") if x]
    watches = {}
    for spec in a.watch:
        name, _, size = spec.partition(":")
        watches[name] = [sym(name), int(size or 4), None]

    peeks = [(n, sym(n), int(size or 4)) for n, _, size in (x.partition(":") for x in a.peek)]
    traces = [(n, sym(n)) for n in a.trace]
    # all arguments are resolved by now: an exception after the core has started would hang its shutdown
    emu = Emulator(a.rom or ROOT / "baseroms" / f"{a.version}.z64", a.video,
                   a.shot_dir, a.verbose, bool(a.trace))

    def hook(e):
        for addr, value, lo, hi in pokes:
            if lo <= e.frame <= hi:
                e.write(addr, value)
        for key, lo, hi in keys:
            hi = lo + 4 if hi == lo else hi  # a bare frame number is a short tap
            if e.frame in (lo, hi):
                e.key(key, e.frame == lo)
        for name, w in watches.items():
            now = e.read(w[0], w[1])
            if now != w[2]:
                print(f"frame {e.frame:5} {name} = {now.hex()}")
                w[2] = now
        if e.frame in shots:
            e.screenshot()
        if e.frame == a.frames:  # memory is only valid while running
            for name, addr, size in peeks:
                print(f"{name} = {e.read(addr, size).hex()}")
    emu.hooks.append(hook)
    for name, addr in traces:
        emu.breaks[addr] = lambda e, n=name: print(
            f"frame {e.frame:5} {n}({', '.join(f'{e.reg(i):#x}' for i in range(4, 8))}) ra={e.reg(31):#x}")
    emu.run(a.frames)
    emu.close()
    print(f"ran {emu.frame} frames")


if __name__ == "__main__":
    main()
