#ifndef FASTMATH_H
#define FASTMATH_H
/* Integer helpers for the FPU-less ARM9. Everything here except the *_fast functions gives exactly the bits an IEEE
 * FPU gives in its default rounding mode (nearest, ties to even). Not handled, because the game never does it: NaN,
 * infinity as an input, and denormals, which are taken as 0 like the N64 does. See docs/port/asm.md. */
#include <stdint.h>

/* Hot functions: always ARM code (Thumb has no smull), and placeable in ITCM by defining PORT_HOT_SECTION. */
#ifdef __arm__
#ifdef PORT_HOT_SECTION
#define PORT_HOT __attribute__((target("arm"), section(PORT_HOT_SECTION)))
#else
#define PORT_HOT __attribute__((target("arm")))
#endif
#else
#define PORT_HOT
#endif
#define PORT_INLINE static inline __attribute__((always_inline, unused))

/** 32 x 32 -> 64 bits signed. GCC sign-extends operands outside of loops and then multiplies 64 x 64 bits, which costs
 * three multiplications, so on ARM the instruction is written out. */
PORT_INLINE int64_t port_mull(int32_t a, int32_t b) {
#if defined(__arm__) && !defined(__thumb__)
    uint32_t lo;
    int32_t hi;
    __asm__("smull %0, %1, %2, %3" : "=&r"(lo), "=&r"(hi) : "r"(a), "r"(b));
    return (int64_t) ((uint64_t) (uint32_t) hi << 32 | lo);
#else
    return (int64_t) a * b;
#endif
}

#define port_likely(x) __builtin_expect(!!(x), 1)
#define port_unlikely(x) __builtin_expect(!!(x), 0)

/* ---- hooks: the DS divider and square root unit ----
 * port_sqrt64: floor(sqrt(n)). port_div64: n / d, d != 0, for quotients that fit 32 bits.
 * port_div64_rem also gives the remainder. */
#if defined(__NDS__) && defined(ARM9)
/* The units are plain memory-mapped registers. An interrupt handler that divides must save and restore them. */
#define PORT_REG32(a) (*(volatile uint32_t *) (a))
#define PORT_REG64(a) (*(volatile uint64_t *) (a))
PORT_INLINE uint32_t port_sqrt64(uint64_t n) {
    PORT_REG32(0x040002B0) = 1; /* SQRTCNT: 64-bit input */
    PORT_REG64(0x040002B8) = n;
    while (PORT_REG32(0x040002B0) & 0x8000) {}
    return PORT_REG32(0x040002B4);
}
PORT_INLINE uint32_t port_div64_rem(uint64_t n, uint32_t d, uint32_t *rem) {
    PORT_REG32(0x04000280) = 2; /* DIVCNT: 64 / 64, since 64 / 32 would take d as signed */
    PORT_REG64(0x04000290) = n;
    PORT_REG64(0x04000298) = d;
    while (PORT_REG32(0x04000280) & 0x8000) {}
    *rem = PORT_REG32(0x040002A8);
    return PORT_REG32(0x040002A0);
}
#else
PORT_INLINE uint32_t port_sqrt64(uint64_t n) {
    uint32_t root = 0, rem = 0, rem_hi = 0; /* the remainder needs 33 bits */
    int i;

    for (i = 0; i < 32; i++) {
        uint64_t r = ((((uint64_t) rem_hi << 32) | rem) << 2) | (n >> 62);
        uint64_t t = ((uint64_t) root << 2) | 1;
        n <<= 2;
        root <<= 1;
        if (r >= t) {
            r -= t;
            root |= 1;
        }
        rem = (uint32_t) r;
        rem_hi = (uint32_t) (r >> 32);
    }
    return root;
}
PORT_INLINE uint32_t port_div64_rem(uint64_t n, uint32_t d, uint32_t *rem) {
    uint32_t q;
    if ((n >> 32) == 0) {
        q = (uint32_t) n / d;
    } else {
        q = (uint32_t) (n / d);
    }
    *rem = (uint32_t) n - q * d;
    return q;
}
#endif
PORT_INLINE uint32_t port_div64(uint64_t n, uint32_t d) {
    uint32_t rem;
    return port_div64_rem(n, d, &rem);
}

