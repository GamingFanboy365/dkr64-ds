/* C versions of game/src/hasm/ido/math_util.s. The assembly decides, also where its result looks wrong.
 * Everything gives the same bits as the original, except the functions inside #ifdef DKR_FAST_MATH: these are integer
 * versions for the ARM9 whose errors are listed in docs/port/asm.md. */
#include "math_util.h"

#include "structs.h"
#include "types.h"
#include "fastmath.h"
#include "math_tables.h"

u8 gIntDisFlag = 0;
s32 gCurrentRNGSeed = 0x5141564D; // 'QAVM'. Official Name: rngSeed
s32 gPrevRNGSeed = 0x5141564D;

/**
 * Threads are coroutines, so there is nothing to disable. Returns what the N64 returns with interrupts enabled.
 * Official Names: disableInterrupts, enableInterrupts, setIntDisFlag, getIntDisFlag
 */
u32 interrupts_disable(void) {
    return gIntDisFlag != 0;
}

void interrupts_enable(UNUSED u32 flags) {
}

void set_gIntDisFlag(u8 setting) {
    gIntDisFlag = setting;
}

u8 get_gIntDisFlag(void) {
    return gIntDisFlag;
}

/** Debugger watchpoint on the N64. */
void set_breakpoint(UNUSED u32 address) {
}

/*
 * Matrix conversions
 */

/** Joins the halves of an RSP matrix to 16.16. The words are native, with the even column in their high half. */
void mtx_to_mtxs(Mtx *m, MtxS *mi) {
    s32 *whole = &m->m[0][0], *fraction = &m->m[2][0], *out = &(*mi)[0][0];
    s32 i;

    for (i = 0; i < 8; i++) {
        u32 w = *whole++, f = *fraction++;
        *out++ = (w & 0xFFFF0000) | (f >> 16);
        *out++ = (w << 16) | (f & 0xFFFF);
    }
}

/** The same function again; the assembly only differs in going element by element. */
void mtx_to_mtxs_2(Mtx *m, MtxS *mi) {
    mtx_to_mtxs(m, mi);
}

/** Float to 16.16, truncated. */
PORT_HOT void mtxf_to_mtxs(MtxF *mf, MtxS *mi) {
    f32 *in = &(*mf)[0][0];
    s32 *out = &(*mi)[0][0];
    s32 i;

    for (i = 0; i < 16; i++) {
        *out++ = port_f32_to_fix(*in++, 16);
    }
}

/** Float to an RSP matrix, rounded to nearest. Official name: mathMtxF2L */
PORT_HOT void mtxf_to_mtx(MtxF *mf, Mtx *m) {
    f32 *in = &(*mf)[0][0];
    s32 *whole = &m->m[0][0], *fraction = &m->m[2][0];
    s32 i;

    for (i = 0; i < 8; i++) {
        u32 a = port_f32_to_fix_rn(*in++, 16);
        u32 b = port_f32_to_fix_rn(*in++, 16);
        *whole++ = (a & 0xFFFF0000) | (b >> 16);
        *fraction++ = (a << 16) | (b & 0xFFFF);
    }
}

/*
 * Matrix products
 */

#ifndef DKR_FAST_MATH

/** Official name: mathMtxXFMF */
void mtxf_transform_point(float mf[4][4], float x, float y, float z, float *ox, float *oy, float *oz) {
    *ox = mf[0][0] * x + mf[1][0] * y + mf[2][0] * z + mf[3][0];
    *oy = mf[0][1] * x + mf[1][1] * y + mf[2][1] * z + mf[3][1];
    *oz = mf[0][2] * x + mf[1][2] * y + mf[2][2] * z + mf[3][2];
}

/** Multiplies by the upper left 3x3 part. `in` and `out` may be the same. Official name: mathMtxFastXFMF */
void mtxf_transform_dir(MtxF *mf, Vec3f *in, Vec3f *out) {
    f32 x = in->x, y = in->y, z = in->z;

    out->x = x * (*mf)[0][0] + y * (*mf)[1][0] + z * (*mf)[2][0];
    out->y = x * (*mf)[0][1] + y * (*mf)[1][1] + z * (*mf)[2][1];
    out->z = x * (*mf)[0][2] + y * (*mf)[1][2] + z * (*mf)[2][2];
}

