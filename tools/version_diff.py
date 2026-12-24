#!/usr/bin/env python3
"""Compare the code and embedded data of two builds, ignoring pure address shifts.

    version_diff.py us_v77 pal_v77                      list everything that changed
    version_diff.py us_v77 pal_v77 --function camera_init   instruction diff of one function
    version_diff.py us_v77 pal_v77 --sections           table of section sizes only

Functions and objects are matched by symbol name (symbols/<ver>/symbols.txt) and end at the next
symbol or file split. Before comparing, every jal/j target, %hi/%lo pair and data pointer is turned
into "symbol+offset", and branch offsets are followed through the alignment, so code that only moved
is not reported. Unnamed .rodata is compared by its contents.

Letters in the list: C changed code, I same opcodes but another immediate, R only registers or stack
slots differ (compiler noise), P only the thing pointed at differs, + added, - removed. In an
instruction diff "~" marks a line that differs in registers only and "!" one that differs in what it
points at.
"""
import argparse
import bisect
import re
import signal
import struct
import sys
from collections import Counter, defaultdict
from difflib import SequenceMatcher
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_config import read_splits  # noqa: E402
from versions import VERSIONS  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SYM = re.compile(r"^([A-Za-z_]\w*)\s*=\s*0x([0-9A-Fa-f]+);\s*(?://(.*))?$", re.M)
ALIAS = {"_timeToSamplesNoRound": "__timeToSamplesNoRound"}
IMM_LOAD = {0x09, *range(0x20, 0x27), *range(0x28, 0x2C), 0x2E, 0x31, 0x35, 0x37, 0x39, 0x3D, 0x3F}  # addiu, loads, stores
CALLER_SAVED = {1, *range(2, 16), 24, 25}


def canon(name):
    """D_us_v77_800E55C8 and D_800E55C8 are the same object."""
    return ALIAS.get(name, name.replace("us_v77_", ""))


class Build:
    def __init__(self, key):
        self.key, self.ver = key, VERSIONS[key]
        self.rom = (ROOT / "baseroms" / f"{key}.z64").read_bytes()
        v = self.ver
        self.bss = v.vram(v.assets)
        self.end = self.bss + v.bss_size
        # files[section] = [(vram start, vram end, file name)]
        limits = {"text": v.vram(v.ucode), "ucode_text": v.vram(v.data), "data": v.vram(v.rodata),
                  "bss": self.end}
        rows = [(a if k == "bss" else v.vram(a), {"pad": "text"}.get(k, k), n) for a, k, n in read_splits(v)]
        ucode = min(a for a, k, _ in rows if k == "ucode_data")
        limits.update(rodata=ucode, ucode_data=self.bss)
        self.files = {}
        for sec, end in limits.items():
            part = sorted((a, n) for a, k, n in rows if k == sec)
            self.files[sec] = [(a, b, n) for (a, n), b in zip(part, [a for a, _ in part[1:]] + [end])]
        self.flat = sorted((a, b, n, s) for s, f in self.files.items() for a, b, n in f)
        self.starts = [f[0] for f in self.flat]
        self.addr, self.funcs = {}, set()
        for name, value, note in SYM.findall((ROOT / "symbols" / key / "symbols.txt").read_text()):
            value, name = int(value, 16), canon(name)
            self.addr.setdefault(name, value)
            if "type:func" in note:
                self.funcs.add(name)
        self.at = {}
        for name, value in self.addr.items():
            if value not in self.at or name in self.funcs:
                self.at[value] = name
        self.order = sorted(a for a in self.at if 0x80000400 <= a < self.end)

    def word(self, vram):
        return struct.unpack_from(">I", self.rom, self.ver.rom(vram))[0]

    def where(self, vram):
        """(start, end, file, section) of the file piece holding an address."""
        i = bisect.bisect_right(self.starts, vram) - 1
        return self.flat[i] if i >= 0 and vram < self.end else None

    def resolve(self, vram):
        """symbol name (or None when nothing in the same file precedes it) and offset."""
        w = self.where(vram)
        i = bisect.bisect_right(self.order, vram) - 1
        if w is None or i < 0:
            return None, vram
        start = self.order[i]
        if start < w[0]:
            return f"{w[2]}:{w[3]}", vram - w[0]
        return self.at[start], vram - start

    def show(self, vram):
        n, o = self.resolve(vram)
        return f"{n or 'abs'}+0x{o:X}" if o else f"{n}"

    def functions(self):
        """name -> (start, end, file). A name-less start of a file gets the name of the file."""
        out = {}
        for a, b, name, in self.files["text"]:
            cuts = [x for x in self.order[bisect.bisect_left(self.order, a):bisect.bisect_left(self.order, b)]
                    if self.at[x] in self.funcs]
            if not cuts or cuts[0] != a:
                cuts.insert(0, a)
            for s, e in zip(cuts, cuts[1:] + [b]):
                out[self.at.get(s, f"{name}:start")] = (s, e, name)
        return out


