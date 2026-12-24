"""Facts about each supported ROM. Offsets are ROM offsets in big-endian (.z64) order.

Every value here was measured from the ROMs: see docs/rom_layout.md for how.
"""
from dataclasses import dataclass

VRAM_BASE = 0x80000400  # entrypoint after the CIC-6103 adjustment
ROM_BASE = 0x1000
ROM_SIZE = 0xC00000


@dataclass(frozen=True)
class Version:
    key: str
    title: str
    sha1: str
    build: str        # build stamp embedded in .data
    ucode: int        # end of CPU .text / start of RSP microcode text
    data: int         # start of .data
    rodata: int       # start of .rodata
    assets: int       # end of the boot segment / asset lookup table
    end: int          # first byte of 0xFF padding
    bss_size: int

    def vram(self, rom):
        return rom - ROM_BASE + VRAM_BASE

    def rom(self, vram):
        return vram - VRAM_BASE + ROM_BASE

    @property
    def text_end_vram(self):
        return self.vram(self.ucode)


VERSIONS = {v.key: v for v in (
    Version("us_v77", "USA (En,Fr)", "0cb115d8716dbbc2922fda38e533b9fe63bb9670",
            "Version 7.7 29/09/97 15.00 L.Schuneman",
            0xD8200, 0xDD230, 0xE5550, 0xECB60, 0xAC9630, 0x41490),
    Version("pal_v77", "Europe (En,Fr,De)", "dd5d64dd140cb7aa28404fa35abdcaba33c29260",
            "Version 7.7 29/09/97 15.00 L.Schuneman",
            0xD8290, 0xDD2C0, 0xE55E0, 0xECBF0, 0xAC96C0, 0x41490),
    Version("jpn_v79", "Japan", "23ba3d302025153d111416e751027cef11213a19",
            "Version 7.9 14/10/97 19.40 L.Schuneman",
            0xD9B90, 0xDEBC0, 0xE70B0, 0xEE5D0, 0xB8E4E0, 0x41500),
    Version("us_v80", "USA (En,Fr) (Rev 1)", "6d96743d46f8c0cd0edb0ec5600b003c89b93755",
            "Version 8.0 27/10/97 12.30 L.Schuneman",
            0xD8760, 0xDD7A0, 0xE5AE0, 0xED0E0, 0xB8CFD0, 0x414D0),
    Version("pal_v80", "Europe (En,Fr,De) (Rev 1)", "b7f628073237b3d211d40406aa0884ff8fdd70d5",
            "Version 8.0 27/10/97 12.30 L.Schuneman",
            0xD87F0, 0xDD830, 0xE5B70, 0xED170, 0xB8D060, 0x414D0),
)}
BY_SHA1 = {v.sha1: v for v in VERSIONS.values()}