/** output = mat1 * mat2. `output` may be mat1, but not mat2. Official name: mathMtxCatF */
void mtxf_mul(MtxF *mat1, MtxF *mat2, MtxF *output) {
    s32 i, j;

    for (i = 0; i < 4; i++) {
        f32 a = (*mat1)[i][0], b = (*mat1)[i][1], c = (*mat1)[i][2], d = (*mat1)[i][3];
        for (j = 0; j < 4; j++) {
            (*output)[i][j] = (b * (*mat2)[1][j] + c * (*mat2)[2][j]) + (a * (*mat2)[0][j] + d * (*mat2)[3][j]);
        }
    }
}

#else

/* Three numbers with a common exponent, see port_align30. */
typedef struct Block3 {
    s32 m[3];
    s32 e;
} Block3;

PORT_INLINE void block3(Block3 *b, u32 x, u32 y, u32 z) {
    s32 e = port_exp(x), ey = port_exp(y), ez = port_exp(z);

    if (e < ey) {
        e = ey;
    }
    if (e < ez) {
        e = ez;
    }
    if (e == 0) { // all are 0, and port_align30 needs a distance to see it
        e = 31;
    }
    b->e = e;
    b->m[0] = port_align30(x, e);
    b->m[1] = port_align30(y, e);
    b->m[2] = port_align30(z, e);
}

/* sum * 2^e + t; |sum| < 3 * 2^60, t is the bits of a float. */
PORT_INLINE f32 pack_plus(s64 sum, s32 e, u32 t) {
    if ((t << 1) != 0) {
        s32 shift = port_exp(t) - 150 - e;
        s32 m = port_umant(t);

        if ((s32) t < 0) {
            m = -m;
        }
        if (shift > 36) {
            shift -= 36;
            e += shift;
            sum = shift > 62 ? 0 : sum >> shift;
            sum += (s64) m << 36;
        } else if (shift >= 0) {
            sum += (s64) m << shift;
        } else if (shift > -24) {
            sum += m >> -shift;
        }
    }
    return port_pack_s64(sum, e);
}

PORT_INLINE s64 dot3(Block3 *a, Block3 *b) {
    return port_mull(a->m[0], b->m[0]) + port_mull(a->m[1], b->m[1]) + port_mull(a->m[2], b->m[2]);
}

/** Official name: mathMtxXFMF */
PORT_HOT void mtxf_transform_point(float mf[4][4], float x, float y, float z, float *ox, float *oy, float *oz) {
    u32 *m = (u32 *) mf;
    Block3 v, c;

    block3(&v, port_f32_bits(x), port_f32_bits(y), port_f32_bits(z));
    block3(&c, m[0], m[4], m[8]);
    *ox = pack_plus(dot3(&v, &c), v.e + c.e - 312, m[12]);
    block3(&c, m[1], m[5], m[9]);
    *oy = pack_plus(dot3(&v, &c), v.e + c.e - 312, m[13]);
    block3(&c, m[2], m[6], m[10]);
    *oz = pack_plus(dot3(&v, &c), v.e + c.e - 312, m[14]);
}

/** Multiplies by the upper left 3x3 part. `in` and `out` may be the same. Official name: mathMtxFastXFMF */
PORT_HOT void mtxf_transform_dir(MtxF *mf, Vec3f *in, Vec3f *out) {
    u32 *m = (u32 *) mf;
    Block3 v, c;

    block3(&v, port_f32_bits(in->x), port_f32_bits(in->y), port_f32_bits(in->z));
    block3(&c, m[0], m[4], m[8]);
    out->x = port_pack_s64(dot3(&v, &c), v.e + c.e - 312);
    block3(&c, m[1], m[5], m[9]);
    out->y = port_pack_s64(dot3(&v, &c), v.e + c.e - 312);
    block3(&c, m[2], m[6], m[10]);
    out->z = port_pack_s64(dot3(&v, &c), v.e + c.e - 312);
}

