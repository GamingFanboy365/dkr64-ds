#!/usr/bin/env python3
"""Extract the sound effects, instruments and music of a DKR ROM. See docs/formats_audio.md for the formats.

usage: audio.py extract <version> [--sounds] [--music] [--id N]

Writes assets/<version>/audio/ (never commit it):
  sounds/       NNN_name.wav per sample, sounds.json with the samples and the table of sound ids
  instruments/  one .wav per waveform, instruments.json, and dkr.sf2 with all 128 instruments
  music/        NN_name.mid per sequence, sequences.json
--sounds or --music limits the run to that part (instruments belong to the music).
--id N writes only sample N or sequence N.
"""
import argparse
import json
import math
import re
import shutil
import struct
import sys
from array import array

from assets import AUDIO_PARTS, ROOT, Assets, audio_names, sequences, slug, sound_table, unpack
from versions import VERSIONS

RATE = 22050        # what amCreateAudioMgr asks the audio interface for; pitch ratio 1.0 plays at this rate
ADPCM, RAW16 = 0, 1
FOREVER = 0xFF      # loop count of a sequence loop without end
RETRIGGER, PITCH_SLIDE = 0x10, 0x20   # sound effect flags


# ---------------------------------------------------------------- banks

def parse_bank(ctl):
    """ALBankFile with one bank -> (instruments, waves). Waves are keyed by their offset in the file."""
    magic, count, bank = unpack("HHI", ctl)
    if (magic, count) != (0x4231, 1):
        raise ValueError("expected a B1 file with one bank")
    count, _, _, rate, percussion = unpack("HBBII", ctl, bank)
    if rate != RATE or percussion:
        raise ValueError("unexpected bank header")
    waves, instruments = {}, []

    def wave(offset):
        if offset not in waves:
            base, size, kind, _, _, loop, book = unpack("IIBBHII", ctl, offset)
            w = waves[offset] = {"base": base, "size": size, "type": kind, "loop": None, "state": None, "book": None}
            if loop:
                start, end, times = unpack("IIi", ctl, loop)
                if times:
                    w["loop"] = (start, end, times)
                if kind == ADPCM:
                    w["state"] = unpack("16h", ctl, loop + 12)
            if kind == ADPCM:
                order, predictors = unpack("II", ctl, book)
                if order != 2:
                    raise ValueError(f"unsupported predictor order {order}")
                w["book"] = [unpack("16h", ctl, book + 8 + 32 * p) for p in range(predictors)]
        return offset

    def sound(offset):
        envelope, keymap, wavetable, pan, volume = unpack("IIIBB", ctl, offset)
        attack, decay, release, attack_volume, decay_volume = unpack("3iBB", ctl, envelope)
        vel_min, vel_max, key_min, key_max, key_base, detune = unpack("5Bb", ctl, keymap)
        return {"wave": wave(wavetable), "pan": pan, "volume": volume,
                "attack_us": attack, "decay_us": decay, "release_us": release,
                "attack_volume": attack_volume, "decay_volume": decay_volume,
                "velocity_min": vel_min, "velocity_max": vel_max, "key_min": key_min, "key_max": key_max,
                "key_base": key_base, "detune": detune}

    for offset in unpack(f"{count}I", ctl, bank + 12):
        values = unpack("12BhH", ctl, offset)
        names = ("volume", "pan", "priority", "flags", "trem_type", "trem_rate", "trem_depth", "trem_delay",
                 "vib_type", "vib_rate", "vib_depth", "vib_delay", "bend_range")
        instruments.append(dict(zip(names, values)) | {
            "sounds": [sound(o) for o in unpack(f"{values[13]}I", ctl, offset + 16)]})
    return instruments, waves


def sfx_params(sound):
    """The key map of a sound effect does not hold keys: the sound player reads its bytes like this."""
    flags = sound["key_max"] & 0xF0
    cents = sound["key_base"] * 100 - 6000
    slide = sound["detune"] if flags & PITCH_SLIDE else 0
    return {"delay_us": sound["velocity_max"] * 33333, "group": sound["key_min"] & 0x3F,
            "next": sound["velocity_min"] | (sound["key_min"] & 0xC0) << 2,
            "retrigger": bool(flags & RETRIGGER), "fx_mix": sound["key_max"] & 0x0F,
            "pitch_cents": cents + (0 if slide else sound["detune"]), "slide_cents": slide}


# ---------------------------------------------------------------- samples

