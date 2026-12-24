/* Software model of the 16 sound channels of the DS, for Linux.
 *
 * Follows the hardware as melonDS (src/SPU.cpp) implements it: every channel advances by its own timer without any
 * interpolation, volume (7 bits, divider) and pan are linear, the mixer clips to 16 bits and runs at 32728 Hz. DSi
 * output, so not reduced to 10 bits.
 *
 *   DKR_WAV  file to write what is heard to (default: none)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port.h"
#include "audio_port.h"

#define OUT_RATE 32728 /* AUDIO_CLOCK / 512 */

typedef struct {
    int on, format, index, loop_index, volume, divider, pan;
    const uint8_t *base;
    uint32_t loop, end, pos; /* samples; IMA: nibbles, with the header */
    uint32_t period, timer;
    int32_t value, loop_value;
} HostChannel;

static HostChannel sHw[AUDIO_CHANNELS_HW];
static int sHwMaster;

static void hw_start(uint32_t c, uint32_t format, uint32_t base, uint32_t loop, uint32_t length) {
    static const int per_word[] = { 4, 2, 8 };
    HostChannel *h = &sHw[c];
    h->base = (const uint8_t *) (uintptr_t) base;
    h->format = format;
    h->loop = loop == AUDIO_NO_LOOP ? AUDIO_NO_LOOP : loop * per_word[format];
    h->end = length / 4 * per_word[format];
    h->pos = 0;
    h->timer = 0;
    h->value = 0;
    h->on = 1;
    if (format > 2 || (base & 3) || (length & 3) || length < 16) {
        plat_panic("audio: bad wave: format %u base %X length %u", format, base, length);
    }
    if (format == 2) {
        h->value = *(const int16_t *) h->base;
        h->index = h->base[2];
        h->pos = 8;
    }
}

static void hw_stop(uint32_t c) {
    sHw[c].on = 0;
}

static int hw_busy(uint32_t c) {
    return sHw[c].on;
}

static void hw_level(uint32_t c, uint32_t volume, uint32_t divider, uint32_t pan) {
    static const int divide[] = { 1, 2, 4, 16 };
    if (volume > 127 || divider > 3 || pan > 127) {
        plat_panic("audio: bad level %u %u %u", volume, divider, pan);
    }
    sHw[c].volume = volume == 127 ? 128 : volume;
    sHw[c].divider = divide[divider];
    sHw[c].pan = pan == 127 ? 128 : pan;
}

static void hw_period(uint32_t c, uint32_t period) {
    sHw[c].period = period;
}

static void hw_master(uint32_t volume) {
    sHwMaster = volume;
}

#include "../common/audio_voice.h"

AudioShared *gAudioShared;
static AudioShared sShared;
static FILE *sWav;
static uint32_t sWritten, sFraction;
uint32_t gAudioHostClipped; /* output samples that were clipped, for the tests */

static void channel_step(HostChannel *h) {
    static const int16_t steps[89] = {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
        118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
        1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
        6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
        32767,
    };
    static const int8_t change[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

    if (h->pos >= h->end) {
        if (h->loop == AUDIO_NO_LOOP) {
            h->on = 0;
            h->value = 0;
            return;
        }
        h->pos = h->loop;
        if (h->format == 2) { /* the decoder state is restored, not decoded again */
            h->value = h->loop_value;
            h->index = h->loop_index;
            h->pos++;
            return;
        }
    }
    if (h->format == 0) {
        h->value = (int8_t) h->base[h->pos] * 256;
    } else if (h->format == 1) {
        h->value = ((const int16_t *) h->base)[h->pos];
    } else {
        int n = h->base[h->pos >> 1] >> (h->pos & 1 ? 4 : 0) & 15, s = steps[h->index];
        int d = (s >> 3) + (n & 1 ? s >> 2 : 0) + (n & 2 ? s >> 1 : 0) + (n & 4 ? s : 0);
        h->value += n & 8 ? -d : d;
        h->value = h->value > 0x7FFF ? 0x7FFF : h->value < -0x7FFF ? -0x7FFF : h->value;
        h->index += change[n & 7];
        h->index = h->index < 0 ? 0 : h->index > 88 ? 88 : h->index;
        if (h->pos == h->loop) {
            h->loop_value = h->value;
            h->loop_index = h->index;
        }
    }
    h->pos++;
}

static void mix(int16_t out[2]) {
    int64_t side[2] = { 0, 0 };
    int i, j;
    for (i = 0; i < AUDIO_CHANNELS_HW; i++) {
        HostChannel *h = &sHw[i];
        int64_t v;
        if (!h->on) {
            continue;
        }
        h->timer += 512;
        while (h->on && h->timer >= h->period) {
            h->timer -= h->period;
            channel_step(h);
        }
        v = (int64_t) h->value * h->volume * 16 / h->divider;
        side[0] += v * (128 - h->pan);
        side[1] += v * h->pan;
    }
    for (j = 0; j < 2; j++) {
        int64_t v = side[j] * (sHwMaster == 127 ? 128 : sHwMaster) >> 25;
        if (v > 32767 || v < -32768) {
            v = v < 0 ? -32768 : 32767;
            gAudioHostClipped++;
        }
        out[j] = v;
    }
}

static void wav_header(void) {
    uint32_t h[11] = { 0x46464952, 36 + sWritten * 4, 0x45564157, 0x20746D66, 16, 1 | 2 << 16, OUT_RATE, OUT_RATE * 4,
                       4 | 16 << 16, 0x61746164, sWritten * 4 };
    fseek(sWav, 0, SEEK_SET);
    fwrite(h, 4, 11, sWav);
    fseek(sWav, 0, SEEK_END);
}

void audio_host_run(uint32_t samples) {
    int16_t buffer[64][2];
    while ((int32_t) (samples - sShared.clock) >= AUDIO_TICK) {
        int n = 0;
        audio_tick(&sShared);
        for (sFraction += AUDIO_TICK * OUT_RATE; sFraction >= AUDIO_RATE; sFraction -= AUDIO_RATE) {
            mix(buffer[n++]);
        }
        if (sWav != NULL) {
            fwrite(buffer, 4, n, sWav);
            sWritten += n;
        }
    }
    if (sWav != NULL) {
        wav_header();
        fflush(sWav);
    }
}

void audio_backend_init(void) {
    const char *path = getenv("DKR_WAV");
    gAudioShared = &sShared;
    audio_voice_init();
    if (path != NULL && *path != '\0') {
        sWav = fopen(path, "wb");
        if (sWav == NULL) {
            plat_panic("cannot write %s", path);
        }
        wav_header();
    }
}

uint32_t audio_backend_clock(void) {
    audio_host_run(plat_time_us() * AUDIO_RATE / 1000000);
    return sShared.clock;
}

void *audio_backend_sample_memory(uint32_t size) {
    return malloc(size);
}

void audio_backend_samples_ready(void *samples, uint32_t size) {
    (void) samples;
    (void) size;
}
