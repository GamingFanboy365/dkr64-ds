# Audio formats

How the music, instruments and sound effects are stored, and how `tools/audio.py` turns them into standard files.
Everything here holds for all five builds unless a build is named: bank 39 is identical in them except for the priority
of two sound ids (see [data/audio.md](data/audio.md)), and the sequence player, sequence reader, sample loader and
mixer code compares equal apart from addresses.

```
.venv/bin/python tools/audio.py extract <version> [--sounds] [--music] [--id N]
```

It needs your own ROM in `baseroms/`, takes a few seconds per build and writes `assets/<version>/audio/`:

| Folder | Content |
|---|---|
| `sounds/` | 784 samples as WAV under their internal names, `sounds.json` with their parameters and the 640 sound ids |
| `instruments/` | 233 waveforms as WAV, `instruments.json`, and `dkr.sf2` with the 128 instruments |
| `music/` | 66 standard MIDI files under their internal names, `sequences.json` |

Load `dkr.sf2` in a MIDI player to hear the music with the right instruments. Reverb is not reproduced.

## Bank 39

Bank 38 holds the offsets of its 12 parts, listed in [assets.md](assets.md). Parts 0 and 1 are the instruments, 2 and 3
the sound effects: each pair is the `ctl` and `tbl` file of the N64 SDK's audio library. All values are big-endian and
all offsets count from the start of the file.

| Structure | Layout |
|---|---|
| file | u16 `B1`, u16 number of banks (1), u32 bank |
| bank | u16 instruments, u8 flags, u8 0, u32 sample rate (22050), u32 percussion (0), u32 per instrument |
| instrument | u8 volume, pan, priority, flags, tremolo type, rate, depth, delay, vibrato type, rate, depth, delay, s16 bend range in cents, u16 sounds, u32 per sound |
| sound | u32 envelope, u32 key map, u32 wave, u8 pan, volume, flags |
| envelope | s32 attack, decay and release time in microseconds, u8 attack volume, decay volume. A decay of -1 holds the note |
| key map | u8 lowest and highest velocity, lowest and highest key, base key, s8 detune in cents |
| wave | u32 offset in `tbl`, u32 bytes, u8 type (0 ADPCM, 1 raw 16-bit), u8 flags, u16 0, u32 loop, u32 codebook |
| loop | u32 first sample, u32 sample behind the last, s32 count (-1 endless); for ADPCM also s16 state[16] |
| codebook | u32 order (always 2), u32 predictors (1 or 4), s16 factor[predictors][2][8] |

| | Instruments | Sound effects |
|---|---|---|
| Sounds / different waves | 297 / 233 | 784 / 444 |
| ADPCM / raw sounds | 243 / 54 | 776 / 8 |
| Waves with a loop, all endless | 117 | 56 |

Tremolo and vibrato are set for some instruments, but do nothing: `sound_seqplayer_init` gives the sequence players no
oscillator functions, and the player skips both without them.

## ADPCM

A frame of 9 bytes gives 16 samples. The first byte is `scale << 4 | predictor` (scale is at most 12), the others are 16
signed 4-bit residuals, shifted left by the scale. The samples are made in two groups of 8. With `s` and `t` the last two
samples before the group, `a` and `b` the two rows of the predictor and `r` the residuals:

```
out[i] = clamp((a[i] * s + b[i] * t + b[i-1] * r[0] + ... + b[0] * r[i-1] + 2048 * r[i]) >> 11)
```

The loop state is the decoded frame in which the loop starts, so the ROM itself has the expected result for 148 waves. The
decoder reproduces 145 of them bit for bit. The other three (one instrument, two sounds) differ by up to 293 because a sample
before the loop is clipped; without the clamp they match exactly too, so the tool that made the bank did not clamp.

## Sample rates

- `amCreateAudioMgr` asks for an output rate of 22050 Hz (`0x5622`) in all builds. The audio clock divider makes that about
  22048 Hz on NTSC and 22050 Hz on PAL consoles (calculated, not measured). The rate field of the bank is never used.
- **Instruments**: a note plays at `2 ^ (((key - base key) * 100 + detune) / 1200)` times the output rate, so the waves are
  22050 Hz recordings of their base key. The base key goes in the `smpl` chunk of the WAV. As a check, the pitch of the
  looped part was measured: of the 87 clearly periodic loops, 79 are within 15 cents of the base key (or octaves of it) and
  the median error is 2 cents. Most of the rest are drums, chords or effects.
- **Sound effects**: the ratio is `2 ^ ((base key * 100 - 6000 + detune) / 1200)`, and the WAV has the rate that results.
  -1200 cents (11025 Hz) is the most common. `sound_play` multiplies this by the pitch of the sound id, which
  `sounds.json` gives as `rate` per id. The envelope lengths agree with this: attack plus decay is within 3% of
  the sample count / 22050 for 439 of the 716 sounds without a loop, and both are stretched by the same ratio.

## Sound effects

All 784 sounds belong to one instrument and are numbered from 1; part 4 has their names. No key is involved, and the
sound player (`sndp_allocate`, `sndp_play_with_priority`) uses the key map for something else:

| Byte | Use |
|---|---|
| 0 | next sound of a chain, low 8 bits |
| 1 | start delay in units of 33333 microseconds |
| 2 | bits 6-7: next sound, bits 8-9; bits 0-5: volume group |
| 3 | bits 4-7: flags, 0x10 play again and again, 0x20 pitch slide; bits 0-3: reverb |
| 4 | pitch: `value * 100 - 6000` cents |
| 5 | fine tuning in cents, or with flag 0x20 the pitch change per step |

