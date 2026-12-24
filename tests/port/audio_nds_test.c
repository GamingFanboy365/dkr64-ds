/* The game's audio on a DSi (or tools/port/emu): plays a song and effects. See audio_nds_test.mk. */
#include "audio.h"
#include "audio_spatial.h"
#include "audiomgr.h"
#include "asset_loading.h"
#include "memory.h"
#include "port.h"
#include "audio_port.h"

#ifndef SONG
#define SONG 22
#endif

void *malloc(unsigned int size);
void free(void *p);

#define TABLE_SIZE 52 /* the asset file is audio_table.bin followed by audio.bin */

u32 *asset_table_load(UNUSED u32 index) {
    u32 *table = malloc(TABLE_SIZE);
    plat_asset_read(0, table, TABLE_SIZE);
    return table;
}
s32 asset_load(UNUSED u32 index, u32 address, s32 offset, s32 size) {
    plat_asset_read(TABLE_SIZE + offset, (void *) address, size);
    return size;
}
u8 *asset_rom_offset(UNUSED u32 index, u32 offset) {
    return (u8 *) offset;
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

int main(void) {
    static OSSched sched;
    u32 frame, spent = 0, most = 0, calls = 0;

    plat_init();
    audio_init(&sched);
    plat_log("clock %u after loading\n", (unsigned) gAudioShared->clock);
    music_play(SONG);
    for (frame = 0;; frame++) {
        plat_wait_vblank();
#ifdef EFFECTS
        if (frame % 45 == 30) {
            sound_play(1 + frame / 45 * 3, NULL);
        }
#endif
        if (frame % 2 == 0) {
            u32 time = plat_time_us();
            sound_update_queue(2);
            audio_frame();
            time = plat_time_us() - time;
            spent += time;
            calls++;
            most = time > most ? time : most;
        }
        if (frame % 300 == 299) {
            plat_log("frame %u clock %u late %u dropped %u overflow %u channels %u; audio_frame %u us, most %u\n", frame,
                     (unsigned) gAudioShared->clock, (unsigned) gAudioShared->late, (unsigned) gAudioShared->dropped,
                     (unsigned) gAudioShared->overflow, (unsigned) gAudioShared->channels, (unsigned) (spent / calls),
                     (unsigned) most);
            spent = most = calls = 0;
        }
    }
}
