/* DSi platform layer: the platform section of port.h on top of libnds (BlocksDS). See docs/port/dsi.md. */
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <nds.h>
#include <fat.h>
#include <filesystem.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bottom_screen.h"
#include "platform_nds.h"
#include "port.h"

/* ---- buttons ---- */

/* The game has no touch controls. Everything it reads from the N64 controller has a button here; L is only used by its
 * debug code. Z is on the left shoulder because the right thumb holds A for a whole race. */
enum {
    N64_A = 0x8000, N64_B = 0x4000, N64_Z = 0x2000, N64_START = 0x1000, N64_R = 0x0010,
    N64_C_UP = 0x0008, N64_C_DOWN = 0x0004, N64_C_RIGHT = 0x0001
};

static const struct {
    uint16_t key;
    uint16_t n64;
    int8_t x, y;
} sButtonMap[] = {
    { KEY_LEFT, 0, -1, 0 },
    { KEY_RIGHT, 0, 1, 0 },
    { KEY_UP, 0, 0, 1 },
    { KEY_DOWN, 0, 0, -1 },
    { KEY_A, N64_A, 0, 0 },            /* accelerate, confirm */
    { KEY_B, N64_B, 0, 0 },            /* brake, back */
    { KEY_L, N64_Z, 0, 0 },            /* use item */
    { KEY_X, N64_Z, 0, 0 },            /* the same */
    { KEY_R, N64_R, 0, 0 },            /* hop, drift */
    { KEY_START, N64_START, 0, 0 },    /* pause */
    { KEY_Y, N64_C_RIGHT, 0, 0 },      /* map, in multiplayer */
    /* camera distance before the start; afterwards the course arrows, or the position display in multiplayer */
    { KEY_SELECT, N64_C_UP | N64_C_DOWN, 0, 0 },
};

/* The game subtracts a dead zone of 8 and limits the rest to 70. */
#define STICK_FULL 80

/* ---- state ---- */

#define SECTOR 512

/* The asset file is read in blocks, the most recently used of which are kept: level loads ask for many small pieces that
 * lie next to each other, and reload what the previous level used. */
#define BLOCK_BYTES 16384
#ifndef NDS_ASSET_CACHE_KB
#define NDS_ASSET_CACHE_KB 5120
#endif
#define MAX_BLOCKS (NDS_ASSET_CACHE_KB / (BLOCK_BYTES / 1024))
#define MAX_FILE_BLOCKS 2048
#define NO_BLOCK 0xFFFF

static volatile uint32_t sVblanks;
static void (*volatile sVblankHook)(void);
static int sAssets = -1;
static uint32_t sAssetBase, sAssetBytes; /* place in the file sAssets */
static uint8_t *sBlocks;
static uint32_t sBlockCount, sBlockClock;
static uint16_t sSlotOfBlock[MAX_FILE_BLOCKS];
static uint16_t sBlockOfSlot[MAX_BLOCKS];
static uint32_t sSlotUse[MAX_BLOCKS];
static const char *sAssetSource = "none";

static uint8_t sEeprom[PLAT_SAVE_BYTES] __attribute__((aligned(32)));
static uint8_t sSaveChanged[PLAT_SAVE_BYTES / SECTOR]; /* the sectors that differ from the file */
static uint32_t sSaveSectors; /* length of the file */
static char sSavePath[256];
static bool sSaveOk, sSavePending;

#define LOG_LINES 16
#define LOG_COLUMNS 64
static char sLog[LOG_LINES][LOG_COLUMNS];
static uint32_t sLogLine, sLogColumn;

/* ---- log and panic ---- */

static void log_text(const char *s) {
    nocashMessage(s);
    for (; *s != '\0'; s++) {
        char *line = sLog[sLogLine % LOG_LINES];
        if (*s == '\n') {
            line[sLogColumn] = '\0';
            sLogLine++;
            sLogColumn = 0;
            sLog[sLogLine % LOG_LINES][0] = '\0';
        } else if (sLogColumn < LOG_COLUMNS - 1) {
            line[sLogColumn++] = *s;
            line[sLogColumn] = '\0';
        }
    }
}

