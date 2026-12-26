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

enum { POWER_NONE, POWER_RESTART, POWER_OFF };
enum { SAVE_VBLANKS = 240 }; /* a save that takes longer than 4 seconds is not going to end */

static volatile int sPower;

/* Instead of libnds's handler, which switches off at once if the button is held, even in the middle of a save. */
static void power_button(void) {
    int status = i2cReadRegister(I2C_PM, I2CREGPM_PWRIF);
    if (status & BIT(1)) {
        sPower = POWER_OFF; /* held */
    } else if ((status & BIT(0)) && sPower == POWER_NONE) {
        sPower = POWER_RESTART; /* tapped */
    }
}

static void power_button_init(void) {
    if (!isDSiMode()) {
        return;
    }
    irqSetAUX(IRQ_I2C, power_button);
    /* A tap is an interrupt. Some loaders leave the other mode on, in which the console restarts by itself, also during a save. */
    int irq = enterCriticalSection();
    i2cWriteRegister(I2C_PM, I2CREGPM_MMCPWR, i2cReadRegister(I2C_PM, I2CREGPM_MMCPWR) | 1);
    leaveCriticalSection(irq);
}

/* Restarting is how DSi games go back to the menu (GBATEK, "DSi Power Button"). Returning from main() is not: if a loader has
 * left its "bootstub" in memory, libnds then makes the ARM9 jump there from an interrupt handler, wherever the game is. */
static void power_leave(void) {
    REG_IPC_SYNC = NDS_SYNC_POWER << 8;
    for (int i = 0; i < SAVE_VBLANKS; i++) {
        /* at least one, so that the ARM9 has seen the message; and the ARM9 needs this CPU for the SD card */
        cothread_yield_irq(IRQ_VBLANK);
        audio7_update();
        if ((REG_IPC_SYNC & 0xF) != NDS_SYNC_SAVING) {
            break;
        }
    }
    swiChangeSoundBias(0, 0x400);
    enterCriticalSection();
    if (sPower == POWER_RESTART) {
        systemReboot();
        swiDelay(100 * 0x20BA);
    }
    systemShutDown();
    while (1) {
    }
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
    power_button_init();

    /* The date, which the file system on the ARM9 needs as soon as it creates a file. Without this it is whatever the
     * loader left in RAM, and libnds crashes if that is not a valid date. */
    initClockIRQSystemTask();

    audio7_init();

    inputSetLidSleepDuration(0); /* the game has its own way */
    irqSet(IRQ_VBLANK, vblank_irq);
    irqEnable(IRQ_VBLANK);

    while (sPower == POWER_NONE) {
        /* Not swiWaitForVBlank(): FIFO messages are handled in another cooperative thread */
        cothread_yield_irq(IRQ_VBLANK);
        audio7_update();
        if ((REG_IPC_SYNC & 0xF) == NDS_SYNC_HALTED) {
            sleep_until_opened();
        }
    }
    power_leave();
}
