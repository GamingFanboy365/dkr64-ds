"""Tests for tools/audio.py. Those that need a ROM are skipped when baseroms/<version>.z64 is missing."""
import io
import math
import random
import struct
import sys
import unittest
import wave
from array import array
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import audio  # noqa: E402
from assets import AUDIO_PARTS, Assets, audio_names, sequences  # noqa: E402
from versions import VERSIONS  # noqa: E402

BOOK = (0, 0, 0, 0, 0, 0, 0, 0, 1900, 1762, 1635, 1517, 1407, 1305, 1211, 1123)   # first order, 0.928


def reference_decode(data, books):
    """VADPCM straight from the definition, one sample at a time."""
    out = [0, 0]
    for pos in range(0, len(data), 9):
        scale, book = data[pos] >> 4, books[data[pos] & 15]
        residuals = [((n ^ 8) - 8) << scale for b in data[pos + 1:pos + 9] for n in (b >> 4, b & 15)]
        for group in residuals[:8], residuals[8:]:
            old = out[-2:]
            for i in range(8):
                total = book[i] * old[0] + book[8 + i] * old[1] + group[i] * 2048
                total += sum(book[8 + i - 1 - k] * group[k] for k in range(i))
                out.append(min(max(total >> 11, -32768), 32767))
    return out[2:]


def encode(samples, book):
    """Greedy VADPCM encoder for a first order book: the smallest scale that fits, each sample in turn."""
    out, last = b"", 0
    for at in range(0, len(samples), 16):
        for scale in range(13):
            nibbles, now, fits = [], last, True
            for want in samples[at:at + 16]:
                guess = now * book[8] / 2048
                n = round((want - guess) / (1 << scale))
                fits &= -8 <= n <= 7
                n = min(max(n, -8), 7)
                nibbles.append(n & 15)
                now = min(max(guess + (n << scale), -32768), 32767)
            if fits:
                break
        out += bytes([scale << 4]) + bytes(a << 4 | b for a, b in zip(nibbles[::2], nibbles[1::2]))
        last = now
    return out


def read_midi(data):
    """Strict standard MIDI reader -> (division, [(end tick, events)]). Raises on anything irregular."""
    magic, size, form, count, division = struct.unpack_from(">4sIHHH", data)
    assert (magic, size, form) == (b"MThd", 6, 1) and division
    pos, tracks = 14, []
    for _ in range(count):
        magic, size = struct.unpack_from(">4sI", data, pos)
        assert magic == b"MTrk"
        pos, stop, tick, events, ended = pos + 8, pos + 8 + size, 0, [], False

        def quantity():
            nonlocal pos
            value = 0
            for _ in range(4):
                pos += 1
                value = value << 7 | data[pos - 1] & 0x7F
                if data[pos - 1] < 0x80:
                    return value
            raise AssertionError("quantity longer than 4 bytes")
        while pos < stop:
            assert not ended, "data behind the end of the track"
            tick += quantity()
            status = data[pos]
            pos += 1
            if status == 0xFF:
                kind = data[pos]
                pos += 1
                size = quantity()
                events.append((tick, "meta", kind, data[pos:pos + size]))
                pos += size
                ended = kind == 0x2F
            else:
                assert 0x80 <= status < 0xF0, "bad status"
                size = 1 if status >> 4 in (0xC, 0xD) else 2
                body = tuple(data[pos:pos + size])
                assert max(body) < 0x80, "bad data byte"
                events.append((tick, status, *body))
                pos += size
        assert ended and pos == stop
        tracks.append((tick, events))
    assert pos == len(data)
    return division, tracks


def notes_of(events):
    """[(tick, channel, key, velocity, duration)]; notes end in the order in which they started."""
    out, sounding = [], {}
    for tick, status, *body in events:
        if status == "meta":
            continue
        if status >> 4 == 9:
            assert body[1], "note on with velocity 0"
            sounding.setdefault((status & 15, body[0]), []).append(len(out))
            out.append([tick, status & 15, *body, None])
        elif status >> 4 == 8:
            note = out[sounding[status & 15, body[0]].pop(0)]
            note[4] = tick - note[0]
    assert not any(sounding.values()), "note without an end"
    return [tuple(n) for n in out]