void plat_log(const char *fmt, ...) {
    /* no$gba's message register takes at most 120 characters */
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    for (size_t i = 0, n = strlen(buf); i < n; i += 100) {
        char part[101];
        strncpy(part, buf + i, 100);
        part[100] = '\0';
        log_text(part);
    }
}

void nds_print_recent_log(void) {
    for (uint32_t i = sLogLine >= LOG_LINES - 1 ? sLogLine - (LOG_LINES - 1) : 0; i <= sLogLine; i++) {
        const char *line = sLog[i % LOG_LINES];
        if (line[0] != '\0') {
            printf("%.32s%s", line, strlen(line) < 32 ? "\n" : "");
        }
    }
}

static void text_screen(void) {
    static PrintConsole console;
    REG_POWERCNT |= POWER_2D_B;
    REG_MASTER_BRIGHT_SUB = 0;
    videoSetModeSub(MODE_0_2D);
    vramSetBankH(VRAM_H_SUB_BG);
    REG_BLDCNT_SUB = 0;
    consoleInit(&console, 0, BgType_Text4bpp, BgSize_T_256x256, 15, 0, false, true);
}

void plat_panic(const char *fmt, ...) {
    char buf[256];
    void *caller = __builtin_return_address(0);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    plat_log("PANIC at %p: %s\n", caller, buf);
    sVblankHook = NULL;
    text_screen();
    printf("\x1b[31;1mThe game has stopped.\x1b[39;0m\n\n%s\n\nat %p, vblank %lu\n\n", buf, caller,
            (unsigned long) sVblanks);
    nds_print_recent_log();
    while ((getCPSR() & CPSR_MODE_MASK) == CPSR_MODE_SYSTEM) {
        /* keeps the FIFO going, so that the power button works */
        cothread_yield_irq(IRQ_VBLANK);
    }
    while (1) {
        /* called from an interrupt handler */
    }
}

/* ---- bottom screen ---- */

/* The picture fills VRAM H and I. A panic takes H back for its text. */
void plat_bottom_show(const uint8_t *pixels, const uint16_t *palette, int x, int y, int w, int h) {
    static bool ready;
    if (!ready) {
        videoSetModeSub(MODE_5_2D);
        vramSetBankH(VRAM_H_SUB_BG);
        vramSetBankI(VRAM_I_SUB_BG_0x06208000);
        bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
        ready = true;
    }
    static uint16_t shown[256];
    if (memcmp(shown, palette, sizeof(shown)) != 0) {
        memcpy(shown, palette, sizeof(shown));
        memcpy(BG_PALETTE_SUB, palette, sizeof(shown));
    }
    for (; h > 0; h--, y++) {
        int at = y * BOTTOM_W + x;
        memcpy((uint8_t *) BG_GFX_SUB + at, pixels + at, w); /* aligned, so by words: VRAM has no byte writes */
    }
}

/* ---- time ---- */

void nds_set_vblank_hook(void (*hook)(void)) {
    sVblankHook = hook;
}

static void vblank_irq(void) {
    sVblanks++;
    if (sVblankHook != NULL) {
        sVblankHook();
    }
}

uint32_t plat_vblank_count(void) {
    return sVblanks;
}

uint64_t plat_time_us(void) {
    /* The system counter runs at BUS_CLOCK / 64. The factor is 1.9097; its fraction is applied in 32.32 fixed point. */
    static const uint32_t frac = (uint32_t) ((64000000.0 / BUS_CLOCK - 1.0) * 4294967296.0);
    uint64_t t = systemCounterGetTicks();
    return t + (t >> 32) * frac + (((t & 0xFFFFFFFF) * frac) >> 32);
}

void plat_wait_vblank(void) {
    /* Not swiWaitForVBlank(): libnds handles messages from the ARM7 in a cooperative thread of its own, which only runs
     * when this one yields. */
    coro_check_stacks();
    cothread_yield_irq(IRQ_VBLANK);
}

/* ---- lid ---- */