/** output = mat1 * mat2. `output` may be either of them. Official name: mathMtxCatF */
PORT_HOT void mtxf_mul(MtxF *mat1, MtxF *mat2, MtxF *output) {
    u32 *a = (u32 *) mat1, *b = (u32 *) mat2;
    f32 *out = &(*output)[0][0];
    Block3 columns[4], row;
    u32 last[4];
    s32 i, j, count = 4;

    /* Most right-hand matrices are affine: their last column is 0, 0, 0, 1. */
    if (((b[3] | b[7] | b[11]) << 1) == 0 && b[15] == 0x3F800000) {
        count = 3;
    }
    for (j = 0; j < count; j++) {
        block3(&columns[j], b[j], b[4 + j], b[8 + j]);
        last[j] = b[12 + j];
    }
    for (i = 0; i < 4; i++) {
        u32 w = a[3];

        block3(&row, a[0], a[1], a[2]);
        for (j = 0; j < count; j++) {
            u32 t = 0;

            /* w is 0 or 1 in all model matrices */
            if (w == 0x3F800000) {
                t = last[j];
            } else if ((w << 1) != 0) {
                t = port_f32_bits(port_mulf(port_bits_f32(w), port_bits_f32(last[j])));
            }
            out[j] = pack_plus(dot3(&row, &columns[j]), row.e + columns[j].e - 312, t);
        }
        if (count == 3) {
            out[3] = port_bits_f32(w);
        }
        a += 4;
        out += 4;
    }
}

#endif

/*
 * Random numbers
 */

/* Official Name: mathSeed */
void set_rng_seed(s32 num) {
    gCurrentRNGSeed = num;
}

void save_rng_seed(void) {
    gPrevRNGSeed = gCurrentRNGSeed;
}

void load_rng_seed(void) {
    gCurrentRNGSeed = gPrevRNGSeed;
}

s32 get_rng_seed(void) {
    return gCurrentRNGSeed;
}

/**
 * Random integer from min to max inclusive. The original works in 64 bits, but nothing above bit 31 gets back.
 * Official Name: mathRnd
 */
s32 rand_range(s32 min, s32 max) {
    s32 seed = gCurrentRNGSeed;
    u32 t = (u32) (seed >> 1) ^ ((u32) seed << 12);
    u32 count = max - min + 1;

    t ^= t >> 20;
    gCurrentRNGSeed = t;
    if (count == 0) { // the full range, or max = min - 1, where the N64 stops with an exception
        return max < min ? min : (s32) t;
    }
    return (t - min) % count + min;
}

/*
 * Fixed point vectors
 */

/**
 * Stores the mirror image of vec[0] at the normal n (3.13) in vec[1].
 * The original subtracts x instead of z in the last line; like in the assembly, AVOID_UB corrects that.
 * Official name: fastShortReflection
 */
void vec3s_reflect(Vec3s *vec, Vec3s *n) {
    s32 x = vec->x, y = vec->y, z = vec->z;
    s32 dot = (x * n->x + y * n->y + z * n->z) >> 12;

    vec[1].x = ((dot * n->x) >> 13) - x;
    vec[1].y = ((dot * n->y) >> 13) - y;
#ifdef AVOID_UB
    vec[1].z = ((dot * n->z) >> 13) - z;
#else
    vec[1].z = ((dot * n->z) >> 13) - x;
#endif
}

/** Transforms a point by a 16.16 matrix in place. */
void mtxs_transform_point(MtxS *mi, Vec3s *vec) {
    s32 x = vec->x, y = vec->y, z = vec->z;

    vec->x = ((*mi)[0][0] * x + (*mi)[1][0] * y + (*mi)[2][0] * z + (*mi)[3][0]) >> 16;
    vec->y = ((*mi)[0][1] * x + (*mi)[1][1] * y + (*mi)[2][1] * z + (*mi)[3][1]) >> 16;
    vec->z = ((*mi)[0][2] * x + (*mi)[1][2] * y + (*mi)[2][2] * z + (*mi)[3][2]) >> 16;
}

/** Transforms a direction by a 16.16 matrix in place. */
void mtxs_transform_dir(MtxS *mi, Vec3s *vec) {
    s32 x = vec->x, y = vec->y, z = vec->z;

    vec->x = ((*mi)[0][0] * x + (*mi)[1][0] * y + (*mi)[2][0] * z) >> 16;
    vec->y = ((*mi)[0][1] * x + (*mi)[1][1] * y + (*mi)[2][1] * z) >> 16;
    vec->z = ((*mi)[0][2] * x + (*mi)[1][2] * y + (*mi)[2][2] * z) >> 16;
}

