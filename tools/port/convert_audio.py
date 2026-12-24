#!/usr/bin/env python3
"""Convert the audio banks (38 and 39) for the DSi port. See docs/port/audio.md.

usage: convert_audio.py <version> <output directory>    writes audio_table.bin and audio.bin, prints statistics

convert_audio(table, bank) is what the asset converter calls. All control data becomes little-endian and is laid out as
the structs of libaudio.h, with ALWaveTable replaced by AudioWave of port/include/audio_port.h. Samples become formats
that the sound channels of the DS play directly.
"""
import math
import os
import struct
import sys
from array import array
from concurrent.futures import ProcessPoolExecutor
from operator import mul
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import audio  # noqa: E402  (tools/audio.py)

BUDGET = 3700 << 10     # bytes of sample data; every wave that is not raised to 8 bits is IMA-ADPCM (3.2 MB in total)
PCM8, PCM16, IMA = 0, 1, 2      # sound formats of the DS (SOUNDxCNT bits 29-30)
NO_LOOP = 0xFFFFFFFF
MUSIC, EFFECT = 0, 1

STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
         107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
         876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
         4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385,
         24623, 27086, 29794, 32767]
# per step index: the change of the sample and the next index for each of the 8 magnitudes
DELTAS = [[(s >> 3) + (s >> 2) * (q & 1) + (s >> 1) * (q >> 1 & 1) + s * (q >> 2) for q in range(8)] for s in STEPS]
NEXT = [[min(max(i + d, 0), 88) for d in (-1, -1, -1, -1, 2, 4, 6, 8)] for i in range(89)]


# ---------------------------------------------------------------- samples

def ima_encode(pcm, index):
    """-> (nibbles, what the DS decodes them to). The first nibble already changes the value of the header."""
    value, codes, out = pcm[0], bytearray(), array("h")
    for x in pcm:
        diff = x - value
        if diff < 0:
            q = -diff * 4 // STEPS[index]
            if q > 7:
                q = 7
            value -= DELTAS[index][q]
            if value < -0x7FFF:
                value = -0x7FFF
            codes.append(q | 8)
        else:
            q = diff * 4 // STEPS[index]
            if q > 7:
                q = 7
            value += DELTAS[index][q]
            if value > 0x7FFF:
                value = 0x7FFF
            codes.append(q)
        index = NEXT[index][q]
        out.append(value)
    return codes, out


def ima(pcm):
    """-> (bytes with header, decoded samples)"""
    head = pcm[:64]
    index = min(range(0, 89, 4), key=lambda i: sum((a - b) ** 2 for a, b in zip(ima_encode(head, i)[1], head)))
    codes, out = ima_encode(pcm, index)
    return struct.pack("<hH", pcm[0], index) + bytes(a | b << 4 for a, b in zip(codes[::2], codes[1::2])), out


def pcm8(pcm):
    """-> (bytes, decoded samples, gain as 4.12). Quiet waves use the full range and are turned down by the gain."""
    peak = max(max(pcm), -min(pcm), 1)
    gain = max(1, math.ceil(peak * 4096 / (127 * 256)))
    scale = 4096 / (gain * 256)
    values = [min(max(round(x * scale), -127), 127) for x in pcm]
    return array("b", values).tobytes(), array("h", [min(max(v * 256 * gain >> 12, -32768), 32767) for v in values]), gain


def error(pcm, out):
    """(SNR in dB, mean SNR of blocks of 512 samples). The second one weighs quiet parts, such as a decay, equally."""
    signal = noise = total = blocks = 0
    for at in range(0, len(pcm), 512):
        a, b = pcm[at:at + 512], out[at:at + 512]
        s, n = sum(map(mul, a, a)), sum((x - y) ** 2 for x, y in zip(a, b))
        signal, noise = signal + s, noise + n
        if s > 100 * len(a):
            total += min(10 * math.log10(s / max(n, 1)), 60)
            blocks += 1
    return 10 * math.log10(max(signal, 1) / max(noise, 1)), total / max(blocks, 1)


