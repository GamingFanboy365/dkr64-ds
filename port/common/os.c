/* libultra's OS services for the port: threads, message queues, scheduler, PI, SI and VI calls.
 *
 * Threads are coroutines. A switch only happens when a thread blocks, sends a message that wakes a thread of higher
 * priority, or reads an asset while a higher priority thread is ready. Nothing runs in interrupt context, so the
 * interrupt masking the game does is a no-op.
 *
 * libultra's scheduler thread is replaced by os_poll(): a display list runs as soon as it is submitted, and what the
 * scheduler did at each retrace happens the next time any thread looks at a queue. */
#include <ultra64.h>
#include <PR/sched.h>
#include "rcp_dkr.h"
#include "port.h"
#include "coro.h"

#define MAX_THREADS 8

typedef struct {
    OSThread *os; /* NULL if the slot is free */
    Coro coro;
    OSMesgQueue *waiting; /* queue the thread is blocked on */
    u8 runnable;
} PortThread;

s32 osTvType = OS_TV_NTSC;

static PortThread sThreads[MAX_THREADS];
static PortThread *sCurrent;

static OSSched *sSched;
static OSMesgQueue *sSchedQueue;
static u32 sVblanksSeen;
static u32 sRetraceCount;

static s32 sSwapMesg[] = { OSMESG_SWAP_BUFFER, OSMESG_SWAP_BUFFER };

static void os_poll(void);

/* ---- Threads ---- */

static PortThread *thread_find(OSThread *t) {
    s32 i;
    if (t == NULL) {
        return sCurrent;
    }
    for (i = 0; i < MAX_THREADS; i++) {
        if (sThreads[i].os == t) {
            return &sThreads[i];
        }
    }
    return NULL;
}

static PortThread *thread_best(void) {
    PortThread *best = NULL;
    s32 i;
    for (i = 0; i < MAX_THREADS; i++) {
        PortThread *t = &sThreads[i];
        if (t->os != NULL && t->runnable && (best == NULL || t->os->priority > best->os->priority)) {
            best = t;
        }
    }
    return best;
}

static void thread_switch(PortThread *to) {
    PortThread *from = sCurrent;
    if (to != from) {
        sCurrent = to;
        coro_switch(&from->coro, &to->coro);
    }
}

/* Runs a ready thread of higher priority than the current one, if there is one. */
static void thread_preempt(void) {
    PortThread *best = thread_best();
    if (best != NULL && sCurrent != NULL && best->os->priority > sCurrent->os->priority) {
        thread_switch(best);
    }
}

static int sLead; /* retraces the game has had before they happened */
static void sched_retrace_video(void);

static void thread_block(OSMesgQueue *mq) {
    PortThread *best;
    sCurrent->waiting = mq;
    sCurrent->runnable = FALSE;
    while ((best = thread_best()) == NULL) {
        os_poll();
        if (thread_best() != NULL) {
            continue;
        }
        /* The game waits for the retrace that ends a frame. It can go on with the next frame at once, as gfx_run() waits
         * until the last one is on the screen. The time gained makes up for a frame that takes longer. */
        if (sLead < PLAT_VBLANK_LEAD && sSched != NULL) {
            sLead++;
            sched_retrace_video();
            continue;
        }
        plat_wait_vblank();
        os_poll();
    }
    thread_switch(best);
}

static void thread_wake(OSMesgQueue *mq) {
    s32 i;
    for (i = 0; i < MAX_THREADS; i++) {
        if (sThreads[i].os != NULL && sThreads[i].waiting == mq) {
            sThreads[i].waiting = NULL;
            sThreads[i].runnable = TRUE;
        }
    }
}

void osCreateThread(OSThread *t, OSId id, void (*entry)(void *), void *arg, UNUSED void *sp, OSPri pri) {
    s32 i;
    for (i = 0; i < MAX_THREADS; i++) {
        PortThread *p = &sThreads[i];
        if (p->os == NULL) {
            t->id = id;
            t->priority = pri;
            p->os = t;
            p->runnable = FALSE;
            p->waiting = NULL;
            coro_create(&p->coro, i, entry, arg);
            return;
        }
    }
    plat_panic("osCreateThread: too many threads");
}

void osStartThread(OSThread *t) {
    PortThread *p = thread_find(t);
    if (p != NULL && p->waiting == NULL) {
        p->runnable = TRUE;
    }
    if (sCurrent != NULL) {
        thread_preempt();
    }
}

