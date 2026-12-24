#!/usr/bin/env python3
"""Disassemble the RSP microcode and the boot code (IPL3) of your own ROM. See docs/microcode.md.

usage: rsp.py <version ...|all> [--out DIR]

Writes asm/<version>/rsp/<name>.s and asm/<version>/boot/ipl3.s. GNU as does not know the vector instructions,
so every line is a .word with its ROM offset, its address and the instruction as a comment. The files assemble
to the bytes of the ROM; that is checked before anything is written.
"""
import argparse
import re
import struct
import sys
from pathlib import Path

import rabbitizer

from gen_config import read_splits
from versions import VERSIONS

ROOT = Path(__file__).resolve().parent.parent
RSP, CPU = rabbitizer.InstrCategory.RSP, rabbitizer.InstrCategory.CPU
IPL3 = 0x40, 0x1000

# F3DDKR: display list command -> name, for the commands whose handler does something
F3D_DMA = {1: "mtx", 3: "movemem", 4: "vtx", 5: "trin", 6: "dl", 7: "dmadl"}
F3D_IMM = {0xB1: "rdphalf_cont", 0xB2: "rdphalf_2", 0xB3: "rdphalf_1", 0xB4: "perspnorm", 0xB6: "cleargeometrymode",
           0xB7: "setgeometrymode", 0xB8: "enddl", 0xB9: "setothermode_l", 0xBA: "setothermode_h", 0xBB: "texture",
           0xBC: "moveword"}
F3D_BLOCKS = ("", "transform", "clip", "exit")      # the overlays, in the order of the table at DMEM 0
F3D_FIXED = {0x1088: "load_operand", 0x10A8: "next_command", 0x10B8: "next_command_no_yield", 0x10C8: "task_done",
             0x10D4: "refill_dl", 0x10F8: "load_overlay", 0x111C: "segment_to_physical", 0x113C: "dma_start",
             0x1164: "dma_wait", 0x1178: "output_flush"}
# routines whose address depends on the variant: name -> first instruction
F3D_FIRST = {"mtx_multiply_unused": 0x4B1FF947, "load_viewport": 0x200801D0, "load_matrix": 0x8C080148,
             "vtx_loop": 0x8ECF0006, "vtx_project": 0xC815083B, "tri_next": 0xA4050194, "tri_return": 0x84060180,
             "tri_draw": 0x846B0024}
F3D_DMEM = {0x110: "dl_stack_depth", 0x112: "persp_norm", 0x114: "geometry_mode", 0x118: "othermode_h",
            0x11C: "othermode_l", 0x120: "texture_w0", 0x124: "texture_w1", 0x144: "billboard", 0x148: "matrix",
            0x14C: "vtx_base_count", 0x194: "tri_left", 0x196: "tri_ptr"}

ASP = ("spnoop adpcm clearbuff envmixer loadbuff resample savebuff segment "
       "setbuff setvol dmemmove loadadpcm mixer interleave polef setloop").split()
ASP_FIXED = {0x1080: "start", 0x10E4: "next_command", 0x1118: "command_done", 0x1138: "task_done", 0x1160: "refill_list",
             0x1194: "dma_read", 0x11C0: "dma_write"}
BOOT_FIXED = {0x1000: "start", 0x100C: "load_ucode", 0x1040: "check_yield", 0x1068: "load_data"}
TURBO_FIXED = {0x1080: "start", 0x10CC: "next_object", 0x11D0: "object_done", 0x11F0: "task_done", 0x120C: "refill_list",
               0x1230: "segment_to_physical", 0x1250: "dma_start", 0x1284: "dma_wait", 0x12A0: "yield",
               0x12EC: "output_reserve", 0x1344: "output_submit", 0x136C: "global_state", 0x139C: "copy_rdp_commands",
               0x1458: "object_state", 0x14C0: "vertices", 0x170C: "triangles", 0x17B0: "tri_draw"}

IPL3_NAMES = {0xA4000040: "start", 0xA4000410: "warm_start", 0xA4000458: "copy_stage2", 0xA400076C: "calibrate_current",
              0xA4000874: "find_current", 0xA4000900: "count_good_bits", 0xA4000974: "convert_current",
              0xA4000A34: "write_current", 0xA4000AC4: "read_current"}