TAPS, PHASES = 16, 256
KERNEL = []
for _p in range(PHASES + 1):
    _row = []
    for _t in range(TAPS):
        _x = _t - (TAPS // 2 - 1) - _p / PHASES
        _row.append((1.0 if abs(_x) < 1e-9 else math.sin(math.pi * _x) / (math.pi * _x))
                    * (0.5 + 0.5 * math.cos(math.pi * _x / (TAPS / 2))) if abs(_x) < TAPS / 2 else 0.0)
    _sum = sum(_row)
    KERNEL.append([v / _sum for v in _row])


def fit_loop(pcm, loop):
    """The DS loops whole words, 8 samples of IMA-ADPCM. -> (samples, loop start, rate), start and length being
    multiples of 8. Short loops are repeated until they fit, long ones stretched by at most 4 samples: the wave then has
    to be played `rate` times as fast."""
    start, end = loop
    length, rate = end - start, 1.0
    repeat = 8 // math.gcd(length, 8)
    body = pcm[start:end]
    if (repeat - 1) * length <= 2048:
        longer = pcm[:end] + body * repeat
        length *= repeat
    else:
        fitted = (length + 4) & ~7
        rate = fitted / length
        source = array("h", bytes(2 * (TAPS // 2 - 1))) + pcm[:end] + body
        while len(source) < end + length + TAPS + 16:
            source += body
        longer = array("h")
        for n in range(math.ceil(start * rate) + fitted + 8):
            at = n / rate
            whole = int(at)
            row = KERNEL[round((at - whole) * PHASES)]
            longer.append(min(max(round(sum(map(mul, row, source[whole:whole + TAPS]))), -32768), 32767))
        start, length = math.ceil(start * rate), fitted
    start = (start + 7) & ~7
    return longer[:start + length], start, rate


def convert_wave(job):
    """-> list of candidates (format, data, gain, SNR, block SNR), then loop start or None, rate, samples"""
    wave, data = job
    wave = dict(wave, base=0)
    pcm = audio.decode_wave(wave, data)
    start, rate = None, 1.0
    if wave["loop"]:
        if wave["loop"][2] not in (-1, 0xFFFFFFFF):
            raise ValueError("only endless loops are supported")
        pcm, start, rate = fit_loop(pcm, wave["loop"][:2])
    pcm.extend([0] * (-len(pcm) % 8 if len(pcm) >= 32 else 32 - len(pcm)))
    if len(pcm) <= 1024:
        return [(PCM16, audio.native(pcm).tobytes(), 4096, 99.0, 60.0)], start, rate, len(pcm)
    small, decoded = ima(pcm)
    large, louder, gain = pcm8(pcm)
    return [(IMA, small, 4096, *error(pcm, decoded)), (PCM8, large, gain, *error(pcm, louder))], start, rate, len(pcm)


def convert_waves(jobs, budget):
    """jobs: [(MUSIC or EFFECT, wave, data)] -> [(format, data, gain, SNR, block SNR, loop start, rate, samples)]"""
    with ProcessPoolExecutor(os.cpu_count()) as pool:
        results = list(pool.map(convert_wave, [j[1:] for j in jobs], chunksize=8))
    chosen = [r[0][0] for r in results]
    room = budget - sum(len(c[1]) for c in chosen)

    def worth(n):   # music is heard in the clear, effects mostly on top of it
        a, b = results[n][0]
        return (b[4] - a[4]) * (3 if jobs[n][0] == MUSIC else 1) / (len(b[1]) - len(a[1]))

    for n in sorted((n for n, r in enumerate(results) if len(r[0]) == 2), key=worth, reverse=True):
        a, b = results[n][0]
        if worth(n) > 0 and len(b[1]) - len(a[1]) <= room:
            room -= len(b[1]) - len(a[1])
            chosen[n] = b
    return [(*c, *r[1:]) for c, r in zip(chosen, results)]


# ---------------------------------------------------------------- control data

def convert_control(ctl, waves):
    """B1 file -> little-endian. waves: {offset of the old ALWaveTable: AudioWave as bytes}"""
    u = audio.unpack
    out, made = bytearray(), {}

    def put(data):
        offset = len(out)
        out.extend(data + bytes(-len(data) % 4))
        return offset

    def once(old, size, convert):       # structures that several others point to stay shared
        if (old, size) not in made:
            made[old, size] = put(convert(ctl[old:old + size], old))
        return made[old, size]

    def sound(data, _):
        envelope, keymap, wave = u("3I", data)
        return struct.pack("<3I", once(envelope, 14, lambda d, _: struct.pack("<3i", *u("3i", d)) + d[12:]),
                           once(keymap, 6, lambda d, _: d), once(wave, 20, lambda _, old: waves[old])) + data[12:14] + b"\0"

    def instrument(data, old):
        bend, count = u("hH", data, 12)
        sounds = [once(o, 15, sound) for o in u(f"{count}I", ctl, old + 16)]
        return data[:3] + b"\0" + data[4:12] + struct.pack(f"<hH{count}I", bend, count, *sounds)

    _, _, bank = u("HHI", ctl)
    count, _, _, rate, percussion = u("HBBII", ctl, bank)
    put(bytes(8 + 12 + 4 * count))
    offsets = [once(o, 16, instrument) for o in u(f"{count}I", ctl, bank + 12)]
    struct.pack_into(f"<HHIHBBII{count}I", out, 0, 0x4231, 1, 8, count, 0, 0, rate, 0, *offsets)
    return bytes(out)


def swap(data, layout):
    """Big- to little-endian for an array of structs"""
    size = struct.calcsize(">" + layout)
    whole = len(data) // size * size
    return b"".join(struct.pack("<" + layout, *v) for v in struct.iter_unpack(">" + layout, data[:whole])) + data[whole:]


def convert_sequences(data):
    """Sequence file. Behind their header of 17 words sequences are bytes, which the game assembles itself."""
    count, = audio.unpack("H", data, 2)
    out = bytearray(data)
    out[:4 + 8 * count] = swap(data[:4], "HH") + swap(data[4:4 + 8 * count], "II")
    for n in range(count):
        offset, length = audio.unpack("II", data, 4 + 8 * n)
        if offset % 4:
            raise ValueError("unaligned sequence")
        out[offset:offset + 68] = swap(data[offset:offset + 68], "I")
    return bytes(out)


def convert(table, bank, budget=BUDGET):
    offsets = [0, *audio.unpack("12I", table)]
    parts = dict(zip(audio.AUDIO_PARTS, (bank[a:b] for a, b in zip(offsets, offsets[1:]))))
    jobs, places = [], []
    for kind, name in (MUSIC, "sequence"), (EFFECT, "sound"):
        for old, wave in audio.parse_bank(parts[name + "_ctl"])[1].items():
            jobs.append((kind, wave, parts[name + "_tbl"][wave["base"]:wave["base"] + wave["size"]]))
            places.append(old)
    converted = convert_waves(jobs, budget)
    tables, records = ({}, {}), (bytearray(), bytearray())
    for (kind, *_), old, (form, data, gain, _, _, start, rate, _) in zip(jobs, places, converted):
        loop = NO_LOOP
        if start is not None:
            loop = {PCM8: start // 4, PCM16: start // 2, IMA: start // 8 + 1}[form]
        # The types 0 and 1 are left to the N64's formats, so that alBnkfNew does not touch the last two fields.
        tables[kind][old] = struct.pack("<IIBBHII", len(records[kind]), len(data), 2 + form, 0, gain, loop,
                                        round(rate * 65536))
        records[kind].extend(data)
    count, = audio.unpack("I", parts["sample_names"])
    parts |= {"sequence_ctl": convert_control(parts["sequence_ctl"], tables[MUSIC]), "sequence_tbl": bytes(records[MUSIC]),
              "sound_ctl": convert_control(parts["sound_ctl"], tables[EFFECT]), "sound_tbl": bytes(records[EFFECT]),
              "sample_names": struct.pack("<I", count) + parts["sample_names"][4:],
              "sequences": convert_sequences(parts["sequences"]),
              "sound_table": swap(parts["sound_table"], "HBBBBHBB"),
              "vehicle_sounds": swap(parts["vehicle_sounds"], "2H20B10H16B7hBx"),
              "reverb": swap(parts["reverb"], "i")}
    out, ends = bytearray(), []
    for name in audio.AUDIO_PARTS:
        out += parts[name] + bytes(-len(parts[name]) % 4)
        ends.append(len(out))
    return struct.pack("<13I", *ends, ends[-1]), bytes(out), jobs, converted


def convert_audio(table, bank):
    """Banks 38 (offsets) and 39 as they are in the ROM -> the same for the port."""
    return convert(table, bank)[:2]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    assets = audio.Assets(sys.argv[1])
    table, bank, jobs, converted = convert(assets["audio_table"], assets["audio"])
    folder = Path(sys.argv[2])
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "audio_table.bin").write_bytes(table)
    (folder / "audio.bin").write_bytes(bank)
    for kind, name in (MUSIC, "music"), (EFFECT, "effects"):
        for form, label in (IMA, "IMA-ADPCM"), (PCM8, "PCM8"), (PCM16, "PCM16"):
            c = [c for j, c in zip(jobs, converted) if j[0] == kind and c[0] == form]
            if c:
                snr = sorted(x[3] for x in c)
                print(f"{name:7} {label:9} {len(c):4} waves {sum(len(x[1]) for x in c):8} bytes, SNR dB "
                      f"min {snr[0]:.1f} median {snr[len(snr) // 2]:.1f} max {snr[-1]:.1f}")
    print(f"samples {sum(len(c[1]) for c in converted)} bytes, bank {len(bank)} bytes")


if __name__ == "__main__":
    main()
