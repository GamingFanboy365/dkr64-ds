#ifndef PORT_H
#define PORT_H
/* Interfaces between the parts of the port. See docs/port/DESIGN.md. Usable from game code and from platform code,
 * so it must not include ultra64.h or nds.h. */
#include <stdint.h>

/* ---- platform (port/host, port/nds) ---- */
void plat_init(void);
/* Reads from the converted asset image (lookup table followed by the banks). Synchronous. */
void plat_asset_read(uint32_t offset, void *dst, uint32_t size);
/* Vertical blanks since start (60 Hz) and a free-running microsecond clock. */
uint32_t plat_vblank_count(void);
uint64_t plat_time_us(void);
/* Called when every thread is blocked: sleeps until something may have changed. */
/* How many vertical blanks the game may be ahead of the screen. None on the host, where work takes no time. */
#ifdef __arm__
#define PLAT_VBLANK_LEAD 1
#else
#define PLAT_VBLANK_LEAD 0
#endif
void plat_wait_vblank(void);
/* N64 button mask (CONT_*) and stick (-80..80) for controller 0-3; returns 0 if not connected. */
int plat_pad(int port, uint16_t *buttons, int8_t *stick_x, int8_t *stick_y);
/* The save data: the EEPROM, then the time trial ghosts (port/common/ghosts.c). The file ends behind the last ghost. */
#define PLAT_EEPROM_BYTES 512 /* 4 Kbit */
#define PLAT_GHOSTS 60
#define PLAT_SAVE_BYTES (PLAT_EEPROM_BYTES + PLAT_GHOSTS * 4608)
void plat_eeprom_read(uint32_t offset, void *dst, uint32_t size);
void plat_eeprom_write(uint32_t offset, const void *src, uint32_t size);
/* Writing only changes the copy in RAM. pending: it differs from the file. flush: writes the file; returns 0 if that failed.
 * Without a file (no writable storage, no DKR_EEPROM) nothing is ever pending. */
int plat_save_pending(void);
int plat_save_flush(void);
void plat_log(const char *fmt, ...);
void plat_panic(const char *fmt, ...) __attribute__((noreturn));

/* ---- graphics (port/common/gfx_dkr.c on top of port/include/gx.h) ---- */
void gfx_init(void);
/* Interprets one F3DDKR display list and submits the frame. `dl` is a Gfx*. */
void gfx_run(void *dl);
/* The DS could not draw all polygons lately: whatever comes last may be missing. */
int gfx_crowded(void);

/* ---- audio (port/common/audio_*.c) ---- */
void audio_backend_init(void);

#endif