void osStopThread(OSThread *t) {
    PortThread *p = thread_find(t);
    if (p != NULL) {
        p->runnable = FALSE;
        if (p == sCurrent) {
            thread_block(NULL);
        }
    }
}

void osSetThreadPri(OSThread *t, OSPri pri) {
    PortThread *p = thread_find(t);
    if (p != NULL) {
        p->os->priority = pri;
        thread_preempt();
    }
}

OSThread *__osGetActiveQueue(void) {
    static OSThread sEnd = { NULL, -1 };
    return &sEnd;
}

/* Starts the first thread; never returns. */
void os_run(void) {
    static PortThread sBoot;
    static OSThread sBootOs = { NULL, -2 };
    PortThread *best = thread_best();
    sBoot.os = &sBootOs;
    sCurrent = &sBoot;
    sVblanksSeen = plat_vblank_count();
    if (best == NULL) {
        plat_panic("os_run: no thread");
    }
    thread_switch(best);
    plat_panic("os_run: returned");
}

/* ---- Messages ---- */

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 count) {
    mq->mtqueue = mq->fullqueue = NULL;
    mq->validCount = mq->first = 0;
    mq->msgCount = count;
    mq->msg = msg;
}

static s32 mesg_put(OSMesgQueue *mq, OSMesg msg) {
    if (mq->validCount >= mq->msgCount) {
        return -1;
    }
    mq->msg[(mq->first + mq->validCount) % mq->msgCount] = msg;
    mq->validCount++;
    thread_wake(mq);
    return 0;
}

static void sched_run_task(DKR_OSTask *task) {
    if (task->task.type == M_GFXTASK) {
        gfx_run(task->task.data_ptr);
        /* Reported at the second retrace after the last one, which is what limits the game to 30 frames a second. */
        sSched->unkTask = (OSScTask *) task;
    } else {
        plat_panic("unexpected RCP task %d", (int) task->task.type);
    }
}

s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) {
    if (mq == sSchedQueue && mq != NULL) {
        sched_run_task(msg);
        return 0;
    }
    while (mesg_put(mq, msg) != 0) {
        if (flag == OS_MESG_NOBLOCK) {
            return -1;
        }
        thread_block(mq);
    }
    thread_preempt();
    return 0;
}

s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag) {
    os_poll();
    while (mq->validCount == 0) {
        if (flag == OS_MESG_NOBLOCK) {
            return -1;
        }
        thread_block(mq);
    }
    if (msg != NULL) {
        *msg = mq->msg[mq->first];
    }
    mq->first = (mq->first + 1) % mq->msgCount;
    mq->validCount--;
    thread_wake(mq); /* a sender may wait for room */
    return 0;
}

/* The SI, the only event source left, answers at once: see osContStartReadData. */
void osSetEventMesg(UNUSED OSEvent e, UNUSED OSMesgQueue *mq, UNUSED OSMesg msg) {
}

/* ---- Scheduler (libultra/src/sc/sched.c with Rare's changes) ---- */

void osCreateScheduler(OSSched *sc, UNUSED void *stack, UNUSED OSPri pri, UNUSED u8 mode, UNUSED u8 numFields) {
    bzero(sc, sizeof(*sc));
    sc->retraceMsg.type = OS_SC_RETRACE_MSG;
    sc->prenmiMsg.type = OS_SC_PRE_NMI_MSG;
    osCreateMesgQueue(&sc->interruptQ, sc->intBuf, OS_SC_MAX_MESGS);
    osCreateMesgQueue(&sc->cmdQ, sc->cmdMsgBuf, OS_SC_MAX_MESGS);
    sSched = sc;
    sSchedQueue = &sc->interruptQ;
}

void osScAddClient(OSSched *sc, OSScClient *c, OSMesgQueue *mq, u8 id) {
    c->msgQ = mq;
    c->id = id;
    c->next = sc->clientList;
    sc->clientList = c;
}

void osScRemoveClient(OSSched *sc, OSScClient *c) {
    OSScClient **p;
    for (p = &sc->clientList; *p != NULL; p = &(*p)->next) {
        if (*p == c) {
            *p = c->next;
            return;
        }
    }
}

OSMesgQueue *osScGetCmdQ(OSSched *sc) {
    return &sc->cmdQ;
}

OSMesgQueue *osScGetInterruptQ(OSSched *sc) {
    return &sc->interruptQ;
}