STAGE2_NAMES = {0x80000000: "load_program", 0x800000A0: "checksum", 0x80000198: "hang", 0x800001A0: "hand_over"}
HARDWARE = {0xA3F0: "RDRAM registers", 0xA3F8: "RDRAM registers, all chips", 0xA400: "RSP memory", 0xA404: "SP registers",
            0xA408: "SP_PC", 0xA430: "MI registers", 0xA450: "AI registers", 0xA460: "PI registers", 0xA470: "RI registers",
            0xA480: "SI registers", 0xB000: "cartridge", 0xB009: "RDRAM id", 0xB019: "RDRAM id"}
FONT, FONT_CHARS, GLYPH = 0xC3C, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!\"#'*", 23       # 13 x 14 pixels, 1 bit each


class Block:
    """Code that runs at `vram` and is stored at ROM offset `rom`."""
    def __init__(self, rom, size, vram, names=None, cat=RSP, tag="", dmem=None):
        self.rom, self.size, self.vram, self.cat, self.tag = rom, size, vram, cat, tag
        self.names, self.dmem = dict(names or {}), dmem or {}

    def __contains__(self, addr):
        return self.vram <= addr < self.vram + self.size


def u16(data, at):
    return struct.unpack_from(">H", data, at)[0]


def instructions(rom, block):
    for i in range(0, block.size, 4):
        word = struct.unpack_from(">I", rom, block.rom + i)[0]
        ins = rabbitizer.Instruction(word, vram=block.vram + i, category=block.cat)
        yield block.vram + i, word, ins


def branch(ins, cat):
    """Target of a branch or jump. The RSP has 12 address bits; its code is linked at 1000."""
    if ins.isBranch():
        return ins.getBranchVramGeneric() & 0xFFFFFFFF
    if ins.isJumpWithAddress():
        a = ins.getInstrIndexAsVram() & 0xFFFFFFFF
        return a & 0xFFC | 0x1000 if cat == RSP else a
    return None


def add_labels(rom, blocks):
    """Give every branch target a name. An address belongs to the block of the jump itself, else to the first match."""
    for b in blocks:
        for addr, _, ins in instructions(rom, b):
            to = branch(ins, b.cat)
            home = to is not None and ins.isValid() and find(blocks, b, to)
            if home:
                home.names.setdefault(to, f".L{home.tag}{to:X}")


def find(blocks, own, addr):
    return next((b for b in (own, *blocks) if addr in b and b.cat == own.cat), None)


def comment(ins, block, blocks):
    to = branch(ins, block.cat)
    home = to is not None and find(blocks, block, to)
    text = ins.disassemble(immOverride=home.names[to]) if home else ins.disassemble()
    text = re.sub(r"\s+", " ", text.split("#")[0]).strip()
    if m := block.dmem and re.search(r"(0x\w+)\(\$(zero|29)\)", text):
        at = int(m[1], 16) + (0x110 if m[2] == "29" else 0)
        text += f"  ; {block.dmem[at]}" if at in block.dmem else ""
    if block.cat == CPU and text.startswith("lui") and (hw := HARDWARE.get(ins.getRaw() & 0xFFFF)):
        text += f"  ; {hw}"
    return text


def code(rom, block, blocks):
    for addr, word, ins in instructions(rom, block):
        if name := block.names.get(addr):
            yield f"{name}:" if name.startswith(".L") else f"\n{name}:"
        yield f"    /* {block.rom + addr - block.vram:06X} {addr:X} */ .word 0x{word:08X}  # {comment(ins, block, blocks)}"


def bytes_of(text):
    """The bytes a generated file assembles to: the self check."""
    out = b""
    for kind, values in re.findall(r"^[^#\n]*?\.(word|half|byte) ([^#\n]+)", text, re.M):
        out += b"".join(int(v, 16).to_bytes(dict(word=4, half=2, byte=1)[kind], "big") for v in values.split(","))
    return out