def opcode(w):
    """Opcode with its sub-fields but without registers and immediate."""
    op = w >> 26
    return op, w & 63 if op == 0 or op == 17 and w >> 25 & 1 else w >> 16 & 31 if op == 1 else 0, \
        w >> 21 & 31 if op in (16, 17) else 0


def decode(b, start, end):
    """-> [(masked word, kind, reference)]; kind is None, 'jal', 'hi', 'lo' or 'br'."""
    words = struct.unpack_from(f">{(end - start) // 4}I", b.rom, b.ver.rom(start))
    while len(words) > 1 and words[-1] == 0 and words[-2] >> 26 not in (1, 2, 3, 4, 5, 6, 7) \
            and not (words[-2] >> 26 == 0 and words[-2] & 63 == 8):
        words = words[:-1]  # alignment padding, unless it is the delay slot of the last jump
    out = [[w, None, None] for w in words]
    # hi: register -> (value, index of the lui); None after an unconditional jump.
    # saved: the same state as seen by the branches that go to an instruction.
    hi, saved, kill, pending = {}, {}, None, None
    for i, w in enumerate(words):
        states = saved.pop(i, [])
        if hi is not None:
            states.append(hi)
        hi = {r: v for r, v in states[0].items() if all(r in s for s in states)} if states else {}
        op, rs, rt, rd, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31, w & 0xFFFF
        simm = imm - 0x10000 if imm & 0x8000 else imm
        after, writes, branch = None, None, None
        if op in (2, 3):
            out[i] = [op << 26, "jal", 0x80000000 | (w & 0x3FFFFFF) << 2]
            after = "call" if op == 3 else "jump"
        elif op in (1, 4, 5, 6, 7, 20, 21, 22, 23) or (op == 17 and rs == 8):
            target = i + 1 + simm
            out[i] = [w & 0xFFFF0000, "br", target]
            branch = target
            if op == 4 and rs == rt:
                after = "jump"
        elif op == 0x0F:
            hi[rt] = (imm << 16, i)
        elif op in IMM_LOAD:
            if rs in hi:
                addr = hi[rs][0] + simm & 0xFFFFFFFF
                if 0x80000300 <= addr < b.end + 0x8000:  # from the variables the boot ROM leaves behind
                    out[i] = [w & 0xFFFF0000, "lo", addr]
                    j = hi[rs][1]
                    if out[j][1] is None:
                        out[j] = [out[j][0] & 0xFFFF0000, "hi", addr]
            if op not in (0x28, 0x29, 0x2A, 0x2B, 0x2E, 0x31, 0x35, 0x39, 0x3D, 0x3F):
                writes = rt
        elif op == 0:
            f = w & 63
            if f == 8:
                after = "jump"
            elif f == 9:
                after = "call"
            elif f == 0x21 and (rs in hi or rt in hi) and w:
                hi[rd] = hi[rs] if rs in hi else hi[rt]
            elif w and f not in (0x11, 0x13, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F):
                writes = rd
        elif 8 <= op < 0x0F:
            writes = rt
        elif op in (16, 17) and rs in (0, 1, 2):
            writes = rt
        if writes is not None:
            hi.pop(writes, None)
        if kill == "call":
            for r in CALLER_SAVED:
                hi.pop(r, None)
        if pending is not None and pending > i:  # the delay slot is done: the branch is taken
            saved.setdefault(pending, []).append(dict(hi))
        if kill == "jump":
            hi = None
        kill, pending = after, branch
    return [tuple(x) for x in out]


