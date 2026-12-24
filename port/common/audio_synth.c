/* libultra's synthesizer interface (alSyn*) for the sequence and sound players, without the synthesizer.
 *
 * On the N64 every voice was a chain of filters that wrote RSP commands. Here a call becomes one command with the time
 * at which it takes effect, for audio_voice.h on the other processor. Voices are allocated and stolen as before, but a
 * stolen voice need not be faded out first, because the sound channel it had does that on its own.
 *
 * No floating point except for the pitch, whose bits are taken apart. */
#include <libaudio.h>
#include "macros.h"
#include "port.h"
#include "audio_port.h"
#include "libultra/src/audio/synstartvoiceparam.h"

#define FRAME (AUDIO_RATE * 2 / 60)  /* the audio thread runs at every second retrace */
#define MARGIN 112
#define LEAD_MAX (FRAME * 3 + MARGIN)
#define CATCH_UP_MAX (AUDIO_RATE / 4)

/* Loudness of the two reverbs relative to their input (1.15), from simulating their delay lines with an impulse: music
 * has the game's own setting, effects AL_FX_BIGROOM. See docs/port/audio.md. */
static const u16 sWetGain[2] = { 7800, 23470 };

/* -3 dB, so that a loud voice in the centre, where the DS gives each side only half, still fits one channel. */
#define HEADROOM_Q15 23170

struct PVoice_s {
    ALLink node;
    ALVoice *vvoice;
    u16 gain;  /* of the wave */
    u8 index;
    u8 fxmix;
    u8 bus;
    u32 rate;  /* of the wave */
};


static u32 sOffset;     /* time in commands - time of the players */
static s32 sLead;       /* how far ahead of the clock the players run */
static u32 sLastClock;
static u8 sReverb = TRUE;
static u16 sMix[3][128]; /* 1.15 by reverb send: music, effects, reverb off */

/* ---- set-up ---- */

static u32 square_root(u32 v) {
    u32 r = 0, bit = 1 << 30;
    for (; bit != 0; bit >>= 2) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
    }
    return r;
}

/* The mixer splits a voice into sin(x) to the output and cos(x) to the reverb, x being the reverb send. Without reverb
 * the second part is added to the output as it is. With it, only its loudness is kept. */
static void mix_init(void) {
    s32 i;
    /* sine by rotation: 1/127 of a quarter circle, 2.30 */
    s32 s = 0, c = 1 << 30;
    for (i = 0; i < 128; i++) {
        s32 wet = s >> 15, dry = c >> 15; /* 1.15 */
        s32 bus, t;
        for (bus = 0; bus < 2; bus++) {
            s32 back = wet * sWetGain[bus] >> 15;
            sMix[bus][i] = square_root(dry * dry + back * back) * HEADROOM_Q15 >> 15;
        }
        sMix[2][i] = (dry + wet) * HEADROOM_Q15 >> 15;
        t = c - (s32) ((s64) s * 13280530 >> 30) - (s32) ((s64) c * 82129 >> 30);
        s = s + (s32) ((s64) c * 13280530 >> 30) - (s32) ((s64) s * 82129 >> 30);
        c = t;
    }
}

void alSynNew(ALSynth *drvr, ALSynConfig *c) {
    s32 i, count = c->maxPVoices < AUDIO_VOICES ? c->maxPVoices : AUDIO_VOICES;
    struct PVoice_s *pv = alHeapAlloc(c->heap, count, sizeof(*pv));

    __builtin_memset(drvr, 0, sizeof(*drvr));
    drvr->numPVoices = count;
    drvr->outputRate = c->outputRate;
    drvr->heap = c->heap;
    for (i = 0; i < count; i++) {
        pv[i].vvoice = NULL;
        pv[i].index = i;
        pv[i].fxmix = 0;
        pv[i].bus = 0;
        pv[i].gain = 0;
        pv[i].rate = 0;
        alLink(&pv[i].node, &drvr->pFreeList);
    }
    mix_init();
    sLead = FRAME + MARGIN;
}

/* ---- time ---- */

static s32 time_to_samples(s32 micros) {
    /* 22050 / 1000000 in 0.32, rounded to the nearest sample */
    return micros <= 0 ? 0 : (u32) (((u64) (u32) micros * 94704029 + 0x80000000) >> 32);
}