/* In sleep mode the clock of the whole console stops, and whatever is on the bus at that moment is lost. libnds has the ARM9
 * wait in a loop meanwhile, but at 134 MHz (and with the cache) that loop ends after about 12 ms, long before the ARM7 is
 * done with fading out the sound and stops the clock. The game then ran on and crashed on a real DSi, on whatever instruction
 * it had come to. So this does not use libnds: the ARM9 halts, tells the ARM7 so, and only the ARM7's answer wakes it. */
#define LID_VBLANKS 20 /* closed for as long as this */

static ITCM_CODE __attribute__((noinline, target("arm"))) void halt_until_awake(void) {
    REG_IPC_SYNC = IPC_SYNC_IRQ_ENABLE | IPC_SYNC_IRQ_REQUEST | NDS_SYNC_HALTED << 8;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0)); /* drain the write buffer */
    while (1) {
        REG_IF = IRQ_IPC_SYNC;
        if ((REG_IPC_SYNC & 0xF) == NDS_SYNC_AWAKE) {
            break;
        }
        __asm__ volatile("mcr p15, 0, %0, c7, c0, 4" : : "r"(0)); /* halt; needs IME = 1, but not interrupts in CPSR */
    }
}

static void sleep_until_opened(void) {
    /* The picture is finished first. No file is being read, as the game reads the controller in the same thread. */
    for (int i = 0; i < 10 && !nds_gx_idle(); i++) {
        plat_wait_vblank();
    }
    if (!nds_gx_idle()) {
        return; /* tried again when the controller is read next */
    }
    plat_save_flush();
    uint32_t cpsr = getCPSR();
    setCPSR(cpsr | CPSR_FLAG_IRQ_DIS);
    uint32_t ie = REG_IE;
    REG_IE = IRQ_IPC_SYNC;
    halt_until_awake();
    REG_IPC_SYNC = NDS_SYNC_NONE << 8;
    REG_IF = IRQ_VBLANK; /* one from 100 ms ago; the handler has to run at the start of a vertical blank */
    REG_IE = ie;
    setCPSR(cpsr);
}

/* ---- controller ---- */

int plat_pad(int port, uint16_t *buttons, int8_t *stick_x, int8_t *stick_y) {
    *buttons = 0;
    *stick_x = *stick_y = 0;
    if (port != 0) {
        return 0;
    }
    /* X and Y arrive as messages from the ARM7; handle them even when the game never has time to wait */
    cothread_yield();
    scanKeys();
    uint32_t keys = keysHeld();
    static uint32_t opened;
    if (!(keys & KEY_LID)) {
        opened = sVblanks;
    } else if (sVblanks - opened >= LID_VBLANKS) {
        sleep_until_opened();
        opened = sVblanks;
    }
    int x = 0, y = 0;
    for (size_t i = 0; i < sizeof(sButtonMap) / sizeof(sButtonMap[0]); i++) {
        if (keys & sButtonMap[i].key) {
            *buttons |= sButtonMap[i].n64;
            x += sButtonMap[i].x;
            y += sButtonMap[i].y;
        }
    }
    *stick_x = x * STICK_FULL;
    *stick_y = y * STICK_FULL;
    return 1;
}

/* ---- assets ---- */

static void file_read(uint32_t offset, void *dst, uint32_t size) {
    for (int attempt = 0; attempt < 3; attempt++) {
        if (lseek(sAssets, sAssetBase + offset, SEEK_SET) == (off_t) (sAssetBase + offset) && read(sAssets, dst, size) == (ssize_t) size) {
            return;
        }
        plat_log("asset read of %lu bytes at 0x%lX failed, errno %d\n", (unsigned long) size, (unsigned long) offset,
                 errno);
    }
    plat_panic("Cannot read the game data (%lu bytes at 0x%lX). Was the SD card removed?", (unsigned long) size,
               (unsigned long) offset);
}

