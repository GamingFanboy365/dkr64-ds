"""Compare port/common/asm_replacements with the machine code in the ROM, which runs in Unicorn.

    python -m unittest tests/port/test_asm_replacements.py       needs unicorn, gcc -m32 and baseroms/pal_v80.z64
    python tests/port/test_asm_replacements.py --bench           errors of the DKR_FAST_MATH versions, ARM cycles

The C code is tested as an x86 program and, if the DS compiler is installed, as ARM code in Unicorn; each with and
without DKR_FAST_MATH. Every test builds the same structures in both address spaces, big-endian for the N64.
"""
import itertools
import math
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from fractions import Fraction
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "tools"))
try:
    import unicorn
    from unicorn import arm_const, mips_const
except ImportError:
    unicorn = None

VERSION = "pal_v80"
ROM = ROOT / "baseroms" / f"{VERSION}.z64"
ARM_BIN = Path("/opt/wonderful/toolchain/gcc-arm-none-eabi/bin")
SOURCES = sorted((ROOT / "port/common/asm_replacements").glob("*.c")) + [ROOT / "game/src/gzip.c",
                                                                        HERE / "test_asm_replacements_driver.c"]
INCLUDES = "game/include game/include/PR game/include/PRinternal game/include/libc game/src game port/include".split()
DEFINES = ("NON_MATCHING=1 AVOID_UB=1 DKR_PORT _FINALROM NDEBUG TARGET_N64 F3DDKR_GBI VERSION_pal_v80 CIC_ID=6103 "
           "BUILD_VERSION=VERSION_G _MIPS_SZLONG=32 _LANGUAGE_C").split()
FLAGS = (["-std=gnu99", "-w", "-funsigned-char", "-fno-strict-aliasing", "-fwrapv", "-ffreestanding"] +
         [f"-I{ROOT / i}" for i in INCLUDES] + [f"-D{d}" for d in DEFINES])

# Addresses in the pal_v80 ROM, from asm/pal_v80/*.s
N64 = dict(
    interrupts_disable=0x8006F750, interrupts_enable=0x8006F77C, set_gIntDisFlag=0x8006F7A4,
    get_gIntDisFlag=0x8006F7B0, mtx_to_mtxs=0x8006F7BC, mtxf_to_mtxs=0x8006F820, mtxf_transform_point=0x8006F88C,
    mtxf_transform_dir=0x8006F92C, mtxf_mul=0x8006F9A8, mtxf_to_mtx=0x8006FAB0, set_rng_seed=0x8006FB4C,
    save_rng_seed=0x8006FB58, load_rng_seed=0x8006FB6C, get_rng_seed=0x8006FB80, rand_range=0x8006FB8C,
    vec3s_reflect=0x8006FBF8, mtx_to_mtxs_2=0x8006FC80, mtxs_transform_point=0x8006FCB8,
    mtxs_transform_dir=0x8006FDA0, mtxf_from_transform=0x8006FE70, mtxf_scale_y=0x80070044,
    mtxf_translate_y=0x80070070, mtxf_from_inverse_transform=0x800700B4, func_80070058=0x80070298,
    mtxf_billboard=0x80070370, vec3s_rotate_rpy=0x80070424, vec3f_rotate=0x80070560, vec3f_rotate_ypr=0x80070618,
    vec3f_rotate_py=0x800706D0, tri2d_xz_contains_point=0x80070730, mtxf_from_translation=0x80070838,
    mtxf_from_scale=0x80070878, atan2s=0x800708AC, arctan2_f=0x80070990, fix32_sqrt=0x800709C0,
    bad_int_sqrt=0x800709EC, sins_f=0x80070A04, coss_f=0x80070A38, coss_s16=0x80070A6C, sins_s16=0x80070A70,
    coss_2=0x80070ACC, sins_2=0x80070AD0, calc_dyn_lighting_for_level_segment=0x80070B10,
    area_triangle_2d=0x80070C6C, dmacopy_doubleword=0x80070D44,
    generate_collision_candidates=0x80031170, compute_grid_overlap_mask=0x8003151C, resolve_collisions=0x80031640,
    obj_animate=0x80061F70, obj_shade_fast=0x80024630, calc_dynamic_lighting_for_object_2=0x80024784,
    gzip_inflate=0x800C6808, get_projection_matrix_f32=0x80069FE4,
    gSineTable=0x800DDA3C, gArcTanTable=0x800DE23E, gCurrentLevelModel=0x800DCF18, gCollisionNormalX=0x8011B6F4,
    gCollisionNormalY=0x8011B6F8, gCollisionNormalZ=0x8011B6FC, gHitWall=0x8011B700, gCollisionMode=0x8011B704,
    gCollisionCandidates=0x8011D980, gCollisionSurfaces=0x8011D984, gNumCollisionCandidates=0x8011D988,
    gHuftTable=0x800E3D80, D_8011D644=0x8011DC54,
)
ARENA, ARENA_SIZE = 0x400000, 0x400000
VERTEX = "3h4B"


def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


def bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def from_bits(x):
    return struct.unpack("<f", struct.pack("<I", x & 0xFFFFFFFF))[0]


def s32(x):
    return (x & 0xFFFFFFFF ^ 0x80000000) - 0x80000000


# ---------------------------------------------------------------- machines

class Machine:
    """Memory layouts use the struct module's letters, and P for an offset in the arena (None is NULL)."""
    exact = True

    def resolve(self, where):
        """An address: a name of the program, or an offset in the arena."""
        return self.symbols[where] if isinstance(where, str) else self.arena + where

    def pack(self, fmt, values):
        if "P" in fmt:
            letters = "".join(c * int(n or 1) for n, c in re.findall(r"(\d*)([a-zA-Z])", fmt))
            values = [(0 if v is None else self.resolve(v)) if c == "P" else v for c, v in zip(letters, values)]
            fmt = letters.replace("P", "I")
        return struct.pack(self.endian + fmt, *values)

    def put(self, where, fmt, *values):
        self.write(self.resolve(where), self.pack(fmt, values))

    def get(self, where, fmt):
        return struct.unpack(self.endian + fmt, self.read(self.resolve(where), struct.calcsize("<" + fmt)))

    def run(self, name, *args, ret="i"):
        """Floats go as floats, integers as they are, ("P", offset) is a pointer."""
        words = [bits(a) if isinstance(a, float) else self.resolve(a[1]) if isinstance(a, tuple) else a & 0xFFFFFFFF
                 for a in args]
        value = self.call(self.symbols[name], words + [0] * (8 - len(words)), ret == "f")
        return from_bits(value) if ret == "f" else s32(value)


class Emulated(Machine):
    RETURN = 0x300000

    def write(self, address, data):
        self.uc.mem_write(self.physical(address), bytes(data))

    def read(self, address, size):
        return bytes(self.uc.mem_read(self.physical(address), size))


class Mips(Emulated):
    name, endian, symbols, arena = "n64", ">", N64, 0x80000000 + ARENA

    def __init__(self):
        rom = ROM.read_bytes()
        self.uc = uc = unicorn.Uc(unicorn.UC_ARCH_MIPS, unicorn.UC_MODE_MIPS64 | unicorn.UC_MODE_BIG_ENDIAN)
        uc.mem_map(0, 0x800000)
        uc.mem_write(0x400, rom[0x1000:0x101000])
        uc.reg_write(mips_const.UC_MIPS_REG_CP0_STATUS, 0x34000000)      # FPU with 32 registers
        self.registers = [getattr(mips_const, "UC_MIPS_REG_" + r) for r in ("A0", "A1", "A2", "A3")]

    @staticmethod
    def physical(address):
        return address & 0x1FFFFFFF

    def call(self, address, words, is_float):
        uc, stack = self.uc, 0x803FF000
        high = 0xFFFFFFFF00000000
        self.write(stack, struct.pack(">8I", *words))
        for register, w in zip(self.registers, words):
            uc.reg_write(register, w | high if w & 0x80000000 else w)
        uc.reg_write(mips_const.UC_MIPS_REG_F12, words[0])
        uc.reg_write(mips_const.UC_MIPS_REG_F14, words[1])
        uc.reg_write(mips_const.UC_MIPS_REG_SP, stack | high)
        uc.reg_write(mips_const.UC_MIPS_REG_RA, 0x80000000 | high | self.RETURN)
        uc.emu_start(address | high, 0x80000000 | high | self.RETURN)
        return uc.reg_read(mips_const.UC_MIPS_REG_F0 if is_float else mips_const.UC_MIPS_REG_V0) & 0xFFFFFFFF