/** Rotates a vector by roll, pitch and yaw in place. */
void vec3s_rotate_rpy(RPYAngles *rotation, Vec3s *vec) {
    s32 x = vec->x, y = vec->y, z = vec->z, t;
    s32 sine = sine_q16(rotation->z_rotation), cosine = cosine_q16(rotation->z_rotation);

    t = x * sine;
    x = (x * cosine - y * sine) >> 16;
    y = (y * cosine + t) >> 16;
    sine = sine_q16(rotation->x_rotation);
    cosine = cosine_q16(rotation->x_rotation);
    t = y * sine;
    y = (y * cosine - z * sine) >> 16;
    z = (z * cosine + t) >> 16;
    sine = sine_q16(rotation->y_rotation);
    cosine = cosine_q16(rotation->y_rotation);
    t = x * sine;
    x = (x * cosine + z * sine) >> 16;
    z = (z * cosine - t) >> 16;
    vec->x = x;
    vec->y = y;
    vec->z = z;
}

/*
 * Matrices from angles
 */

#ifndef DKR_FAST_MATH

/**
 * Scale, then roll (z), pitch (x), yaw (y), then translate.
 */
void mtxf_from_transform(MtxF *mtx, ObjectTransform *trans) {
    f32 ys = sins_f(trans->rotation.y_rotation), yc = coss_f(trans->rotation.y_rotation);
    f32 xs = sins_f(trans->rotation.x_rotation), xc = coss_f(trans->rotation.x_rotation);
    f32 zs = sins_f(trans->rotation.z_rotation), zc = coss_f(trans->rotation.z_rotation);
    f32 scale = trans->scale;

    (*mtx)[0][0] = (xs * ys * zs + zc * yc) * scale;
    (*mtx)[0][1] = zs * xc * scale;
    (*mtx)[0][2] = (xs * yc * zs - zc * ys) * scale;
    (*mtx)[0][3] = 0.0f;
    (*mtx)[1][0] = (xs * ys * zc - zs * yc) * scale;
    (*mtx)[1][1] = zc * xc * scale;
    (*mtx)[1][2] = (xs * yc * zc + zs * ys) * scale;
    (*mtx)[1][3] = 0.0f;
    (*mtx)[2][0] = xc * ys * scale;
    (*mtx)[2][1] = -(xs * scale);
    (*mtx)[2][2] = xc * yc * scale;
    (*mtx)[2][3] = 0.0f;
    (*mtx)[3][0] = trans->x_position;
    (*mtx)[3][1] = trans->y_position;
    (*mtx)[3][2] = trans->z_position;
    (*mtx)[3][3] = 1.0f;
}

/**
 * World to object space, for a transform whose angles and position are already negated: translate, then yaw, pitch,
 * roll. The scale is not used.
 * Official Name: mathRpyXyzMtx
 */
void mtxf_from_inverse_transform(MtxF *mtx, ObjectTransform *trans) {
    f32 ys = sins_f(trans->rotation.y_rotation), yc = coss_f(trans->rotation.y_rotation);
    f32 xs = sins_f(trans->rotation.x_rotation), xc = coss_f(trans->rotation.x_rotation);
    f32 zs = sins_f(trans->rotation.z_rotation), zc = coss_f(trans->rotation.z_rotation);
    f32 x = trans->x_position, y = trans->y_position, z = trans->z_position;
    s32 j;

    (*mtx)[0][0] = yc * zc - xs * zs * ys;
    (*mtx)[0][1] = xs * zc * ys + yc * zs;
    (*mtx)[0][2] = -(ys * xc);
    (*mtx)[0][3] = 0.0f;
    (*mtx)[1][0] = -(xc * zs);
    (*mtx)[1][1] = xc * zc;
    (*mtx)[1][2] = xs;
    (*mtx)[1][3] = 0.0f;
    (*mtx)[2][0] = xs * zs * yc + ys * zc;
    (*mtx)[2][1] = ys * zs - xs * zc * yc;
    (*mtx)[2][2] = yc * xc;
    (*mtx)[2][3] = 0.0f;
    for (j = 0; j < 3; j++) {
        (*mtx)[3][j] = (*mtx)[0][j] * x + (*mtx)[1][j] * y + (*mtx)[2][j] * z;
    }
    (*mtx)[3][3] = 1.0f;
}

#else

/* Products of sines in s32: two factors as 2.30, a rotation matrix element as 3.29. */
#define Q30(a, b) ((s32) (port_mull(a, b) >> 2))
#define Q29(a, b) ((s32) (port_mull(a, b) >> 3))
#define Q29_SUM(ab, c, d, e) ((s32) ((port_mull(ab, c) + (port_mull(d, e) << 14)) >> 17))
#define Q29_DIFF(ab, c, d, e) ((s32) ((port_mull(ab, c) - (port_mull(d, e) << 14)) >> 17))

