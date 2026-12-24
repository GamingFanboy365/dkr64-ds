/* Voices to sound channels: takes the commands of audio_synth.c in time and drives the 16 channels of the DS.
 *
 * Included by exactly one file per target, port/nds/arm7/audio7.c or port/host/audio_host.c, which defines before:
 *   hw_start(channel, format, base, loop, length)   (re)starts a silent channel; loop and length in words
 *   hw_stop(channel)
 *   hw_busy(channel)                                0 once a wave without a loop has ended
 *   hw_level(channel, volume, divider, pan)         as in SOUNDxCNT
 *   hw_period(channel, counts)                      timer counts per sample
 *   hw_master(volume)
 */
#include "audio_port.h"

#define NO_CHANNEL 0xFF
#define FALL_TICKS 4        /* the shortest fade out, to avoid clicks */
#define STARVED (AUDIO_RATE / 8) /* samples without news from the ARM9 until the sound is faded out */

typedef struct {
    int32_t level, target, step; /* volume, 17.15 */
    uint16_t left;               /* ticks until target */
    uint16_t gain;               /* 4.12 */
    uint16_t period;
    uint8_t pan, format;
    uint8_t active;
    uint8_t started;             /* has had a channel */
    uint8_t channel;
    uint32_t base, loop, length;
} Voice;

typedef struct {
    uint8_t voice;    /* NO_CHANNEL when detached: fades out, then stops */
    uint8_t on, pan, fade_in;
    uint16_t level, fall;
    uint16_t period;
    uint32_t written; /* the last volume, divider and pan */
} Channel;

static Voice sVoices[AUDIO_VOICES];
static Channel sChannels[AUDIO_CHANNELS_HW];
static uint32_t sClock;
static uint8_t sMaster;

/* The N64 pans with a quarter sine for each side, the DS linearly. sPower (2.14) is the sum of both sides and sPan the
 * position with the same ratio between them. */
static const uint16_t sPower[128] = {
    16384, 16585, 16784, 16981, 17174, 17365, 17554, 17739, 17923, 18103, 18280, 18455, 18627, 18796, 18962, 19125,
    19285, 19443, 19597, 19749, 19897, 20042, 20184, 20324, 20460, 20593, 20723, 20849, 20973, 21093, 21210, 21324,
    21434, 21541, 21645, 21746, 21843, 21937, 22028, 22115, 22199, 22279, 22356, 22430, 22500, 22566, 22630, 22690,
    22746, 22799, 22848, 22894, 22936, 22975, 23011, 23042, 23071, 23096, 23117, 23135, 23149, 23159, 23167, 23170,
    23170, 23167, 23159, 23149, 23135, 23117, 23096, 23071, 23042, 23011, 22975, 22936, 22894, 22848, 22799, 22746,
    22690, 22630, 22566, 22500, 22430, 22356, 22279, 22199, 22115, 22028, 21937, 21843, 21746, 21645, 21541, 21434,
    21324, 21210, 21093, 20973, 20849, 20723, 20593, 20460, 20324, 20184, 20042, 19897, 19749, 19597, 19443, 19285,
    19125, 18962, 18796, 18627, 18455, 18280, 18103, 17923, 17739, 17554, 17365, 17174, 16981, 16784, 16585, 16384,
};
static const uint8_t sPan[128] = {
    0, 2, 3, 5, 6, 7, 9, 10, 12, 13, 14, 15, 17, 18, 19, 20,
    21, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37,
    38, 39, 40, 40, 41, 42, 43, 44, 45, 46, 47, 47, 48, 49, 50, 51,
    52, 52, 53, 54, 55, 56, 56, 57, 58, 59, 60, 60, 61, 62, 63, 64,
    64, 65, 66, 67, 68, 68, 69, 70, 71, 72, 72, 73, 74, 75, 76, 76,
    77, 78, 79, 80, 81, 81, 82, 83, 84, 85, 86, 87, 88, 88, 89, 90,
    91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 107,
    108, 109, 110, 111, 113, 114, 115, 116, 118, 119, 121, 122, 123, 125, 126, 127,
};

