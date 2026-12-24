#ifndef CORO_H
#define CORO_H
/* Stack switching for port/common/os.c, implemented per target. */
typedef struct Coro {
    void *sp;
} Coro;

/* `slot` numbers the stacks the target provides. The entry function must not return. */
void coro_create(Coro *c, int slot, void (*entry)(void *), void *arg);
void coro_switch(Coro *from, Coro *to);
#endif