def sequence(*tracks, division=384):
    """Compressed MIDI file from raw track data."""
    offsets, body = [], b""
    for t in tracks:
        offsets.append(68 + len(body))
        body += t
    return struct.pack(">17I", *offsets, *[0] * (16 - len(tracks)), division) + body


def instrument(**changes):
    sound = dict(wave=0, pan=64, volume=127, attack_us=1, decay_us=-1, release_us=3200, attack_volume=127,
                 decay_volume=127, velocity_min=0, velocity_max=127, key_min=0, key_max=127, key_base=60, detune=0)
    return dict(volume=127, pan=64, bend_range=200, sounds=[sound | changes])


class Synthetic(unittest.TestCase):
    def test_decoder_matches_the_definition(self):
        rng = random.Random(1)
        books = [BOOK, [rng.randrange(-2200, 2200) for _ in range(16)]]
        data = b"".join(bytes([rng.randrange(13) << 4 | rng.randrange(2)]) + rng.randbytes(8) for _ in range(300))
        self.assertEqual(list(audio.decode_adpcm(data, books)), reference_decode(data, books))

    def test_sine_round_trip(self):
        pcm = [round(12000 * math.sin(i / 9)) for i in range(1600)]
        out = audio.decode_adpcm(encode(pcm, BOOK), [BOOK])
        noise = sum((a - b) ** 2 for a, b in zip(pcm, out)) / sum(a * a for a in pcm)
        self.assertEqual(len(out), 1600)
        self.assertGreater(-10 * math.log10(noise), 25)

    def test_wav(self):
        data = audio.wav(array("h", range(-50, 50)), 16000, (10, 90, -1), 60, -130)
        with wave.open(io.BytesIO(data)) as w:
            self.assertEqual((w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()), (1, 2, 16000, 100))
            self.assertEqual(struct.unpack("<100h", w.readframes(100)), tuple(range(-50, 50)))
        smpl = struct.unpack_from("<15I", data, data.index(b"smpl") + 8)
        self.assertEqual(smpl[3], 58)                                  # 60 - 1.30 = 58 + 0.70
        self.assertAlmostEqual(smpl[4] / 2 ** 32, 0.7, 6)
        self.assertEqual((smpl[7], smpl[11], smpl[12], smpl[14]), (1, 10, 89, 0))

    def test_compressed_midi(self):
        phrase = bytes((0x90, 60, 100, 48, 48, 62, 101, 48, 48, 64, 102, 0x81, 0x00))   # running status, 2 byte length
        track = b"\0\xFF\x51\x07\xA1\x20" + b"\0\xC0\x01" + b"\0" + phrase
        track += b"\x60\xE0\x00\xFE\xFE\0"                             # an escaped FE that is not a valid data byte
        track += b"\xFE" + struct.pack(">HB", len(track) - 10, len(phrase)) + b"\x30\xFF\x2F"
        _, [(number, events)] = audio.parse_sequence(sequence(track))
        self.assertEqual(number, 0)
        notes = [e for e in events if e[1] == "note"]
        self.assertEqual(notes[:3], [(0, "note", 0, 60, 100, 48), (48, "note", 0, 62, 101, 48),
                                     (96, "note", 0, 64, 102, 128)])
        self.assertEqual([(t - 192, *rest) for t, *rest in notes[3:]], notes[:3])
        self.assertIn((192, "midi", 0xE0, 0, 0xFE), events)
        self.assertEqual(events[-1], (336, "end"))

    def test_loops(self):
        def loop(count, body):
            return b"\0\xFF\x2E\0\xFF" + body + b"\x60\xFF\x2D" + bytes((count, count)) \
                + struct.pack(">I", len(body) + 9)
        note = b"\0\x90\x3C\x64\x10"
        finite = loop(2, note) + b"\0\xFF\x2F"
        endless = loop(0xFF, note + b"\x60\x3E\x64\x10")
        shorter = loop(0xFF, b"\0\x92\x40\x64\x7F")
        midi, facts = audio.midi_file(sequence(finite), "t", [instrument()])
        self.assertEqual([n[0] for n in notes_of(read_midi(midi)[1][0][1])], [0, 96, 192])
        self.assertIsNone(facts["loop"])
        midi, facts = audio.midi_file(sequence(finite, endless), "t", [instrument()])
        self.assertEqual((facts["ticks"], facts["tracks"][1]["loop"]), (288, [0, 192]))
        midi, facts = audio.midi_file(sequence(endless, shorter), "t", [instrument()])
        division, tracks = read_midi(midi)
        self.assertEqual({end for end, _ in tracks}, {96 + 127})       # the last note rings past the loop end
        self.assertEqual([n[0] for n in notes_of(tracks[1][1])], [0, 96])
        self.assertEqual([(e[0], *e[2:]) for e in tracks[0][1] if e[1] == 0xB0 and e[2] > 115],
                         [(0, 116, 0), (192, 117, 127)])

    def test_bank(self):
        env, key = struct.pack(">3iBBH", 1, -1, 5000, 127, 100, 0), struct.pack(">5BbH", 0, 127, 12, 72, 60, -7, 0)
        book = struct.pack(">II16h", 2, 1, *BOOK)
        loop = struct.pack(">IIi16h", 16, 32, -1, *range(16)) + bytes(4)
        head = 8 + 16 + 20 + 16
        at = [head, head + 16, head + 24, head + 24 + 40, head + 24 + 40 + 48]
        ctl = struct.pack(">HHI", 0x4231, 1, 8) + struct.pack(">HBBIII", 1, 0, 0, 22050, 0, 24)
        ctl += struct.pack(">12BhHI", 127, 64, 5, *[0] * 9, 200, 1, 44) + struct.pack(">IIIBBH", at[0], at[1], at[4], 64, 90, 0)
        ctl += env + key + book + loop + struct.pack(">IIBBHII", 0, 27, 0, 0, 0, at[3], at[2])
        [inst], waves = audio.parse_bank(ctl)
        [sound] = inst["sounds"]
        self.assertEqual((sound["key_min"], sound["key_max"], sound["key_base"], sound["detune"]), (12, 72, 60, -7))
        self.assertEqual((sound["volume"], sound["decay_volume"], inst["bend_range"]), (90, 100, 200))
        w = waves[sound["wave"]]
        self.assertEqual((w["loop"], w["state"], w["book"]), ((16, 32, -1), tuple(range(16)), [BOOK]))
        pcm = audio.decode_wave(w, bytes(27))
        self.assertEqual(len(pcm), 48)
        check_soundfont(self, audio.soundfont([inst], waves, {sound["wave"]: pcm}), 1)