/* ---- raw float access ---- */
PORT_INLINE uint32_t port_f32_bits(float f) {
    union { float f; uint32_t u; } x;
    x.f = f;
    return x.u;
}
PORT_INLINE float port_bits_f32(uint32_t u) {
    union { float f; uint32_t u; } x;
    x.u = u;
    return x.f;
}

/* A float is port_mant(bits) * 2^(port_exp(bits) - 150). */
PORT_INLINE int port_exp(uint32_t bits) {
    return (bits >> 23) & 0xFF;
}
PORT_INLINE uint32_t port_umant(uint32_t bits) {
    return (bits & 0x7F800000) ? ((bits & 0x7FFFFF) | 0x800000) : 0;
}

/* Rounds hi:lo * 2^(e - 32) to a float; `sign` is 0 or 0x80000000. */
PORT_INLINE float port_pack_u64(uint32_t sign, uint32_t hi, uint32_t lo, int e) {
    uint32_t m;
    int n;

    if (hi == 0) {
        if (lo == 0) {
            return port_bits_f32(sign);
        }
        hi = lo;
        lo = 0;
        e -= 32;
    }
    n = __builtin_clz(hi);
    if (n != 0) {
        hi = (hi << n) | (lo >> (32 - n));
        lo <<= n;
    }
    m = hi >> 8;
    if (hi & 0x80) {
        if ((hi & 0x17F) | lo) { /* above the tie, or odd */
            m++;
        }
    }
    e += 31 - n + 127;
    if (port_unlikely(e <= 0)) {
        return port_bits_f32(sign);
    }
    if (port_unlikely(e >= 255)) {
        return port_bits_f32(sign | 0x7F800000);
    }
    /* m has the hidden bit, so it adds one to the exponent; a carry from rounding goes there too */
    return port_bits_f32(sign + ((uint32_t) (e - 1) << 23) + m);
}
/* v * 2^e, correctly rounded */
PORT_INLINE float port_pack_s64(int64_t v, int e) {
    uint32_t sign = (uint32_t) (v >> 63);
    uint64_t u = ((uint64_t) v ^ (((uint64_t) sign << 32) | sign)) + (sign & 1);
    return port_pack_u64(sign & 0x80000000, (uint32_t) (u >> 32), (uint32_t) u, e + 32);
}
/* v * 2^e, correctly rounded; exact for |v| < 2^24 */
PORT_INLINE float port_fix_to_f32(int32_t v, int e) {
    uint32_t sign = (uint32_t) (v >> 31);
    return port_pack_u64(sign & 0x80000000, ((uint32_t) v ^ sign) - sign, 0, e);
}

/* f * 2^shift truncated, or rounded to nearest even. Out of range values saturate (the N64 stops with an exception). */
PORT_INLINE int32_t port_f32_to_fix(float f, int shift) {
    uint32_t b = port_f32_bits(f), m = port_umant(b);
    int sh = port_exp(b) - 150 + shift;

    if (sh >= 0) {
        if (port_unlikely(sh > 7)) {
            return m == 0 ? 0 : (int32_t) (0x7FFFFFFF + (b >> 31));
        }
        m <<= sh;
    } else if (sh > -24) {
        m >>= -sh;
    } else {
        return 0;
    }
    return (int32_t) b < 0 ? -(int32_t) m : (int32_t) m;
}
PORT_INLINE int32_t port_f32_to_fix_rn(float f, int shift) {
    uint32_t b = port_f32_bits(f), m = port_umant(b);
    int sh = port_exp(b) - 150 + shift;

    if (sh >= 0) {
        if (port_unlikely(sh > 7)) {
            return m == 0 ? 0 : (int32_t) (0x7FFFFFFF + (b >> 31));
        }
        m <<= sh;
    } else if (sh >= -24) {
        uint32_t rem = m << (32 + sh);
        m >>= -sh;
        if (rem > 0x80000000u - (m & 1)) {
            m++;
        }
    } else {
        return 0;
    }
    return (int32_t) b < 0 ? -(int32_t) m : (int32_t) m;
}