A WAV holds only the wave: envelopes, chains (echoes and repeats) and slides are left to `sounds.json`. 15 sounds whose
wave has a loop have an envelope that ends, among them `collect_coin1`, `skid_1` and the `powerup` sounds: the game stops
them after `attack_us + decay_us`, scaled by the pitch.

## Sequences

Part 5 is an SDK sequence file: u16 `S1`, u16 count, then u32 offset and u32 length for each sequence. A sequence starts with
16 track offsets (0 = no track) and the ticks per quarter note (384 in all 66). A track is like a MIDI track, except that:

- a note on is followed by its duration, a variable length number, and there are no note offs;
- meta event 0x51 (tempo) has no length byte, and 0x2F (end of track) has none either;
- `FF 2E nn FF` starts a loop; `FF 2D count counter u32` jumps back that many bytes, counted from the end of the event. A
  count of 0xFF is endless, which all loops in the ROM are;
- `FE hi lo n` stands for the n bytes that start `hi << 8 | lo` bytes before the `FE`; `FE FE` is a plain `FE`.

Track n uses only channel n. The controllers in use are 7 (volume), 10 (pan), 91 (reverb) and once 23, which the player
ignores. The player also knows 8 (channel fade), 95 (reverb limit), 106 and 108 (switch the channel given as value off and
on), which no sequence contains.

`wtr_btle` has two broken loop ends in track 8, one with the offset `00 FF FF FF`. They follow an endless loop, so the game
never reads them.

### Conversion to MIDI

- Notes, controllers, program changes, pitch bends, tempo and channel numbers are kept. Every track ends at the same tick.
- Loops are played once. Each looping track has controller 116 at the start and 117 at the end of the loop, and if all tracks
  loop together there are also the markers `loopStart` and `loopEnd`.
- `central1`, `seashore`, `wind2` and `ghost` have loops of different lengths per track, so they never repeat as a whole. The
  shorter ones are repeated up to the end of the longest and have no controllers; `sequences.json` has the loop of every track.
- The game takes the volume, pan and bend range of a channel from the instrument. The matching controllers are added at the
  start of a track and where a program change alters them.
- Volume is linear in the game's mixer, and squared by the default rules of SF2. `dkr.sf2` overrides these.
- The game has no drum channel, but MIDI players treat channel 10 as one. `dkr.sf2` has all instruments a second time as
  bank 128 for this reason.

### The tempo table

Part 6 has a volume, a tempo and a reverb switch per sequence. The tempo has no effect on how a sequence starts:
`music_sequence_init` queues it before the player reads the first event, and that event sets the tempo of the sequence itself.
Checked by running us_v77 with all 66 table entries changed to 60: the title, menu and intro music still played at its own 182 and
96 beats per minute. The table value is what `music_tempo_set_relative` scales when the game speeds the music up.
It differs from the tempo in the sequence for these:

| Sequence | Own tempo | Table |
|---|---|---|
| 0 silence1, 5 dno_amb2 | 120 | 110 |
| 12 sea_2b | 138 | 154 |
| 31 greenmn2 (Greenwood Village, Windmill Plains) | 132 | 138 |
| 32 prk_wrdn | 120 | 95 |
| 35 seashore (then 140, 120) | 130 | 110 |
| 41 wind2 | 95 | 110 |
| 43-50 silver1-silver8 | 155 | 120 |
| 51 big_dr2 | 120 | 133 |
| 63 spook_1 (Haunted Woods) | 128 | 130 |

## Music that is never heard

The music test in the options menu can play every sequence with all channels on. Apart from that:

- **Sequences 12 `sea_2b` and 27 `ominous1`** are never started. No level header, animation or audio line names them, and
  none of the constants passed to `music_play` and `music_jingle_play` is 12 or 27.
- **Channel 6 of `slt_dk6`** (character select, 92 notes on instrument 101) is always off. The character, game and file select
  menus each switch it off, and the table `gCharacterVolumes`, which says which channel belongs to which character, does not
  contain it. In a run of us_v77 with the cursor moved over the characters it stayed off.
- **Channel 9 of `conga2`** (72 notes) has no program change, so it plays instrument 0. The key range of both sounds
  of this instrument is empty (2 to 0), and the player finds nothing to play. This holds in the music test as well.
- **Channel 13 of `sndlap`** (15 notes) uses instrument 51, one of 27 placeholders that only accept key 0. Also silent
  everywhere.
- Single notes outside the range of their instrument: one each in `party_1a` (track 7), `slt_dk6` (track 6) and `spook_1` (track
  2), and four in `hpy_door` (track 12). `sequences.json` counts them as `silent_notes`.
- **Instruments 4, 12, 109, 110, 111 and 127** are complete, but no sequence uses them.

No other channel is permanently off. Only two level headers start their music with some channels muted, Central Area
(`new_cnt2`) and Boulder Canyon (`bould_1b`), and the MIDI fade and channel objects of these levels, or Taj in the first, turn
on each of the missing ones somewhere.

## How it was checked

`tests/test_audio.py` compares the decoder with a second implementation written from the formula, round-trips synthetic
samples, sequences and banks, and with a ROM reads every converted MIDI file back with a strict parser: all notes
have an end, all tracks have the same length, and the notes equal those in the ROM. All 677 waves and 66 sequences convert
without errors in every build, and every loop lies inside its wave.

## Open questions

- `icey_3e`, `selct_2b`, `slt_dk6` and `u_cstle3` have tracks whose loop is 1 to 8 ticks shorter or longer than the others, so
  these tracks should drift apart the longer the music plays. Not confirmed by listening.
- Instruments have no names in the ROM. The files are called `<program>_<sound>.wav`.
- The attack in `dkr.sf2` follows the SF2 curve, which differs from the exponential ramp of the game's mixer.
