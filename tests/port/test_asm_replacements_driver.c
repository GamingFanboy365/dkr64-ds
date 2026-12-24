/* Test program for test_asm_replacements.py: gives the caller access to memory and functions of the 32-bit build.
 * With -DDRIVER_ARM it is a bare ARM image that the caller runs in Unicorn. */
#include "types.h"
#include "structs.h"
#include "fastmath.h"

/* What the replacements expect from the rest of the game */
LevelModel *gCurrentLevelModel;
f32 gCollisionNormalX, gCollisionNormalY, gCollisionNormalZ;
s32 gHitWall, gCollisionMode, gNumCollisionCandidates, D_8011D644;
s32 *gCollisionCandidates;
s8 *gCollisionSurfaces;
MtxF gTestProjection;
static u8 sHeap[0x3000] __attribute__((aligned(16)));
static u32 sHeapUsed;

MtxF *get_projection_matrix_f32(void) {
    return &gTestProjection;
}
void *mempool_alloc_safe(s32 size, u32 tag) {
    void *p = &sHeap[sHeapUsed];
    sHeapUsed += size;
    return p;
}
s32 asset_load(u32 index, u32 address, s32 offset, s32 size) {
    return 0;
}
void bzero(void *p, int n) {
    volatile u8 *b = p;
    while (n-- > 0) {
        *b++ = 0;
    }
}

/* The inline functions of fastmath.h */
f32 op_mul(f32 a, f32 b) {
    return port_mulf(a, b);
}
f32 op_div(f32 a, f32 b) {
    return port_divf(a, b);
}
f32 op_mul_q16(s32 a, f32 b) {
    return port_mul_q16_f32(a, b);
}
f32 op_from_fix(s32 a, s32 e) {
    return port_fix_to_f32(a, e);
}
f32 op_from_s64(s32 hi, u32 lo, s32 e) {
    return port_pack_s64((s64) ((u64) (u32) hi << 32 | lo), e);
}

#ifdef DRIVER_ARM
void *memset(void *p, int c, unsigned n) {
    u8 *b = p;
    while (n-- > 0) {
        *(volatile u8 *) b++ = c;
    }
    return p;
}
void *memcpy(void *to, const void *from, unsigned n) {
    volatile u8 *a = to;
    const u8 *b = from;
    while (n-- > 0) {
        *a++ = *b++;
    }
    return to;
}
int raise(int x) {
    return x;
}
void _start(void) {
}
#else
#include <sys/mman.h>
#include <unistd.h>

static void transfer(ssize_t (*f)(), int fd, void *data, u32 size) {
    u8 *p = data;
    while (size > 0) {
        ssize_t n = f(fd, p, size);
        if (n <= 0) {
            _exit(0);
        }
        p += n;
        size -= n;
    }
}

int main(void) {
    u32 head[3], a[8];

    mmap((void *) 0x20000000, 0x800000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    while (1) {
        transfer(read, 0, head, 12); /* command, address, size */
        if (head[0] == 'W') {
            transfer(read, 0, (void *) head[1], head[2]);
        } else if (head[0] == 'R') {
            transfer((ssize_t(*)()) write, 1, (void *) head[1], head[2]);
        } else {
            union { u32 u; f32 f; } result;
            transfer(read, 0, a, 32);
            if (head[2]) {
                result.f = ((f32(*)(u32, u32, u32, u32, u32, u32, u32, u32)) head[1])(a[0], a[1], a[2], a[3], a[4], a[5],
                                                                                    a[6], a[7]);
            } else {
                result.u = ((u32(*)(u32, u32, u32, u32, u32, u32, u32, u32)) head[1])(a[0], a[1], a[2], a[3], a[4], a[5],
                                                                                    a[6], a[7]);
            }
            transfer((ssize_t(*)()) write, 1, &result, 4);
        }
    }
}
#endif