/* Returns the slot for a block that is not cached yet and reserves it. */
static uint32_t slot_take(uint32_t block) {
    uint32_t best = 0;
    for (uint32_t i = 0; i < sBlockCount; i++) {
        if (sBlockOfSlot[i] == NO_BLOCK) {
            best = i;
            break;
        }
        if (sSlotUse[i] < sSlotUse[best]) {
            best = i;
        }
    }
    if (sBlockOfSlot[best] != NO_BLOCK) {
        sSlotOfBlock[sBlockOfSlot[best]] = NO_BLOCK;
    }
    sBlockOfSlot[best] = block;
    sSlotOfBlock[block] = best;
    return best;
}

static uint32_t block_size(uint32_t block) {
    uint32_t start = block * BLOCK_BYTES;
    return sAssetBytes - start < BLOCK_BYTES ? sAssetBytes - start : BLOCK_BYTES;
}

void plat_asset_read(uint32_t offset, void *dst, uint32_t size) {
    uint8_t *out = dst;

    if (offset > sAssetBytes || size > sAssetBytes - offset) {
        plat_panic("Game data read outside the file: %lu bytes at 0x%lX", (unsigned long) size, (unsigned long) offset);
    }
    /* The ARM7 and the DMA controllers cannot see DTCM, so nothing is read straight into it. */
    bool direct = ((uintptr_t) dst & 31) == 0 && (uintptr_t) dst >= 0x02000000 && (uintptr_t) dst + size <= 0x02FF0000;

    while (size != 0) {
        uint32_t block = offset / BLOCK_BYTES, skip = offset % BLOCK_BYTES;
        uint32_t part = BLOCK_BYTES - skip < size ? BLOCK_BYTES - skip : size;

        if (sSlotOfBlock[block] == NO_BLOCK && direct && skip == 0 && size >= BLOCK_BYTES) {
            /* A run of whole blocks goes to its destination in one request. Only the copy is kept. */
            uint32_t run = 1;
            while ((run + 1) * BLOCK_BYTES <= size && sSlotOfBlock[block + run] == NO_BLOCK) {
                run++;
            }
            file_read(offset, out, run * BLOCK_BYTES);
            for (uint32_t i = 0; i < run && i < sBlockCount; i++) {
                uint32_t slot = slot_take(block + i);
                memcpy(sBlocks + slot * BLOCK_BYTES, out + i * BLOCK_BYTES, BLOCK_BYTES);
                sSlotUse[slot] = ++sBlockClock;
            }
            offset += run * BLOCK_BYTES;
            out += run * BLOCK_BYTES;
            size -= run * BLOCK_BYTES;
            continue;
        }
        if (sSlotOfBlock[block] == NO_BLOCK) {
            file_read(block * BLOCK_BYTES, sBlocks + slot_take(block) * BLOCK_BYTES, block_size(block));
        }
        uint32_t slot = sSlotOfBlock[block];
        sSlotUse[slot] = ++sBlockClock;
        memcpy(out, sBlocks + slot * BLOCK_BYTES + skip, part);
        offset += part;
        out += part;
        size -= part;
    }
}

/* Opens the .nds file itself, in which assets.bin is the only file and so the first entry of the file table. NitroFS would
 * do the same, but its cluster table for quick seeking has room for 255 fragments. In a file with more, on a much used
 * card, it reads past the end of that table. */
static bool assets_open_rom(const char *rom) {
    uint32_t table, range[2];
    if (rom == NULL || !fatInitDefault() || (sAssets = open(rom, O_RDONLY)) < 0) {
        return false;
    }
    int words = fatInitLookupCache(sAssets, 2048);
    if (words > 0) {
        close(sAssets);
        sAssets = open(rom, O_RDONLY);
        fatInitLookupCache(sAssets, words * 4);
    }
    off_t size = lseek(sAssets, 0, SEEK_END);
    if (lseek(sAssets, 0x48, SEEK_SET) == 0x48 && read(sAssets, &table, 4) == 4
        && lseek(sAssets, table, SEEK_SET) == (off_t) table && read(sAssets, range, 8) == 8
        && range[0] >= 0x4000 && range[0] < range[1] && (off_t) range[1] <= size) {
        sAssetBase = range[0];
        sAssetBytes = range[1] - range[0];
        return true;
    }
    close(sAssets);
    return false;
}

