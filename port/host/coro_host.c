/* Stack switching on 32-bit x86. */
#include "coro.h"
#include "port.h"
#include <stdint.h>

#define SLOTS 8
#define STACK_BYTES (256 * 1024)

static uint8_t sStacks[SLOTS][STACK_BYTES] __attribute__((aligned(16)));

__asm__(".text\n"
        ".globl coro_switch\n"
        "coro_switch:\n"
        "    mov 4(%esp), %eax\n"
        "    mov 8(%esp), %edx\n"
        "    push %ebp\n"
        "    push %ebx\n"
        "    push %esi\n"
        "    push %edi\n"
        "    mov %esp, (%eax)\n"
        "    mov (%edx), %esp\n"
        "    pop %edi\n"
        "    pop %esi\n"
        "    pop %ebx\n"
        "    pop %ebp\n"
        "    ret\n");

static void coro_exit(void) {
    plat_panic("a thread returned");
}

void coro_create(Coro *c, int slot, void (*entry)(void *), void *arg) {
    uint32_t *sp = (uint32_t *) (sStacks[slot] + STACK_BYTES - 16);
    *--sp = (uint32_t) arg;
    *--sp = (uint32_t) coro_exit;
    *--sp = (uint32_t) entry;
    sp -= 4; /* edi, esi, ebx, ebp */
    sp[0] = sp[1] = sp[2] = sp[3] = 0;
    c->sp = sp;
}