NIBBLES = [[tuple((n - 16 if n & 8 else n) << scale for n in (byte >> 4, byte & 15)) for byte in range(256)]
           for scale in range(13)]


def decode_adpcm(data, book):
    """VADPCM: 9 byte frames of 16 samples. The header byte is scale << 4 | predictor. A predictor has 8
    factors for the last sample but one and 8 for the last sample before a group of 8; the second row also
    weighs the residuals inside the group. All values are 1.11 fixed point."""
    out = array("h")
    s, t = 0, 0
    for pos in range(0, len(data) - 8, 9):
        head = data[pos]
        nibbles = NIBBLES[head >> 4]
        a0, a1, a2, a3, a4, a5, a6, a7, b0, b1, b2, b3, b4, b5, b6, b7 = book[head & 15]
        for at in (pos + 1, pos + 5):
            r0, r1 = nibbles[data[at]]
            r2, r3 = nibbles[data[at + 1]]
            r4, r5 = nibbles[data[at + 2]]
            r6, r7 = nibbles[data[at + 3]]
            group = (
                (a0 * s + b0 * t + (r0 << 11)) >> 11,
                (a1 * s + b1 * t + b0 * r0 + (r1 << 11)) >> 11,
                (a2 * s + b2 * t + b1 * r0 + b0 * r1 + (r2 << 11)) >> 11,
                (a3 * s + b3 * t + b2 * r0 + b1 * r1 + b0 * r2 + (r3 << 11)) >> 11,
                (a4 * s + b4 * t + b3 * r0 + b2 * r1 + b1 * r2 + b0 * r3 + (r4 << 11)) >> 11,
                (a5 * s + b5 * t + b4 * r0 + b3 * r1 + b2 * r2 + b1 * r3 + b0 * r4 + (r5 << 11)) >> 11,
                (a6 * s + b6 * t + b5 * r0 + b4 * r1 + b3 * r2 + b2 * r3 + b1 * r4 + b0 * r5 + (r6 << 11)) >> 11,
                (a7 * s + b7 * t + b6 * r0 + b5 * r1 + b4 * r2 + b3 * r3 + b2 * r4 + b1 * r5 + b0 * r6
                 + (r7 << 11)) >> 11)
            if max(group) > 32767 or min(group) < -32768:
                group = [min(max(v, -32768), 32767) for v in group]
            out.extend(group)
            s, t = group[6], group[7]
    return out


def native(samples):
    """Convert between little-endian file order and the byte order of this machine."""
    if sys.byteorder == "big":
        samples = samples[:]
        samples.byteswap()
    return samples


def decode_wave(wave, tbl):
    """One entry of parse_bank()'s waves -> 16-bit samples."""
    data = tbl[wave["base"]:wave["base"] + wave["size"]]
    if len(data) != wave["size"]:
        raise ValueError("sample outside of the table")
    if wave["type"] == ADPCM:
        pcm = decode_adpcm(data, wave["book"])
    elif wave["type"] == RAW16:
        pcm = array("h", struct.unpack(f">{len(data) // 2}h", data[:len(data) & ~1]))
    else:
        raise ValueError(f"unknown wave type {wave['type']}")
    if wave["loop"] and not 0 <= wave["loop"][0] < wave["loop"][1] <= len(pcm):
        raise ValueError(f"loop {wave['loop']} outside of {len(pcm)} samples")
    return pcm


def wav(pcm, rate=RATE, loop=None, key=60, cents=0):
    """Mono 16-bit WAV. A smpl chunk is added for a loop (start, end past the last sample, count) or a pitch.
    The sample sounds at its recorded pitch on `key` + `cents`."""
    def chunk(tag, body):
        return tag + struct.pack("<I", len(body)) + body + b"\0" * (len(body) & 1)
    key, cents = key + cents // 100, cents % 100
    out = chunk(b"fmt ", struct.pack("<HHIIHH", 1, 1, rate, rate * 2, 2, 16)) + chunk(b"data", native(pcm).tobytes())
    if loop or (key, cents) != (60, 0):
        loops = b"" if not loop else struct.pack("<6I", 0, 0, loop[0], loop[1] - 1, 0, max(loop[2], 0))
        out += chunk(b"smpl", struct.pack("<9I", 0, 0, round(1e9 / rate), key, round(cents / 100 * 2 ** 32), 0, 0,
                                          bool(loop), 0) + loops)
    return b"RIFF" + struct.pack("<I", len(out) + 4) + b"WAVE" + out