static void assets_open_nitro(void) {
    if (!nitroFSInit(NULL)) {
        plat_panic("Game data not found (error %d).\n\nThe loader must say where the\n.nds file is. Start it from the\nSD card with TWiLight Menu++,\n"
                   "nds-hb-menu or Unlaunch.", errno);
    }
    sAssets = open("nitro:/assets.bin", O_RDONLY);
    if (sAssets < 0) {
        plat_panic("This .nds file has no assets.bin (error %d)", errno);
    }
    sAssetBytes = lseek(sAssets, 0, SEEK_END);
}

static void assets_init(const char *rom) {
    if (!assets_open_rom(rom)) {
        assets_open_nitro();
    }
    if (sAssetBytes > MAX_FILE_BLOCKS * BLOCK_BYTES) {
        plat_panic("assets.bin is too large");
    }
    memset(sSlotOfBlock, 0xFF, sizeof(sSlotOfBlock));
    memset(sBlockOfSlot, 0xFF, sizeof(sBlockOfSlot));
    for (sBlockCount = MAX_BLOCKS; sBlockCount >= 4; sBlockCount /= 2) {
        sBlocks = memalign(32, sBlockCount * BLOCK_BYTES);
        if (sBlocks != NULL) {
            break;
        }
    }
    if (sBlocks == NULL) {
        plat_panic("Not enough memory for the game data");
    }
}

const char *nds_asset_source(void) {
    return sAssetSource;
}

/* ---- save data ---- */

/* While this is on, the ARM7 waits with restarting the console: see power_leave() in port/nds/arm7/main.c. */
static void save_begin(void) {
    if ((REG_IPC_SYNC >> 8 & 0xF) == NDS_SYNC_SAVING) {
        return;
    }
    REG_IPC_SYNC = NDS_SYNC_SAVING << 8;
    if ((REG_IPC_SYNC & 0xF) == NDS_SYNC_POWER) {
        /* Too late, the ARM7 may have looked just before */
        REG_IPC_SYNC = NDS_SYNC_NONE << 8;
        while (1) {
            swiWaitForVBlank();
        }
    }
}

static void save_end(void) {
    REG_IPC_SYNC = NDS_SYNC_NONE << 8;
}

static bool save_load(void) {
    bool ok = false;
    FILE *f = fopen(sSavePath, "rb");
    if (f != NULL) {
        size_t n = fread(sEeprom, 1, sizeof(sEeprom), f);
        ok = n >= PLAT_EEPROM_BYTES;
        n = ok ? n / SECTOR * SECTOR : 0;
        sSaveSectors = n / SECTOR;
        memset(sEeprom + n, 0xFF, sizeof(sEeprom) - n);
        fclose(f);
    }
    return ok;
}

/* The file is overwritten in place, and only where it changed. The game's progress is the first sector, so a write that is
 * cut off later on can at worst damage a ghost, which the game notices. New ghosts make the file longer, without gaps. */
static bool save_write(void) {
    uint32_t sectors = 1, first, i;
    for (i = 0; i < PLAT_SAVE_BYTES / SECTOR; i++) {
        if (sSaveChanged[i]) sectors = i + 1;
    }
    for (i = sSaveSectors; i < sectors; i++) sSaveChanged[i] = 1;

    FILE *f = fopen(sSavePath, "r+b");
    if (f == NULL) {
        f = fopen(sSavePath, "wb");
    }
    if (f == NULL) {
        return false;
    }
    bool ok = true;
    for (i = 0; ok && i < sectors;) {
        if (!sSaveChanged[i]) {
            i++;
            continue;
        }
        for (first = i; i < sectors && sSaveChanged[i]; i++) {}
        ok = fseek(f, first * SECTOR, SEEK_SET) == 0 &&
             fwrite(sEeprom + first * SECTOR, SECTOR, i - first, f) == i - first;
    }
    ok = fclose(f) == 0 && ok;
    if (ok) {
        memset(sSaveChanged, 0, sizeof(sSaveChanged));
        if (sectors > sSaveSectors) sSaveSectors = sectors;
    }
    return ok;
}

static bool save_store(void) {
    save_begin();
    bool ok = save_write();
    save_end();
    return ok;
}

