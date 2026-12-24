# Audio

The game's sequence player (`alCSP*`), sound player (`sndp_*`) and their event queues run unchanged on the ARM9. The
synthesizer below them is replaced by commands with a time stamp, which the ARM7 executes on the 16 sound channels.

| File | Runs on | Does |
|---|---|---|
| `tools/port/convert_audio.py` | PC | converts banks 38 and 39 |
| `port/common/audio_synth.c` | ARM9 | `alSyn*`; advances the players; writes commands to a ring |
| `port/include/audio_port.h` | | wave table, commands, shared structure |
| `port/common/audio_voice.h` | ARM7, host | volume ramps, choice of channels, volume and pan registers |
| `port/nds/arm9/audio_nds.c`, `port/nds/arm7/audio7.c` | DS | the two ends of the ring |
| `port/host/audio_host.c` | host | model of the sound channels, writes the WAV file named by `DKR_WAV` |

## Time

The players count samples at 22050 Hz, as on the N64. The clock is the ARM7's: timer 0 fires every 32 samples and timer 1
counts how often, so a delayed interrupt is made up for. `audio_frame()` runs the players until they are 38 ms ahead of
the clock, or up to 105 ms if the audio thread has lately been called that rarely. A command is executed in the
tick its time falls into. Missed frames therefore change neither the tempo nor the time of a note. If the ARM9 does
not come back for longer than 125 ms the output is faded out, and after 250 ms the players go on where they
were instead of catching up.

Like the N64, the players round every wait to whole samples, which makes songs up to 0.08% slower or faster than written.

## Samples

All samples stay in main RAM, 3.7 MB for `BUDGET` = 3700 KB. All as IMA-ADPCM would be 3.2 MB. The room between is given
to the waves that gain most signal-to-noise ratio per byte as 8 bit samples, music counting three times. Waves of up to
1024 samples are 16 bit. The other parts of the bank (0.38 MB) stay in the asset image and are loaded as on the N64.

Loops must start and end on a word (8 samples of IMA-ADPCM). Short loops are repeated until they fit, long ones are
resampled by up to 4 samples, and `rate` in the wave table corrects the pitch. `AudioWave` takes the place of
`ALWaveTable` with the same size.

## Voices

* The players may use 40 voices as before and steal them by priority as before.
* When more than 16 sound, the quietest loses its channel, or a new one gets none if it is the quietest. A wave without
  loop stays silent then; a loop starts over, faded in, once a channel is free.
* A volume above 1/2, 1/4 and 1/16 uses the dividers 1, 2 and 4, below that 16, to keep the steps small.
* A channel that stops or is turned down does so over at least 4 ticks (6 ms).
* The N64's equal-power pan is reproduced by one volume and the linear pan of the DS with the same ratio of the sides.
* All voices are 3 dB quieter than on the N64: a voice in the centre would need more than the maximum of a channel.

## Reverb

There is none. The N64 sent sin(x) of a voice to a reverb and cos(x) to the output. The loudness that the reverb would have
added is kept in the dry voice: the output energy of its delay lines for an impulse is 0.057 (music, the
setting in the bank) and 0.51 (effects, `AL_FX_BIGROOM`). With the reverb turned off by the game (`alFxReverbSet`) the N64
added both parts, and so does the port. Turning it on or off applies to voices from their next change of the mix on.

## libultra files

To compile, from `game/libultra/src/audio`: bnkf, cents2ratio, copy, cseq, cspgetchlvol, cspgetstate, cspgettempo, cspplay,
cspsetbank, cspsetchlvol, cspsetpan, cspsetseq, cspsettempo, cspsetvol, cspstop, event, heapalloc, heapinit, seqpgetfxmix,
sl, synaddplayer, syndelete, synsetpriority, and from `mips1`: cspgetfadein, csplayer, cspsetfadein, seqchannel, seqplayer,
unknown_064690.

Not to compile: env, filter, load, mainbus, resample, save, all other syn*, and from `mips1` auxbus, drvrnew, reverb,
synallocfx, synsetpan, synstartvoiceparam, synthesizer.

## Cost

Instructions, counted in an emulator (Unicorn, no caches or wait states) over 30 s of three songs, one of them again with
an effect every 0.13 s:

* ARM9: 0.2-0.3 million per second, 6800-9400 per call of `audio_frame()`, at most 53000 when a song starts. Soft float is
  about a tenth of that, so the players' `f32` was left alone.
* ARM7: 0.6-1.0 million per second.

In `tools/port/emu`, which models the ARM9's caches, `audio_frame()` takes 0.2 ms of 33 ms, and 8 ms once when a song is read
from the card.

## Tests

`python3 tests/port/test_audio_port.py` runs the real players over the converted banks and leaves WAV files with their
references in `build/port/test/audio`. It checks the control data, the times, waves and pitches of the notes against
the ROM, the seams of the loops, missed frames, a pause, and the output against a floating point mixer that plays the
original samples.

`tests/port/audio_nds_test.mk` builds a DSi program with the same players and the real ARM7 code. In the emulator its sound
matches the WAV of the host model: spectra correlate 0.985, level within 0.2 dB, clocks apart by 0.006%.

What this cannot show: how it sounds to a person, and how the hardware behaves where it differs from the model. The
model follows melonDS, which plays every sample without interpolation. Low notes therefore have images at high frequencies
that the N64 did not have; the spectra are compared up to 5 kHz only.