static void sched_send(u8 id) {
    OSScClient *c;
    for (c = sSched->clientList; c != NULL; c = c->next) {
        if (c->id == id) {
            mesg_put(c->msgQ, sSched);
        }
    }
}

/* What a retrace means to the game's thread. It may come up to PLAT_VBLANK_LEAD vertical blanks early, see thread_block(). */
static void sched_retrace_video(void) {
    DKR_OSTask *task;

    sSched->frameCount++;
    task = (DKR_OSTask *) sSched->unkTask;
    if (task != NULL && sSched->frameCount >= 2) {
        if (task->mesgQueue != NULL) {
            mesg_put(task->mesgQueue, (task->unk68 || task->mesg) ? task->mesg : (OSMesg) sSwapMesg);
        }
        sSched->frameCount = 0;
        sSched->unkTask = NULL;
    }
    sched_send(OS_SC_ID_VIDEO);
}

static void sched_retrace(void) {
    sRetraceCount++;
    if (sLead > 0) {
        sLead--; /* the game has already had this one */
    } else {
        sched_retrace_video();
    }
    if ((sRetraceCount & 1) == 0) {
        sched_send(OS_SC_ID_AUDIO);
    }
}

/* Catches up with the retraces that have happened since the last call. */
static void os_poll(void) {
    u32 now = plat_vblank_count();
    if (now != sVblanksSeen) {
        if (sSched == NULL) {
            sVblanksSeen = now;
            return;
        }
        while (sVblanksSeen != now) {
            sVblanksSeen++;
            sched_retrace();
        }
    }
}

/* For long computations: gives threads of higher priority (the audio thread) a chance to run. */
void os_yield(void) {
    os_poll();
    thread_preempt();
}

/* ---- PI: assets ---- */

void osCreatePiManager(UNUSED OSPri pri, UNUSED OSMesgQueue *cmdQ, UNUSED OSMesg *cmdBuf, UNUSED s32 cmdMsgCnt) {
}

s32 osPiStartDma(OSIoMesg *mb, UNUSED s32 priority, UNUSED s32 direction, u32 devAddr, void *vAddr, u32 nbytes,
                 OSMesgQueue *mq) {
    plat_asset_read(devAddr, vAddr, nbytes);
    os_yield();
    return osSendMesg(mq, (OSMesg) mb, OS_MESG_NOBLOCK);
}

/* ---- SI: controllers, EEPROM. There are no accessories: no pak, no rumble. ---- */

s32 osContInit(UNUSED OSMesgQueue *mq, u8 *bitpattern, OSContStatus *data) {
    s32 i;
    *bitpattern = 0;
    for (i = 0; i < MAXCONTROLLERS; i++) {
        u16 buttons;
        s8 x, y;
        data[i].type = data[i].status = 0;
        data[i].errno = CONT_NO_RESPONSE_ERROR;
        if (plat_pad(i, &buttons, &x, &y)) {
            data[i].type = CONT_ABSOLUTE | CONT_JOYPORT;
            data[i].errno = 0;
            *bitpattern |= 1 << i;
        }
    }
    return 0;
}

s32 osContStartReadData(OSMesgQueue *mq) {
    mesg_put(mq, NULL);
    return 0;
}

void osContGetReadData(OSContPad *pad) {
    s32 i;
    for (i = 0; i < MAXCONTROLLERS; i++) {
        pad[i].button = 0;
        pad[i].stick_x = pad[i].stick_y = 0;
        pad[i].errno = plat_pad(i, &pad[i].button, &pad[i].stick_x, &pad[i].stick_y) ? 0 : CONT_NO_RESPONSE_ERROR;
    }
}

s32 osEepromProbe(UNUSED OSMesgQueue *mq) {
    return EEPROM_TYPE_4K;
}

s32 osEepromRead(UNUSED OSMesgQueue *mq, u8 address, u8 *buffer) {
    plat_eeprom_read(address * EEPROM_BLOCK_SIZE, buffer, EEPROM_BLOCK_SIZE);
    return 0;
}

s32 osEepromWrite(UNUSED OSMesgQueue *mq, u8 address, u8 *buffer) {
    plat_eeprom_write(address * EEPROM_BLOCK_SIZE, buffer, EEPROM_BLOCK_SIZE);
    return 0;
}