PORT_HOT void mtxf_from_transform(MtxF *mtx, ObjectTransform *trans) {
    s32 ys = sine_q16(trans->rotation.y_rotation), yc = cosine_q16(trans->rotation.y_rotation);
    s32 xs = sine_q16(trans->rotation.x_rotation), xc = cosine_q16(trans->rotation.x_rotation);
    s32 zs = sine_q16(trans->rotation.z_rotation), zc = cosine_q16(trans->rotation.z_rotation);
    u32 bits = port_f32_bits(trans->scale);
    s32 e = port_exp(bits) - 150 - 29, i;
    s32 scale = (s32) bits < 0 ? -(s32) port_umant(bits) : (s32) port_umant(bits);
    s32 xsys = Q30(xs, ys), xsyc = Q30(xs, yc);
    s32 r[9];

    r[0] = Q29_SUM(xsys, zs, zc, yc);
    r[1] = Q29(zs, xc);
    r[2] = Q29_DIFF(xsyc, zs, zc, ys);
    r[3] = Q29_DIFF(xsys, zc, zs, yc);
    r[4] = Q29(zc, xc);
    r[5] = Q29_SUM(xsyc, zc, zs, ys);
    r[6] = Q29(xc, ys);
    r[7] = -xs * (1 << 13);
    r[8] = Q29(xc, yc);
    for (i = 0; i < 3; i++) {
        (*mtx)[i][0] = port_pack_s64(port_mull(r[i * 3], scale), e);
        (*mtx)[i][1] = port_pack_s64(port_mull(r[i * 3 + 1], scale), e);
        (*mtx)[i][2] = port_pack_s64(port_mull(r[i * 3 + 2], scale), e);
        (*mtx)[i][3] = 0.0f;
    }
    (*mtx)[3][0] = trans->x_position;
    (*mtx)[3][1] = trans->y_position;
    (*mtx)[3][2] = trans->z_position;
    (*mtx)[3][3] = 1.0f;
}

PORT_HOT void mtxf_from_inverse_transform(MtxF *mtx, ObjectTransform *trans) {
    s32 ys = sine_q16(trans->rotation.y_rotation), yc = cosine_q16(trans->rotation.y_rotation);
    s32 xs = sine_q16(trans->rotation.x_rotation), xc = cosine_q16(trans->rotation.x_rotation);
    s32 zs = sine_q16(trans->rotation.z_rotation), zc = cosine_q16(trans->rotation.z_rotation);
    s32 xszs = Q30(xs, zs), xszc = Q30(xs, zc);
    Block3 r[3], p;
    s32 j;

    r[0].m[0] = -Q29_DIFF(xszs, ys, yc, zc);
    r[1].m[0] = Q29_SUM(xszc, ys, yc, zs);
    r[2].m[0] = -Q29(ys, xc);
    r[0].m[1] = -Q29(xc, zs);
    r[1].m[1] = Q29(xc, zc);
    r[2].m[1] = xs * (1 << 13);
    r[0].m[2] = Q29_SUM(xszs, yc, ys, zc);
    r[1].m[2] = -Q29_DIFF(xszc, yc, ys, zs);
    r[2].m[2] = Q29(yc, xc);
    block3(&p, port_f32_bits(trans->x_position), port_f32_bits(trans->y_position), port_f32_bits(trans->z_position));
    for (j = 0; j < 3; j++) {
        (*mtx)[0][j] = port_fix_to_f32(r[j].m[0], -29);
        (*mtx)[1][j] = port_fix_to_f32(r[j].m[1], -29);
        (*mtx)[2][j] = port_fix_to_f32(r[j].m[2], -29);
        (*mtx)[3][j] = port_pack_s64(dot3(&r[j], &p), p.e - 156 - 29);
        (*mtx)[j][3] = 0.0f;
    }
    (*mtx)[3][3] = 1.0f;
}

#endif

/** Leftover of a rotation matrix function: only the last column is written. The original computes sines for nothing. */
void func_80070058(MtxF *mtx, UNUSED RPYAngles *rotation) {
    (*mtx)[0][3] = 0.0f;
    (*mtx)[1][3] = 0.0f;
    (*mtx)[2][3] = 0.0f;
    (*mtx)[3][3] = 1.0f;
}

/** Squashes a model along its own Y axis. Official name: mathSquashY */
void mtxf_scale_y(MtxF *input, f32 scale) {
    (*input)[1][0] *= scale;
    (*input)[1][1] *= scale; // the original multiplies garbage here (wrong register)
    (*input)[1][2] *= scale;
}

