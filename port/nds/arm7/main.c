/* ARM7 program: input, power management, storage (libnds) and sound (audio7.c). */
#include <nds.h>

/* Implemented by audio7.c. audio7_init runs once, after the FIFO is ready; audio7_update runs after every vertical
 * blank. Anything that needs a finer clock can start timer 0 or 1 in audio7_init; libnds uses timers 2 and 3. */
void audio7_init(void);
void audio7_update(void);

__attribute__((weak)) void audio7_init(void) {
}

__attribute__((weak)) void audio7_update(void) {
}

static volatile bool sPowerOff;

static void power_button(void) {
    sPowerOff = true;
}

static void vblank_irq(void) {
    inputGetAndSend();
}

int main(void) {
    enableSound();
    readUserSettings();
    ledBlink(0);
    touchInit();

    irqInit();
    fifoInit();
    systemCounterSetup();
    installSoundFIFO();
    installSystemFIFO(); /* also serves the SD card to the ARM9 */
    setPowerButtonCB(power_button);

    /* The date, which the file system on the ARM9 needs as soon as it creates a file. Without this it is whatever the
     * loader left in RAM, and libnds crashes if that is not a valid date. */
    initClockIRQSystemTask();

    audio7_init();

    irqSet(IRQ_VBLANK, vblank_irq);
    irqEnable(IRQ_VBLANK);

    while (!sPowerOff) {
        /* Not swiWaitForVBlank(): FIFO messages are handled in another cooperative thread */
        cothread_yield_irq(IRQ_VBLANK);
        audio7_update();
    }
    /* Returning goes back to the loader, or to the DSi menu if there is none */
    return 0;
}