def check_soundfont(test, data, count):
    """Walk the chunks of an SF2 file and check that every index is in range."""
    def walk(pos, stop):
        while pos < stop:
            tag, size = struct.unpack_from("<4sI", data, pos)
            if tag in (b"RIFF", b"LIST"):
                yield from walk(pos + 12, pos + 8 + size)
            else:
                yield tag.decode(), data[pos + 8:pos + 8 + size]
            pos += 8 + size + (size & 1)
        test.assertEqual(pos, stop)
    c = dict(walk(0, len(data)))
    rows = {k: list(struct.iter_unpack(f, c[k])) for k, f in dict(
        phdr="<20s3H3I", pbag="<HH", pgen="<HH", inst="<20sH", ibag="<HH", imod="<HHhHH", igen="<HH",
        shdr="<20s5IBbHH").items()}
    test.assertEqual(len(rows["phdr"]), 2 * count + 1)
    test.assertEqual(rows["phdr"][-1][3], len(rows["pbag"]) - 1)
    test.assertEqual(rows["inst"][-1][1], len(rows["ibag"]) - 1)
    test.assertEqual(rows["ibag"][-1], (len(rows["igen"]) - 1, len(rows["imod"]) - 1))
    # velocity and channel volume (controller 7) are made linear; any other controller would silence the bank
    test.assertEqual({m[0] for m in rows["imod"][:-1]}, {0x0502, 0x0587})
    for (_, first), (_, last) in zip(rows["inst"], rows["inst"][1:]):
        for (a, _), (b, _) in zip(rows["ibag"][first:last], rows["ibag"][first + 1:last + 1]):
            if zone := rows["igen"][a:b]:
                test.assertIn(zone[0][0], (43,))                       # the key range has to come first
                test.assertEqual(zone[-1][0], 53)                      # and the sample last
                test.assertLess(zone[-1][1], len(rows["shdr"]) - 1)
    for _, start, end, loop, loop_end, rate, *_ in rows["shdr"][:-1]:
        test.assertTrue(start <= loop <= loop_end <= end <= len(c["smpl"]) // 2 - 46)
        test.assertEqual(rate, audio.RATE)


def rom_tests(version):
    class RomTests(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.assets = Assets(version)
            cls.parts = dict(zip(AUDIO_PARTS, cls.assets.entries("audio")))

        def test_samples(self):
            for name in "sequence", "sound":
                instruments, waves = audio.parse_bank(self.parts[name + "_ctl"])
                looped = [w for w in waves.values() if w["loop"]]
                plain = [w for w in waves.values() if not w["loop"]]
                for w in looped + plain[::8]:
                    pcm = audio.decode_wave(w, self.parts[name + "_tbl"])   # also checks the loop bounds
                    if w["state"]:   # the ROM has the decoded frame of the loop start, without clipping
                        at = w["loop"][0] & ~15
                        frame = tuple(pcm[at:at + 16])
                        self.assertTrue(frame == w["state"] or max(map(abs, pcm[:at + 16])) >= 32767)
                        self.assertLess(max(abs(a - b) for a, b in zip(frame, w["state"])), 300)
            self.assertEqual(len(instruments[0]["sounds"]), len(audio_names(self.assets)[2]))
            links = {audio.sfx_params(s)["next"] for s in instruments[0]["sounds"]}
            self.assertLessEqual(max(links), len(instruments[0]["sounds"]))

        def test_music(self):
            instruments, _ = audio.parse_bank(self.parts["sequence_ctl"])
            for data, name in zip(sequences(self.assets), audio_names(self.assets)[1]):
                with self.subTest(name):
                    midi, facts = audio.midi_file(data, name, instruments)
                    division, tracks = read_midi(midi)
                    source = audio.parse_sequence(data)
                    self.assertEqual((division, len(tracks)), (source[0], len(source[1])))
                    self.assertEqual(len({end for end, _ in tracks}), 1)
                    for (_, out), (n, events), t in zip(tracks, source[1], facts["tracks"]):
                        notes = notes_of(out)
                        want = [(e[0], *e[2:]) for e in events if e[1] == "note"]
                        ends = lambda some: sorted((c, k, at + length) for at, c, k, _, length in some)
                        # of two equal keys the older one ends first, in MIDI as in the game's player
                        self.assertEqual([x[:4] for x in notes[:len(want)]], [x[:4] for x in want])
                        if len(notes) == len(want):
                            self.assertEqual(ends(notes), ends(want))
                        self.assertEqual(t["notes"], len(notes))
                        self.assertEqual({s & 15 for _, s, *_ in out if s != "meta"} - {n}, set())
    return unittest.skipUnless((ROOT / "baseroms" / f"{version}.z64").exists(), "no ROM")(RomTests)


for _version in VERSIONS:
    globals()[f"Rom_{_version}"] = rom_tests(_version)


if __name__ == "__main__":
    unittest.main()