/** Moves a model along its own Y axis. Official name: mathTransY */
void mtxf_translate_y(MtxF *input, f32 offset) {
    (*input)[3][0] += (*input)[1][0] * offset;
    (*input)[3][1] += (*input)[1][1] * offset;
    (*input)[3][2] += (*input)[1][2] * offset;
}

/** Rotation around Z, scale, and an extra scale for Y; for sprites, which are drawn in view space. */
void mtxf_billboard(MtxF *mtx, s32 angle, f32 scale, f32 scaleY) {
    f32 cosine = port_mul_q16_f32(cosine_q16(angle), scale);
    f32 sine = port_mul_q16_f32(sine_q16(angle), scale);

    (*mtx)[0][0] = cosine;
    (*mtx)[0][1] = sine;
    (*mtx)[0][2] = 0.0f;
    (*mtx)[0][3] = 0.0f;
    (*mtx)[1][0] = -sine;
    (*mtx)[1][1] = cosine * scaleY;
    (*mtx)[1][2] = 0.0f;
    (*mtx)[1][3] = 0.0f;
    (*mtx)[2][0] = 0.0f;
    (*mtx)[2][1] = 0.0f;
    (*mtx)[2][2] = scale;
    (*mtx)[2][3] = 0.0f;
    (*mtx)[3][0] = 0.0f;
    (*mtx)[3][1] = 0.0f;
    (*mtx)[3][2] = 0.0f;
    (*mtx)[3][3] = 1.0f;
}

/** Official Name: mathTranslateMtx */
void mtxf_from_translation(MtxF *mtx, f32 x, f32 y, f32 z) {
    mtxf_from_scale(mtx, 1.0f, 1.0f, 1.0f);
    (*mtx)[3][0] = x;
    (*mtx)[3][1] = y;
    (*mtx)[3][2] = z;
}

/** Official Name: mathScaleMtx */
void mtxf_from_scale(MtxF *mtx, f32 scaleX, f32 scaleY, f32 scaleZ) {
    f32 *m = &(*mtx)[0][0];
    s32 i;

    for (i = 0; i < 16; i++) {
        m[i] = 0.0f;
    }
    m[0] = scaleX;
    m[5] = scaleY;
    m[10] = scaleZ;
    m[15] = 1.0f;
}

/*
 * Float vectors
 */

#ifndef DKR_FAST_MATH

/* Turns (a, b) by an angle: a' = a cos - b sin, b' = b cos + a sin. */
#define TURN(a, b, angle)              \
    {                                  \
        f32 sine = sins_f(angle);      \
        f32 cosine = coss_f(angle);    \
        f32 t = a * sine;              \
        a = a * cosine - b * sine;     \
        b = b * cosine + t;            \
    }

/** Roll, pitch, yaw. Official Name: mathOneFloatRPY */
void vec3f_rotate(Vec3s *rotation, Vec3f *vec) {
    f32 x = vec->x, y = vec->y, z = vec->z;

    TURN(x, y, rotation->z_rotation);
    TURN(y, z, rotation->x_rotation);
    TURN(z, x, rotation->y_rotation);
    vec->x = x;
    vec->y = y;
    vec->z = z;
}

/** Yaw, pitch, roll: with negated angles the inverse of vec3f_rotate. Official Name: mathOneFloatYPR */
void vec3f_rotate_ypr(Vec3s *rotation, Vec3f *vec) {
    f32 x = vec->x, y = vec->y, z = vec->z;

    TURN(z, x, rotation->y_rotation);
    TURN(y, z, rotation->x_rotation);
    TURN(x, y, rotation->z_rotation);
    vec->x = x;
    vec->y = y;
    vec->z = z;
}

#else

#define TURN(a, b, angle)                                  \
    {                                                      \
        s32 sine = sine_q16(angle);                        \
        s32 cosine = cosine_q16(angle);                    \
        s32 t = ((s64) b * cosine + (s64) a * sine) >> 16; \
        a = ((s64) a * cosine - (s64) b * sine) >> 16;     \
        b = t;                                             \
    }

/* 28-bit mantissas, so that a component can grow to the length of the vector */
#define ROTATION_BEGIN                                                                \
    Block3 b;                                                                         \
    s32 x, y, z;                                                                      \
    block3(&b, port_f32_bits(vec->x), port_f32_bits(vec->y), port_f32_bits(vec->z));  \
    x = b.m[0] >> 2;                                                                  \
    y = b.m[1] >> 2;                                                                  \
    z = b.m[2] >> 2;
