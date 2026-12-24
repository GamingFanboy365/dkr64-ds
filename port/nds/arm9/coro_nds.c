/* Stack switching for the game's threads (port/include/coro.h) on the ARM9. */
#include <malloc.h>
#include <nds.h>
#include <stdlib.h>

#include "coro.h"
#include "platform_nds.h"
#include "port.h"

#define SLOTS 8
/* In main RAM. The largest N64 stack is 8 KB; this leaves room for printf and the file system. */
#define STACK_BYTES (24 * 1024)
#define STACK_FILL 0x57ACF111

static uint32_t *sStacks[SLOTS];
static uint32_t sStackBytes[SLOTS];

/* The game's own thread, which does nearly all the work, has its stack in DTCM, where nothing misses the cache: in the space
 * of main()'s stack, which only waits from the first thread on. A stack that is too large goes on in the main RAM below
 * DTCM. That is the end of the heap, which has to be made shorter. */
#define GAME_THREAD 2 /* the third thread created, after the idle and the crash handler thread */
#define MAIN_BYTES 1536
#define BELOW_DTCM (8 * 1024)
extern char __sp_usr[];

/* Written in assembly as a whole, so that the compiler adds no prologue. Runs from ITCM; Thumb callers can use it. */
__asm__(".pushsection .itcm.coro_switch, \"ax\", %progbits\n"
        ".arm\n"
        ".align 2\n"
        ".global coro_switch\n"
        ".type coro_switch, %function\n"
        "coro_switch:\n"
        "    push {r4-r11, lr}\n"
        "    str sp, [r0]\n"
        "    ldr sp, [r1]\n"
        "    pop {r4-r11, lr}\n"
        "    bx lr\n"
        ".size coro_switch, . - coro_switch\n"
        "coro_start:\n"
        "    mov r0, r4\n"
        "    blx r5\n"
        "    bl coro_returned\n"
        ".popsection\n");

extern void coro_start(void);

__attribute__((used)) static void coro_returned(void) {
    plat_panic("a thread returned");
}

void coro_create(Coro *c, int slot, void (*entry)(void *), void *arg) {
    if ((unsigned) slot >= SLOTS) {
        plat_panic("too many threads");
    }
    if (sStacks[slot] == NULL) {
        if (slot == GAME_THREAD) {
            if (reduceHeapSize(BELOW_DTCM) != 0) {
                plat_panic("no memory for the stack");
            }
            sStacks[slot] = (uint32_t *) ((uintptr_t) __dtcm_start - BELOW_DTCM);
            sStackBytes[slot] = (__sp_usr - MAIN_BYTES - (char *) sStacks[slot]) & ~31;
        } else {
            sStacks[slot] = memalign(32, STACK_BYTES);
            sStackBytes[slot] = STACK_BYTES;
        }
        if (sStacks[slot] == NULL) {
            plat_panic("no memory for a thread");
        }
    }
    uint32_t *stack = sStacks[slot], *sp = stack + sStackBytes[slot] / 4 - 10; /* 9 registers, 8 byte alignment */
    for (uint32_t i = 0; i < sStackBytes[slot] / 4; i++) {
        stack[i] = STACK_FILL;
    }
    sp--; /* the top must be 8 byte aligned once the registers have been taken off */
    sp[0] = (uint32_t) arg;   /* r4 */
    sp[1] = (uint32_t) entry; /* r5 */
    sp[8] = (uint32_t) coro_start;
    c->sp = sp;
}

void coro_check_stacks(void) {
#ifdef DKR_FPS_LOG
    static int calls;
    if (++calls % 600 == 0) {
        for (int i = 0; i < SLOTS; i++) {
            if (sStacks[i] != NULL) plat_log("stack %d: %lu bytes used", i, sStackBytes[i] - nds_stack_unused(i));
        }
    }
#endif
    for (int i = 0; i < SLOTS; i++) {
        if (sStacks[i] != NULL && sStacks[i][0] != STACK_FILL) {
            plat_panic("stack overflow in thread %d", i);
        }
    }
}

uint32_t nds_stack_unused(int slot) {
    uint32_t n = 0;
    if ((unsigned) slot >= SLOTS || sStacks[slot] == NULL) {
        return 0;
    }
    while (n < sStackBytes[slot] / 4 && sStacks[slot][n] == STACK_FILL) {
        n++;
    }
    return n * 4;
}
