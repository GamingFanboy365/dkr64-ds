#ifndef AUDIO_PORT_H
#define AUDIO_PORT_H
/* Interface between the parts of the audio back end. See docs/port/audio.md.
 *
 *   port/common/audio_synth.c   ARM9: libultra's synthesizer API; turns it into commands with a time stamp
 *   port/common/audio_voice.h   ARM7 (or the host): executes them, drives the 16 sound channels
 *   port/nds/arm9/audio_nds.c, port/nds/arm7/audio7.c, port/host/audio_host.c   the two ends on each target */
#include <stdint.h>

#define AUDIO_RATE 22050  /* the players count time in samples of this rate */
#define AUDIO_TICK 32     /* samples between two updates of the sound channels (1.45 ms) */
#define AUDIO_VOICES 40   /* voices the players can use at once */
#define AUDIO_CHANNELS_HW 16
#define AUDIO_RING 256    /* commands, a power of 2 */
#define AUDIO_CLOCK 16756991 /* Hz, what the timers of the sound channels count */
#define AUDIO_NO_LOOP 0xFFFFFFFF
#define FIFO_AUDIO_PORT FIFO_USER_08 /* DS: carries the address of AudioShared to the ARM7, once */

/* Takes the place of ALWaveTable (same size) in the banks made by tools/port/convert_audio.py. */
typedef struct {
    uint32_t base;   /* offset in the sample data, an address once alBnkfNew has run */
    uint32_t length; /* bytes, a multiple of 4 */
    uint8_t type;    /* 2 + sound format of the DS (0 8 bit, 1 16 bit, 2 IMA-ADPCM) */
    uint8_t flags;
    uint16_t gain;   /* 4.12 */
    uint32_t loop;   /* loop start in words from the base, or AUDIO_NO_LOOP; the end is that of the wave */
    uint32_t rate;   /* 16.16, times the pitch the player asks for */
} AudioWave;

enum { AUDIO_CMD_START, AUDIO_CMD_STOP, AUDIO_CMD_VOLUME, AUDIO_CMD_PAN, AUDIO_CMD_PITCH, AUDIO_CMD_GAIN };

typedef struct {
    uint32_t time;     /* in samples; commands are ordered by it */
    uint8_t op, voice;
    uint8_t pan;       /* START, PAN: 0-127 */
    uint8_t format;    /* START */
    uint16_t volume;   /* START, VOLUME: target, 0-32767 */
    uint16_t gain;     /* START, GAIN: 4.12 */
    uint32_t ramp;     /* START, VOLUME: samples until the target is reached; START begins at 0 unless this is 0 */
    uint32_t period;   /* START, PITCH: timer counts per sample */
    uint32_t base, length, loop; /* START, as in AudioWave */
} AudioCmd;

typedef struct {
    volatile uint32_t clock;   /* ARM7: samples played */
    volatile uint32_t read;    /* ARM7: commands taken */
    volatile uint32_t write;   /* ARM9: commands given */
    volatile uint32_t horizon; /* ARM9: all commands up to this time have been given */
    /* statistics */
    volatile uint32_t late;     /* commands that came after their time */
    volatile uint32_t dropped;  /* notes that got no channel or lost it to a louder one */
    volatile uint32_t overflow; /* commands lost because the ring was full */
    volatile uint32_t channels; /* sounding now */
    AudioCmd ring[AUDIO_RING];
} AudioShared;

/* ---- back ends ---- */
extern AudioShared *gAudioShared; /* set by audio_backend_init() of port.h */
uint32_t audio_backend_clock(void);
/* Memory for `size` bytes of samples that the sound channels can reach; ready() is called once they are loaded. */
void *audio_backend_sample_memory(uint32_t size);
void audio_backend_samples_ready(void *samples, uint32_t size);

/* ---- port/common/audio_synth.c ---- */
/* Runs the players up to a little ahead of the clock. Called by the game's audio thread at every second retrace, but
 * any interval works. */
void audio_frame(void);

/* ---- port/host/audio_host.c ---- */
/* Mixes until `samples` (of AUDIO_RATE) have been played since the start. */
void audio_host_run(uint32_t samples);

#endif