#define ROTATION_END                       \
    vec->x = port_fix_to_f32(x, b.e - 154); \
    vec->y = port_fix_to_f32(y, b.e - 154); \
    vec->z = port_fix_to_f32(z, b.e - 154);

PORT_HOT void vec3f_rotate(Vec3s *rotation, Vec3f *vec) {
    ROTATION_BEGIN
    TURN(x, y, rotation->z_rotation);
    TURN(y, z, rotation->x_rotation);
    TURN(z, x, rotation->y_rotation);
    ROTATION_END
}

PORT_HOT void vec3f_rotate_ypr(Vec3s *rotation, Vec3f *vec) {
    ROTATION_BEGIN
    TURN(z, x, rotation->y_rotation);
    TURN(y, z, rotation->x_rotation);
    TURN(x, y, rotation->z_rotation);
    ROTATION_END
}

#endif

/** Turns (0, 0, z) by pitch and yaw; x and y of the input are ignored. Official Name: mathOneFloatPY */
void vec3f_rotate_py(Vec3s *rotation, Vec3f *vec) {
    f32 z = vec->z;
    f32 forward = port_mul_q16_f32(cosine_q16(rotation->x_rotation), z);

    vec->y = -port_mul_q16_f32(sine_q16(rotation->x_rotation), z);
    vec->x = port_mul_q16_f32(sine_q16(rotation->y_rotation), forward);
    vec->z = port_mul_q16_f32(cosine_q16(rotation->y_rotation), forward);
}

/**
 * True if (x, z) is inside a triangle seen from above. An edge counts as inside for one of the two orientations only.
 * Official Name: mathXZInTri
 */
s32 tri2d_xz_contains_point(s32 x, s32 z, Vec3s *pointA, Vec3s *pointB, Vec3s *pointC) {
    s32 aX = pointA->x, aZ = pointA->z;
    s32 bX = pointB->x, bZ = pointB->z;
    s32 cX = pointC->x, cZ = pointC->z;
    s32 ab = (x - aX) * (bZ - aZ) - (bX - aX) * (z - aZ);
    s32 bc = (x - bX) * (cZ - bZ) - (cX - bX) * (z - bZ);
    s32 ca;

    if ((ab ^ bc) < 0) {
        return FALSE;
    }
    ca = (x - cX) * (aZ - cZ) - (aX - cX) * (z - cZ);
    return (ca ^ bc) >= 0;
}

/*
 * Angles and roots
 */

/**
 * Angle of the vector (x, y) measured from the y axis towards x: atan2(x, y) with 0x10000 for a full turn.
 */
s32 atan2s(s32 x, s32 y) {
    u32 ux = x < 0 ? -(u32) x : (u32) x;
    u32 uy = y < 0 ? -(u32) y : (u32) y;
    u32 angle, small, large;

    if ((x | y) == 0) {
        return 0;
    }
    if (x < 0) {
        angle = y < 0 ? 0x8000 : 0xC000;
    } else {
        angle = y < 0 ? 0x4000 : 0;
    }
    if ((x ^ y) < 0) { // second and fourth quadrant
        u32 t = ux;
        ux = uy;
        uy = t;
    }
    small = ux < uy ? ux : uy;
    large = ux < uy ? uy : ux;
    // The table has 1024 steps; the original computes 2048 and drops the last bit, which is the same.
    if (small < 0x400000) {
        small = (small << 10) / large;
    } else {
        small = port_div64((u64) small << 10, large);
    }
    if (ux < uy) {
        angle += gArcTanTable[small];
    } else {
        angle += 0x4000 - gArcTanTable[small];
    }
    return angle & 0xFFFF;
}

/* (s32) (f * 255.0f) in the steps of the FPU: the product is rounded to 24 bits, then the result to an integer. */
PORT_INLINE s32 times_255(f32 f) {
    return port_f32_to_fix_rn(port_mulf(f, 255.0f), 0);
}

/** atan2s for floats. They are rounded to 1/255 first. */
u16 arctan2_f(f32 y, f32 x) {
    return atan2s(times_255(y), times_255(x));
}

