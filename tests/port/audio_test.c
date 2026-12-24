/* Runs the game's audio code (audio.c, audiosfx.c, the sequence player) with the port's back end for Linux.
 *
 *   audio_test <folder with audio_table.bin and audio.bin> <log> <seconds> <retraces per audio frame> <event>...
 *
 * Events are <letter><number>@<seconds>: m music, j jingle, s sound id, d sound sample, t tempo in percent, x stop music,
 * p pause of the ARM9 in milliseconds, v limit of music voices. DKR_WAV names the output of the sound channels. The log has every command of the
 * synthesizer: time, operation, voice, pan, volume, gain, ramp, period, part of the bank, offset in it, loop.
 * Built and evaluated by test_audio_port.py. */
#define _POSIX_C_SOURCE 1 /* no bcopy etc., which the game declares in its own way */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "audio_spatial.h"
#include "audiomgr.h"
#include "asset_loading.h"
#include "memory.h"
#include "port.h"
#include "audio_port.h"

extern uint32_t gAudioHostClipped;
extern ALHeap gALHeap;

static u32 *sTable, sTableSize;
static u8 *sBank;
static u32 sVblank, sNow;
static struct {
    u8 *start;
    u32 size;
} sParts[2];
static s32 sPartCount;

/* ---- what audio.c needs of the game ---- */

u32 *asset_table_load(UNUSED u32 index) {
    u32 *copy = malloc(sTableSize);
    memcpy(copy, sTable, sTableSize);
    return copy;
}

s32 asset_load(UNUSED u32 index, u32 address, s32 offset, s32 size) {
    memcpy((void *) address, sBank + offset, size);
    if ((offset == sTable[ASSET_AUDIO_0] || offset == sTable[ASSET_AUDIO_2]) && sPartCount < 2) {
        sParts[sPartCount].start = (u8 *) address;
        sParts[sPartCount++].size = size;
    }
    return size;
}

u8 *asset_rom_offset(UNUSED u32 index, u32 offset) {
    return (u8 *) 0x100000 + offset;
}

void *mempool_alloc_safe(s32 size, UNUSED u32 tag) {
    return malloc(size);
}

void mempool_free(void *p) {
    free(p);
}

void audspat_calculate_echo(UNUSED SoundHandle h, UNUSED f32 x, UNUSED f32 y, UNUSED f32 z) {
}

void osCreateMesgQueue(UNUSED OSMesgQueue *q, UNUSED OSMesg *m, UNUSED s32 n) {
}
void osCreateThread(UNUSED OSThread *t, UNUSED OSId id, UNUSED void (*f)(void *), UNUSED void *a, UNUSED void *s,
                    UNUSED OSPri p) {
}
void osStartThread(UNUSED OSThread *t) {
}
void osStopThread(UNUSED OSThread *t) {
}
void osScAddClient(UNUSED OSSched *s, UNUSED OSScClient *c, UNUSED OSMesgQueue *q, UNUSED u8 id) {
}
s32 osRecvMesg(UNUSED OSMesgQueue *q, UNUSED OSMesg *m, UNUSED s32 f) {
    return 0;
}
OSIntMask osSetIntMask(UNUSED OSIntMask m) {
    return 0;
}
u32 osGetCount(void) {
    return plat_time_us() * 46875 / 1000;
}

uint64_t plat_time_us(void) {
    return (u64) sNow * 1000000 / 60;
}
void plat_panic(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    exit(2);
}

/* ---- */

static void *load(const char *folder, const char *name, u32 *size) {
    char path[512];
    FILE *f;
    void *data;
    snprintf(path, sizeof(path), "%s/%s", folder, name);
    if ((f = fopen(path, "rb")) == NULL) {
        plat_panic("cannot open %s", path);
    }
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    rewind(f);
    data = malloc(*size);
    if (fread(data, 1, *size, f) != *size) {
        plat_panic("cannot read %s", path);
    }
    fclose(f);
    return data;
}

static u32 log_commands(FILE *f, u32 from) {
    static const char *const names[] = { "start", "stop", "volume", "pan", "pitch", "gain" };
    for (; from != gAudioShared->write; from++) {
        const AudioCmd *c = &gAudioShared->ring[from % AUDIO_RING];
        s32 part = 0;
        if (c->op == AUDIO_CMD_START) {
            while (part < 2 && c->base - (u32) sParts[part].start >= sParts[part].size) {
                part++;
            }
            if (part == 2) {
                plat_panic("wave outside of the samples");
            }
            fprintf(f, "%u start %u %u %u %u %u %u %d %u %d\n", c->time, c->voice, c->pan, c->volume, c->gain, c->ramp,
                    c->period, part, c->base - (u32) sParts[part].start, (s32) c->loop);
        } else {
            fprintf(f, "%u %s %u %u %u %u %u %u\n", c->time, names[c->op], c->voice, c->op == AUDIO_CMD_PAN ? c->pan : 0,
                    c->op == AUDIO_CMD_VOLUME ? c->volume : 0, c->op == AUDIO_CMD_GAIN ? c->gain : 0,
                    c->op == AUDIO_CMD_VOLUME ? c->ramp : 0, c->op == AUDIO_CMD_PITCH ? c->period : 0);
        }
    }
    return from;
}

int main(int argc, char **argv) {
    static OSSched sched;
    FILE *log;
    u32 size, last, every, given = 0, most = 0;
    s32 i, paused = 0;

    if (argc < 5) {
        return 1;
    }
    sTable = load(argv[1], "audio_table.bin", &sTableSize);
    sBank = load(argv[1], "audio.bin", &size);
    log = fopen(argv[2], "w");
    last = atof(argv[3]) * 60;
    every = atoi(argv[4]);

    audio_init(&sched);
    for (sVblank = 0; sVblank < last; sVblank++) {
        sNow = sVblank;
        for (i = 5; i < argc; i++) {
            char *at = strchr(argv[i], '@');
            s32 value = atoi(argv[i] + 1);
            if (sVblank != (u32) ((at ? atof(at + 1) : 0) * 60)) {
                continue;
            }
            switch (argv[i][0]) {
                case 'm': music_play(value); break;
                case 'j': music_jingle_play(value); break;
                case 's': sound_play(value, NULL); break;
                case 'd': sound_play_direct(value, NULL); break;
                case 't': music_tempo_set_relative(value / 100.0f); break;
                case 'v': music_voicelimit_set(value); break;
                case 'x': music_stop(); break;
                case 'p': paused = value * 60 / 1000; break;
            }
        }
        if (paused > 0) {
            paused--;
            continue;
        }
        if (sVblank % 2 == 0) {
            sound_update_queue(2);
        }
        if (sVblank % every == 0) {
            audio_frame();
            given = log_commands(log, given);
            if (gAudioShared->channels > most) {
                most = gAudioShared->channels;
            }
        }
    }
    audio_host_run(last * AUDIO_RATE / 60);
    fclose(log);
    printf("late %u dropped %u overflow %u clipped %u channels %u heap %d\n", gAudioShared->late, gAudioShared->dropped,
           gAudioShared->overflow, gAudioHostClipped, most, gALHeap.cur - gALHeap.base);
    return 0;
}