/* a * b, a / b and sqrt(a), correctly rounded */
PORT_INLINE float port_mulf(float a, float b) {
    uint32_t x = port_f32_bits(a), y = port_f32_bits(b);
    uint64_t p = (uint64_t) port_umant(x) * port_umant(y);
    return port_pack_u64((x ^ y) & 0x80000000, (uint32_t) (p >> 32), (uint32_t) p, port_exp(x) + port_exp(y) - 300 + 32);
}
PORT_INLINE float port_divf(float a, float b) {
    uint32_t x = port_f32_bits(a), y = port_f32_bits(b), d = port_umant(y), sign = (x ^ y) & 0x80000000, q, rem;

    if (port_unlikely(d == 0)) {
        return port_bits_f32(sign | 0x7F800000);
    }
    q = port_div64_rem((uint64_t) port_umant(x) << 30, d, &rem); /* 30 or 31 significant bits */
    return port_pack_u64(sign, q, rem, port_exp(x) - port_exp(y) - 30);
}
/* q * 2^-16 * b, correctly rounded, for |q| < 2^31 */
PORT_INLINE float port_mul_q16_f32(int32_t q, float b) {
    uint32_t y = port_f32_bits(b), sign = (uint32_t) (q >> 31);
    uint64_t p = (uint64_t) (((uint32_t) q ^ sign) - sign) * port_umant(y);
    return port_pack_u64((sign ^ y) & 0x80000000, (uint32_t) (p >> 32), (uint32_t) p, port_exp(y) - 150 - 16 + 32);
}
/* Not inline: it is large where there is no square root unit. Negative numbers give 0 instead of NaN. */
float port_sqrtf(float a);

/* a < b and a == b, not for NaN */
PORT_INLINE int port_f32_less(float a, float b) {
    int32_t x = (int32_t) port_f32_bits(a), y = (int32_t) port_f32_bits(b);
    x ^= (int32_t) ((uint32_t) (x >> 31) >> 1); /* the order of the numbers, but for -0 */
    y ^= (int32_t) ((uint32_t) (y >> 31) >> 1);
    return x + (x < 0) < y + (y < 0);
}
PORT_INLINE int port_f32_same(float a, float b) {
    uint32_t x = port_f32_bits(a), y = port_f32_bits(b);
    return x == y || ((x | y) << 1) == 0;
}

/* ---- block floating point ---- */
/* Mantissa of a number with exponent field at most e: value = result * 2^(e - 150 - 6), |result| < 2^30, rounded down.
 * The numbers that share an e keep 30 bits relative to the largest one. */
PORT_INLINE int32_t port_align30(uint32_t bits, int e) {
    int sh = e - port_exp(bits);
    int32_t m = (int32_t) (((bits & 0x7FFFFF) | 0x800000) << 6);
    if (port_unlikely(sh > 30)) { /* also 0, as long as e is above 30 */
        return 0;
    }
    m >>= sh;
    return (int32_t) bits < 0 ? -m : m;
}

/* ---- collision candidate list ----
 * On the N64 a segment pointer has bit 31 cleared and a facet pointer has it set. Here no pointer has bit 31, so a
 * segment is marked by bit 0. */
#define COLLISION_IS_SEGMENT(entry) ((entry) & 1)
#define COLLISION_SEGMENT(entry) ((LevelModelSegment *) ((entry) & ~1))
#define COLLISION_ENTRY(segment) ((s32) (segment) | 1)

#endif