/* Runs the players for `samples`, which may be any number. Calls that fall into this time are made early. */
static void run_players(ALSynth *drvr, s32 samples) {
    for (;;) {
        ALPlayer *p, *next = drvr->head;
        for (p = next->next; p != NULL; p = p->next) {
            if (p->samplesLeft - next->samplesLeft < 0) {
                next = p;
            }
        }
        drvr->paramSamples = next->samplesLeft & ~0xF;
        if (next->samplesLeft - drvr->curSamples >= samples) {
            break;
        }
        next->samplesLeft += time_to_samples(next->handler(next));
    }
    drvr->curSamples += samples;
}

void audio_frame(void) {
    ALSynth *drvr;
    u32 clock;
    s32 behind, samples, gap;

    if (alGlobals == NULL || alGlobals->drvr.head == NULL) {
        return;
    }
    drvr = &alGlobals->drvr;
    clock = audio_backend_clock();

    /* If calls come late, run further ahead, so that the notes are still on time. */
    gap = clock - sLastClock + MARGIN;
    sLastClock = clock;
    if (gap > sLead) {
        sLead = gap < LEAD_MAX ? gap : LEAD_MAX;
    } else if (sLead > FRAME + MARGIN) {
        sLead--;
    }

    if (drvr->curSamples == 0) {
        sOffset = clock;
    }
    behind = clock - (drvr->curSamples + sOffset);
    if (behind > CATCH_UP_MAX) {
        /* A long pause, such as loading: the music goes on where it was instead of rushing. */
        sOffset += behind;
        behind = 0;
    }
    samples = (behind + sLead) & ~0xF;
    if (samples > 0) {
        run_players(drvr, samples);
        gAudioShared->horizon = drvr->curSamples + sOffset;
    }
}

/* ---- commands ---- */

static AudioCmd *command(u32 op, struct PVoice_s *pv) {
    AudioShared *s = gAudioShared;
    AudioCmd *c;
    if (s->write - s->read >= AUDIO_RING) {
        s->overflow++;
        return NULL;
    }
    c = &s->ring[s->write % AUDIO_RING];
    c->time = alGlobals->drvr.paramSamples + sOffset;
    c->op = op;
    c->voice = pv->index;
    return c;
}

static void command_send(void) {
    gAudioShared->write++;
}

static u32 voice_gain(const struct PVoice_s *pv) {
    return pv->gain * sMix[sReverb ? pv->bus : 2][pv->fxmix] >> 15;
}

/* The pitch as timer counts per sample. The N64 cannot go up by more than an octave. */
static u32 voice_period(const struct PVoice_s *pv, f32 pitch) {
    union {
        f32 f;
        u32 i;
    } u;
    u32 ratio, period;
    s32 shift;
    u.f = pitch;
    shift = 134 - (s32) (u.i >> 23); /* to 16.16 */
    if (shift > 31) { /* negative too */
        ratio = 1;
    } else if (shift < 7) {
        ratio = 0x1FFFF;
    } else {
        ratio = ((u.i & 0x7FFFFF) | 0x800000) >> shift;
    }
    ratio = (u64) ratio * pv->rate >> 16;
    if (ratio == 0) {
        ratio = 1;
    }
    period = ((u32) ((u64) AUDIO_CLOCK * 65536 / AUDIO_RATE) + ratio / 2) / ratio;
    return period > 0xFFFF ? 0xFFFF : period;
}

static void start(struct PVoice_s *pv, ALWaveTable *table, f32 pitch, s32 volume, u32 pan, s32 ramp) {
    const AudioWave *w = (const AudioWave *) table;
    AudioCmd *c = command(AUDIO_CMD_START, pv);
    pv->gain = w->gain;
    pv->rate = w->rate;
    if (c != NULL) {
        c->format = w->type - 2;
        c->base = w->base;
        c->length = w->length;
        c->loop = w->loop;
        c->volume = volume < 0 ? 0 : volume;
        c->ramp = ramp;
        c->pan = pan;
        c->gain = voice_gain(pv);
        c->period = voice_period(pv, pitch);
        command_send();
    }
}

/* ---- alSyn* ---- */

