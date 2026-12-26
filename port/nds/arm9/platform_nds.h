#ifndef PLATFORM_NDS_H
#define PLATFORM_NDS_H
/* DSi specific additions to port.h for the back ends in this directory. */
#include <stdbool.h>
#include <stdint.h>

/* Called from the vertical blank interrupt. libnds has only one handler, which belongs to platform_nds.c. */
void nds_set_vblank_hook(void (*hook)(void));
/* Bytes that malloc() can still return in total. */
uint32_t nds_free_ram(void);
/* Path of the save file, or NULL when the console has no writable storage (the save then lasts until power-off). */
const char *nds_save_path(void);
/* Where the assets come from: "sd:", "nand:", "card" ... For diagnostics. */
const char *nds_asset_source(void);
/* The log lines most recently printed, oldest first, for the panic screen. */
void nds_print_recent_log(void);
/* Bytes of a thread's stack that were never used; `slot` is the index in port/common/os.c. */
uint32_t nds_stack_unused(int slot);
/* Panics if a thread has overflowed its stack. Runs at every vertical blank that the game waits for. */
void coro_check_stacks(void);

/* gx_nds.c: neither a swap nor a command is under way. */
bool nds_gx_idle(void);

/* What the CPUs tell each other through IPCSYNC when the lid is closed or the power button is pressed. libnds only uses the
 * register at start and exit. */
enum {
    NDS_SYNC_NONE = 7,   /* what libnds leaves there */
    NDS_SYNC_HALTED = 9, /* ARM9: halted, the clock may stop */
    NDS_SYNC_AWAKE = 10, /* ARM7: the console is awake again */
    NDS_SYNC_SAVING = 11, /* ARM9: a save is due or being written, do not restart now */
    NDS_SYNC_POWER = 12  /* ARM7: restarts the console as soon as the ARM9 is not saving */
};

#endif
