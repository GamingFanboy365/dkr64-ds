/* ARM7 end of the audio back end: executes the commands of the ARM9 and drives the sound channels.
 *
 * Uses timers 0 and 1. libnds needs 2 and 3; 1 would also be the microphone's, which the game does not use.
 * Nothing else may touch the sound channels (libnds only does when the ARM9 calls its sound functions). */
#include <nds.h>
#include "audio_port.h"

#define CYCLES_PER_TICK 760 /* of the bus clock / 64: AUDIO_TICK samples, 0.006% long */

static inline void hw_start(uint32_t c, uint32_t format, uint32_t base, uint32_t loop, uint32_t length) {
    uint32_t start = loop == AUDIO_NO_LOOP ? 0 : loop;
    REG_SOUNDXSAD(c) = base;
    REG_SOUNDXPNT(c) = start;
    REG_SOUNDXLEN(c) = length / 4 - start;
    REG_SOUNDXCNT(c) = SOUNDXCNT_ENABLE | format << 29 | SOUNDXCNT_PAN(64)
                       | (loop == AUDIO_NO_LOOP ? SOUNDXCNT_ONE_SHOT : SOUNDXCNT_REPEAT);
}

static inline void hw_stop(uint32_t c) {
    REG_SOUNDXCNT(c) = 0;
}

static inline uint32_t hw_busy(uint32_t c) {
    return REG_SOUNDXCNT(c) & SOUNDXCNT_ENABLE;
}

static inline void hw_level(uint32_t c, uint32_t volume, uint32_t divider, uint32_t pan) {
    /* not the whole register, which could restart a channel that has just ended */
    *(vu16 *) &REG_SOUNDXCNT(c) = volume | divider << 8;
    REG_SOUNDXPAN(c) = pan;
}

static inline void hw_period(uint32_t c, uint32_t period) {
    REG_SOUNDXTMR(c) = -period;
}

static inline void hw_master(uint32_t volume) {
    REG_MASTER_VOLUME = volume;
}

#include "../../common/audio_voice.h"

static AudioShared *sShared;
static uint16_t sTicks;

static void audio7_tick(void) {
    /* Timer 1 counts the ticks, so none is lost if this interrupt is held up. */
    uint16_t missing = TIMER_DATA(1) - sTicks;
    if (missing > 32) {
        sTicks += missing - 32;
        missing = 32;
    }
    sTicks += missing;
    while (missing-- != 0) {
        audio_tick(sShared);
    }
}

/* The ARM9 is ready. */
static void audio7_start(void *address, void *userdata) {
    (void) userdata;
    TIMER_CR(0) = 0;
    TIMER_CR(1) = 0;
    sShared = address;
    sTicks = 0;
    audio_voice_init();
    TIMER_DATA(0) = -CYCLES_PER_TICK;
    TIMER_DATA(1) = 0;
    irqSet(IRQ_TIMER0, audio7_tick);
    irqEnable(IRQ_TIMER0);
    TIMER_CR(1) = TIMER_ENABLE | TIMER_CASCADE;
    TIMER_CR(0) = TIMER_ENABLE | TIMER_IRQ_REQ | ClockDivider_64;
}

/* To be called once, after irqInit() and fifoInit(). */
void audio7_init(void) {
    enableSound();
    /* a loader may leave its music playing, from memory that has other contents now */
    REG_SNDCAP0CNT = REG_SNDCAP1CNT = 0;
    for (uint32_t c = 0; c < 16; c++) {
        hw_stop(c);
    }
    fifoSetAddressHandler(FIFO_AUDIO_PORT, audio7_start, NULL);
}

/* Nothing to do: everything happens in the interrupt. */
void audio7_update(void) {
}