s32 osPfsIsPlug(UNUSED OSMesgQueue *mq, u8 *pattern) {
    *pattern = 0;
    return 0;
}
s32 osMotorInit(UNUSED OSMesgQueue *mq, UNUSED OSPfs *pfs, UNUSED int channel) { return PFS_ERR_NOPACK; }
s32 osMotorStart(UNUSED OSPfs *pfs) { return PFS_ERR_NOPACK; }
s32 osMotorStop(UNUSED OSPfs *pfs) { return PFS_ERR_NOPACK; }
s32 osPfsInit(UNUSED OSMesgQueue *mq, UNUSED OSPfs *pfs, UNUSED int channel) { return PFS_ERR_NOPACK; }
s32 osPfsReFormat(UNUSED OSPfs *pfs, UNUSED OSMesgQueue *mq, UNUSED int channel) { return PFS_ERR_NOPACK; }
s32 osPfsChecker(UNUSED OSPfs *pfs) { return PFS_ERR_NOPACK; }
s32 osPfsAllocateFile(UNUSED OSPfs *p, UNUSED u16 c, UNUSED u32 g, UNUSED u8 *n, UNUSED u8 *e, UNUSED int l, UNUSED s32 *f) { return PFS_ERR_NOPACK; }
s32 osPfsFindFile(UNUSED OSPfs *p, UNUSED u16 c, UNUSED u32 g, UNUSED u8 *n, UNUSED u8 *e, UNUSED s32 *f) { return PFS_ERR_NOPACK; }
s32 osPfsDeleteFile(UNUSED OSPfs *p, UNUSED u16 c, UNUSED u32 g, UNUSED u8 *n, UNUSED u8 *e) { return PFS_ERR_NOPACK; }
s32 osPfsReadWriteFile(UNUSED OSPfs *p, UNUSED s32 f, UNUSED u8 fl, UNUSED int o, UNUSED int s, UNUSED u8 *b) { return PFS_ERR_NOPACK; }
s32 osPfsFileState(UNUSED OSPfs *p, UNUSED s32 f, UNUSED OSPfsState *s) { return PFS_ERR_NOPACK; }
s32 osPfsFreeBlocks(UNUSED OSPfs *p, UNUSED s32 *b) { return PFS_ERR_NOPACK; }
s32 osPfsNumFiles(UNUSED OSPfs *p, UNUSED s32 *m, UNUSED s32 *u) { return PFS_ERR_NOPACK; }

/* ---- VI, RCP, CPU ---- */

OSViMode osViModeTable[56], osViModeNtscLpn1, osViModePalLpn1, osViModeMpalLpn1, osViModeNtscLan1, osViModePalLan1,
    osViModeMpalLan1;

void osViSetMode(UNUSED OSViMode *mode) {}
void osViSetSpecialFeatures(UNUSED u32 func) {}
void osViBlack(UNUSED u8 active) {}
void osViSwapBuffer(UNUSED void *fb) {} /* the 3D engine swaps by itself at the end of gfx_run */

void __osSpSetStatus(UNUSED u32 data) {}
u32 osDpGetStatus(void) { return 0; }
void osDpSetStatus(UNUSED u32 data) {}
s32 osDpSetNextBuffer(UNUSED void *buf, UNUSED u64 size) { return 0; }

void osInvalDCache(UNUSED void *p, UNUSED s32 n) {}
void osWritebackDCacheAll(void) {}
u32 osVirtualToPhysical(void *p) { return (u32) p; }
OSIntMask osSetIntMask(UNUSED OSIntMask m) { return 0; }

u32 osGetCount(void) {
    return (u32) (plat_time_us() * 46875 / 1000);
}

void osInitialize(void) {}

/* Cartridge header words that the game compares to detect copies (camera.c, objects.c). */
s32 D_B0000578 = 0x8965, D_B0000574 = 0x6C07;

f32 __libm_qnan_f = __builtin_nanf("");

void osSetTime(UNUSED OSTime t) {} /* never read back */

/* Addresses the game puts in tasks; the microcode itself is not used. */
long long rspbootTextStart[1], rspbootTextEnd[1], rspF3DDKRXbusStart[1], rspF3DDKRDataXbusStart[1], rspF3DDKRFifoStart[1],
    rspF3DDKRDataFifoStart[1], aspMainTextStart[1], aspMainDataStart[1];

void rmonPrintf(const char *fmt, ...) {
    plat_log("%s", fmt);
}