def f3d_blocks(rom, start, data, name):
    """Main program and overlays from the table at the start of the data: offset (32), size - 1 (16), address (16)."""
    blocks = []
    for i, tag in enumerate(F3D_BLOCKS):
        off, last, vram = struct.unpack_from(">IHH", data, 8 * i)
        blocks.append(Block(start + off, last + 1, vram, tag=tag and tag + "_", dmem=F3D_DMEM))
    main, transform, clip, leave = blocks
    main.names |= F3D_FIXED | {0x1080: "start", branch(next(instructions(rom, main))[2], RSP): "init"}
    if name.endswith("xbus"):
        main.names |= {0x1178: "output_reserve", 0x11D0: "output_submit"}
    ignored = u16(data, 0xC4)
    main.names |= {u16(data, 0xC0): "cmd_immediate", u16(data, 0xC2): "cmd_rdp", u16(data, 0xBC): "cmd_dma"}
    for table, first, names in (0xC4, 0, F3D_DMA), (0xD8, 0xB1, F3D_IMM):
        for cmd, label in names.items():
            handler = u16(data, table + 2 * (cmd - first))
            assert handler != ignored, f"{name}: command {cmd:02X} has no handler"
            main.names[handler] = "cmd_" + label
    first = {word: addr for addr, word, _ in reversed(list(instructions(rom, main)))}
    main.names |= {first[word]: label for label, word in F3D_FIRST.items()}
    transform.names |= {0x1000: "reciprocal", 0x1058: "dl_loaded", 0x1060: "read_command"}
    clip.names |= {u16(data, 0x100): "clip_triangle", u16(data, 0xF6): "clip_first_inside", u16(data, 0xF8): "clip_outside",
                   u16(data, 0xFA): "clip_edge_in", u16(data, 0xFC): "clip_edge_out", u16(data, 0x102): "clip_next_plane",
                   u16(data, 0xFE): "clip_draw_fan"}
    leave.names |= {u16(data, 0x1E): "yield", u16(data, 0xB6): "finish"}
    main.names[clip.vram] = "call_clip"
    return blocks


def microcodes(ver):
    """name -> (ROM offset of the code, its end, offset of the data, its end)"""
    out = {}
    for kind, stop in ("ucode_text", ver.data), ("ucode_data", ver.assets):
        rows = [(a, n) for a, k, n in read_splits(ver) if k == kind]
        for (at, name), (end, _) in zip(rows, rows[1:] + [(stop, "")]):
            out.setdefault(name, []).extend((at, end))
    return out


def microcode(rom, name, start, end, data_at=0, data_end=0):
    data = rom[data_at:data_end]
    if name.startswith("f3ddkr"):
        blocks = f3d_blocks(rom, start, data, name)
    else:
        names = {"aspMain": ASP_FIXED, "rspboot": BOOT_FIXED, "ucode_unknown_2": TURBO_FIXED}[name]
        if name == "aspMain":
            names = names | {u16(data, 0x10 + 2 * i): "cmd_" + n for i, n in enumerate(ASP) if i}
        blocks = [Block(start, end - start, 0x1000 if name == "rspboot" else 0x1080, names)]
    used = blocks[-1].rom + blocks[-1].size
    if used < end:
        blocks.append(Block(used, end - used, blocks[-1].vram + blocks[-1].size, tag="pad_"))
    add_labels(rom, blocks)
    out = [f"# RSP microcode {name}: ROM {start:X}-{end:X}", "# Columns: ROM offset, address in IMEM", ".text"]
    for b in blocks:
        assert b.rom == start + len(bytes_of("\n".join(out))), f"{name}: gap before {b.rom:X}"
        if len(blocks) > 1 and any(rom[b.rom:b.rom + b.size]):
            out.append(f"\n# {(b.tag or 'main_')[:-1]}: {b.size:X} bytes for IMEM {b.vram:X}")
        out += code(rom, b, blocks)
    text = "\n".join(out) + "\n"
    assert bytes_of(text) == rom[start:end], f"{name}: the code differs from the ROM"
    if data:
        rows = [f"\n# Data: ROM {data_at:X}-{data_end:X}, loaded to DMEM 0", ".data"]
        used = (len(data.rstrip(b"\0")) + 15) & ~15
        for i in range(0, used, 16):
            values = ", ".join(f"0x{v:04X}" for v in struct.unpack_from(">8H", data, i))
            rows.append(f"    /* {data_at + i:06X} {i:03X} */ .half {values}")
        table = "\n".join(rows) + "\n"
        assert bytes_of(table) == data[:used], f"{name}: the data differs from the ROM"
        text += table + (f"    .space 0x{len(data) - used:X}\n" if used < len(data) else "")
    return text


