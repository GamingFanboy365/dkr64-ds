/* Sound part of the test: a square wave with a slow tremolo, from the ARM7 only. */
#include <nds.h>

void audio7_init(void) {
    SCHANNEL_TIMER(8) = SOUND_FREQ(440 * 8);
    SCHANNEL_CR(8) = SCHANNEL_ENABLE | SOUND_VOL(60) | SOUND_PAN(64) | SOUND_FORMAT_PSG | (3 << 24);
}

void audio7_update(void) {
    static unsigned t;
    unsigned v = t++ & 63;
    SCHANNEL_CR(8) = (SCHANNEL_CR(8) & ~0x7F) | SOUND_VOL(20 + (v < 32 ? v : 63 - v));
}