# ---------------------------------------------------------------- sequences

def parse_sequence(data):
    """Compressed MIDI -> (ticks per quarter note, [track number and events]). Events are (tick, kind, ...):
    note (channel, key, velocity, duration), midi (status, byte 1, byte 2), tempo (us per quarter note),
    loop (number), jump (count, index of the first event after the loop start) and end. A track ends with an end
    or an endless jump."""
    *offsets, division = unpack("17I", data)
    return division, [(n, parse_track(data, o)) for n, o in enumerate(offsets) if o]


def parse_track(data, pos):
    copy, left = 0, 0      # position and remaining length of a back reference

    def byte():
        nonlocal pos, copy, left
        if not left:
            value = data[pos]
            pos += 1
            if value != 0xFE:
                return value
            if data[pos] == 0xFE:   # FE FE is a plain FE
                pos += 1
                return value
            copy, left = pos - 1 - (data[pos] << 8 | data[pos + 1]), data[pos + 2]
            pos += 3
        copy, left = copy + 1, left - 1
        return data[copy - 1]

    def varlen():
        value = 0
        while True:
            c = byte()
            value = value << 7 | c & 0x7F
            if c < 0x80:
                return value

    events, starts, tick, status = [], {}, 0, 0
    while True:
        tick += varlen()
        first = byte()
        if first == 0xFF:
            kind, status = byte(), 0
            if kind == 0x51:
                events.append((tick, "tempo", byte() << 16 | byte() << 8 | byte()))
            elif kind == 0x2F:
                events.append((tick, "end"))
                return events
            elif kind == 0x2E:
                events.append((tick, "loop", byte()))
                byte()
                starts[pos] = len(events)
            elif kind == 0x2D:      # count, the player's counter, distance back from the end of this event
                if left:
                    raise ValueError("loop end inside a back reference")
                count, distance = data[pos], unpack("I", data, pos + 2)[0]
                pos += 6
                events.append((tick, "jump", count, starts[pos - distance]))
                if count == FOREVER:    # nothing behind it is ever played, and wtr_btle has a broken loop there
                    return events
            else:
                raise ValueError(f"unknown meta event {kind:#x}")
            continue
        if first & 0x80:
            status, first = first, byte()
        elif not status:
            raise ValueError("running status without a status byte")
        kind = status >> 4
        second = 0 if kind in (0xC, 0xD) else byte()
        if kind == 9:
            events.append((tick, "note", status & 15, first, second, varlen()))
        else:
            events.append((tick, "midi", status, first, second))


def perform(events, until=None):
    """Unroll the loops of a track the way the player does. Without `until` stop at the first endless loop;
    otherwise go round it until that tick. Returns the events, their end tick and the endless loop or None."""
    out, index, shift, counts, endless = [], 0, 0, {}, None
    while True:
        tick, kind, *args = events[index]
        tick += shift
        index += 1
        if kind == "end" or endless and tick >= until:
            return out, tick if kind == "end" else until, endless
        if kind != "jump":
            out.append((tick, kind, *args))
            continue
        count, target = args
        start = events[target - 1][0]
        length = tick - shift - start
        if count == FOREVER:
            endless = endless or (start + shift, tick)
            if not until or tick >= until or not length:
                return out, tick, endless
        elif counts.setdefault(index, count) == 0:
            del counts[index]
            continue
        else:
            counts[index] -= 1
        index, shift = target, shift + length


def find_sound(instrument, key, velocity):
    """The game's binary search over the sounds of an instrument; None if it finds nothing to play."""
    low, high = 1, len(instrument["sounds"])
    while low <= high:
        middle = (low + high) // 2
        s = instrument["sounds"][middle - 1]
        if s["key_min"] <= key <= s["key_max"] and s["velocity_min"] <= velocity <= s["velocity_max"]:
            return middle - 1
        if key < s["key_min"] or velocity < s["velocity_min"] and key <= s["key_max"]:
            high = middle - 1
        else:
            low = middle + 1
    return None


def quantity(value):
    """MIDI variable length number."""
    out = [value & 0x7F]
    while value := value >> 7:
        out.append(value & 0x7F | 0x80)
    return bytes(reversed(out))


def meta(kind, body):
    return bytes((0xFF, kind)) + quantity(len(body)) + body


