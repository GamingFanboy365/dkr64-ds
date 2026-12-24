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
        sStacks[slot] = memalign(32, STACK_BYTES);
        if (sStacks[slot] == NULL) {
            plat_panic("no memory for a thread");
        }
    }
    uint32_t *stack = sStacks[slot], *sp = stack + STACK_BYTES / 4 - 10; /* 9 registers, 8 byte alignment */
    for (uint32_t i = 0; i < STACK_BYTES / 4; i++) {
        stack[i] = STACK_FILL;
    }
    sp--; /* the top must be 8 byte aligned once the registers have been taken off */
    sp[0] = (uint32_t) arg;   /* r4 */
    sp[1] = (uint32_t) entry; /* r5 */
    sp[8] = (uint32_t) coro_start;
    c->sp = sp;
}

void coro_check_stacks(void) {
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
    while (n < STACK_BYTES / 4 && sStacks[slot][n] == STACK_FILL) {
        n++;
    }
    return n * 4;
}