def ipl3(rom):
    base = 0xA4000000
    blocks = [Block(0x40, 0x480, base + 0x40, IPL3_NAMES, CPU), Block(0x4C0, 0x2A8, 0x80000000, STAGE2_NAMES, CPU),
              Block(0x768, 0xB70 - 0x768, base + 0x768, IPL3_NAMES, CPU), Block(0xB70, FONT - 0xB70, 0x1000)]
    add_labels(rom, blocks)
    titles = ("runs in RSP data memory, where the PIF boot code put it", "copied to RAM and run there",
              "RDRAM current calibration, called by the first part", "RSP boot program, not used by the boot code")
    out = ["# IPL3, boot code for the CIC 6103: ROM 40-1000", "# Columns: ROM offset, address when it runs", ".text"]
    for b, title in zip(blocks, titles):
        out += [f"\n# {title}", *code(rom, b, blocks)]
    out.append("\n# Font, 13 x 14 pixels per character, 1 bit per pixel. Not used by the boot code")
    for i, char in enumerate(FONT_CHARS):
        glyph = rom[FONT + GLYPH * i:][:GLYPH]
        bits = "".join(f"{b:08b}" for b in glyph).translate({48: ".", 49: "@"})
        out += [f"# {char}", *(f"#   {bits[r:r + 13]}" for r in range(0, 182, 13)),
                f"    /* {FONT + GLYPH * i:06X} */ .byte " + ", ".join(f"0x{b:02X}" for b in glyph)]
    end = FONT + GLYPH * len(FONT_CHARS)
    out.append(f"    /* {end:06X} */ .byte " + ", ".join(f"0x{b:02X}" for b in rom[end:IPL3[1]]))
    text = "\n".join(out) + "\n"
    assert bytes_of(text) == rom[slice(*IPL3)], "ipl3: the code differs from the ROM"
    return text


def checksum(rom, seed=0x78):
    """The two words IPL3 computes over the first MiB after the header and compares with ROM 10 and 14."""
    mask = 0xFFFFFFFF
    start = (seed * 0x6C078965 + 1) & mask
    total = carries = mixed = xored = rotated = combined = start
    for (v,) in struct.iter_unpack(">I", rom[0x1000:0x101000]):
        carries += total + v > mask
        total = total + v & mask
        turned = (v << (v & 31) | v >> (32 - (v & 31))) & mask
        xored ^= v
        rotated = rotated + turned & mask
        mixed ^= total ^ v if mixed < v else turned
        combined = combined + (v ^ rotated) & mask
    return ((total ^ carries) + xored) & mask, ((rotated ^ mixed) + combined) & mask


def files(ver, rom):
    """relative path -> text"""
    out = {f"rsp/{name}.s": microcode(rom, name, *at) for name, at in microcodes(ver).items()}
    out["boot/ipl3.s"] = ipl3(rom)
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("version", nargs="+", choices=[*VERSIONS, "all"])
    p.add_argument("--out", type=Path, default=ROOT / "asm", help="default: asm/ of the repository")
    a = p.parse_args()
    for key in VERSIONS if "all" in a.version else a.version:
        path = ROOT / "baseroms" / f"{key}.z64"
        if not path.exists():
            print(f"{key}: no ROM, skipped")
            continue
        rom = path.read_bytes()
        done = files(VERSIONS[key], rom)
        for name, text in done.items():
            to = a.out / key / name
            to.parent.mkdir(parents=True, exist_ok=True)
            to.write_text(text)
        good = checksum(rom) == struct.unpack_from(">2I", rom, 0x10)
        print(f"{key}: {len(done)} files, all bytes as in the ROM; header checksum {'OK' if good else 'WRONG'}")


if __name__ == "__main__":
    sys.exit(main())