/* Volume of a voice for its channel, 32768 = 1 */
static uint32_t voice_level(const Voice *v, int32_t volume) {
    uint32_t a = ((uint32_t) (volume >> 15) * v->gain >> 12) * sPower[v->pan] >> 14;
    return a > 32767 ? 32767 : a;
}

static void voice_detach(Voice *v) {
    if (v->channel != NO_CHANNEL) {
        sChannels[v->channel].voice = NO_CHANNEL;
        v->channel = NO_CHANNEL;
    }
}

static void voice_command(const AudioCmd *c) {
    Voice *v = &sVoices[c->voice];
    uint32_t ticks;

    if (c->op == AUDIO_CMD_START) {
        voice_detach(v);
        v->active = 1;
        v->started = 0;
        v->base = c->base;
        v->loop = c->loop;
        v->length = c->length;
        v->format = c->format;
        v->gain = c->gain;
        v->pan = c->pan;
        v->period = c->period;
        v->level = 0;
    } else if (!v->active) {
        return;
    }
    switch (c->op) {
        case AUDIO_CMD_STOP:
            voice_detach(v);
            v->active = 0;
            break;
        case AUDIO_CMD_START:
        case AUDIO_CMD_VOLUME:
            ticks = (c->ramp + AUDIO_TICK / 2) / AUDIO_TICK;
            v->target = (int32_t) c->volume << 15;
            v->left = ticks > 0xFFFF ? 0xFFFF : ticks;
            if (v->left == 0) {
                v->level = v->target;
            } else {
                v->step = (v->target - v->level) / v->left;
            }
            break;
        case AUDIO_CMD_PAN:
            v->pan = c->pan;
            break;
        case AUDIO_CMD_PITCH:
            v->period = c->period;
            break;
        case AUDIO_CMD_GAIN:
            v->gain = c->gain;
            break;
    }
}

/* A channel for a voice of the given level, or NO_CHANNEL if every channel plays something louder. */
static uint32_t channel_find(uint32_t level, AudioShared *s) {
    uint32_t i, best = NO_CHANNEL, quietest = level;
    for (i = 0; i < AUDIO_CHANNELS_HW; i++) {
        if (!sChannels[i].on) {
            return i;
        }
    }
    for (i = 0; i < AUDIO_CHANNELS_HW; i++) {
        const Channel *ch = &sChannels[i];
        uint32_t l = ch->level;
        if (ch->voice != NO_CHANNEL) {
            const Voice *v = &sVoices[ch->voice];
            /* a voice that is still rising counts as what it will be */
            uint32_t t = voice_level(v, v->target > v->level ? v->target : v->level);
            l = t > l ? t : l;
        }
        if (l < quietest) {
            quietest = l;
            best = i;
        }
    }
    if (best != NO_CHANNEL && sChannels[best].voice != NO_CHANNEL) {
        voice_detach(&sVoices[sChannels[best].voice]);
        s->dropped++;
    }
    return best;
}

static void voice_place(Voice *v, uint32_t index, AudioShared *s) {
    uint32_t level = voice_level(v, v->target > v->level ? v->target : v->level);
    uint32_t c;
    Channel *ch;

    /* A wave that has lost its channel cannot be resumed in the middle. Loops start over once there is room. */
    if (level == 0 || (v->started && v->loop == AUDIO_NO_LOOP)) {
        return;
    }
    c = channel_find(level, s);
    if (c == NO_CHANNEL) {
        if (!v->started) {
            s->dropped++;
        }
        v->started = 1;
        return;
    }
    ch = &sChannels[c];
    if (ch->on) {
        hw_stop(c);
    }
    ch->on = 1;
    ch->voice = index;
    ch->fade_in = v->started;
    ch->level = 0;
    ch->fall = 0;
    ch->written = 0xFFFFFFFF;
    ch->period = v->period;
    v->started = 1;
    v->channel = c;
    hw_period(c, v->period);
    hw_level(c, 0, 0, sPan[v->pan]);
    hw_start(c, v->format, v->base, v->loop, v->length);
}

