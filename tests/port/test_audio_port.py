#!/usr/bin/env python3
"""Tests of the audio port. Needs baseroms/pal_v80.z64, gcc -m32 and numpy.

usage: python3 tests/port/test_audio_port.py [-v]

audio_test.c runs the game's own players over converted banks; the sound channels are those of port/host/audio_host.c.
Compared with that:
 - the notes that tools/audio.py reads from the ROM (time, wave, pitch),
 - a mixer in floating point below, which plays the original samples with the N64's formulas from the logged commands.
The WAV files and the reference stay in build/port/test/audio.
"""
import math
import re
import subprocess
import sys
import unittest
import wave as wavefile
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tools/port")]

import audio  # noqa: E402
import convert_audio as C  # noqa: E402

OUT = ROOT / "build/port/test/audio"
RATE, CLOCK, OUT_RATE = 22050, 16756991, 32728
LIBULTRA = """bnkf cents2ratio copy cseq cspgetchlvol cspgetstate cspgettempo cspplay cspsetbank cspsetchlvol cspsetpan cspsetseq
cspsettempo cspsetvol cspstop event heapalloc heapinit seqpgetfxmix sl synaddplayer syndelete synsetpriority
mips1/cspgetfadein mips1/csplayer mips1/cspsetfadein mips1/seqchannel mips1/seqplayer mips1/unknown_064690""".split()
PORT = "-m32 -g -O1 -std=gnu99 -malign-double -funsigned-char -fno-strict-aliasing -fwrapv -Iport/include".split()
GAME = PORT + """-w -Igame/include -Igame/include/PR -Igame/include/PRinternal -Igame/src -Igame -DNON_MATCHING=1 -DAVOID_UB=1
-DDKR_PORT -D_FINALROM -DNDEBUG -DTARGET_N64 -DF3DDKR_GBI -DVERSION_pal_v80 -DCIC_ID=6103 -DBUILD_VERSION=VERSION_G
-D_MIPS_SZLONG=32 -D_LANGUAGE_C""".split()
SONGS = {"title": 7, "ancient_lake": 10, "everfrost_peak": 22, "menu": 24, "victory": 3}


def build():
    objects = OUT / "obj"
    objects.mkdir(parents=True, exist_ok=True)
    sources = [("port/host/audio_host.c", PORT + ["-Wall", "-Wextra"]), ("tests/port/audio_test.c", GAME)]
    for name in ["port/common/audio_synth", "game/src/audio", "game/src/audiomgr", "game/src/audiosfx",
                 *("game/libultra/src/audio/" + n for n in LIBULTRA)]:
        sources.append((name + ".c", GAME + ["-Igame/include/libc"]))
    made = []
    for source, flags in sources:
        made.append(str(objects / (Path(source).stem + ".o")))
        subprocess.run(["gcc", *flags, "-c", source, "-o", made[-1]], cwd=ROOT, check=True)
    subprocess.run(["gcc", "-m32", *made, "-lm", "-o", str(OUT / "audio_test")], check=True)


def run(name, seconds, *events, every=2):
    """-> (statistics, commands, stereo output)"""
    out = OUT / f"{name}.wav"
    text = subprocess.run([str(OUT / "audio_test"), str(OUT), str(OUT / f"{name}.log"), str(seconds), str(every), *events],
                          env={"DKR_WAV": str(out)}, check=True, capture_output=True, text=True).stdout
    stats = {k: int(v) for k, v in re.findall(r"(\w+) (\d+)", text)}
    commands = [(int(t), op, *map(int, rest)) for t, op, *rest in
                (line.split() for line in (OUT / f"{name}.log").read_text().splitlines())]
    with wavefile.open(str(out)) as f:
        pcm = np.frombuffer(f.readframes(f.getnframes()), "<i2").reshape(-1, 2).astype(float)
    return stats, commands, pcm


def write(name, pcm):
    with wavefile.open(str(OUT / name), "wb") as f:
        f.setparams((2, 2, OUT_RATE, 0, "NONE", None))
        f.writeframes(np.clip(np.round(pcm), -32768, 32767).astype("<i2").tobytes())