static bool save_try(const char *path) {
    snprintf(sSavePath, sizeof(sSavePath), "%s", path);
    return save_load() || save_store();
}

static void save_init(const char *rom) {
    memset(sEeprom, 0xFF, sizeof(sEeprom)); /* an erased EEPROM; the game then creates its data */

    /* Next to the .nds file; the root of the SD card if that is not writable or not known */
    if (rom != NULL && strchr(rom, ':') != NULL && strncmp(rom, "nand", 4) != 0 && strlen(rom) + 5 < sizeof(sSavePath)) {
        char path[sizeof(sSavePath)];
        strcpy(path, rom);
        char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
        strcpy(dot != NULL && dot > slash ? dot : path + strlen(path), ".sav");
        sSaveOk = save_try(path);
    }
    if (!sSaveOk) {
        sSaveOk = fatInitDefault() && save_try("sd:/dkr64ds.sav");
    }
    plat_log("save data: %s\n", sSaveOk ? sSavePath : "no writable storage, kept in RAM only");
}

const char *nds_save_path(void) {
    return sSaveOk ? sSavePath : NULL;
}

void plat_eeprom_read(uint32_t offset, void *dst, uint32_t size) {
    if (offset > PLAT_SAVE_BYTES || size > PLAT_SAVE_BYTES - offset) {
        plat_panic("save data read of %lu bytes at %lu", (unsigned long) size, (unsigned long) offset);
    }
    memcpy(dst, sEeprom + offset, size);
}

void plat_eeprom_write(uint32_t offset, const void *src, uint32_t size) {
    if (offset > PLAT_SAVE_BYTES || size > PLAT_SAVE_BYTES - offset) {
        plat_panic("save data write of %lu bytes at %lu", (unsigned long) size, (unsigned long) offset);
    }
    if (memcmp(sEeprom + offset, src, size) == 0) {
        return;
    }
    for (uint32_t i = offset; i < offset + size; i++) {
        if (sEeprom[i] != ((const uint8_t *) src)[i - offset]) sSaveChanged[i / SECTOR] = 1;
    }
    memcpy(sEeprom + offset, src, size);
    sSavePending = sSaveOk;
    if (sSavePending) save_begin();
}

int plat_save_pending(void) {
    return sSavePending;
}

int plat_save_flush(void) {
    if (!sSavePending) {
        return 1;
    }
    sSavePending = false;
    if (!save_store()) {
        /* e.g. the card was removed or is full: go on without it, and try again at the next write */
        plat_log("cannot write %s, errno %d\n", sSavePath, errno);
        return 0;
    }
    plat_log("saved\n");
    return 1;
}

/* ---- start ---- */

uint32_t nds_free_ram(void) {
    return mallinfo().fordblks + (getHeapLimit() - getHeapEnd());
}

void plat_init(void) {
    const char *rom = NULL;

    defaultExceptionHandler();
    irqSet(IRQ_VBLANK, vblank_irq);
    irqEnable(IRQ_VBLANK);
    if (!isDSiMode()) {
        plat_panic("This game needs a Nintendo\nDSi or 3DS, in DSi mode.");
    }
    setCpuClock(true);
    text_screen(); /* the bottom screen is white while it is off */
    printf("\n Loading...\n"); /* several seconds from a slow SD card */

    if (__system_argv->argvMagic == ARGV_MAGIC && __system_argv->argc >= 1) {
        rom = __system_argv->argv[0];
    }
    assets_init(rom);
    if (rom != NULL && strncmp(rom, "sd:", 3) == 0) {
        sAssetSource = "sd:";
    } else if (rom != NULL && strchr(rom, ':') != NULL) {
        sAssetSource = rom;
    } else {
        sAssetSource = "card";
    }
    save_init(rom);
    plat_log("DSi mode, assets %lu KB from %s, cache %lu KB, %lu KB free\n", (unsigned long) sAssetBytes / 1024,
             sAssetSource, (unsigned long) sBlockCount * (BLOCK_BYTES / 1024), (unsigned long) nds_free_ram() / 1024);
}