f32 port_sqrtf(f32 a) {
    u32 bits = port_f32_bits(a), m = port_umant(bits);
    s32 e = port_exp(bits) - 150;
    s32 shift = 39 + (~e & 1); // makes e - shift even and the root 32 bits long

    if (m == 0 || (s32) bits < 0) {
        return port_bits_f32(m == 0 ? bits & 0x80000000 : 0);
    }
    // The root of a 24-bit number is never halfway between two floats, so a sticky bit can always be set.
    return port_pack_u64(0, port_sqrt64((u64) m << shift), 1, (e - shift) >> 1);
}

/** Square root of a 16.16 number. */
s32 fix32_sqrt(s32 x) {
    return port_f32_to_fix_rn(port_sqrtf(port_fix_to_f32(x, -16)), 16);
}

/** Broken in the original: takes and returns the bits of a float. */
s32 bad_int_sqrt(s32 x) {
    return port_f32_bits(port_sqrtf(port_bits_f32(x)));
}

/** Sine and cosine; 0x10000 is a full turn. */
f32 sins_f(s16 angle) {
    return port_fix_to_f32(sine_q16(angle), -16);
}

f32 coss_f(s16 angle) {
    return port_fix_to_f32(cosine_q16(angle), -16);
}

/** As 16.16, so 1.0 needs 17 bits in spite of the name. Official Names: mathSinInterp, mathCosInterp */
s32 sins_s16(s16 angle) {
    return sine_q16(angle);
}

s32 coss_s16(s16 angle) {
    return cosine_q16(angle);
}

/** Without interpolation. Official Names: mathSin, mathCos */
s32 sins_2(s16 angle) {
    return sine_q16((angle & 0x4000) ? angle | 0xF : angle & ~0xF);
}

s32 coss_2(s16 angle) {
    return sins_2(angle + 0x4000);
}

/*
 * The rest
 */

/**
 * Unused. Writes lit colours to the vertices of all batches that have normals in place of colours in unk2C. Alpha is
 * the ambient light, 128 is full light. Returns the number of vertices in the batches skipped at the end.
 */
s32 calc_dyn_lighting_for_level_segment(LevelModelSegment *segment, s32 *direction) {
    s32 dx = direction[0], dy = direction[1], dz = direction[2];
    TriangleBatchInfo *batch = segment->batches;
    TriangleBatchInfo *end = batch + (u16) segment->numberOfBatches;
    Vertex *out = segment->vertices, *in = segment->unk2C;
    s32 skipped = 0;

    do {
        s32 count = batch[1].verticesOffset - batch->verticesOffset;

        if (batch->miscData == BATCH_VTX_COL) {
            skipped += count;
            continue;
        }
        out += skipped;
        in += skipped;
        skipped = 0;
        for (; count > 0; count--, in++, out++) {
            s32 dot = in->x * dx + in->y * dy + in->z * dz;
            u32 light = in->a;

            if (dot > 0) {
                light += dot >> 22;
                if (light > 128) {
                    light = 128;
                }
            }
            out->r = (light * in->r) >> 7;
            out->g = (light * in->g) >> 7;
            out->b = (light * in->b) >> 7;
        }
    } while (++batch < end);
    return skipped;
}

/** Area of a triangle from the lengths of its sides (Heron). */
f32 area_triangle_2d(f32 x0, f32 z0, f32 x1, f32 z1, f32 x2, f32 z2) {
    f32 dx0 = x1 - x0, dz0 = z1 - z0;
    f32 dx1 = x2 - x1, dz1 = z2 - z1;
    f32 dx2 = x0 - x2, dz2 = z0 - z2;
    f32 d0 = port_sqrtf(dx0 * dx0 + dz0 * dz0);
    f32 d1 = port_sqrtf(dx1 * dx1 + dz1 * dz1);
    f32 d2 = port_sqrtf(dx2 * dx2 + dz2 * dz2);
    f32 s = 0.5f * (d0 + d1 + d2);
    f32 square = (s - d0) * s * ((s - d1) * (s - d2));

    return square < 0.0f ? 0.0f : port_sqrtf(square);
}

/** Copies upwards in blocks of 16 bytes until dst == end, and at least one block. */
void dmacopy_doubleword(void *src, void *dst, u32 end) {
    u32 *in = src, *out = dst;

    do {
        u32 a = in[0], b = in[1], c = in[2], d = in[3];
        out[0] = a;
        out[1] = b;
        out[2] = c;
        out[3] = d;
        in += 4;
        out += 4;
    } while ((u32) out != end);
}