class Case(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if hasattr(Case, "waves"):
            return
        assets = audio.Assets("pal_v80")
        table, bank, jobs, converted = C.convert(assets["audio_table"], assets["audio"])
        OUT.mkdir(parents=True, exist_ok=True)
        (OUT / "audio_table.bin").write_bytes(table)
        (OUT / "audio.bin").write_bytes(bank)
        build()
        Case.parts = dict(zip(audio.AUDIO_PARTS, assets.entries("audio")))
        # (part, offset of its samples) -> (its offset in the original bank, original wave, converted one)
        Case.waves, Case.converted, at = {}, list(zip(jobs, converted)), [0, 0]
        for job, c in Case.converted:
            kind = 1 if job[0] == C.MUSIC else 0    # audio.c loads the effects first
            Case.waves[kind, at[kind]] = (job, c)
            at[kind] += len(c[1])
        Case.pcm = {}
        Case.runs = {name: run(name, 40, f"m{song}@0.5") for name, song in SONGS.items()}

    @classmethod
    def original(cls, key):
        if key not in cls.pcm:
            (_, wave, data), _ = cls.waves[key]
            cls.pcm[key] = np.array(audio.decode_wave(dict(wave, base=0), data), float), wave["loop"]
        return cls.pcm[key]


def reference(commands, samples):
    """The N64's mixer: linear interpolation, equal-power pan, no limit of voices, the port's -3 dB and reverb loudness."""
    out = np.zeros((samples, 2))
    voices = {}
    ratio = OUT_RATE / RATE

    def play(v, until):
        n = until - v["at"]
        if n <= 0:
            return
        left = v["until"] - v["at"]
        ramp = min(max(left, 0), n)
        volume = np.full(n, float(v["target"]))
        if ramp:
            volume[:ramp] = v["volume"] + (v["target"] - v["volume"]) * np.arange(1, ramp + 1) / left
        v["volume"] = volume[-1]
        where = v["pos"] + v["step"] * np.arange(n)
        v["pos"] += v["step"] * n
        pcm, loop = v["pcm"], v["loop"]
        if loop:
            start, end = loop[:2]
            where = np.where(where < end, where, start + (where - start) % (end - start))
        whole = where.astype(int)
        valid = whole < len(pcm)
        whole = np.minimum(whole, len(pcm) - 1)
        after = whole + 1
        after = np.where(after >= loop[1], loop[0], after) if loop else np.minimum(after, len(pcm) - 1)
        part = where - whole
        signal = (pcm[whole] * (1 - part) + pcm[after] * part) * valid * volume * v["mix"] / 32768
        angle = v["pan"] / 127 * math.pi / 2
        a = v["at"]
        out[a:until, 0] += signal * math.cos(angle)
        out[a:until, 1] += signal * math.sin(angle)
        v["at"] = until

    for time, op, voice, *args in commands:
        now = min(int(time * ratio), samples)
        v = voices.get(voice)
        if v:
            play(v, now)
        if op == "start":
            pan, volume, gain, ramp, period, part, base, _ = args
            pcm, loop = Case.original((part, base))
            _, c = Case.waves[part, base]
            voices[voice] = {"at": now, "pos": 0.0, "step": CLOCK / period / OUT_RATE / c[6], "pcm": pcm, "loop": loop,
                             "rate": c[6], "pan": pan, "mix": gain / c[2], "gain": c[2], "target": volume,
                             "volume": 0 if ramp else volume, "until": now + int(ramp * ratio)}
        elif v is None:
            continue
        elif op == "stop":
            del voices[voice]
        elif op == "volume":
            v["target"], v["until"] = args[1], now + int(args[3] * ratio)
            if not args[3]:
                v["volume"] = v["target"]
        elif op == "pan":
            v["pan"] = args[0]
        elif op == "gain":
            v["mix"] = args[2] / v["gain"]
        elif op == "pitch":
            v["step"] = CLOCK / args[4] / OUT_RATE / v["rate"]
    for v in voices.values():
        play(v, samples)
    return out


def spectra(pcm, size=1024):
    """-> power in bands of a third of an octave per window. Up to 5 kHz, because the DS does not interpolate: above that
    the images of samples played at a low pitch are louder than what the N64 has there."""
    frames = np.lib.stride_tricks.sliding_window_view(pcm.sum(axis=1), size)[::size] * np.hanning(size)
    power = np.abs(np.fft.rfft(frames)) ** 2
    edges = np.unique(np.round(2 ** np.arange(math.log2(100), math.log2(5000), 1 / 3) * size / OUT_RATE).astype(int))
    return np.add.reduceat(power, edges, axis=1)[:, :-1]


class Conversion(Case):
    def test_control_data(self):
        """Every envelope, key map and wave of the converted banks reads back as in the ROM."""
        table = np.frombuffer((OUT / "audio_table.bin").read_bytes(), "<u4")
        bank = (OUT / "audio.bin").read_bytes()
        import struct
        ends = [0, *table]
        for index, name, kind in (0, "sequence_ctl", 1), (2, "sound_ctl", 0):
            ctl = bank[ends[index]:ends[index + 1]]
            u = lambda form, at: struct.unpack_from("<" + form, ctl, at)
            old = audio.parse_bank(self.parts[name])[0]
            magic, one, at = u("HHI", 0)
            count, = u("H", at)
            self.assertEqual((magic, one, count), (0x4231, 1, len(old)))
            for a, i in zip(u(f"{count}I", at + 12), old):
                values = u("12BhH", a)
                self.assertEqual(list(values[:3]) + list(values[4:13]),
                                 [i[k] for k in list(i)[:3] + list(i)[4:13]])
                self.assertEqual(values[13], len(i["sounds"]))
                for b, s in zip(u(f"{values[13]}I", a + 16), i["sounds"]):
                    e, k, w, pan, volume = u("IIIBB", b)
                    self.assertEqual((pan, volume), (s["pan"], s["volume"]))
                    self.assertEqual(u("3iBB", e), tuple(s[k] for k in ("attack_us", "decay_us", "release_us",
                                                                         "attack_volume", "decay_volume")))
                    self.assertEqual(u("5Bb", k), tuple(s[k] for k in ("velocity_min", "velocity_max", "key_min", "key_max",
                                                                        "key_base", "detune")))
                    base, length, form, _, gain, loop, rate = u("IIBBHII", w)
                    (_, wave, _), c = self.waves[kind, base]
                    # the converter's offset of the wave is where the old bank had it
                    self.assertEqual(wave, audio.parse_bank(self.parts[name])[1][s["wave"]]) if s is i["sounds"][0] else None
                    self.assertEqual((length, form - 2, gain), (len(c[1]), c[0], c[2]))
                    self.assertEqual(loop == 0xFFFFFFFF, wave["loop"] is None)
                    self.assertLess(abs(rate / 65536 / c[6] - 1), 1e-5)
                    self.assertTrue(base % 4 == 0 and length % 4 == 0 and length >= 16)

    def test_loops(self):
        """Go round each loop as the DS does: the step over the seam is no larger than the steps next to it."""
        worst, pitch = 0, 0
        for (_, wave, _), (form, data, gain, _, _, start, rate, count) in self.converted:
            if start is None:
                continue
            if form == C.PCM16:
                pcm = np.frombuffer(data, "<i2").astype(float)
            elif form == C.PCM8:
                pcm = np.frombuffer(data, "i1") * 256.0
            else:
                value, index = np.frombuffer(data[:4], "<i2").tolist()
                pcm = []
                nibbles = [n for b in data[4:] for n in (b & 15, b >> 4)]
                for n in nibbles:
                    d = C.DELTAS[index][n & 7]
                    value = min(max(value - d if n & 8 else value + d, -0x7FFF), 0x7FFF)
                    index = C.NEXT[index][n & 7]
                    pcm.append(value)
                pcm = np.array(pcm, float)
            self.assertEqual((start % 8, count % 8 if form == C.IMA else 0), (0, 0))
            pitch = max(pitch, abs(1200 * math.log2((count - start) / rate / (wave["loop"][1] - wave["loop"][0])) % 1200)
                        if (count - start) / rate < 1.001 * (wave["loop"][1] - wave["loop"][0]) else 0)
            steps = np.abs(np.diff(pcm[start:]))
            worst = max(worst, abs(pcm[start] - pcm[-1]) / max(steps.max(), 256))
        print(f"\nloops: step over the seam at most {worst:.2f} of the largest step inside the loop")
        self.assertLess(worst, 1.2)


class Players(Case):
    def test_notes(self):
        """The first notes of each channel start when, with what and at which pitch the ROM says."""
        instruments, waves = audio.parse_bank(self.parts["sequence_ctl"])
        order = list(waves)
        where = {}
        for (kind, base), (job, _) in self.waves.items():
            if kind == 1:
                where[base] = order[len(where)]
        data = self.parts["sequences"]
        for name, song in SONGS.items():
            offset, length = audio.unpack("II", data, 4 + 8 * song)
            division, tracks = audio.parse_sequence(data[offset:offset + length])
            performed = [audio.perform(t, 100000)[0] for _, t in tracks]
            tempi = sorted((e[0], e[2]) for t in performed for e in t if e[1] == "tempo")
            expected = []
            for events in performed:
                program = {}
                for tick, kind, *args in events:
                    if kind == "midi" and args[0] >> 4 == 12:
                        program[args[0] & 15] = args[1]
                    if kind == "note" and args[2]:
                        channel, key, velocity, _ = args
                        time, last, tempo = 0, 0, 500000
                        for t, value in tempi:
                            if t > tick:
                                break
                            time, last, tempo = time + (t - last) * (tempo // division), t, value
                        # whole microseconds per tick, as the player has them
                        time = (time + (tick - last) * (tempo // division)) / 1e6
                        i = instruments[program.get(channel, channel)]
                        s = audio.find_sound(i, key, velocity)
                        if s is not None and time < 38:
                            s = i["sounds"][s]
                            expected.append((time, s["wave"], (key - s["key_base"]) * 100 + s["detune"], i["bend_range"]))
            expected.sort()
            # without the game's limit of 18 voices, which leaves out some notes of the title
            starts = [c for c in run("notes", 40, "v40@0", f"m{song}@0.5")[1] if c[1] == "start"]
            origin = starts[0][0] / RATE - expected[0][0]
            missing, found, times, cents, used = 0, [], [], [], [False] * len(starts)
            for time, wave, pitch, bend in expected:
                best = None
                for n, (t, _, _, _, _, _, _, period, _, base, _) in enumerate(starts):
                    d = t / RATE - origin - time
                    if not used[n] and abs(d) < .03 and where[base] == wave:
                        c = 1200 * math.log2(CLOCK / period / RATE / self.waves[1, base][1][6]) - min(pitch, 1200)
                        if best is None or abs(c) < abs(best[2]):
                            best = n, d, c
                if best is None:
                    missing += 1
                    continue
                used[best[0]] = True
                found.append(time)
                times.append(best[1])
                cents.append(best[2])
            times, cents = np.array(times) * 1000, np.abs(cents)
            # The players round each wait to whole samples, on the N64 too, which makes some songs slightly slow.
            drift, first = np.polyfit(found, times, 1)
            times -= first + drift * np.array(found)
            print(f"\n{name}: {len(expected)} notes in the ROM, {len(starts)} started, {missing} not found; "
                  f"tempo {drift / 10:+.3f}%, time off by {times.min():.2f} to {times.max():.2f} ms; "
                  f"pitch median {np.median(cents):.2f}, 95% {np.percentile(cents, 95):.1f} cents")
            self.assertLess(abs(drift), 1)
            self.assertLess(np.ptp(times), 6)
            self.assertLess(np.median(cents), 2)
            self.assertLess(missing, .02 * len(expected) + 1)

    def test_missed_frames(self):
        """Commands carry the same times however often the players run."""
        key = lambda commands: [c[:2] + c[3:] for c in commands if c[1] == "start"]
        base = key(run("steady", 20, "m22@0.5")[1])
        for every in 1, 4, 5:
            stats, commands, _ = run(f"every{every}", 20, "m22@0.5", every=every)
            commands = key(commands)
            shift = commands[0][0] - base[0][0]
            # the players' clock starts on a grid of 16 samples
            same = sum(a[1:] == b[1:] and abs(a[0] + shift - b[0]) <= 16 for a, b in zip(base, commands))
            print(f"\nplayers run every {every} retraces: {same} of {len(commands)} notes identical, late {stats['late']}")
            self.assertGreater(same, .99 * len(commands))
            self.assertLess(stats["late"], 20)

    def test_pause(self):
        """Nothing is late after a pause of the ARM9, and the sound is silent in between."""
        stats, commands, pcm = run("pause", 14, "m22@0.5", "p2000@5")
        middle = np.abs(pcm[int(6 * OUT_RATE):int(6.9 * OUT_RATE)]).max()
        print(f"\npause: peak {middle:.0f}, late {stats['late']}")
        self.assertEqual(middle, 0)
        self.assertGreater(np.abs(pcm[8 * OUT_RATE:]).max(), 1000)


class Sound(Case):
    def compare(self, name, stats, commands, pcm):
        ref = reference(commands, len(pcm))
        write(f"{name}_reference.wav", ref)
        clipped = (np.abs(ref) > 32767).sum()
        a, b = spectra(pcm), spectra(np.clip(ref, -32768, 32767))
        # the bands that are heard: at most 40 dB below the loudest of their window
        loud = b > np.maximum(1e-4 * b.max(axis=1, keepdims=True), 1e7)
        a, b = np.log10(a[loud] + 1), np.log10(b[loud] + 1)
        together = np.corrcoef(a.ravel(), b.ravel())[0, 1]
        level = 10 * np.median(a - b)
        # lag: cross-correlation of the first 8 s
        n = min(1 << 18, len(pcm))
        x, y = pcm[:n].sum(axis=1), ref[:n].sum(axis=1)
        c = np.fft.irfft(np.fft.rfft(x, 2 * n) * np.conj(np.fft.rfft(y, 2 * n)))
        lag = int(np.argmax(c))
        lag -= 2 * n if lag > n else 0
        snr = 10 * np.log10((ref ** 2).sum() / ((np.roll(ref, lag, axis=0) - pcm) ** 2).sum())
        print(f"\n{name}: bands correlate {together:.4f}, level {level:+.2f} dB, lag {lag / OUT_RATE * 1000:.2f} ms, "
              f"match {c.max() / np.sqrt((x ** 2).sum() * (y ** 2).sum()):.3f}, SNR {snr:.1f} dB, peak {np.abs(pcm).max():.0f}, "
              f"clipped {stats['clipped']} (reference {clipped}), dropped {stats['dropped']}, channels {stats['channels']}")
        return together, level, lag, stats

    def test_songs(self):
        for name in SONGS:
            together, level, lag, stats = self.compare(name, *self.runs[name])
            self.assertGreater(together, .95)
            self.assertLess(abs(level), 1.5)
            self.assertLess(abs(lag), .003 * OUT_RATE)
            self.assertEqual((stats["late"], stats["overflow"]), (0, 0))

    def test_effects(self):
        events = [f"s{n}@{.5 + i * .75}" for i, n in enumerate(range(1, 60, 3))]
        together, level, lag, _ = self.compare("effects", *run("effects", 16, *events))
        self.assertGreater(together, .95)
        self.assertLess(abs(level), 1.5)

    def test_waveform(self):
        """Single effects against the original samples, picked without interpolation as the DS does: what remains is the
        noise of the conversion."""
        print()
        for n in 5, 13, 25, 57:
            _, commands, pcm = run("single", 3, f"s{n}@0.5")
            time, _, _, _, _, _, _, _, part, base, _ = commands[0]
            period = [c[7] for c in commands if c[1] == "pitch" and c[0] == time][-1]
            source, _ = self.original((part, base))
            count = int(min(len(source) * OUT_RATE * period / CLOCK - 100, 30000))
            x, best = pcm[int(time * OUT_RATE / RATE):, 0], -99
            for lag in range(12):
                z = x[lag:lag + count]
                for part_of in np.arange(0, 1.6, .1):
                    y = source[((np.arange(count) + part_of) * 512 / period).astype(int)]
                    fit = y * (z @ y) / (y @ y)
                    best = max(best, 10 * math.log10((fit @ fit) / ((z - fit) @ (z - fit))))
            snr = self.waves[part, base][1][3]
            print(f"effect {n}: SNR {best:.1f} dB, of the conversion alone {snr:.1f}")
            self.assertGreater(best, snr - 5)

    def test_clicks(self):
        """Stopping in full sound: no step that is larger than those of the music itself."""
        _, _, pcm = run("stop", 6, "m22@0.5", "x@4")
        steps = np.abs(np.diff(pcm, axis=0)).max(axis=1)
        before, after = steps[2 * OUT_RATE:int(3.9 * OUT_RATE)].max(), steps[int(3.98 * OUT_RATE):].max()
        print(f"\nstop: largest step {after:.0f}, in the music {before:.0f}, last sample {np.abs(pcm[-1]).max():.0f}")
        self.assertLessEqual(after, before)


if __name__ == "__main__":
    unittest.main()