def midi_file(data, name, instruments):
    """Compressed MIDI -> (standard MIDI file, facts for sequences.json).

    Endless loops are played once and marked: controllers 116 and 117 (start and end of a loop, per track) and,
    if all tracks loop together, the markers loopStart and loopEnd. Tracks with shorter loops are repeated to the
    end of the longest. The player sets the volume, pan and bend range of a channel from the instrument, which
    standard MIDI does not, so controllers with these values are added at the start and at program changes."""
    division, tracks = parse_sequence(data)
    once = [perform(events) for _, events in tracks]
    until = max((end for _, end, _ in once), default=0)
    played = [(n, *perform(events, until)) for n, events in tracks]
    loops = [loop for *_, loop in played if loop]
    together = bool(loops) and all(end == until for _, end in loops) and max(l[0] for l in loops) - min(loops)[0] <= 8
    facts = {"division": division, "ticks": until, "tempo_us": [], "tracks": [], "silent_notes": 0,
             "loop": [min(loops)[0], until] if together else None}
    chunks = []
    for n, events, _, loop in played:
        out = [(0, 1, meta(0x03, name.encode()))] if not chunks else []
        put = lambda tick, *message: out.append((tick, 1, bytes(message)))
        if together and not chunks:
            out += [(facts["loop"][0], 1, meta(0x06, b"loopStart")), (until, 1, meta(0x06, b"loopEnd"))]
        state, notes = {}, 0
        programs, silent = [], 0

        def select(tick, channel, program):   # what the game does with a channel when it gets an instrument
            inst, now = instruments[program], state.setdefault(channel, {"bend_range": 200})
            for control, field in (7, "volume"), (10, "pan"):
                if now.get(field) != inst[field]:
                    now[field] = inst[field]
                    put(tick, 0xB0 | channel, control, inst[field])
            if now["bend_range"] != inst["bend_range"]:
                now["bend_range"] = inst["bend_range"]
                for control, value in (101, 0), (100, 0), (6, inst["bend_range"] // 100), (38, inst["bend_range"] % 100):
                    put(tick, 0xB0 | channel, control, value)
            now["program"] = inst

        for channel in sorted({e[2] if e[1] == "note" else e[2] & 15 for e in events if e[1] in ("note", "midi")}):
            select(0, channel, 0)
            put(0, 0xB0 | channel, 91, 0)
        if loop and loop[1] == until:
            put(loop[0], 0xB0 | n, 116, 0)
            put(until, 0xB0 | n, 117, 127)
        for tick, kind, *args in events:
            if kind == "note":
                channel, key, velocity, duration = args
                put(tick, 0x90 | channel, key, velocity)
                out.append((tick + duration, 0, bytes((0x80 | channel, key, 64))))
                notes += 1
                silent += find_sound(state[channel]["program"], key, velocity) is None
            elif kind == "midi":
                status, first, second = args
                put(tick, *((status, first) if status >> 4 in (0xC, 0xD) else args))
                if status >> 4 == 0xC:
                    select(tick, status & 15, first)
                    programs += [first] if first not in programs else []
                elif status >> 4 == 0xB and first in (7, 10):
                    state[status & 15]["volume" if first == 7 else "pan"] = second
            elif kind == "tempo":
                out.append((tick, 1, meta(0x51, args[0].to_bytes(3, "big"))))
                facts["tempo_us"].append([tick, args[0]])
        facts["tracks"].append({"track": n, "notes": notes, "silent_notes": silent, "programs": programs,
                                "loop": list(loop) if loop else None})
        facts["silent_notes"] += silent
        chunks.append(out)
    end = max([until] + [e[0] for out in chunks for e in out])
    body = b""
    for out in chunks:
        track, now = b"", 0
        for tick, _, message in sorted(out, key=lambda e: e[:2]) + [(end, 2, meta(0x2F, b""))]:
            track += quantity(tick - now) + message
            now = tick
        body += b"MTrk" + struct.pack(">I", len(track)) + track
    return b"MThd" + struct.pack(">IHHH", 6, 1, len(chunks), division) + body, facts


# ---------------------------------------------------------------- SF2

def soundfont(instruments, waves, pcm):
    """SF2 file with every instrument as a preset of bank 0, and again of bank 128, which players use for the
    MIDI drum channel; the game has no drum channel."""
    def chunk(tag, body):
        return tag + struct.pack("<I", len(body)) + body + b"\0" * (len(body) & 1)

    def listing(kind, *chunks):
        return chunk(b"LIST", kind + b"".join(chunks))

    def timecents(us):
        return max(-12000, min(8000, round(1200 * math.log2(max(us, 1) / 1e6))))

    def centibels(volume):
        return min(1440, round(200 * math.log10(127 / max(volume, 1))))

    data, headers, index, at = [], b"", {}, 0
    for number, (offset, wave) in enumerate(waves.items()):
        samples, (start, end) = pcm[offset], (wave["loop"] or (0, 0))[:2]
        headers += struct.pack("<20s5IBbHH", b"wave_%03d" % number, at, at + len(samples), at + start, at + end,
                               RATE, 60, 0, 0, 1)
        index[offset] = number
        data.append(native(samples).tobytes() + bytes(92))
        at += len(samples) + 46
    headers += struct.pack("<20s5IBbHH", b"EOS", *[0] * 9)

    # The game's volume is linear in velocity and channel volume; SF2's default curves are twice as steep.
    linear = struct.pack("<HHhHH", 0x0502, 48, 480, 0, 0) + struct.pack("<HHhHH", 0x0587, 48, 480, 0, 0)
    inst, ibag, igen, bags, gens = b"", b"", b"", 0, 0
    for program, instrument in enumerate(instruments):
        inst += struct.pack("<20sH", b"program_%03d" % program, bags)
        ibag += struct.pack("<HH", gens, 2 * program)
        bags += 1
        for s in instrument["sounds"]:
            if s["key_min"] > s["key_max"] or s["velocity_min"] > s["velocity_max"]:
                continue     # the game can never select these
            cents = s["detune"] - 100 * s["key_base"]
            coarse, fine = (cents + 6050) // 100, (cents + 6050) % 100 - 50
            fields = [(43, s["key_min"] | s["key_max"] << 8), (44, s["velocity_min"] | s["velocity_max"] << 8),
                      (17, round((s["pan"] - 64) / 63 * 500)), (48, centibels(s["volume"])),
                      (34, timecents(s["attack_us"])), (38, timecents(s["release_us"])), (51, coarse), (52, fine)]
            sustain = centibels(s["decay_volume"])
            if s["decay_us"] >= 0 and sustain:   # SF2 wants the time of a 100 dB fall
                fields += [(36, timecents(s["decay_us"] * 1000 / sustain)), (37, sustain)]
            fields += [(54, 1 if waves[s["wave"]]["loop"] else 0), (53, index[s["wave"]])]
            ibag += struct.pack("<HH", gens, 2 * program + 2)
            igen += b"".join(struct.pack("<HH", g, v & 0xFFFF) for g, v in fields)
            bags, gens = bags + 1, gens + len(fields)
    count = len(instruments)
    inst += struct.pack("<20sH", b"EOI", bags)
    ibag += struct.pack("<HH", gens, 2 * count)
    presets = [(p, bank) for bank in (0, 128) for p in range(count)]
    phdr = b"".join(struct.pack("<20sHHHIII", b"program_%03d" % p, p, bank, i, 0, 0, 0)
                    for i, (p, bank) in enumerate(presets))
    phdr += struct.pack("<20sHHHIII", b"EOP", 0, 0, len(presets), 0, 0, 0)
    sfbk = b"sfbk" + listing(b"INFO", chunk(b"ifil", struct.pack("<HH", 2, 1)), chunk(b"isng", b"EMU8000\0"),
                             chunk(b"INAM", b"DKR instruments\0"))
    sfbk += listing(b"sdta", chunk(b"smpl", b"".join(data)))
    sfbk += listing(b"pdta", chunk(b"phdr", phdr),
                    chunk(b"pbag", b"".join(struct.pack("<HH", i, 0) for i in range(len(presets) + 1))),
                    chunk(b"pmod", bytes(10)),
                    chunk(b"pgen", b"".join(struct.pack("<HH", 41, p) for p, _ in presets) + bytes(4)),
                    chunk(b"inst", inst), chunk(b"ibag", ibag), chunk(b"imod", linear * count + bytes(10)),
                    chunk(b"igen", igen + bytes(4)), chunk(b"shdr", headers))
    return chunk(b"RIFF", sfbk)


# ---------------------------------------------------------------- commands

class Extractor:
    def __init__(self, version):
        self.assets = Assets(version)
        self.parts = dict(zip(AUDIO_PARTS, self.assets.entries("audio")))
        self.base = ROOT / "assets" / version / "audio"
        self.sound_names, self.tunes, self.samples = audio_names(self.assets)
        self.count = 0

    def write(self, path, data):
        path = self.base / path
        path.parent.mkdir(parents=True, exist_ok=True)
        if not isinstance(data, bytes):   # one line for each innermost list or object
            text = json.dumps(data, indent=1)
            data = (re.sub(r"[\[{][^\[\]{}]*[\]}]", lambda m: re.sub(r"\s+", " ", m[0]), text) + "\n").encode()
        path.write_bytes(data)
        self.count += 1

    def sounds(self, only=None):
        (instrument,), waves = parse_bank(self.parts["sound_ctl"])
        pcm, samples = {}, []
        for number, sound in enumerate(instrument["sounds"], 1):
            info, wave = sfx_params(sound), waves[sound["wave"]]
            rate = RATE * 2 ** (info["pitch_cents"] / 1200)
            name = self.samples[number - 1].removesuffix("_snd")
            file = f"{number:03}_{slug(name)}.wav"
            samples.append({"number": number, "name": name, "file": file, "rate": round(rate, 2),
                            "loop": wave["loop"] and wave["loop"][:2], **info,
                            **{k: sound[k] for k in ("volume", "pan", "attack_us", "decay_us", "release_us",
                                                     "attack_volume", "decay_volume")}})
            if only in (None, number):
                if sound["wave"] not in pcm:
                    pcm[sound["wave"]] = decode_wave(wave, self.parts["sound_tbl"])
                self.write(f"sounds/{file}", wav(pcm[sound["wave"]], round(rate), wave["loop"]))
        if only is None:
            ids = [{"id": i, "name": name, "sample": n, "file": samples[n - 1]["file"] if n else None,
                    "volume": volume, "min_volume": low, "pitch_percent": pitch, "range": reach, "priority": priority,
                    "rate": round(samples[n - 1]["rate"] * pitch / 100, 2) if n else None}
                   for i, (name, (n, volume, low, pitch, reach, priority))
                   in enumerate(zip(self.sound_names, sound_table(self.assets)))]
            self.write("sounds/sounds.json", {"output_rate": RATE, "samples": samples, "ids": ids})

    def music(self, only=None):
        instruments, waves = parse_bank(self.parts["sequence_ctl"])
        mix, facts = self.parts["sequence_mix"], []
        for number, data in enumerate(sequences(self.assets)):
            if only in (None, number):
                name = f"{number:02}_{slug(self.tunes[number])}"
                midi, info = midi_file(data, self.tunes[number], instruments)
                self.write(f"music/{name}.mid", midi)
                volume, tempo, reverb = mix[number * 3:number * 3 + 3]
                facts.append({"id": number, "name": self.tunes[number], "file": name + ".mid", "volume": volume,
                              "table_tempo_bpm": tempo, "reverb": reverb, **info})
        if only is None:
            self.write("music/sequences.json", facts)
            self.instruments(instruments, waves)

    def instruments(self, instruments, waves):
        pcm, files = {}, {}
        for program, instrument in enumerate(instruments):
            for n, s in enumerate(instrument["sounds"]):
                offset = s["wave"]
                if offset not in pcm:
                    pcm[offset] = decode_wave(waves[offset], self.parts["sequence_tbl"])
                    files[offset] = f"{program:03}_{n:02}.wav"
                    self.write(f"instruments/{files[offset]}",
                               wav(pcm[offset], RATE, waves[offset]["loop"], s["key_base"], -s["detune"]))
        self.write("instruments/dkr.sf2", soundfont(instruments, waves, pcm))
        self.write("instruments/instruments.json", {"output_rate": RATE, "instruments": [
            {"program": p, **{k: v for k, v in i.items() if k != "sounds"},
             "sounds": [{"file": files[s["wave"]], "loop": waves[s["wave"]]["loop"] and waves[s["wave"]]["loop"][:2],
                         **{k: v for k, v in s.items() if k != "wave"}} for s in i["sounds"]]}
            for p, i in enumerate(instruments)]})


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("command", choices=["extract"])
    p.add_argument("version", choices=VERSIONS)
    p.add_argument("--sounds", action="store_true")
    p.add_argument("--music", action="store_true")
    p.add_argument("--id", type=int)
    a = p.parse_args()
    both = a.sounds == a.music
    x = Extractor(a.version)
    if a.id is None:
        for folder in ["sounds"] * (both or a.sounds) + ["instruments", "music"] * (both or a.music):
            shutil.rmtree(x.base / folder, ignore_errors=True)
    if both or a.sounds:
        x.sounds(a.id)
    if both or a.music:
        x.music(a.id)
    print(f"{a.version}: {x.count} files in {x.base.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
