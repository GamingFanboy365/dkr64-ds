# ROM layout

All five ROMs are 12 MiB, big-endian, and built from the same parts in the same order. The code is a single segment that
the boot code copies to RAM; there are no overlays. Offsets in hexadecimal:

| Part | `us_v77` | `pal_v77` | `jpn_v79` | `us_v80` | `pal_v80` |
| --- | --- | --- | --- | --- | --- |
| Header | 0 | 0 | 0 | 0 | 0 |
| Boot code (IPL3, for the 6103 CIC) | 40 | 40 | 40 | 40 | 40 |
| CPU code | 1000 | 1000 | 1000 | 1000 | 1000 |
| RSP microcode, code part | D8200 | D8290 | D9B90 | D8760 | D87F0 |
| Data | DD230 | DD2C0 | DEBC0 | DD7A0 | DD830 |
| Read-only data | E5550 | E55E0 | E70B0 | E5AE0 | E5B70 |
| RSP microcode, data part | EA4D0 | EA560 | EBF40 | EAA50 | EAAE0 |
| Assets | ECB60 | ECBF0 | EE5D0 | ED0E0 | ED170 |
| Padding (FF) up to C00000 | AC9630 | AC96C0 | B8E4E0 | B8CFD0 | B8D060 |
| Build stamp | 7.7, 29/09/97 | 7.7, 29/09/97 | 7.9, 14/10/97 | 8.0, 27/10/97 | 8.0, 27/10/97 |

* The code segment is linked at 0x80000400, so `address = ROM offset - 0x1000 + 0x80000400`. Variables without an initial
  value (bss) follow the segment in RAM and are cleared by the entry point; they take no ROM space.
* The asset block starts with a count (50), then 51 big-endian offsets, relative to the end of that 0xD0-byte table. The
  last offset is the end of the block. [assets.md](assets.md) describes the 50 banks.
* Compressed assets start with a little-endian 32-bit size and the byte 09, followed by a raw deflate stream.

The split between source files is in `config/<version>.splits`. File boundaries in the read-only data and bss are partly
estimates: nothing in a ROM marks them, and they do not affect the match.
