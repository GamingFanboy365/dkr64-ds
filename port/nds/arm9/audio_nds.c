/* ARM9 end of the audio back end: shares the command ring with the ARM7 (port/nds/arm7/audio7.c). */
#include <nds.h>
#include <malloc.h>
#include <string.h>
#include "port.h"
#include "audio_port.h"

AudioShared *gAudioShared;

/* Whole cache lines, because this side only uses the uncached mirror. */
static union {
    AudioShared shared;
    uint8_t lines[(sizeof(AudioShared) + 31) & ~31];
} sMemory __attribute__((aligned(32)));

void audio_backend_init(void) {
    DC_FlushRange(&sMemory, sizeof(sMemory));
    gAudioShared = memUncached(&sMemory);
    memset(gAudioShared, 0, sizeof(*gAudioShared));
    fifoSendAddress(FIFO_AUDIO_PORT, &sMemory);
}

uint32_t audio_backend_clock(void) {
    return gAudioShared->clock;
}

void *audio_backend_sample_memory(uint32_t size) {
    void *samples = memalign(32, (size + 31) & ~31);
    if (samples == NULL) {
        plat_panic("no memory for %u bytes of samples", (unsigned) size);
    }
    return samples;
}

void audio_backend_samples_ready(void *samples, uint32_t size) {
    DC_FlushRange(samples, size);
}