class Pair:
    def __init__(self, a, b):
        self.a, self.b = a, b
        self.fa, self.fb = a.functions(), b.functions()
        self.memo = {}

    def same_ref(self, x, y):
        """Do address x (build A) and y (build B) name the same thing?"""
        if (x, y) not in self.memo:
            self.memo[x, y] = True  # cycles
            self.memo[x, y] = self._same_ref(x, y)
        return self.memo[x, y]

    def _same_ref(self, x, y):
        wx, wy = self.a.where(x), self.b.where(y)
        if wx is None or wy is None:  # linker symbols such as the end of .bss
            return x == y or x - self.a.end == y - self.b.end
        if wx[3] != wy[3]:
            return False
        (nx, ox), (ny, oy) = self.a.resolve(x), self.b.resolve(y)
        if wx[3] == "rodata":
            return self.same_const(x, y)
        if nx == ny and ox == oy:
            return True
        # one side may simply lack a symbol in the middle of an object: use the other side's name
        for n, o, src, dst, to in ((nx, ox, self.a, self.b, y), (ny, oy, self.b, self.a, x)):
            if n in dst.addr and dst.addr[n] + o == to:
                return True
        return False

    def same_const(self, x, y):
        a, b = self.a, self.b
        ra, rb = a.ver.rom(x), b.ver.rom(y)
        for r in range(0, 0x400, 4):
            wa, wb = a.rom[ra + r:ra + r + 4], b.rom[rb + r:rb + r + 4]
            if wa != wb:
                va, vb = int.from_bytes(wa, "big"), int.from_bytes(wb, "big")
                pa, pb = a.where(va), b.where(vb)
                if pa and pb and pa[3] == pb[3] == "text":  # jump table
                    return a.resolve(va)[0] == b.resolve(vb)[0]
                return bool(r >= 8 and x % 8 == 0 or r >= 4 and a.rom[ra] not in range(0x20, 0x7F))
            if 0 in wa and a.rom[ra] in range(9, 0x7F):
                return True  # string
            if r == 4 and a.rom[ra] >= 0x7F or r == 8 and a.rom[ra] == 0:
                return True
        return True

    def same_split(self, x, y, luis_a, luis_b):
        """Second chance for two words whose immediates differ: a %lo whose lui is on the far side of
        a backward branch, a physical address (gSPDisplayList and friends) or a ROM address."""
        if x[1] or y[1] or x[0] >> 16 != y[0] >> 16 or x[0] >> 26 not in IMM_LOAD:
            return False
        rs, lx, ly = x[0] >> 21 & 31, x[0] & 0xFFFF, y[0] & 0xFFFF
        for h in luis_a[rs]:
            for g in luis_b[rs]:
                u, v = (h << 16) + lx - (lx & 0x8000) * 2, (g << 16) + ly - (ly & 0x8000) * 2
                rom = [(b.ver.ucode, b.ver.data, b.ver.assets, b.ver.assets + 0xD0, b.ver.end) for b in (self.a, self.b)]
                if (u, v) in zip(*rom):
                    return True
                u, v = (0x80000000 | w if 0x400 <= w < 0x200000 else w for w in (u, v))
                if self.a.where(u) and self.b.where(v) and min(u, v) >= 0x80000400 and self.same_ref(u, v):
                    return True
        return False

    def compare(self, name):
        """-> (kind, rows, na, nb) where rows = [(tag, index in A, index in B)]"""
        ia = decode(self.a, *self.fa[name][:2])
        ib = decode(self.b, *self.fb[name][:2])
        sa, sb, luis = self.fa[name][0], self.fb[name][0], []
        for code in (ia, ib):
            luis.append(defaultdict(set))
            for w, k, ref in code:
                if w >> 26 == 0x0F:
                    luis[-1][w >> 16 & 31].add(w & 0xFFFF if k is None else ref + 0x8000 >> 16)
        if [x[0] for x in ia] == [x[0] for x in ib]:
            blocks = [("equal", 0, len(ia), 0, len(ib))]
        else:
            blocks = SequenceMatcher(None, [self.loose(self.a, x) for x in ia],
                                     [self.loose(self.b, x) for x in ib], autojunk=False).get_opcodes()
        starts = {a0: b0 for _, a0, _, b0, _ in blocks}
        rows, amap = [], {}
        for tag, a0, a1, b0, b1 in blocks:
            if tag == "equal" or tag == "replace" and a1 - a0 == b1 - b0 and all(
                    ia[a0 + n][0] == ib[b0 + n][0] and ia[a0 + n][1] == ib[b0 + n][1]
                    or self.same_split(ia[a0 + n], ib[b0 + n], *luis) for n in range(a1 - a0)):
                rows += [("=", a0 + n, b0 + n) for n in range(a1 - a0)]
                amap.update((a0 + n, b0 + n) for n in range(a1 - a0))
            else:
                rows += [("-", i, None) for i in range(a0, a1)] + [("+", None, j) for j in range(b0, b1)]
        for n, (tag, i, j) in enumerate(rows):
            if tag != "=":
                continue
            (w, k, x), (v, k2, y) = ia[i], ib[j]
            if k == "br":
                ok = amap.get(x) == y or starts.get(x) == y or x == len(ia) and y == len(ib)
                if not (0 <= x < len(ia) and 0 <= y < len(ib)):  # hand-written asm: into a neighbour
                    ok = ok or self.same_ref(sa + 4 * x, sb + 4 * y)
            else:
                ok = k == k2 and (k is None or self.same_ref(x, y))
            if not ok:
                rows[n] = ("!", i, j)
            elif w != v and not self.same_split(ia[i], ib[j], *luis):
                rows[n] = ("~", i, j)
        tags = {t for t, *_ in rows}
        kind = " "
        if tags & {"-", "+"}:
            kind = "C"
            if len(ia) == len(ib) and all(opcode(x[0]) == opcode(y[0]) for x, y in zip(ia, ib)):
                kind = "I"
        elif "!" in tags:
            kind = "C" if any(t == "!" and ia[i][1] == "br" for t, i, _ in rows) else "P"
        elif "~" in tags:
            kind = "R"
        return kind, rows, ia, ib

    def loose(self, b, x):
        """What an instruction does, without registers and stack slots: the unit of alignment."""
        w, k, ref = x
        if k in ("hi", "lo", "jal"):
            sec = b.where(ref)
            return opcode(w), k, "rodata" if sec and sec[3] == "rodata" else b.resolve(ref)
        op, rs = w >> 26, w >> 21 & 31
        if op in (0, 1, 2, 3, 17) or k == "br" or rs == 29 or op == 9 and w >> 16 & 31 == 29:
            shift = w >> 6 & 31 if op == 0 and w & 63 < 4 else 0
            return opcode(w), k, shift
        return opcode(w), k, w & 0xFFFF

    # ---- reports ----
    def list_functions(self):
        out = defaultdict(list)
        for name, (s, e, f) in self.fa.items():
            if name not in self.fb:
                out[f].append((s, "-", name, f"0x{s:08X}", (e - s) // 4, 0, 0))
                continue
            kind, rows, ia, ib = self.compare(name)
            if kind != " ":
                n = Counter(r[0] for r in rows)
                s2 = self.fb[name][0]
                out[f].append((s, kind, name, f"0x{s:08X} -> 0x{s2:08X}", len(ia), len(ib),
                               f"-{n['-']} +{n['+']} !{n['!']} ~{n['~']}"))
        for name, (s, e, f) in self.fb.items():
            if name not in self.fa:
                out[f].append((s, "+", name, f"0x{s:08X}", 0, (e - s) // 4, 0))
        total = Counter()
        for f in [x[2] for x in self.a.files["text"]]:
            if f in out:
                print(f"  {f}")
                for _, k, name, at, na, nb, n in sorted(out.pop(f)):
                    total[k] += 1
                    print(f"    {k} {name:<44} {at:<26} {na:>5} -> {nb:<5} insns  {n or ''}")
        print(f"  total: {dict(total)}; {len(self.fa)} functions in {self.a.key}, {len(self.fb)} in {self.b.key}")

    def words(self, b, start, end):
        return struct.unpack_from(f">{(end - start) // 4}I", b.rom, b.ver.rom(start))

    def tokens(self, b, start, end):
        """Words with pointers replaced by names; pointers into functions keep only the name."""
        out = []
        for w in self.words(b, start, end):
            p = b.where(w) if 0x80000400 <= w < b.end and w % 4 == 0 or 0x800D0000 <= w < b.end else None
            if p is None:
                out.append(w)
            elif p[3] == "rodata":
                raw = b.rom[b.ver.rom(w):b.ver.rom(w) + 200].split(b"\0")[0]
                out.append(("rodata", raw))
            else:
                n, o = b.resolve(w)
                out.append((p[3], n, 0 if p[3] == "text" else o))
        return out

    def objects(self, b, sec):
        out = {}
        for a, e, f in b.files[sec]:
            cuts = [x for x in b.order[bisect.bisect_left(b.order, a):bisect.bisect_left(b.order, e)]]
            if not cuts or cuts[0] != a:
                cuts.insert(0, a)
            for s, t in zip(cuts, cuts[1:] + [e]):
                out[b.at.get(s, f"{f}:start")] = (s, t, f)
        return out

    def list_data(self):
        oa, ob = self.objects(self.a, "data"), self.objects(self.b, "data")
        print("\n.data objects (byte sizes)")
        n = 0
        for name in list(oa) + [x for x in ob if x not in oa]:
            if name not in ob or name not in oa:
                b, (s, e, f) = (self.a, oa[name]) if name in oa else (self.b, ob[name])
                print(f"    {'-' if name in oa else '+'} {f}: {name} 0x{s:08X} (0x{e - s:X})")
                n += 1
                continue
            (s, e, f), (s2, e2, _) = oa[name], ob[name]
            if s % 4 or s2 % 4 or e % 4 or e2 % 4:
                ra = self.a.rom[self.a.ver.rom(s):self.a.ver.rom(e)]
                rb = self.b.rom[self.b.ver.rom(s2):self.b.ver.rom(e2)]
                ta, tb = list(ra.rstrip(b"\0")), list(rb.rstrip(b"\0"))
                fmt = "{:02X}".format
            else:
                ta, tb = self.tokens(self.a, s, e), self.tokens(self.b, s2, e2)
                while ta and ta[-1] == 0:
                    ta.pop()
                while tb and tb[-1] == 0:
                    tb.pop()
                fmt = token_text
            if ta != tb:
                n += 1
                print(f"    C {f}: {name} 0x{s:08X} -> 0x{s2:08X} (0x{e - s:X} -> 0x{e2 - s2:X})")
                show_change(ta, tb, fmt)
        print(f"  total: {n}")

    def list_rodata(self):
        """The whole section is one stream: files that merely sit in another order do not matter."""
        print("\n.rodata, by content (file of the first item)")
        names, streams = [], []
        for b in (self.a, self.b):
            name, stream = [], []
            for a, e, f in b.files["rodata"]:
                part = split_rodata(b, a, e)
                stream += part
                name += [f] * len(part)
            names.append(name + ["end"])
            streams.append(stream)
        for tag, a0, a1, b0, b1 in SequenceMatcher(None, *streams, autojunk=False).get_opcodes():
            for sign, part, n in (("-", streams[0][a0:a1], names[0][a0]), ("+", streams[1][b0:b1], names[1][b0])):
                if tag != "equal" and part:
                    more = f" ... {len(part)} items" if len(part) > 40 else ""
                    print(f"    {sign} {n}: " + " ".join(map(token_text, part[:40])) + more)

    def list_ucode(self):
        print("\nRSP microcode")
        for sec in ("ucode_text", "ucode_data"):
            fb = {n: (a, e) for a, e, n in self.b.files[sec]}
            for a, e, f in self.a.files[sec]:
                x, (c, d) = self.a.rom[self.a.ver.rom(a):self.a.ver.rom(e)], fb[f]
                y = self.b.rom[self.b.ver.rom(c):self.b.ver.rom(d)]
                same = "identical" if x == y else (
                    f"{sum(p != q for p, q in zip(x, y))} bytes differ in the common length")
                print(f"    {sec:<11}{f:<18}0x{e - a:X} -> 0x{d - c:X}  {same}")


def token_text(t):
    if isinstance(t, tuple):
        return repr(t[1].decode("latin-1")) if t[0] == "rodata" else f"&{t[1]}" + (f"+0x{t[2]:X}" if t[2] else "")
    if isinstance(t, bytes):
        return repr(t.decode("ascii"))
    raw = t.to_bytes(4, "big").rstrip(b"\0")
    if len(raw) > 1 and all(0x20 <= c < 0x7F for c in raw):
        return f"0x{t:X}{raw.decode()!r}"
    f = struct.unpack(">f", t.to_bytes(4, "big"))[0]
    return f"0x{t:X}" + (f"({f:.6g})" if 1e-4 < abs(f) < 1e7 else "")


def show_change(ta, tb, fmt, limit=16):
    for tag, a0, a1, b0, b1 in SequenceMatcher(None, ta, tb, autojunk=False).get_opcodes():
        if tag == "equal":
            continue
        for sign, part, at in (("-", ta[a0:a1], a0), ("+", tb[b0:b1], b0)):
            if part:
                more = f" ... {len(part)} items" if len(part) > limit else ""
                print(f"        {sign} [{at}] " + " ".join(fmt(x) for x in part[:limit]) + more)


def split_rodata(b, start, end):
    """Cut a .rodata file into strings (bytes), text pointers and plain words."""
    raw = b.rom[b.ver.rom(start):b.ver.rom(end)]
    out, i = [], 0
    while i < len(raw):
        z = raw.find(b"\0", i)
        s = raw[i:z] if z > 0 else b""
        if len(s) >= 2 and all(c in (9, 10, 13) or 0x20 <= c < 0x7F for c in s):
            out.append(s)
            i = z + 4 & ~3
            continue
        w = int.from_bytes(raw[i:i + 4], "big")
        p = b.where(w) if 0x80000400 <= w < b.end else None
        if p:
            out.append((p[3], b.resolve(w)[0], 0))
        elif w:
            out.append(w)
        i += 4
    return out


def print_function(p, name):
    name = canon(name)
    import rabbitizer
    if name not in p.fa or name not in p.fb:
        sys.exit(f"{name}: in {p.a.key}: {name in p.fa}, in {p.b.key}: {name in p.fb}")
    kind, rows, ia, ib = p.compare(name)

    def text(b, code, start, i):
        vram = start + 4 * i
        _, k, ref = code[i]
        t = rabbitizer.Instruction(b.word(vram), vram).disassemble()
        if k == "br":
            t = re.sub(r"\. \+ 4.*$", f".L{start + 4 * ref:08X}", t)
        elif k:
            r = b.show(ref) if ref < b.end else hex(ref)
            t = re.sub(r"\S+?(\(\$\w+\))?$", lambda m: r if k == "jal" else f"%{k}({r})" + (m[1] or ""), t, count=1)
            w = b.where(ref)
            if k == "lo" and w and w[3] == "rodata":
                raw = b.rom[b.ver.rom(ref):b.ver.rom(ref) + 60].split(b"\0")[0]
                t += "  # " + (repr(raw.decode("ascii")) if len(raw) > 2 and all(9 <= c < 0x7F for c in raw)
                               else token_text(b.word(ref)))
        return f"{vram:08X}  {t}"

    sa, sb = p.fa[name][0], p.fb[name][0]
    print(f"{name}: {p.a.key} 0x{sa:08X} ({len(ia)} insns) -> {p.b.key} 0x{sb:08X} ({len(ib)} insns), kind '{kind}'")
    near = set()
    for i, r in enumerate(rows):
        if r[0] not in "=~":
            near.update(range(i - 4, i + 5))
    gap = False
    for n, (tag, i, j) in enumerate(rows):
        if n not in near:
            gap = True
            continue
        if gap:
            print("   ...")
            gap = False
        if tag in "-!":
            print(f"-  {text(p.a, ia, sa, i)}")
        if tag in "+!":
            print(f"+  {text(p.b, ib, sb, j)}")
        if tag in "=~":
            print(f"{tag.replace('=', ' ')}  {text(p.a, ia, sa, i)}")


def print_sections(builds):
    rows = [("text (CPU)", "text"), ("RSP text", "ucode_text"), (".data", "data"), (".rodata", "rodata"),
            ("RSP data", "ucode_data"), (".bss", "bss")]
    print("section     " + "".join(f"{b.key:>12}" for b in builds))
    for title, sec in rows:
        print(f"{title:<12}" + "".join(f"{b.files[sec][-1][1] - b.files[sec][0][0]:>#12x}" for b in builds))
    print(f"{'assets':<12}" + "".join(f"{b.ver.end - b.ver.assets:>#12x}" for b in builds))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("a", choices=VERSIONS)
    ap.add_argument("b", choices=VERSIONS)
    ap.add_argument("--function", metavar="NAME", action="append", help="print an instruction diff")
    ap.add_argument("--sections", action="store_true", help="section sizes only")
    o = ap.parse_args()
    p = Pair(Build(o.a), Build(o.b))
    if o.function:
        for f in o.function:
            print_function(p, f)
        return
    print_sections([p.a, p.b])
    if not o.sections:
        print(f"\nfunctions, {o.a} -> {o.b}")
        p.list_functions()
        p.list_data()
        p.list_rodata()
        p.list_ucode()


if __name__ == "__main__":
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)  # so that "| head" ends quietly
    main()