static void channel_update(uint32_t c) {
    Channel *ch = &sChannels[c];
    uint32_t want = 0, level = ch->level, volume, divider, value;

    if (!hw_busy(c)) {
        if (ch->voice != NO_CHANNEL) {
            sVoices[ch->voice].channel = NO_CHANNEL;
        }
        ch->on = 0;
        return;
    }
    if (ch->voice != NO_CHANNEL) {
        const Voice *v = &sVoices[ch->voice];
        want = voice_level(v, v->level);
        ch->pan = sPan[v->pan];
        if (ch->period != v->period) {
            ch->period = v->period;
            hw_period(c, v->period);
        }
    }
    if (want < level) {
        if (ch->fall == 0) {
            ch->fall = (level + FALL_TICKS - 1) / FALL_TICKS;
        }
        level = level > want + ch->fall ? level - ch->fall : want;
        ch->fade_in = 0;
    } else {
        ch->fall = 0;
        if (ch->fade_in && want > level + 2048) {
            level += 2048;
        } else {
            level = want;
            ch->fade_in = 0;
        }
    }
    ch->level = level;
    if (level == 0 && ch->voice == NO_CHANNEL) {
        hw_stop(c);
        ch->on = 0;
        return;
    }
    /* seven bits with a divider by 1, 2, 4 or 16 */
    if (level >= 16384) {
        divider = 0;
        volume = level >> 8;
    } else if (level >= 8192) {
        divider = 1;
        volume = level >> 7;
    } else if (level >= 2048) {
        divider = 2;
        volume = level >> 6;
    } else {
        divider = 3;
        volume = level >> 4;
    }
    value = volume | divider << 8 | (uint32_t) ch->pan << 16;
    if (value != ch->written) {
        ch->written = value;
        hw_level(c, volume, divider, ch->pan);
    }
}

/* One step of AUDIO_TICK samples */
static void audio_tick(AudioShared *s) {
    uint32_t i, read = s->read, write = s->write, count = 0;
    int32_t behind;

    while (read != write) {
        const AudioCmd *c = &s->ring[read % AUDIO_RING];
        int32_t wait = (int32_t) (c->time - sClock);
        if (wait >= AUDIO_TICK) {
            break;
        }
        if (wait < 0) {
            s->late++;
        }
        voice_command(c);
        read++;
    }
    s->read = read;

    for (i = 0; i < AUDIO_VOICES; i++) {
        Voice *v = &sVoices[i];
        if (!v->active) {
            continue;
        }
        if (v->channel == NO_CHANNEL) {
            voice_place(v, i, s);
        }
        if (v->left != 0) {
            v->level = --v->left == 0 ? v->target : v->level + v->step;
        }
    }
    for (i = 0; i < AUDIO_CHANNELS_HW; i++) {
        if (sChannels[i].on) {
            channel_update(i);
            count += sChannels[i].on;
        }
    }
    s->channels = count;

    /* The ARM9 is busy with something long, such as loading: do not hold the last notes. */
    behind = (int32_t) (sClock - s->horizon);
    if (behind > STARVED) {
        if (sMaster > 0) {
            sMaster = sMaster > 2 ? sMaster - 2 : 0;
            hw_master(sMaster);
        }
    } else if (sMaster < 127) {
        sMaster = sMaster < 119 ? sMaster + 8 : 127;
        hw_master(sMaster);
    }
    sClock += AUDIO_TICK;
    s->clock = sClock;
}

static void audio_voice_init(void) {
    uint32_t i;
    for (i = 0; i < AUDIO_VOICES; i++) {
        sVoices[i].active = 0;
        sVoices[i].channel = NO_CHANNEL;
    }
    for (i = 0; i < AUDIO_CHANNELS_HW; i++) {
        sChannels[i].on = 0;
        sChannels[i].voice = NO_CHANNEL;
    }
    sClock = 0;
    sMaster = 0;
    hw_master(0);
}