def read_symbols(nm, path):
    lines = subprocess.run([nm, path], check=True, capture_output=True, text=True).stdout.split("\n")
    return {name: int(address, 16) for address, _, name in (line.split() for line in lines if line[:1] != " " and line)}


class Native(Machine):
    endian, arena = "<", 0x20000000

    def __init__(self, folder, fast):
        self.exact, self.name = not fast, "x86 fast" if fast else "x86"
        program = Path(folder) / f"x86_{fast}"
        subprocess.run(["gcc", "-m32", "-msse2", "-mfpmath=sse", "-malign-double", "-no-pie", "-O2", *FLAGS,
                        *(["-DDKR_FAST_MATH"] if fast else []), "-o", program, *SOURCES], check=True, cwd=ROOT)
        self.symbols = read_symbols("nm", program)
        self.process = subprocess.Popen([program], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def write(self, address, data):
        self.process.stdin.write(struct.pack("<3I", ord("W"), address, len(data)) + data)

    def reply(self, size):
        self.process.stdin.flush()
        data = self.process.stdout.read(size)
        if len(data) != size:
            raise RuntimeError(f"{self.name}: crashed ({self.process.wait()})")
        return data

    def read(self, address, size):
        self.process.stdin.write(struct.pack("<3I", ord("R"), address, size))
        return self.reply(size)

    def call(self, address, words, is_float):
        self.process.stdin.write(struct.pack("<11I", ord("C"), address, is_float, *words))
        return struct.unpack("<I", self.reply(4))[0]

    def close(self):
        self.process.stdin.close()
        self.process.wait()
        self.process.stdout.close()


class Arm(Emulated):
    """The fast build also uses the DS divider and square root unit, which are modelled here."""
    endian, arena = "<", 0x02000000 + ARENA

    def __init__(self, folder, fast):
        self.exact, self.name = not fast, "arm fast" if fast else "arm"
        program = Path(folder) / f"arm_{fast}"
        subprocess.run([ARM_BIN / "arm-none-eabi-gcc", "-mcpu=arm946e-s+nofp", "-marm", "-O2", "-fno-short-enums",
                        "-nostdlib", "-static", "-Wl,-Ttext=0x02000000,-e,_start", *FLAGS, "-DDRIVER_ARM",
                        *(["-DDKR_FAST_MATH", "-D__NDS__", "-DARM9"] if fast else []), "-o", program, *SOURCES, "-lgcc"], check=True, cwd=ROOT)
        self.program, self.symbols = program, read_symbols(ARM_BIN / "arm-none-eabi-nm", program)
        elf = program.read_bytes()
        self.uc = uc = unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_ARM | unicorn.UC_MODE_ARM926)
        uc.mem_map(0x02000000, 0x800000)
        uc.mem_map(0x04000000, 0x1000)
        uc.hook_add(unicorn.UC_HOOK_MEM_READ, self.math_units, begin=0x04000280, end=0x040002BF)
        table, size, count = *struct.unpack_from("<I", elf, 28), *struct.unpack_from("<2H", elf, 42)
        for i in range(count):
            kind, offset, address, _, length = struct.unpack_from("<5I", elf, table + i * size)
            if kind == 1:
                uc.mem_write(address, elf[offset:offset + length])

    @staticmethod
    def math_units(uc, access, address, size, value, _):
        """Computes a result when it is read."""
        if 0x040002A0 <= address < 0x040002B0:
            mode, n, d = *struct.unpack("<I", uc.mem_read(0x04000280, 4)), *struct.unpack("<2q", uc.mem_read(0x04000290, 16))
            assert mode == 2 and n >= 0 and d > 0
            uc.mem_write(0x040002A0, struct.pack("<2q", n // d, n % d))
        elif address == 0x040002B4:
            mode, _, n = struct.unpack("<IIQ", uc.mem_read(0x040002B0, 16))
            assert mode == 1
            uc.mem_write(0x040002B4, struct.pack("<I", math.isqrt(n)))

    @staticmethod
    def physical(address):
        return address

    def call(self, address, words, is_float):
        uc, stack = self.uc, self.arena - 0x1000
        uc.mem_write(stack, struct.pack("<4I", *words[4:]))
        for i, w in enumerate(words[:4]):
            uc.reg_write(arm_const.UC_ARM_REG_R0 + i, w)
        uc.reg_write(arm_const.UC_ARM_REG_SP, stack)
        uc.reg_write(arm_const.UC_ARM_REG_LR, 0x02000000 + self.RETURN)
        uc.emu_start(address, 0x02000000 + self.RETURN)
        return uc.reg_read(arm_const.UC_ARM_REG_R0)


# ---------------------------------------------------------------- game data

@lru_cache(None)
def models():
    import models as module
    return module


@lru_cache(None)
def assets():
    import assets as module
    return module.Assets(VERSION)


class Level:
    """A level model with the collision data that generate_track adds, for both machines."""

    def __init__(self, number, base):
        data = assets().entries("level_models")[number]
        u = lambda fmt, offset: struct.unpack_from(">" + fmt, data, offset)
        textures, segments, boxes = u("3I", 0)
        num_textures, self.count = u("2h", 0x18)
        self.base, self.writes, self.points, self.boxes = base, [], [], []
        put = lambda offset, fmt, *values: self.writes.append((base + offset, fmt, values))
        put(0, "3P", base + textures, base + segments, base + boxes)
        put(0x18, "2h", num_textures, self.count)
        for i in range(num_textures):
            put(textures + i * 8, "I3Bb", *u("I3Bb", textures + i * 8))
        end = (len(data) + 15) & ~15
        for i in range(self.count):
            o = segments + i * 0x44
            box = u("6h", boxes + i * 12)
            self.boxes.append(box)
            put(boxes + i * 12, "6h", *box)
            vertices, triangles, _, batches, _, facets = u("6I", o)
            counts = u("3h", o + 0x1C)
            vertex = [u("3h", vertices + n * 10) for n in range(counts[0])]
            triangle = [u("4B", triangles + n * 16) for n in range(counts[1])]
            batch = [u("Bb2h2BI", batches + n * 12) for n in range(counts[2] + 1)]
            facet = [list(u("4H", facets + n * 8)) for n in range(counts[1])]
            planes, masks = self.collision(box, vertex, triangle, batch, facet)
            for n, b in enumerate(batch):
                put(batches + n * 12, "Bb2h2BI", *b)
            for n, f in enumerate(facet):
                put(facets + n * 8, "4H", *f)
            put(end, f"{len(masks)}H", *masks)
            grid, end = end, (end + len(masks) * 2 + 15) & ~15
            put(end, f"{len(planes) * 4}f", *(x for p in planes for x in p))
            put(o, "6P", base + vertices, base + triangles, 0, base + batches, base + grid, base + facets)
            put(o + 0x18, "P3h", base + end, *counts)
            end = (end + len(planes) * 16 + 15) & ~15
            self.points += [vertex[t[1 + n % 3] + b[2]] for b, c in zip(batch, batch[1:])
                            for n, t in enumerate(triangle[b[3]:c[3]])]
        assert base + end < 0x300000, hex(end)

    @staticmethod
    def collision(box, vertex, triangle, batch, facet):
        """track_init_collision and func_8002C954"""
        planes, masks = [], [0] * len(triangle)

        def plane(a, b, c):
            u, v = [q - p for p, q in zip(a, b)], [q - p for p, q in zip(a, c)]
            n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
            size = math.sqrt(sum(x * x for x in n)) or 1
            n = [x / size for x in n]
            planes.append((*n, -sum(p * q for p, q in zip(a, n))))

        def cells(low, high, minimum, maximum):
            size = ((high - low) >> 3) + 1
            return sum(1 << k for k in range(8) if low + size * (k + 1) >= minimum and maximum >= low + size * k)

        ranges = [(b, n, [vertex[v + b[2]] for v in triangle[n][1:]]) for b, following in zip(batch, batch[1:])
                  for n in range(b[3], following[3]) if not triangle[n][0] & 0x80]
        for _, n, corners in ranges:
            plane(*corners)
            xs, zs = [c[0] for c in corners], [c[2] for c in corners]
            masks[n] = cells(box[0], box[3], min(xs), max(xs)) | cells(box[2], box[5], min(zs), max(zs)) << 8
        base_count = len(planes)
        for b, n, corners in ranges:
            if b[6] & 0x200:
                continue
            for i in range(3):
                other = facet[n][1 + i]
                if other >= base_count:
                    continue
                a = corners[i]
                up = [a[k] + 10 * (planes[facet[n][0]][k] + planes[other][k]) for k in range(3)]
                if other != facet[n][0]:
                    facet[other][1:] = [len(planes) | 0x8000 if x == facet[n][0] else x for x in facet[other][1:]]
                facet[n][1 + i] = len(planes)
                plane(a, corners[(i + 1) % 3], up)
        return planes, masks


class SimpleLevel:
    def __init__(self):
        self.base, self.writes, self.points = 0, [], [(0, 0, 0)]


class Model:
    """An object model with one animation, and an object that shows it."""
    OBJECT, HEADER, INSTANCES, INSTANCE, SHADE, ANIMATIONS, VERTICES = 0, 0x80, 0x100, 0x120, 0x160, 0x1A0, 0x200

    def __init__(self, base, vertices, batches, normals, slots, animations, rng):
        """batches: (vertex count, group, flags); slots: vertex -> animated position or -1"""
        self.base, self.writes, self.vertices = base, [], len(vertices)
        put = lambda offset, fmt, *values: self.writes.append((base + offset, fmt, values))
        p = self.VERTICES
        buffers = [p, p + len(vertices) * 10 + 6 & ~7]
        p = positions = buffers[1] + len(vertices) * 10 + 6 & ~7
        self.buffers, self.count = buffers, max(slots, default=-1) + 1
        for b in buffers:
            for i in range(len(vertices)):
                put(b + i * 10, VERTEX, *[rng.randrange(128) for _ in range(7)])
        self.positions = positions
        put(positions, f"{self.count * 3}h", *[0] * (self.count * 3))
        model = p = positions + max(self.count, 1) * 6 + 15 & ~15
        source = p = p + 0x80
        for v in vertices:
            put(p, VERTEX, *v)
            p += 10
        p = batch_offset = p + 3 & ~3
        first = 0
        for count, group, flags in batches + [(0, 0, 0)]:
            put(p, "Bb2h2BI", 0, 0, first, 0, group, 0, flags)
            first += count
            p += 12
        normal_offset = p
        for n in normals:
            put(p, "3h", *n)
            p += 6
        slot_offset = p
        put(p, f"{len(slots)}h", *slots)
        p = p + len(slots) * 2 + 3 & ~3
        for i, animation in enumerate(animations):
            length, = struct.unpack_from(">I", animation)
            # Without the length word. It starts at a multiple of 4 like in the game
            put(p, "6h", *struct.unpack_from(">6h", animation, 4))
            put(p + 12, f"{self.count * 3}h", *struct.unpack_from(f">{self.count * 3}h", animation, 16))
            stride, start = 12 + self.count * 3, 12 + self.count * 6
            for n in range(length - 1):
                q = start + n * stride
                put(p + q, "6h", *struct.unpack_from(">6h", animation, 4 + q))
                put(p + q + 12, f"{self.count * 3}b", *struct.unpack_from(f">{self.count * 3}b", animation, 16 + q))
            put(self.ANIMATIONS + i * 8, "Pi", base + p, length)
            p = p + start + stride * (length - 1) + 3 & ~3
        self.lengths = [struct.unpack_from(">I", a)[0] for a in animations]
        self.end = p
        assert len(animations) <= 12
        put(model, "2P", None, base + source)
        put(model + 0x24, "3h", len(vertices), 0, len(batches))
        put(model + 0x38, "P", base + batch_offset)
        put(model + 0x40, "2P2hP", base + normal_offset, base + self.ANIMATIONS if animations else None,
            len(animations), self.count, base + slot_offset)
        put(self.HEADER + 0x55, "b", 1)
        put(self.INSTANCES, "3P", base + self.INSTANCE, base + self.INSTANCE + 0x20, None)
        put(self.INSTANCE + 0x20, "P", base + self.HEADER)      # the second model has no animations
        put(self.HEADER + 0x44, "P", None)
        put(self.INSTANCE, "4P3h", base + model, base + buffers[0], base + buffers[1], base + positions, -1, -1, -1)
        put(self.INSTANCE + 0x1E, "2b", 1, 0)
        put(self.OBJECT + 0x38, "4b", 0, 0, 0, 0)
        put(self.OBJECT + 0x40, "2P", base + self.HEADER, base + buffers[0])
        put(self.OBJECT + 0x54, "P", base + self.SHADE)
        put(self.OBJECT + 0x68, "P", base + self.INSTANCES)
        self.model = base + model


def rom_model(number, base, rng):
    m = models()
    model = m.ObjectModel(assets().entries("object_models")[number])
    first, last = struct.unpack_from(">2h", assets()["animation_ids"], number * 2)
    animations = assets().entries("animations")[first:last][:12]
    batches = [(b.vertex_end - b.vertex, b.group, b.flags) for b in model.mesh.batches]
    # The directions do not matter here, only that there is one per lit vertex
    count = sum(c for c, group, flags in batches if group != 0xFF or flags & 0x8000)
    normals = [unit(rng, 8192) for _ in range(count)]
    return Model(base, model.mesh.vertices, batches, normals, model.animated if animations else [],
                 animations, rng)


def unit(rng, length):
    v = [rng.gauss(0, 1) for _ in range(3)]
    size = math.sqrt(sum(x * x for x in v))
    return [round(x / size * length) for x in v]


# ---------------------------------------------------------------- tests

ANGLES = [0, 1, 15, 16, 0x3FFF, 0x4000, 0x4001, 0x7FFF, -0x8000, -0x7FFF, -0x4000, -0x4001, -1]


def angle(rng):
    return rng.choice(ANGLES) if rng.random() < 0.2 else rng.randrange(-0x8000, 0x8000)


def number(rng, size=1000.0):
    """A float as the game uses them: not only of one magnitude, sometimes simple."""
    if rng.random() < 0.15:
        return rng.choice((0.0, 1.0, -1.0, 0.5, 2.0))
    return f32(rng.uniform(-size, size) * 2.0 ** -rng.choice((0, 0, 0, 1, 4, 10)))


def matrix(rng, kind=None, scale=None):
    """16 floats: model matrix, projection, or anything"""
    kind = kind or rng.choice(("affine", "affine", "projection", "any"))
    if kind == "any":
        return [number(rng, 100.0) for _ in range(16)]
    if kind == "projection":
        n, f = 10.0, 15000.0
        return [f32(x) for x in (1.2, 0, 0, 0, 0, 1.6, 0, 0, 0, 0, -(f + n) / (f - n), -1, 0, 0, -2 * f * n / (f - n), 0)]
    rows, scale = [unit(rng, 1 << 20) for _ in range(3)], scale or rng.choice((1.0, 0.1, 3.7))
    return [f32(x) for row in rows for x in (*(v / (1 << 20) * scale for v in row), 0.0)] + \
        [number(rng, 20000.0) for _ in range(3)] + [1.0]


@unittest.skipUnless(unicorn, "needs the unicorn package")
@unittest.skipUnless(ROM.exists(), "needs baseroms/pal_v80.z64")
@unittest.skipUnless(shutil.which("gcc"), "needs gcc")
class AsmReplacements(unittest.TestCase):
    arm = (ARM_BIN / "arm-none-eabi-gcc").exists()
    errors = {}

    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as folder:
            probe = Path(folder) / "probe.c"
            probe.write_text("#include <unistd.h>\nint main(void) { return 0; }")
            if subprocess.run(["gcc", "-m32", probe, "-o", probe.with_suffix("")], capture_output=True).returncode:
                raise unittest.SkipTest("gcc cannot build 32-bit programs")
            cls.n64 = Mips()
            cls.native = [Native(folder, False), Native(folder, True)]
            cls.ports = cls.native + ([Arm(folder, False), Arm(folder, True)] if cls.arm else [])
        cls.all = [cls.n64, *cls.ports]

    @classmethod
    def tearDownClass(cls):
        for m in cls.native:
            m.close()

    def setUp(self):
        self.rng = random.Random(self.id())

    def put(self, where, fmt, *values):
        for m in self.all:
            m.put(where, fmt, *values)

    def install(self, thing):
        for where, fmt, values in thing.writes:
            self.put(where, fmt, *values)

    def same(self, name, *args, ret="i", out=(), tolerance=None, mask=None, note=""):
        """Call a function everywhere and compare its result and the memory in `out` with the N64's.
        With a tolerance (absolute), the DKR_FAST_MATH builds may be off by that much."""
        expected = [self.n64.run(name, *args, ret=ret)] if ret else []
        if not ret:
            self.n64.run(name, *args)
        expected += [self.n64.get(where, fmt) for where, fmt in out]
        for m in self.ports:
            got = [m.run(name, *args, ret=ret)] if ret else []
            if not ret:
                m.run(name, *args)
            got += [m.get(where, fmt) for where, fmt in out]
            if mask and ret:
                got[0], expected[0] = got[0] & mask, expected[0] & mask
            if tolerance is not None and not m.exact:
                pairs = [(a, b) for x, y in zip(expected, got) for a, b in
                         (zip(x, y) if isinstance(x, tuple) else [(x, y)])]
                error = max(abs(a - b) for a, b in pairs)
                key = name, note
                self.errors[key] = max(self.errors.get(key, 0), error / tolerance)
                self.assertLessEqual(error, tolerance, (m.name, name, args, expected, got))
            elif repr(expected) != repr(got):       # tells -0.0 from 0.0
                self.fail((m.name, name, args, expected, got))
        return expected

    # ---- fastmath.h

    def test_float_operations(self):
        """Against Python: rounding the result in double precision once more gives the right float."""
        rng = self.rng

        def value():
            x = rng.choice((0, 0x7FFFFF, 0x400000, 1, rng.getrandbits(23), rng.getrandbits(23), rng.getrandbits(23)))
            return from_bits(rng.getrandbits(1) << 31 | rng.randrange(90, 165) << 23 | x)

        for _ in range(4000):
            a, b = value(), value()
            i = s32(rng.getrandbits(rng.randrange(1, 33)))
            e = rng.randrange(-40, 40)
            hi, lo = s32(rng.getrandbits(rng.randrange(1, 32))), rng.choice((0, 1, 0x80000000, rng.getrandbits(32)))
            wide = hi << 32 | lo
            cases = [("op_mul", (a, b), f32(a * b)), ("op_div", (a, b), f32(a / b)),
                     ("port_sqrtf", (abs(a),), f32(math.sqrt(abs(a)))),
                     ("op_mul_q16", (i, b), self.nearest(Fraction(i, 65536) * Fraction(b))),
                     ("op_from_fix", (i, e), f32(i * 2.0 ** e)),
                     ("op_from_s64", (hi, lo, e), self.nearest(Fraction(wide) * Fraction(2) ** e))]
            for name, args, expected in cases:
                for m in self.ports:
                    self.assertEqual(expected, m.run(name, *args, ret="f"), (m.name, name, args))
        for m in self.ports:
            self.assertEqual(0.0, m.run("port_sqrtf", 0.0, ret="f"))
            self.assertEqual(0.0, m.run("op_div", 0.0, 3.0, ret="f"))
            self.assertEqual(0.0, m.run("op_mul", 0.0, 3.0, ret="f"))

    @staticmethod
    def nearest(x):
        """The float nearest to a fraction, ties to even."""
        if x == 0:
            return 0.0
        e = abs(x.numerator).bit_length() - x.denominator.bit_length() - 24
        while abs(x) >= Fraction(2) ** (e + 24):
            e += 1
        return round(x / Fraction(2) ** e) * 2.0 ** e

    # ---- math_util.s

    def test_tables(self):
        for name in ("gSineTable", "gArcTanTable"):
            for m in self.ports:
                self.assertEqual(self.n64.get(name, "1025H"), m.get(name, "1025H"))

    def test_sines(self):
        for a in range(-0x8000, 0x8000, 7):
            expected = [self.n64.run(n, a) for n in ("sins_s16", "coss_s16", "sins_2", "coss_2")]
            for m in self.native:
                self.assertEqual(expected, [m.run(n, a) for n in ("sins_s16", "coss_s16", "sins_2", "coss_2")], a)
        for a in ANGLES + [self.rng.randrange(-0x8000, 0x8000) for _ in range(2000)]:
            for n in ("sins_s16", "coss_s16", "sins_2", "coss_2"):
                self.same(n, a)
            self.same("sins_f", a, ret="f")
            self.same("coss_f", a, ret="f")

    def test_random(self):
        rng = self.rng
        for _ in range(3000):
            self.same("set_rng_seed", rng.choice((0, 1, -1, 0x7FFFFFFF, -0x80000000, rng.getrandbits(32))), ret=None)
            low = rng.choice((0, 0, rng.randrange(-1000, 1000), rng.randrange(-1 << 30, 1 << 30)))
            self.same("rand_range", low, low + rng.choice((0, 1, 99, rng.randrange(1 << 30))))
            self.same("get_rng_seed")
        self.same("save_rng_seed", ret=None)
        self.same("rand_range", 0, 5)
        self.same("load_rng_seed", ret=None)
        self.same("get_rng_seed")

    def test_interrupt_flag(self):
        for value in (1, 0):
            self.same("set_gIntDisFlag", value, ret=None)
            self.same("get_gIntDisFlag")
        self.same("set_gIntDisFlag", 1, ret=None)
        self.n64.uc.reg_write(mips_const.UC_MIPS_REG_CP0_STATUS, 0x34000001)
        self.same("interrupts_disable")
        self.same("interrupts_enable", 1, ret=None)
        self.same("set_gIntDisFlag", 0, ret=None)

    def test_fixed_matrices(self):
        rng = self.rng
        edges = [0, 1, -1, 0x7FFFFFFF, -0x80000000, 0x10000, 0xFFFF]
        for _ in range(500):
            self.put(0, "16i", *[rng.choice(edges) if rng.random() < 0.2 else s32(rng.getrandbits(32)) for _ in range(16)])
            for n in ("mtx_to_mtxs", "mtx_to_mtxs_2"):
                self.same(n, ("P", 0), ("P", 0x100), ret=None, out=[(0x100, "16i")])
            # small enough that nothing overflows: the N64 would stop
            m = [rng.randrange(-0x3000, 0x3000) for _ in range(12)] + [rng.randrange(-1 << 29, 1 << 29) for _ in range(4)]
            self.put(0, "16i", *m)
            for n in ("mtxs_transform_point", "mtxs_transform_dir"):
                self.put(0x100, "4h", *[rng.randrange(-0x3000, 0x3000) for _ in range(4)])
                self.same(n, ("P", 0), ("P", 0x100), ret=None, out=[(0x100, "4h")])

    def test_matrix_conversion(self):
        rng = self.rng
        for i in range(1500):
            values = [number(rng, 30000.0) for _ in range(16)]
            if i % 3 == 0:      # halfway cases for the rounding
                values = [f32((rng.randrange(-1 << 20, 1 << 20) + rng.choice((0.5, 0.25, 0.75))) / 65536) for _ in values]
            if i % 3 == 1:
                values = [f32(rng.uniform(-2, 2) * 2.0 ** -rng.randrange(14, 40)) for _ in values]
            self.put(0, "16f", *values)
            self.same("mtxf_to_mtx", ("P", 0), ("P", 0x100), ret=None, out=[(0x100, "16i")])
            self.same("mtxf_to_mtxs", ("P", 0), ("P", 0x100), ret=None, out=[(0x100, "16i")])

    def test_matrix_products(self):
        rng = self.rng
        for _ in range(1500):
            a, b = matrix(rng), matrix(rng)
            self.put(0, "32f", *a, *b)
            size = max(abs(x) for x in a) * max(abs(x) for x in b)
            for out in (0x100, 0):      # the game also multiplies in place
                self.put(0, "16f", *a)
                self.same("mtxf_mul", ("P", 0), ("P", 0x40), ("P", out), ret=None, out=[(out, "16f")],
                          tolerance=size * 2 ** -22, note="of the largest possible term")
            self.put(0, "16f", *a)
            v = [number(rng, 20000.0) for _ in range(3)]
            limit = max(max(map(abs, a[:12])) * max(map(abs, v)), max(map(abs, a))) * 2 ** -22
            self.same("mtxf_transform_point", ("P", 0), *v, *[("P", 0x104 + 4 * i) for i in range(3)], ret=None,
                      out=[(0x104, "3f")], tolerance=limit, note="of the largest term")
            for out in (0x110, 0x100):
                self.put(0x100, "3f", *v)
                self.same("mtxf_transform_dir", ("P", 0), ("P", 0x100), ("P", out), ret=None, out=[(out, "3f")],
                          tolerance=limit, note="of the largest term")

    def test_matrices_from_angles(self):
        rng = self.rng
        for _ in range(2000):
            scale, position = f32(rng.choice((1.0, 0.1, rng.uniform(0, 20)))), [number(rng, 20000.0) for _ in range(3)]
            self.put(0x100, "3hh4f", *[angle(rng) for _ in range(3)], 0, scale, *position)
            self.same("mtxf_from_transform", ("P", 0), ("P", 0x100), ret=None, out=[(0, "16f")],
                      tolerance=scale * 2 ** -22, note="of the scale")
            self.same("mtxf_from_inverse_transform", ("P", 0), ("P", 0x100), ret=None, out=[(0, "12f")],
                      tolerance=2 ** -22, note="rotation")
            self.same("mtxf_from_inverse_transform", ("P", 0), ("P", 0x100), ret=None, out=[(0x30, "4f")],
                      tolerance=max(map(abs, position)) * 2 ** -21 + 1e-30, note="position, of the largest coordinate")
            values = matrix(rng)
            self.put(0, "16f", *values)
            self.same("func_80070058", ("P", 0), ("P", 0x100), ret=None, out=[(0, "16f")])
            self.same("mtxf_translate_y", ("P", 0), number(rng), ret=None, out=[(0, "16f")])
            self.same("mtxf_billboard", ("P", 0), angle(rng), scale, number(rng, 5.0), ret=None, out=[(0, "16f")])
            self.same("mtxf_from_translation", ("P", 0), *position, ret=None, out=[(0, "16f")])
            self.same("mtxf_from_scale", ("P", 0), *position, ret=None, out=[(0, "16f")])

    def test_scale_y(self):
        """The original takes mtx[1][1] from the matrix in a3, by mistake."""
        for _ in range(500):
            values, scale = matrix(self.rng), number(self.rng, 5.0)
            self.put(0, "16f", *values)
            self.same("mtxf_scale_y", ("P", 0), scale, 0, ("P", 0), ret=None, out=[(0, "16f")])

    def test_zero_vector(self):
        """An object that stands still must stay exactly there."""
        self.put(0, "16f", *[1e6] * 12, 0.0, 0.0, 0.0, 1.0)
        self.put(0x100, "3f", 0.0, 0.0, 0.0)
        self.same("mtxf_transform_dir", ("P", 0), ("P", 0x100), ("P", 0x100), ret=None, out=[(0x100, "3f")], tolerance=1e-99)
        self.same("mtxf_transform_point", ("P", 0), 0.0, 0.0, 0.0, *[("P", 0x104 + 4 * i) for i in range(3)], ret=None,
                  out=[(0x104, "3f")], tolerance=1e-99)

    def test_float_rotations(self):
        rng = self.rng
        for _ in range(3000):
            self.put(0x100, "3h", *[angle(rng) for _ in range(3)])
            for name in ("vec3f_rotate", "vec3f_rotate_ypr", "vec3f_rotate_py"):
                v = [number(rng, rng.choice((1.0, 100.0, 20000.0))) for _ in range(3)]
                self.put(0, "3f", *v)
                self.same(name, ("P", 0x100), ("P", 0), ret=None, out=[(0, "3f")], note="of the largest coordinate",
                          tolerance=None if name.endswith("py") else max(map(abs, v)) * 2 ** -21 + 1e-30)

    def test_short_vectors(self):
        rng = self.rng
        for _ in range(3000):
            self.put(0, "3h", *[rng.randrange(-0x3FFF, 0x3FFF) for _ in range(3)])
            self.put(0x100, "3h", *[angle(rng) for _ in range(3)])
            self.same("vec3s_rotate_rpy", ("P", 0x100), ("P", 0), ret=None, out=[(0, "3h")])
            # The original subtracts x from the reflected z; AVOID_UB corrects that in the assembly source too
            v, n = [rng.randrange(-3000, 3000) for _ in range(3)], unit(rng, 8192)
            self.put(0, "6h", *v, 0, 0, 0)
            self.put(0x100, "3h", *n)
            self.n64.run("vec3s_reflect", ("P", 0), ("P", 0x100))
            expected = list(self.n64.get(0, "6h"))
            expected[5] = (expected[5] + v[0] - v[2] & 0xFFFF ^ 0x8000) - 0x8000
            for m in self.ports:
                m.run("vec3s_reflect", ("P", 0), ("P", 0x100))
                self.assertEqual(expected, list(m.get(0, "6h")), m.name)

    def test_triangle(self):
        rng = self.rng
        inside = 0
        for i in range(6000):
            size = 5 if i % 3 == 0 else 10000        # small: often exactly on an edge
            for p in range(3):
                self.put(0x10 * p, "3h", *[rng.randrange(-size, size + 1) for _ in range(3)])
            x, z = (rng.randrange(-size, size + 1) // 2 for _ in range(2))
            inside += self.same("tri2d_xz_contains_point", x, z, ("P", 0), ("P", 0x10), ("P", 0x20))[0]
        self.assertGreater(inside, 500)

    def test_arctangent(self):
        rng = self.rng
        edges = [0, 1, -1, 2, 1023, 1024, 0x3FFFFF, 0x400000, 0x7FFFFFFF, -0x7FFFFFFF]
        pairs = list(itertools.product(edges, edges))
        for size in (100, 1 << 16, 1 << 31):
            pairs += [(rng.randrange(1 - size, size), rng.randrange(1 - size, size)) for _ in range(2000)]
        pairs += [(x, x + rng.randrange(-2, 3)) for x in (rng.randrange(1 << 20) for _ in range(300))]
        for x, y in pairs:
            self.same("atan2s", x, y)
        for i in range(4000):
            size = rng.choice((1.0, 0.01, 10000.0))
            x, y = number(rng, size), number(rng, size)
            if i % 4 == 0:      # halfway between two integers after the multiplication
                x, y = (f32((rng.randrange(-5000, 5000) + 0.5) / 255) for _ in range(2))
            self.same("arctan2_f", x, y, mask=0xFFFF)

    def test_roots(self):
        rng = self.rng
        for x in [0, 1, 2, 3, 4, 0xFFFF, 0x10000, 0x7FFFFFFF] + [rng.getrandbits(rng.randrange(1, 32)) for _ in range(4000)]:
            self.same("fix32_sqrt", x)
            if x >= 0x800000:
                self.same("bad_int_sqrt", x % 0x7F000000 + 0x800000)

    def test_area(self):
        for _ in range(4000):
            size = self.rng.choice((1.0, 100.0, 20000.0))
            self.same("area_triangle_2d", *[number(self.rng, size) for _ in range(6)], ret="f")
        self.same("area_triangle_2d", 0.0, 0.0, 1.0, 1.0, 2.0, 2.0, ret="f")
        self.same("area_triangle_2d", 3.0, 3.0, 3.0, 3.0, 3.0, 3.0, ret="f")

    def test_copy(self):
        for size in (16, 32, 256):
            self.put(0, f"{size}B", *self.rng.randbytes(size))
            self.same("dmacopy_doubleword", ("P", 0), ("P", 0x200), ("P", 0x200 + size), ret=None,
                      out=[(0x200, f"{size}B")])

    def test_level_lighting(self):
        rng = self.rng
        for _ in range(300):
            counts = [rng.randrange(1, 12) for _ in range(rng.randrange(1, 8))]
            total = sum(counts)
            self.put(0, "4P", 0x1000, None, None, 0x100)
            self.put(0x20, "h", len(counts))
            self.put(0x2C, "P", 0x2000)
            first = 0
            for i, count in enumerate(counts + [0]):
                self.put(0x100 + i * 12, "Bb2h2BI", 0, 0, first, 0, rng.choice((0xFF, 0, 1)), 0, 0)
                first += count
            for i in range(total):
                self.put(0x1000 + i * 10, VERTEX, *([7] * 7))
                self.put(0x2000 + i * 10, VERTEX, *unit(rng, 8192), *rng.randbytes(4))
            self.put(0x80, "3i", *unit(rng, 0x10000))
            self.same("calc_dyn_lighting_for_level_segment", ("P", 0), ("P", 0x80),
                      out=[(0x1000, VERTEX * total)])

    # ---- obj_shade_fast.s

    def lit_models(self):
        rng = self.rng
        yield rom_model(2, 0, rng)
        yield rom_model(19, 0, rng)
        for _ in range(40):
            batches = [(rng.randrange(1, 9), rng.choice((0xFF, 0, 5)), rng.choice((0, 0x8000)))
                       for _ in range(rng.randrange(1, 6))]
            count = sum(b[0] for b in batches)
            vertices = [[rng.randrange(-500, 500) for _ in range(3)] + [9] * 4 for _ in range(count)]
            yield Model(0, vertices, batches, [unit(rng, rng.choice((8192, 8191, 100))) for _ in range(count)], [], [],
                        rng)

    def test_lighting(self):
        rng = self.rng
        original = self.n64.run("get_projection_matrix_f32") & 0x1FFFFFFF
        for model in self.lit_models():
            self.install(model)
            out = [(model.buffers[0], VERTEX * model.vertices)]
            for i in range(12):
                direction = unit(rng, 0x2000)
                self.put(model.SHADE, "f", f32(rng.choice((1.0, 0.5, rng.uniform(0, 2)))))
                self.put(model.SHADE + 0x1C, "3h", *direction)
                self.put(model.SHADE + 0x28, "2f", f32(rng.uniform(0, 1)), f32(rng.uniform(0, 1.5)))
                self.put(0, "3h", *[angle(rng) for _ in range(3)])
                intensity = f32(rng.choice((1.0, 0.0, rng.uniform(0, 2))))
                self.same("obj_shade_fast", ("P", model.model), ("P", 0), intensity, ret=None, out=out)
                view = matrix(rng, "affine", 1.0)
                if i % 2:
                    view = [x if n % 5 else 0.0 for n, x in enumerate(view)]
                self.n64.write(original, struct.pack(">16f", *view))
                for m in self.ports:
                    m.put("gTestProjection", "16f", *view)
                # The light direction gets truncated, so the fast versions may change a colour by one step (and by more
                # where a vertex is on the line between light and shadow, but not in this data)
                self.same("calc_dynamic_lighting_for_object_2", ("P", 0), ("P", model.model), i & 1, intensity,
                          ret=None, out=out, tolerance=2)
        self.put(0x54, "P", None)
        self.same("obj_shade_fast", ("P", model.model), ("P", 0), 1.0, ret=None, out=out)
        self.same("calc_dynamic_lighting_for_object_2", ("P", 0), ("P", model.model), 1, 1.0, ret=None, out=out)

    # ---- obj_animate.s

    def animate(self, model, steps):
        rng = self.rng
        self.install(model)
        buffer = ARENA_SIZE - 0x4000
        self.put("D_8011D644", "P", buffer)
        outputs = [(model.INSTANCE + 0x10, "7h3b"), (model.positions, f"{model.count * 3}h"),
                   *((b, VERTEX * model.vertices) for b in model.buffers)]
        done, frame = 0, 0
        for _ in range(steps):
            animation = rng.randrange(len(model.lengths)) if rng.random() < 0.1 else rng.randrange(-1, len(model.lengths) + 1) \
                if rng.random() < 0.05 else 0
            last = model.lengths[min(max(animation, 0), len(model.lengths) - 1)] * 16
            kind = rng.random()
            frame = rng.randrange(last + 40) if kind < 0.2 else -5 if kind < 0.22 else \
                max(frame + rng.randrange(-20, 30), 0) if kind < 0.9 else frame
            self.put(0x18, "h", frame)
            self.put(0x3A, "2b", rng.choice((0, 0, 0, -1, 1, 2)), animation)
            done += self.same("obj_animate", ("P", 0), out=outputs)[0]
        self.assertGreater(done, steps // 4)

    def test_animation(self):
        rng = self.rng
        table = struct.unpack_from(f">{len(assets().entries('object_models')) + 1}h", assets()["animation_ids"])
        animated = [n for n, (a, b) in enumerate(zip(table, table[1:])) if b > a]
        for number in animated[:3] + rng.sample(animated, 5):
            model = rom_model(number, 0, rng)
            if model.end < 0x100000:
                self.animate(model, 60)
        for _ in range(25):      # odd sizes, large differences
            count, length = rng.randrange(1, 9), rng.randrange(2, 9)
            animations = []
            for _ in range(2):
                words = lambda n: b"".join(struct.pack(">h", rng.randrange(-0x4000, 0x4000)) for _ in range(n))
                animations.append(struct.pack(">I", length) + words(6 + count * 3) + b"".join(
                    words(6) + rng.randbytes(count * 3) for _ in range(length - 1)))
            slots = [rng.randrange(-1, count) for _ in range(12)] + [count - 1]
            vertices = [[rng.randrange(-500, 500) for _ in range(3)] + [9] * 4 for _ in slots]
            self.animate(Model(0, vertices, [(13, 0, 0)], [(0, 0, 0)], slots, animations, rng), 30)

    # ---- collision.s

    LISTS = 0x300000

    def test_grid(self):
        rng = self.rng
        for _ in range(3000):
            box = sorted(rng.randrange(-9000, 9000) for _ in range(2)), sorted(rng.randrange(-9000, 9000) for _ in range(2))
            self.put(0, "6h", box[0][0], 0, box[1][0], box[0][1], 0, box[1][1])
            xs, zs = (sorted(rng.randrange(-9500, 9500) for _ in range(2)) for _ in range(2))
            self.same("compute_grid_overlap_mask", ("P", 0), xs[0], zs[0], xs[1], zs[1])
        self.same("compute_grid_overlap_mask", 0, 1, 2, 3, 4)

    def use_level(self, level):
        self.install(level)
        self.put("gCurrentLevelModel", "P", level.base)
        self.put("gCollisionCandidates", "P", self.LISTS)
        self.put("gCollisionSurfaces", "P", self.LISTS + 0x2000)

    def candidates(self, *args):
        """generate_collision_candidates everywhere; returns the entries as (is segment, arena offset)."""
        results = []
        for m in self.all:
            m.write(m.resolve(self.LISTS), bytes(0x2000 + 520))
            self.assertEqual(m.run("generate_collision_candidates", *args), 0)
            count, = m.get("gNumCollisionCandidates", "i")
            entries = m.get(self.LISTS, f"{count}I")
            if m is self.n64:
                entries = [(e < 0x80000000, (e | 0x80000000) - m.arena) for e in entries]
            else:
                entries = [(bool(e & 1), (e & ~1) - m.arena) for e in entries]
            surfaces = m.get(self.LISTS + 0x2000, f"{count}b")
            results.append((entries, [None if e[0] else s for e, s in zip(entries, surfaces)]))
        for m, r in zip(self.ports, results[1:]):
            self.assertEqual(results[0], r, (m.name, args))
        return results[0][0]

    def moves(self, level, points):
        """Origins and targets of points that move by a few units near the ground or a wall."""
        rng = self.rng
        x, y, z = rng.choice(level.points)
        x, y, z = x + rng.uniform(-60, 60), y + rng.uniform(-5, 40), z + rng.uniform(-60, 60)
        speed = [rng.uniform(-1, 1) * rng.choice((5, 30, 200)) for _ in range(3)]
        speed[1] -= rng.choice((0, 20))
        origins, targets = [], []
        for _ in range(points):
            p = [f32(c + rng.uniform(-15, 15)) for c in (x, y, z)]
            origins += p
            targets += [f32(c + d + rng.uniform(-3, 3)) for c, d in zip(p, speed)]
        return origins, targets

    def collide(self, level, count, vehicles=(-1, 0, 1, 2)):
        rng, hits, walls = self.rng, 0, 0
        everything = [("gHitWall", "i"), ("gCollisionNormalX", "f"), ("gCollisionNormalY", "f"),
                      ("gCollisionNormalZ", "f"), (0x3F0000, "24f"), (0x3F0100, "8b"), (0x3F0180, "i")]
        for _ in range(count):
            points = rng.choice((1, 1, 4, 8))
            origins, targets = self.moves(level, points)
            self.put(0x3E0000, f"{points * 3}f", *origins)
            self.put(0x3F0000, f"{points * 3}f", *targets)
            self.put(0x3F0080, f"{points}f", *[f32(rng.choice((9.0, 14.0, 0.0, rng.uniform(1, 60)))) for _ in range(points)])
            self.put(0x3F0100, f"{points}b", *([-1] * points))
            self.put(0x3F0180, "i", 0)
            self.put("gCollisionMode", "i", rng.choice((0, 0, 0, 1, 2)))
            entries = self.candidates(points, ("P", 0x3E0000), ("P", 0x3F0000), rng.choice(vehicles))
            if len(entries) <= 500:
                result = self.same("resolve_collisions", ("P", 0x3E0000), ("P", 0x3F0000), ("P", 0x3F0080),
                                   ("P", 0x3F0100), points, ("P", 0x3F0180), out=everything)
                hits += result[0] != 0
                walls += result[1][0]
        return hits, walls

    def test_collision(self):
        for number in (0, 9, 20, 27):
            level = Level(number, 0)
            self.use_level(level)
            hits, walls = self.collide(level, 500)
            self.assertGreater(hits, 50)
            self.assertGreater(walls, 10)

    def test_collision_soup(self):
        """Planes at random around the origin: many hits, corners without a way out, all kinds of batches."""
        rng, total_hits = self.rng, 0
        for _ in range(60):
            soup, segments = SimpleLevel(), rng.choice((1, 2, 12))
            put = lambda offset, fmt, *values: soup.writes.append((offset, fmt, values))
            put(0, "3P", 0x100, 0x200, 0x600)
            put(0x18, "2h", 8, segments)
            for i, surface in enumerate((0, 4, 11, 17, 18, 5, -1, 1)):
                put(0x100 + i * 8, "I3Bb", 0, 0, 0, 0, surface)
            total = 0
            for i in range(segments):
                put(0x600 + i * 12, "6h", -200, -200, -200, 200, 200, 200)
                o, at = 0x200 + i * 0x44, 0x1000 + i * 0x4000
                sizes = [rng.choice((0, 1, rng.randrange(1, 100 // segments + 2))) for _ in range(rng.randrange(1, 6))]
                facets = sum(sizes)
                if total + facets + segments * 7 > 499:     # see test_full_list
                    sizes, facets = [0], 0
                total += facets
                first = 0
                for n, size in enumerate(sizes + [0]):
                    put(at + n * 12, "Bb2h2BI", rng.choice((0xFF, *range(8))), 0, 0, first, 0, 0,
                        rng.choice((0, 0, 0, 0x100, 0x200)))
                    first += size
                put(at + 0x100, f"{facets + 1}H", *[rng.choice((0xFFFF, 0xFFFF, 0xFF, 0x1818)) for _ in range(facets + 1)])
                for n in range(facets + 1):
                    put(at + 0x800 + n * 8, "4H", rng.randrange(64),
                        *[rng.randrange(64) | rng.choice((0, 0x8000)) for _ in range(3)])
                for n in range(64):
                    normal = [x / 8192 for x in unit(rng, 8192)]
                    if rng.random() < 0.3:
                        normal = [0.0, 1.0, 0.0]
                    put(at + 0x2000 + n * 16, "4f", *normal, rng.uniform(-10, 60) * rng.choice((1, 1, -20, 20)))
                put(o, "6P", None, None, 0, at, at + 0x100, at + 0x800)
                put(o + 0x18, "P3h", at + 0x2000, 0, facets, len(sizes))
            self.use_level(soup)
            total_hits += self.collide(soup, 25)[0]
        self.assertGreater(total_hits, 200)

    def test_full_list(self):
        """The list ends after 500 entries. The original misses the end if entry 500 is a segment."""
        level = SimpleLevel()
        put = lambda offset, fmt, *values: level.writes.append((offset, fmt, values))
        put(0, "3P", None, 0x200, 0x180)
        put(0x18, "2h", 0, 2)
        for i, facets in enumerate((400, 400)):
            put(0x180 + i * 12, "6h", -200, -200, -200, 200, 200, 200)
            at = 0x1000 + i * 0x4000
            put(at, "Bb2h2BI", 0xFF, 0, 0, 0, 0, 0, 0)
            put(at + 12, "Bb2h2BI", 0xFF, 0, 0, facets, 0, 0, 0)
            put(at + 0x100, f"{facets}H", *[0xFFFF] * facets)
            for n in range(facets):
                put(at + 0x800 + n * 8, "4H", 0, 0, 0, 0)
            put(at + 0x2000, "4f", 0.0, 1.0, 0.0, 0.0)
            put(0x200 + i * 0x44, "6P", None, None, 0, at, at + 0x100, at + 0x800)
            put(0x200 + i * 0x44 + 0x18, "P3h", at + 0x2000, 0, facets, 1)
        self.use_level(level)
        self.put(0x3E0000, "3f", 0.0, 0.0, 0.0)
        self.assertEqual(len(self.candidates(1, ("P", 0x3E0000), ("P", 0x3E0000), 0)), 500)
        self.put(0x1000 + 12 + 4, "h", 499)     # reads grid cells and facets past the end; any will do
        for m in self.ports:
            m.run("generate_collision_candidates", 1, ("P", 0x3E0000), ("P", 0x3E0000), 0)
            self.assertLessEqual(m.get("gNumCollisionCandidates", "i")[0], 500)

    def test_collision_far_away(self):
        """Beyond the range of the fixed point filter of DKR_FAST_MATH."""
        level = Level(0, 0)
        level.points = [(x * 40, y * 40, z * 40) for x, y, z in level.points]
        self.use_level(level)
        self.collide(level, 30)

    def test_no_candidates(self):
        self.put("gNumCollisionCandidates", "i", 0)
        self.put("gHitWall", "i", 1)
        self.same("resolve_collisions", 0, 0, 0, 0, 1, 0, out=[("gHitWall", "i")])

    # ---- gzip_asm.s

    def inflate(self, packed):
        """In place, with the compressed data at the end like the asset loader does."""
        size, = struct.unpack_from("<I", packed)
        for offset, gap in ((0x10000, 0x80), (0x10001, 0x83)):
            start = offset + size + gap - len(packed)
            if start < offset:
                continue
            for m in self.all if gap == 0x80 and size < 100000 else self.ports:
                m.write(m.resolve(offset), packed.rjust(size + gap, b"\xAA"))
                m.run("gzip_inflate", ("P", start), ("P", offset))
                expected = zlib.decompressobj(-15).decompress(packed[5:])
                self.assertEqual(m.read(m.resolve(offset), size), expected, m.name)

    def test_inflate(self):
        rng = self.rng
        for m in self.all:
            m.put("gHuftTable", "P", 0x8000)
        for bank in ("level_models", "object_models", "animations", "object_maps"):
            packed = self.packed(bank)
            for p in rng.sample(packed, min(len(packed), 25)):
                self.inflate(p)
        text = b"".join(rng.choice((b"kart ", b"hovercraft ", b"plane ", b"\0\0\0\0\0")) for _ in range(5000))
        for data in (rng.randbytes(50000), text, b"\0" * 70000, b"a", b""):
            for level, strategy in ((0, 0), (1, 0), (9, 0), (9, zlib.Z_FIXED), (9, zlib.Z_HUFFMAN_ONLY), (6, zlib.Z_RLE)):
                z = zlib.compressobj(level, zlib.DEFLATED, -15, 9, strategy)
                body = z.compress(data[:len(data) // 2]) + z.flush(zlib.Z_FULL_FLUSH) + z.compress(data[len(data) // 2:])
                body += z.flush()
                packed = struct.pack("<IB", len(data), 9) + body
                for m in self.ports:        # not in place; the original never ends on an empty stored block
                    m.write(m.resolve(0x100001), packed)
                    m.run("gzip_inflate", ("P", 0x100001), ("P", 0x200000))
                    self.assertEqual(m.read(m.resolve(0x200000), len(data)), data, m.name)

    @staticmethod
    def packed(bank):
        a = assets()
        data, offsets = a[bank], a.offsets(bank)
        return [data[x:y] for x, y in zip(offsets, offsets[1:]) if y > x + 5]


# ---------------------------------------------------------------- speed on the ARM9

def cycles(word, following):
    """Issue cycles of an ARM946E-S instruction with everything in the caches, plus the wait for a loaded register.
    Taken branches are added by the caller."""
    if word & 0x0F000000 in (0x0A000000, 0x0B000000) or word >> 28 == 15:
        return 1
    if word & 0x0F0000F0 == 0x00000090:         # 32-bit or long multiplication
        return 3 if word & 0x00800000 else 2
    load = 0
    if word & 0x0C000000 == 0x04000000:
        load = word & 0x100000 and (2 if word & 0x400000 else 1)
    elif word & 0x0E000090 == 0x90 and word & 0x60:
        load = word & 0x100000 and 2
    elif word & 0x0E000000 == 0x08000000:
        return max(2, bin(word & 0xFFFF).count("1"))
    elif word & 0x0E000010 == 0x10 and word & 0x80 == 0 and word & 0x01900000 != 0x01000000:
        return 2                                # shift by a register
    register = word >> 12 & 15
    uses = register in (following >> 16 & 15, following & 15, following >> 8 & 15)
    return 1 + (load if load and uses else 0)


class Profile:
    def __init__(self, machine):
        self.machine, self.costs = machine, {}
        start = 0x02000000
        self.code = struct.unpack("<65536I", machine.uc.mem_read(start, 0x40000))
        machine.uc.hook_add(unicorn.UC_HOOK_CODE, self.step)
        self.instructions = self.total = self.last = 0

    def step(self, uc, address, size, _):
        i = address - 0x02000000 >> 2
        if address not in self.costs:
            self.costs[address] = cycles(self.code[i], self.code[i + 1])
        self.instructions += 1
        self.total += self.costs[address] + (2 if address != self.last + 4 else 0)
        self.last = address

    def __call__(self, *args, **kw):
        self.instructions = self.total = 0
        self.machine.run(*args, **kw)
        return self.instructions, self.total


def bench():
    rng = random.Random(1)
    with tempfile.TemporaryDirectory() as folder:
        machines = [Arm(folder, False), Arm(folder, True)]
    profiles = [Profile(m) for m in machines]
    totals = {}

    def put(where, fmt, *values):
        for m in machines:
            m.put(where, fmt, *values)

    def measure(name, *args, units=1, label=None, **kw):
        t = totals.setdefault(label or name, [0, 0, 0, 0, 0])
        for i, p in enumerate(profiles):
            n, c = p(name, *args, **kw)
            t[i * 2] += n
            t[i * 2 + 1] += c
        t[4] += units

    for _ in range(50):
        put(0, "32f", *matrix(rng, "affine"), *matrix(rng, "affine"))
        measure("mtxf_mul", ("P", 0), ("P", 0x40), ("P", 0x80), label="mtxf_mul, affine")
        measure("mtxf_transform_point", ("P", 0), *[f32(rng.uniform(-900, 900)) for _ in range(3)],
                *[("P", 0x104 + 4 * i) for i in range(3)])
        measure("mtxf_to_mtx", ("P", 0), ("P", 0x80))
        put(0x40, "16f", *[f32(rng.uniform(-9, 9)) for _ in range(16)])
        measure("mtxf_mul", ("P", 0), ("P", 0x40), ("P", 0x80), label="mtxf_mul, projection")
        put(0x100, "3hh4f", *[angle(rng) for _ in range(3)], 0, f32(rng.uniform(0, 2)),
            *[f32(rng.uniform(-9000, 9000)) for _ in range(3)])
        put(0x120, "3f", *[f32(rng.uniform(-9, 9)) for _ in range(3)])
        measure("mtxf_transform_dir", ("P", 0), ("P", 0x120), ("P", 0x120))
        measure("mtxf_from_transform", ("P", 0), ("P", 0x100))
        measure("mtxf_from_inverse_transform", ("P", 0), ("P", 0x100))
        measure("vec3f_rotate", ("P", 0x100), ("P", 0x120))
        measure("sins_f", angle(rng))
        measure("arctan2_f", f32(rng.uniform(-9, 9)), f32(rng.uniform(-9, 9)))
        measure("area_triangle_2d", *[f32(rng.uniform(-90, 90)) for _ in range(6)])
        measure("port_sqrtf", f32(rng.uniform(0, 90)))

    model = rom_model(19, 0, rng)
    for where, fmt, values in model.writes:
        put(where, fmt, *values)
    put("D_8011D644", "P", ARENA_SIZE - 0x4000)
    for i in range(40):
        put(0x18, "h", 20 + i * 5)
        measure("obj_animate", ("P", 0), units=model.vertices, label="obj_animate, per vertex")
    put(model.SHADE, "f", 1.0)
    put(model.SHADE + 0x1C, "3h", 4000, 5000, 4000)
    measure("obj_shade_fast", ("P", model.model), ("P", 0), 1.0, units=model.vertices, label="obj_shade_fast, per vertex")

    level = Level(9, 0)
    for where, fmt, values in level.writes:
        put(where, fmt, *values)
    put("gCurrentLevelModel", "P", 0)
    put("gCollisionCandidates", "P", AsmReplacements.LISTS)
    put("gCollisionSurfaces", "P", AsmReplacements.LISTS + 0x2000)
    test = AsmReplacements("test_collision")
    test.rng = rng
    for _ in range(60):
        origins, targets = test.moves(level, 4)
        put(0x3E0000, "12f", *origins)
        put(0x3F0000, "12f", *targets)
        put(0x3F0080, "4f", *[10.0] * 4)
        measure("generate_collision_candidates", 4, ("P", 0x3E0000), ("P", 0x3F0000), 0)
        count, = machines[0].get("gNumCollisionCandidates", "i")
        measure("resolve_collisions", ("P", 0x3E0000), ("P", 0x3F0000), ("P", 0x3F0080), ("P", 0x3F0100), 4,
                ("P", 0x3F0180), units=count * 4, label="resolve_collisions, per point and candidate")
        measure("resolve_collisions", ("P", 0x3E0000), ("P", 0x3F0000), ("P", 0x3F0080), ("P", 0x3F0100), 4,
                ("P", 0x3F0180), label=f"resolve_collisions, 4 points")

    for m in machines:
        m.put("gHuftTable", "P", 0x8000)
    packed = AsmReplacements.packed("level_models")[0]
    size, = struct.unpack_from("<I", packed)
    for m in machines:
        m.write(m.resolve(0x10000), packed)
    measure("gzip_inflate", ("P", 0x10000), ("P", 0x100000), units=size, label="gzip_inflate, per byte")

    print(f"{'':46}{'exact':>20}{'DKR_FAST_MATH':>20}\n{'':46}{'instr.  cycles':>20}{'instr.  cycles':>20}")
    for name, (*values, units) in totals.items():
        print(f"{name:46}" + "".join(f"{v / units:10.1f}" for v in values) + f"{values[1] / values[3]:8.1f}x")


def show_errors():
    result = unittest.TextTestRunner(verbosity=0).run(unittest.defaultTestLoader.loadTestsFromTestCase(AsmReplacements))
    print("Largest errors of DKR_FAST_MATH, as part of the tolerance in the test:")
    for (name, note), error in AsmReplacements.errors.items():
        print(f"{name:40} {error:.3f}  {note}")
    return result


if __name__ == "__main__":
    if "--bench" in sys.argv:
        show_errors()
        bench()
    else:
        unittest.main()
