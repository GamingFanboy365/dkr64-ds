/* ARM7 program: input, power management, storage (libnds) and sound (audio7.c). */
#include <nds.h>

#include "../arm9/platform_nds.h"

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

/* The lid is closed and the ARM9 has halted: see sleep_until_opened() in platform_nds.c. The steps are those that libnds takes
 * for its own sleep mode, which is switched off. */
static void sleep_until_opened(void) {
    swiChangeSoundBias(0, 0x400);

    int irq = enterCriticalSection();
    uint32_t ie = REG_IE, auxie = REG_AUXIE;
    uint32_t power = readPowerManagement(PM_CONTROL_REG);
    writePowerManagement(PM_CONTROL_REG, PM_LED_CONTROL(1)); /* backlights and amplifier off */
    REG_AUXIE = 0;
    REG_IE = IRQ_LID;
    while (1) {
        /* In this order, so that opening the lid right now is not missed. A pending interrupt ends the sleep at once. */
        REG_IF = IRQ_LID;
        if (!(REG_KEYXY & KEYXY_LID)) {
            break;
        }
        swiSleep();
        swiDelay(838000); /* 100 ms for the clock and the lid's switch to settle */
    }
    REG_IE = ie;
    REG_AUXIE = auxie;
    writePowerManagement(PM_CONTROL_REG, power);
    resyncClock();
    leaveCriticalSection(irq);

    swiChangeSoundBias(1, 0x400);

    REG_IPC_SYNC = IPC_SYNC_IRQ_REQUEST | NDS_SYNC_AWAKE << 8;
    while ((REG_IPC_SYNC & 0xF) == NDS_SYNC_HALTED) {
    }
    REG_IPC_SYNC = NDS_SYNC_NONE << 8;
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

    inputSetLidSleepDuration(0); /* the game has its own way */
    irqSet(IRQ_VBLANK, vblank_irq);
    irqEnable(IRQ_VBLANK);

    while (!sPowerOff) {
        /* Not swiWaitForVBlank(): FIFO messages are handled in another cooperative thread */
        cothread_yield_irq(IRQ_VBLANK);
        audio7_update();
        if ((REG_IPC_SYNC & 0xF) == NDS_SYNC_HALTED) {
            sleep_until_opened();
        }
    }
    /* Returning goes back to the loader, or to the DSi menu if there is none */
    return 0;
}
