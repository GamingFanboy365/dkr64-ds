#ifndef MATH_TABLES_H
#define MATH_TABLES_H
#include "types.h"
extern const u16 gSineTable[1025];
extern const u16 gArcTanTable[1025];

/* Sine as 16.16 of a 16-bit angle, interpolated between table entries. */
static inline __attribute__((always_inline)) s32 sine_q16(u32 angle) {
    u32 a = (angle & 0x4000) ? angle ^ 0x7FFF : angle;
    const u16 *t = &gSineTable[(a >> 4) & 0x3FF];
    u32 low = t[0];
    s32 v = 2 * low + (((t[1] - low) * (a & 0xF)) >> 3);
    return (a & 0x8000) ? -v : v;
}
#define cosine_q16(angle) sine_q16((angle) + 0x4000)
#endif
