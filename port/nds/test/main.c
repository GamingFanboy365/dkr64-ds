/* Test of the DSi platform layer and of the emulator: 3D, asset file, memory, log, sound, buttons. */
#include <nds.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coro.h"
#include "platform_nds.h"
#include "port.h"

/* The renderer is not part of this program; platform_nds.c asks before the console goes to sleep. */
bool nds_gx_idle(void) {
    return true;
}

static uint32_t sCrcTable[256];
DTCM_BSS static uint32_t sDtcmProbe[4];

static uint32_t crc32(uint32_t crc, const uint8_t *p, uint32_t n) {
    crc = ~crc;
    while (n--) {
        crc = sCrcTable[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

/* A copy through the data cache followed by a DMA that does not see it: shows whether the emulator models the cache. */
static bool cache_is_modelled(void) {
    static uint32_t src[8] __attribute__((aligned(32))), dst[8] __attribute__((aligned(32)));
    for (int i = 0; i < 8; i++) {
        src[i] = 1;
    }
    DC_FlushAll();
    (void) *(volatile uint32_t *) src; /* load the line, so that the write stays in the cache */
    *(volatile uint32_t *) src = 2;
    dmaCopyWords(3, src, dst, 32);
    DC_InvalidateRange(dst, 32);
    return *(volatile uint32_t *) dst == 1;
}

/* Cycles per access for a few kinds of memory access, against the figures in GBATEK. */
ITCM_CODE __attribute__((noinline, target("arm"))) static uint32_t time_loads(volatile uint32_t *p, int count, int step) {
    cpuStartTiming(0);
    for (int i = 0; i < count; i += 4) {
        (void) *p; p += step;
        (void) *p; p += step;
        (void) *p; p += step;
        (void) *p; p += step;
    }
    return cpuEndTiming() * 4; /* bus cycles to ARM9 cycles */
}

static unsigned tenths(uint32_t cycles, uint32_t base, uint32_t count) {
    return (cycles - base) * 10 / count;
}

static void memory_timing(void) {
    uint32_t *buf = memalign(32, 256 * 1024);
    unsigned miss, hit, uncached, dtcm, vram;
    DC_FlushRange(buf, 256 * 1024);
    time_loads(buf, 4, 0);
    uint32_t none = time_loads(buf, 4, 0);
    miss = tenths(time_loads(buf, 4096, 8), none, 4096);
    hit = tenths(time_loads(buf, 4096, 0), none, 4096);
    uncached = tenths(time_loads(memUncached(buf), 4096, 8), none, 4096);
    dtcm = tenths(time_loads(sDtcmProbe, 4096, 0), none, 4096);
    vram = tenths(time_loads((volatile uint32_t *) BG_PALETTE, 4096, 0), none, 4096);
    plat_log("cycles per load, loop included: miss %u.%u hit %u.%u uncached %u.%u dtcm %u.%u palette %u.%u\n", miss / 10,
             miss % 10, hit / 10, hit % 10, uncached / 10, uncached % 10, dtcm / 10, dtcm % 10, vram / 10, vram % 10);
    free(buf);
}

static uint32_t check_assets(void) {
    enum { CHUNK = 256 * 1024 };
    uint8_t *buf = memalign(32, CHUNK);
    uint32_t crc = 0, offset, us;
    extern uint32_t test_asset_size(void);
    uint32_t size = test_asset_size();
    uint64_t start = plat_time_us();

    for (offset = 0; offset < size; offset += CHUNK) {
        plat_asset_read(offset, buf, size - offset < CHUNK ? size - offset : CHUNK);
    }
    us = plat_time_us() - start;
    plat_log("read %lu KB in %lu ms, %lu KB/s\n", (unsigned long) size / 1024, (unsigned long) us / 1000,
             (unsigned long) ((uint64_t) size * 1000000 / 1024 / us));
    for (offset = 0; offset < size; offset += CHUNK) {
        uint32_t n = size - offset < CHUNK ? size - offset : CHUNK;
        plat_asset_read(offset, buf, n);
        crc = crc32(crc, buf, n);
    }
    /* unaligned pieces that cross block borders, and a destination in DTCM, must give the same data */
    uint8_t small[100];
    for (offset = 5; offset + 100 < CHUNK; offset += 16331) {
        plat_asset_read(offset, small, 100);
        plat_asset_read(0, buf, CHUNK);
        if (memcmp(small, buf + offset, 100) != 0) {
            plat_panic("small read at %lu differs", (unsigned long) offset);
        }
    }
    free(buf);
    return crc;
}

uint32_t test_asset_size(void) {
    FILE *f = fopen("nitro:/assets.bin", "rb");
    fseek(f, 0, SEEK_END);
    uint32_t n = ftell(f);
    fclose(f);
    return n;
}

static Coro sMainCoro, sCoro[2];
static int sCoroSum;

static void coro_body(void *arg) {
    int me = (int) arg;
    double x = me; /* needs an aligned stack in printf */
    char text[32];
    for (;;) {
        x += 0.5;
        snprintf(text, sizeof(text), "%.1f %llu", x, 1ull << 40);
        if (strcmp(text + 4, "1099511627776") != 0) {
            plat_panic("thread printed %s", text);
        }
        plat_wait_vblank(); /* sleeping must work on any stack */
        sCoroSum += me;
        coro_switch(&sCoro[me - 1], me == 1 ? &sCoro[1] : &sMainCoro);
    }
}

static void check_threads(void) {
    coro_create(&sCoro[0], 0, coro_body, (void *) 1);
    coro_create(&sCoro[1], 1, coro_body, (void *) 2);
    for (int i = 0; i < 5; i++) {
        coro_switch(&sMainCoro, &sCoro[0]);
    }
    plat_log("threads %s, stack bytes never used: %lu %lu\n", sCoroSum == 15 ? "ok" : "BROKEN",
             (unsigned long) nds_stack_unused(0), (unsigned long) nds_stack_unused(1));
}

int main(void) {
    static uint16_t texture[64 * 64];
    int tex;
    uint32_t crc, boots = 0;
    /* the way to have a large static buffer, see docs/port/dsi.md */
    TWL_BSS static uint8_t pool[8 * 1024 * 1024];

    plat_init();

    videoSetMode(MODE_0_3D);
    vramSetBankA(VRAM_A_TEXTURE);
    videoSetModeSub(MODE_0_2D);
    vramSetBankH(VRAM_H_SUB_BG);
    static PrintConsole console;
    consoleInit(&console, 0, BgType_Text4bpp, BgSize_T_256x256, 15, 0, false, true);

    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) {
            c = c & 1 ? 0xEDB88320 ^ (c >> 1) : c >> 1;
        }
        sCrcTable[i] = c;
    }

    plat_log("data cache %s\n", cache_is_modelled() ? "behaves like hardware" : "is transparent (emulator without cache)");
    memory_timing();
    check_threads();
    crc = check_assets();
    plat_log("assets crc32 %08lx\n", (unsigned long) crc);

    memset(pool, 0x5A, 8 * 1024 * 1024);
    plat_log("8 MB pool at %p, %lu KB still free\n", pool, (unsigned long) nds_free_ram() / 1024);

    plat_eeprom_read(0, &boots, 4);
    boots = boots == 0xFFFFFFFF ? 1 : boots + 1;
    plat_eeprom_write(0, &boots, 4);
    plat_save_flush();
    plat_log("start number %lu according to the save data\n", (unsigned long) boots);

    glInit();
    glEnable(GL_TEXTURE_2D);
    glClearColor(4, 6, 12, 31);
    glClearPolyID(63);
    glClearDepth(0x7FFF);
    glViewport(0, 0, 255, 191);
    glGenTextures(1, &tex);
    glBindTexture(0, tex);
    for (int i = 0; i < 64 * 64; i++) {
        int x = i % 64, y = i / 64;
        texture[i] = ((x ^ y) & 8 ? RGB15(31, 31, 31) : RGB15(x / 2, y / 2, 8)) | BIT(15);
    }
    glTexImage2D(0, 0, GL_RGBA, 64, 64, 0, TEXGEN_TEXCOORD, texture);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(60, 256.0 / 192.0, 0.1, 40);

    for (int frame = 0;; frame++) {
        uint16_t buttons;
        int8_t x, y;
        plat_pad(0, &buttons, &x, &y);

        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        gluLookAt(0, 0, 2.4, 0, 0, 0, 0, 1, 0);
        glRotateZi(frame * 128);
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);
        glColor3b(255, 255, 255);
        glBegin(GL_TRIANGLES);
        glTexCoord2t16(inttot16(0), inttot16(64));
        glVertex3f(-1, -0.8, 0);
        glTexCoord2t16(inttot16(64), inttot16(64));
        glVertex3f(1, -0.8, 0);
        glTexCoord2t16(inttot16(32), 0);
        glVertex3f(0, 1, 0);
        glEnd();
        glFlush(0);

        printf("\x1b[0;0HDKR64 DS platform test\n\nassets %-10.10s crc32 %08lx\nsave   %-24.24s\nstart number %lu\n"
                "free RAM %lu KB\nvblank %lu, %lu ms\n\nN64 buttons %04x stick %3d %3d\n", nds_asset_source(), crc,
                nds_save_path() ? nds_save_path() : "RAM only", boots, nds_free_ram() / 1024, plat_vblank_count(),
                (unsigned long) (plat_time_us() / 1000), buttons, x, y);
        static const char *names[] = { "A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y" };
        printf("DSi buttons:");
        for (int i = 0; i < 12; i++) {
            if (keysHeld() & BIT(i)) {
                printf(" %s", names[i]);
            }
        }
        printf("\x1b[K\n");
        if (keysHeld() == (KEY_SELECT | KEY_L)) {
            plat_panic("test of the panic screen");
        }
        if (keysHeld() == (KEY_SELECT | KEY_R)) {
            *(volatile int *) 0x10 = 1; /* test of the crash report */
        }
        if (keysHeld() == (KEY_SELECT | KEY_X)) {
            void (*volatile nothing)(void) = NULL;
            nothing();
        }
        if (frame == 0) {
            plat_log("test program running\n");
        }
        plat_wait_vblank();
    }
}
