/* Host platform: headless and deterministic. Time only advances when every thread waits, so a run is reproducible and
 * as fast as the machine allows.
 *
 *   DKR_ASSETS  converted asset image (default build/port/assets.bin)
 *   DKR_FRAMES  vertical blanks to run before exiting (default 600)
 *   DKR_INPUT   controller 1 script: "first-last:hexbuttons[:x:y],..." in vertical blanks
 *   DKR_INPUT2  the same for controller 2, which is only connected if this is set
 *   DKR_DEBUG   shortcuts for tests, see debug_hook.c
 *   DKR_SHOTS   vertical blanks between screenshots (default 0: none), written to DKR_SHOT_DIR (default build/port/shots)
 *   DKR_EEPROM  save file (default: none, starts empty)
 */
#include "bottom_screen.h"
#include "gx.h"
#include "../common/gfx_dkr.h"
#include "port.h"
#include <execinfo.h>
#include <malloc.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


void debug_hook(unsigned frame, uint16_t *buttons, int8_t *stick_x, int8_t *stick_y);
static FILE *sAssets;
static uint32_t sVblank, sLastVblank = 600;
static uint8_t sEeprom[PLAT_SAVE_BYTES];
static size_t sSaveBytes = PLAT_EEPROM_BYTES; /* length of the file */
static int sSavePending;

static void crash(int sig) {
    void *trace[48];
    int n = backtrace(trace, 48);
    fprintf(stderr, "signal %d at vblank %u\n", sig, sVblank);
    backtrace_symbols_fd(trace, n, 2);
    _exit(3);
}

void plat_init(void) {
    const char *path = getenv("DKR_ASSETS"), *s;
    static uint8_t sAltStack[65536];
    stack_t ss = { .ss_sp = sAltStack, .ss_size = sizeof(sAltStack) };
    struct sigaction sa = { .sa_handler = crash, .sa_flags = SA_ONSTACK };
    void *warm[1];
    backtrace(warm, 1);
    mallopt(M_MMAP_MAX, 0); /* keep the heap below 0x80000000, as on the DSi: the game compares addresses as s32 */
    sigaltstack(&ss, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGALRM, &sa, NULL);

    path = path ? path : "build/port/assets.bin";
    sAssets = fopen(path, "rb");
    if (sAssets == NULL) {
        plat_panic("cannot open %s", path);
    }
    if ((s = getenv("DKR_FRAMES")) != NULL) {
        sLastVblank = strtoul(s, NULL, 0);
    }
    memset(sEeprom, 0xFF, sizeof(sEeprom));
    if ((s = getenv("DKR_EEPROM")) != NULL) {
        FILE *f = fopen(s, "rb");
        if (f != NULL) {
            size_t n = fread(sEeprom, 1, sizeof(sEeprom), f);
            if (n < PLAT_EEPROM_BYTES) {
                plat_log("short save file\n");
            } else {
                sSaveBytes = n;
            }
            fclose(f);
        }
    }
}

void plat_asset_read(uint32_t offset, void *dst, uint32_t size) {
    if (fseek(sAssets, offset, SEEK_SET) != 0 || fread(dst, 1, size, sAssets) != size) {
        plat_panic("asset read of %u bytes at 0x%X failed", size, offset);
    }
}

uint32_t plat_vblank_count(void) {
    return sVblank;
}

uint64_t plat_time_us(void) {
    return (uint64_t) sVblank * 1000000 / 60;
}

void plat_bottom_show(const uint8_t *pixels, const uint16_t *palette, int x, int y, int w, int h) {
    static uint8_t rgb[BOTTOM_W * BOTTOM_H * 3], vram[BOTTOM_W * BOTTOM_H];
    for (; h > 0; h--, y++) memcpy(vram + y * BOTTOM_W + x, pixels + y * BOTTOM_W + x, w); /* only this part, as on the DSi */
    for (int i = 0; i < BOTTOM_W * BOTTOM_H; i++) {
        for (int k = 0; k < 3; k++) {
            rgb[i * 3 + k] = (palette[vram[i]] >> (5 * k) & 31) * 255 / 31;
        }
    }
    gx_soft_set_bottom(rgb);
}

static void screenshot(void) {
    const char *every = getenv("DKR_SHOTS"), *dir = getenv("DKR_SHOT_DIR");
    unsigned n = every ? strtoul(every, NULL, 0) : 0;
    if (n != 0 && sVblank % n == 0) {
        const GxStats *st = gx_soft_stats();
        char path[512];
        snprintf(path, sizeof(path), "%s/%06u.png", dir ? dir : "build/port/shots", sVblank);
        if (!gx_soft_png(path)) {
            plat_log("cannot write %s\n", path);
        }
        plat_log("%06u: %d polygons, %d vertices, %d dropped, %d batches left out\n", sVblank, st->polygons, st->vertices,
                 st->dropped, gfx_stats.skipped_full);
    }
}

void plat_wait_vblank(void) {
    screenshot();
    if (++sVblank > sLastVblank) {
        plat_save_flush();
        plat_log("ran %u vertical blanks\n", sLastVblank);
        exit(0);
    }
    alarm(20); /* a frame that takes this long is a hang */
}

int plat_pad(int port, uint16_t *buttons, int8_t *stick_x, int8_t *stick_y) {
    const char *s = port == 0 ? getenv("DKR_INPUT") : port == 1 ? getenv("DKR_INPUT2") : NULL;
    *buttons = 0;
    *stick_x = *stick_y = 0;
    if (port != 0 && s == NULL) {
        return 0;
    }
    while (s != NULL && *s != '\0') {
        unsigned first, last, b;
        int x = 0, y = 0;
        if (sscanf(s, "%u-%u:%x:%d:%d", &first, &last, &b, &x, &y) >= 3 && sVblank >= first && sVblank <= last) {
            *buttons |= b;
            *stick_x = x;
            *stick_y = y;
        }
        s = strchr(s, ',');
        s = s ? s + 1 : NULL;
    }
    if (port == 0) {
        debug_hook(sVblank, buttons, stick_x, stick_y);
    }
    return 1;
}

void plat_eeprom_read(uint32_t offset, void *dst, uint32_t size) {
    memcpy(dst, sEeprom + offset, size);
}

void plat_eeprom_write(uint32_t offset, const void *src, uint32_t size) {
    if (memcmp(sEeprom + offset, src, size) != 0) {
        memcpy(sEeprom + offset, src, size);
        sSavePending = getenv("DKR_EEPROM") != NULL;
        if (offset + size > sSaveBytes) {
            sSaveBytes = (offset + size + 511) / 512 * 512;
        }
    }
}

int plat_save_pending(void) {
    return sSavePending;
}

int plat_save_flush(void) {
    if (!sSavePending) {
        return 1;
    }
    sSavePending = 0;
    FILE *f = fopen(getenv("DKR_EEPROM"), "wb");
    if (f == NULL) {
        return 0;
    }
    int ok = fwrite(sEeprom, 1, sSaveBytes, f) == sSaveBytes;
    plat_log("saved in vertical blank %u\n", sVblank);
    return fclose(f) == 0 && ok;
}

void plat_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

void plat_panic(const char *fmt, ...) {
    void *trace[48];
    int n = backtrace(trace, 48);
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "panic at vblank %u: ", sVblank);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    backtrace_symbols_fd(trace, n, 2);
    _exit(2);
}