s32 alSynAllocVoice(ALSynth *drvr, ALVoice *voice, ALVoiceConfig *vc) {
    struct PVoice_s *pv = (struct PVoice_s *) drvr->pFreeList.next;

    voice->priority = vc->priority;
    voice->unityPitch = vc->unityPitch;
    voice->table = NULL;
    voice->fxBus = vc->fxBus;
    voice->state = AL_STOPPED;
    voice->pvoice = NULL;

    if (pv == NULL) {
        /* the last one of the lowest priority, if that is not above ours */
        s16 priority = vc->priority;
        ALLink *l;
        for (l = drvr->pAllocList.next; l != NULL; l = l->next) {
            struct PVoice_s *p = (struct PVoice_s *) l;
            if (p->vvoice->priority <= priority) {
                priority = p->vvoice->priority;
                pv = p;
            }
        }
        if (pv == NULL) {
            return FALSE;
        }
        alSynStopVoice(drvr, pv->vvoice);
        pv->vvoice->pvoice = NULL;
    }
    alUnlink(&pv->node);
    alLink(&pv->node, &drvr->pAllocList);
    pv->vvoice = voice;
    voice->pvoice = pv;
    return TRUE;
}

void alSynFreeVoice(ALSynth *drvr, ALVoice *voice) {
    if (voice->pvoice != NULL) {
        alUnlink(&voice->pvoice->node);
        alLink(&voice->pvoice->node, &drvr->pFreeList);
        voice->pvoice = NULL;
    }
}

void alSynStartVoice(UNUSED ALSynth *drvr, ALVoice *v, ALWaveTable *table) {
    if (v->pvoice != NULL) {
        start(v->pvoice, table, 1.0f, 0, AL_PAN_CENTER, 0);
    }
}

void alSynStartVoiceParams(UNUSED ALSynth *drvr, ALVoice *v, ALWaveTable *table, f32 pitch, s16 volume, ALPan pan, u8 fxmix,
                           ALMicroTime t) {
    if (v->pvoice != NULL) {
        v->pvoice->fxmix = fxmix & 0x7F;
        start(v->pvoice, table, pitch, volume, modify_panning(pan), time_to_samples(t) & ~0xF);
    }
}

void alSynStopVoice(UNUSED ALSynth *drvr, ALVoice *v) {
    if (v->pvoice != NULL && command(AUDIO_CMD_STOP, v->pvoice) != NULL) {
        command_send();
    }
}

void alSynSetVol(UNUSED ALSynth *drvr, ALVoice *v, s16 volume, ALMicroTime t) {
    AudioCmd *c;
    if (v->pvoice != NULL && (c = command(AUDIO_CMD_VOLUME, v->pvoice)) != NULL) {
        c->volume = volume < 0 ? 0 : volume;
        c->ramp = time_to_samples(t) & ~0xF;
        command_send();
    }
}

void alSynSetPitch(UNUSED ALSynth *drvr, ALVoice *v, f32 pitch) {
    AudioCmd *c;
    if (v->pvoice != NULL && (c = command(AUDIO_CMD_PITCH, v->pvoice)) != NULL) {
        c->period = voice_period(v->pvoice, pitch);
        command_send();
    }
}

void alSynSetPan(UNUSED ALSynth *drvr, ALVoice *v, ALPan pan) {
    AudioCmd *c;
    if (v->pvoice != NULL && (c = command(AUDIO_CMD_PAN, v->pvoice)) != NULL) {
        c->pan = modify_panning(pan);
        command_send();
    }
}

void alSynSetFXMix(UNUSED ALSynth *drvr, ALVoice *v, u8 fxmix) {
    AudioCmd *c;
    if (v->pvoice != NULL) {
        v->pvoice->fxmix = fxmix & 0x7F;
        if ((c = command(AUDIO_CMD_GAIN, v->pvoice)) != NULL) {
            c->gain = voice_gain(v->pvoice);
            command_send();
        }
    }
}

/* The game chose one of two reverbs for music and effects with this. */
void func_80065A80(UNUSED ALSynth *drvr, struct PVoice_s *pv, s16 bus) {
    pv->bus = bus;
}

/* Voices that already sound keep their level. */
void alFxReverbSet(u8 setting) {
    sReverb = setting != 0;
}

/* ---- synstartvoiceparam.c ---- */

s16 gStereoPanMode = STEREO;

void set_stereo_pan_mode(s32 panMode) {
    gStereoPanMode = panMode;
}

s32 modify_panning(s32 pan) {
    switch (gStereoPanMode) {
        case STEREO:
            return pan;
        case HEADPHONES:
            return ((pan - AL_PAN_CENTER) >> 1) + AL_PAN_CENTER;
        default:
            return AL_PAN_CENTER;
    }
}
