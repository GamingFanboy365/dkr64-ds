/* Interprets F3DDKR display lists (docs/microcode.md) and drives the DS 3D engine through gx.h. Integer code only.
 * docs/port/graphics.md explains the mapping and what is lost. */
#include "gfx_dkr.h"
#include "gx.h"
#include "port.h"

#include <string.h>
void *memset(void *, int, size_t); /* missing in the game's own <string.h> */

typedef struct {
    uint32_t w0, w1;
} Cmd;

/* ---- constants of the N64 side; same values as gbi.h ---- */
#define GM_ZBUFFER 0x1
#define GM_CULL_FRONT 0x1000
#define GM_FOG 0x10000
#define ML_Z_CMP 0x10
#define ML_Z_UPD 0x20
#define ML_ZMODE_DEC 0xC00
#define ML_CVG_X_ALPHA 0x1000
#define ML_FORCE_BL 0x4000
#define MH_CYCLE (3 << 20)
#define MH_2CYCLE (1 << 20)
#define MH_COPY (2 << 20)
#define MH_FILL (3 << 20)
#define MH_FILTER (3 << 12)

/* ---- depth ----
 * One level is one step of the DS depth buffer, 1/16384 in z/w. Things drawn with a depth test use the middle range.
 * Things without one get a constant level: from the back if nothing with depth was drawn in that part of the screen
 * before, else from the front, each nearer than the last. */
#define LEVEL_BACK (16384 - 4)
#define LEVEL_WORLD_FAR 16056
#define LEVEL_WORLD_NEAR (-14746)
#define LEVEL_FRONT (-16384 + 2)
/* Decals are moved forward by the depth difference between neighbouring pixels, as vertices snap to whole pixels, plus: */
#define LEVEL_DECAL 3
#define LEVEL_DECAL_MAX 100
/* N64 z/w (Q12) that lands on LEVEL_WORLD_NEAR. 0.2 is a distance of 25 with the game's planes of 10 and 15000. Raising
 * it gives more depth resolution, but moves the near clip plane. */
#define NEAR_CUT 819
/* Q16: world depth = z * Z_SCALE + w * Z_OFFSET */
#define Z_SCALE ((int32_t)((int64_t)(LEVEL_WORLD_FAR - LEVEL_WORLD_NEAR) * 4 * 4096 / (4096 - NEAR_CUT)))
#define Z_OFFSET (LEVEL_WORLD_FAR * 4 - Z_SCALE)

#define MAX_POLYGONS 2048
#define RESERVED_POLYGONS 200 /* kept for the HUD, which is drawn last, if the previous frame does not tell its size */
#define SPARE_POLYGONS 64     /* objects may need this many more than in the frame before */
#define OTHERS_POLYGONS 1000  /* scenery makes room for this many at most */

/* A matrix as loaded by one command. Elements are 20.12 for vertices taken as 4.12 numbers, everything scaled by 16
 * (w = 1 becomes 256), and rows are those of the N64: a vertex is a row vector. */
typedef struct {
    int32_t m[4][4];
    int32_t sx[4], sy[4]; /* x and y columns relative to the scissor rectangle */
    uint32_t view;        /* view_serial these are for */
    uint8_t flat;         /* z is always 0: orthographic, the N64 relies on drawing order */
} Inst;
#define NUM_INST 16

/* How the current combiner and render mode translate. Depends only on the seven words of the key. */
typedef struct {
    uint32_t key[7];
    int16_t base[3], ds[3], da[3], dsa[3]; /* vertex colour = base + S ds + A da + S A dsa, all 0..255 */
    uint16_t c0, c1;     /* colours for texture intensity 0 and 1, if `ramp` */
    uint8_t vertex;      /* 0 constant colour, 1 shade as it is, 2 scaled shade, 3 also uses shade alpha */
    uint8_t ramp;        /* with an intensity texture, a palette from c0 to c1 gives the exact result */
    uint8_t texture;     /* 0 not used, 1 yes, 2 only its alpha */
    uint8_t alpha0, alpha1; /* polygon alpha for shade alpha 0 and 255 */
    uint8_t variant;     /* TEXV_ flags */
    uint8_t opaque, no_depth, decal, fog, blend_tiles;
    uint32_t attr;
} Mode;
#define NUM_MODE 256

typedef struct {
    uint32_t ptr;
    uint32_t n;
    TexDesc desc;
    int16_t entry[TEXV_COUNT]; /* not used if serial does not match */
    uint32_t serial[TEXV_COUNT];
} TexList;
#define NUM_LIST 512

typedef struct {
    uint32_t w0, w1; /* SetTile */
    uint32_t size0, size1;
} Tile;
typedef struct {
    const uint8_t *img;
    uint16_t tmem;
    uint8_t swapped, used;
} Load;

static DTCM_BSS struct {
    uint32_t geometry;
    uint32_t rsp_h, rsp_l; /* other modes as the RSP remembers them */
    uint32_t mode_h, mode_l;
    uint32_t cc0, cc1;
    uint32_t prim, env, fill, fog_color;
    int16_t fog_mul, fog_ofs;
    uint32_t rect_w0, rect_w1, half1;
    int16_t text_scale, text_from, text_to, text_yc; /* gDkrPortText */
    int scenery;         /* polygons there were when the scenery (gDkrPortScenery) began, or -1: this is something else */
    int scenery_total;   /* of this frame */
    int polygon_limit;
    int others;          /* polygons of the previous frame that were not scenery, with those that found no room */
    int others_skipped;
    int flat;            /* polygons of the HUD and other pictures in this frame */
    int reserved;        /* room kept for them, from the previous frame */
    uint8_t crowded; /* not everything found room in the previous frame */
    const uint8_t *image;
    uint32_t image_w0;
    uint8_t color_is_depth, billboard, mode_dirty, view_dirty;

    /* matrices */
    int8_t slot[3], cur_slot, bb_inst;
    uint8_t next_inst;
    uint32_t view_serial;

    /* vertices */
    int num_base, num_vtx;
    uint8_t colors_dirty;
    uint8_t mixed; /* not all of them have the same matrix */
    uint32_t hw_color;

    /* viewport and scissor, scissor in DS pixels */
    int16_t vscale[2], vtrans[2];
    int16_t sc_x0, sc_y0, sc_x1, sc_y1;
    int32_t ax, bx, ay, by; /* Q16 */
    uint32_t viewport;
    int64_t decal_x, decal_y; /* see decal_offset() */
    uint8_t scissor_full, overlay;

    /* layers */
    int back, front;
    int num_regions;
    int16_t region[8][4];

    /* what the 3D engine is set to */
    int hw_inst; /* -1 unknown, -2 the rectangle matrix */
    int32_t hw_zmul, hw_zadd;
    uint32_t hw_viewport, hw_attr, hw_tex, hw_pal;
    int hw_prim;
    uint8_t poly_id, drawn;

    Mode *mode;
    TexList *list; /* current texture if it came from a 07 list, else NULL */
    TexDesc desc;
    uint8_t desc_dirty;
} G;

/* The microcode's vertex buffer. 16 bytes, so that an entry is found with one shift. */
typedef struct {
    uint32_t color, xy, z, inst; /* BGR555 for the current mode, position, matrix */
} Vertex;
static DTCM_BSS Vertex vtx[32];
static DTCM_BSS uint32_t vtx_rgba[32];
static Inst inst[NUM_INST];
static GX_FAR_BSS Mode modes[NUM_MODE];
static GX_FAR_BSS TexList lists[NUM_LIST];
static Tile tiles[8];
static Load loads[4];
static GxFrame frame;

/* ---------------------------------------------------------------- viewport, scissor, matrices */

static int to_ds(int quarter_pixels) { /* 320 x 240 to 256 x 192 */
    return (quarter_pixels + 2) / 5;
}

static void check_overlay(void) {
    G.overlay = 0;
    for (int i = 0; i < G.num_regions; i++) {
        const int16_t *r = G.region[i];
        if (r[0] < G.sc_x1 && r[2] > G.sc_x0 && r[1] < G.sc_y1 && r[3] > G.sc_y0) G.overlay = 1;
    }
}

static void set_scissor(uint32_t w0, uint32_t w1) {
    int x0 = w0 >> 12 & 0xFFF, y0 = w0 & 0xFFF, x1 = w1 >> 12 & 0xFFF, y1 = w1 & 0xFFF;
    /* the game often leaves out the last line and column of the screen */
    if (x1 >= 319 * 4) x1 = 320 * 4;
    if (y1 >= 239 * 4) y1 = 240 * 4;
    G.sc_x0 = to_ds(x0), G.sc_y0 = to_ds(y0), G.sc_x1 = to_ds(x1), G.sc_y1 = to_ds(y1);
    G.scissor_full = G.sc_x0 == 0 && G.sc_y0 == 0 && G.sc_x1 == 256 && G.sc_y1 == 192;
    G.view_dirty = 1;
    check_overlay();
}

/* The DS viewport is the scissor rectangle; the difference between it and the N64's viewport goes into the matrix. */
static void update_view(void) {
    int w = G.sc_x1 - G.sc_x0, h = G.sc_y1 - G.sc_y0;
    G.view_dirty = 0;
    G.view_serial++;
    if (w <= 0 || h <= 0) return;
    G.viewport = G.sc_x0 | (192 - G.sc_y1) << 8 | (G.sc_x1 - 1) << 16 | (uint32_t)(191 - G.sc_y0) << 24;
    /* vscale and vtrans are in quarter pixels, 1/5 DS pixel */
    G.ax = ((int32_t)G.vscale[0] << 17) / (5 * w);
    G.bx = (((int32_t)G.vtrans[0] << 17) - (5 * (G.sc_x0 + G.sc_x1) << 16)) / (5 * w);
    G.ay = ((int32_t)G.vscale[1] << 17) / (5 * h);
    G.by = ((5 * (G.sc_y0 + G.sc_y1) << 16) - ((int32_t)G.vtrans[1] << 17)) / (5 * h);
    /* depth levels per 1 / w, for w scaled by 256 */
    const int64_t k = (int64_t)(Z_SCALE / 4) * 20 * 256 * 2;
    static int last_w, last_h; /* these divisions are slow, and the size is nearly always the same */
    if (w != last_w) G.decal_x = k / (last_w = w);
    if (h != last_h) G.decal_y = k / (last_h = h);
}

static inline int32_t mul16(int32_t a, int32_t b) {
    return (int64_t)a * b >> 16;
}

/* The next matrix entry that nothing refers to. The world's matrix stays in its slot for the whole frame while the
 * objects load theirs, so simply taking turns would overwrite it. */
static inline int new_inst(void) {
    int n = G.next_inst;
    while (n == G.slot[0] || n == G.slot[1] || n == G.slot[2] || n == (int)vtx[0].inst) n = (n + 1) & (NUM_INST - 1);
    G.next_inst = (n + 1) & (NUM_INST - 1);
    return n;
}

static __attribute__((noinline)) void ITCM_CODE load_matrix(const uint32_t *src, int slot) {
    int n = new_inst();
    Inst *t = &inst[n];
    for (int r = 0; r < 4; r++, src += 2) {
        uint32_t i0 = src[0], i1 = src[1], f0 = src[8], f1 = src[9];
        int32_t a = (i0 & 0xFFFF0000) | f0 >> 16, b = i0 << 16 | (f0 & 0xFFFF);
        int32_t c = (i1 & 0xFFFF0000) | f1 >> 16, d = i1 << 16 | (f1 & 0xFFFF);
        if (r < 3) a <<= 4, b <<= 4, c <<= 4, d <<= 4;
        else a >>= 8, b >>= 8, c >>= 8, d >>= 8;
        t->m[r][0] = a, t->m[r][1] = b, t->m[r][2] = c, t->m[r][3] = d;
    }
    t->flat = !(t->m[0][2] | t->m[1][2] | t->m[2][2] | t->m[3][2]);
    t->view = 0;
    if (G.hw_inst == n) G.hw_inst = -1;
    G.slot[slot] = n;
    G.cur_slot = slot;
    G.bb_inst = -1;
}

/* The matrix for billboard corners: that of the slot, moved by the clip coordinates of vertex 0. */
static int ITCM_CODE billboard_inst(void) {
    int n = new_inst();
    Inst *t = &inst[n];
    const Inst *a = &inst[vtx[0].inst], *s = &inst[G.slot[G.cur_slot]];
    int x = (int16_t)vtx[0].xy, y = (int16_t)(vtx[0].xy >> 16), z = (int16_t)vtx[0].z;
    memcpy(t->m, s->m, sizeof t->m);
    for (int c = 0; c < 4; c++)
        t->m[3][c] += (int32_t)(((int64_t)x * a->m[0][c] + (int64_t)y * a->m[1][c] + (int64_t)z * a->m[2][c]) >> 12) +
                      a->m[3][c];
    t->flat = !(t->m[0][2] | t->m[1][2] | t->m[2][2] | t->m[3][2]);
    t->view = 0;
    if (G.hw_inst == n) G.hw_inst = -1;
    return n;
}

static void ITCM_CODE fit_view(Inst *t) {
    if (t->view == G.view_serial) return;
    t->view = G.view_serial;
    for (int r = 0; r < 4; r++) {
        t->sx[r] = mul16(t->m[r][0], G.ax) + mul16(t->m[r][3], G.bx);
        t->sy[r] = mul16(t->m[r][1], G.ay) + mul16(t->m[r][3], G.by);
    }
}

/* Sends the matrix with its z column replaced by z * zmul + w * zadd (Q20). */
static __attribute__((noinline)) void ITCM_CODE send_matrix(int n) {
    Inst *t = &inst[n];
    fit_view(t);
    int32_t zmul = G.hw_zmul, zadd = G.hw_zadd;
    for (int r = 0; r < 4; r++) {
        gx_mtx_word(t->sx[r]);
        gx_mtx_word(t->sy[r]);
        gx_mtx_word((int32_t)(((int64_t)t->m[r][2] * zmul + (int64_t)t->m[r][3] * zadd) >> 20));
        gx_mtx_word(t->m[r][3]);
    }
    G.hw_inst = n;
}

/* ---------------------------------------------------------------- layers */

static int next_level(int step) {
    if (G.overlay) {
        G.front -= step;
        if (G.front < LEVEL_FRONT) G.front = LEVEL_FRONT;
        return G.front;
    }
    G.back -= step;
    if (G.back < LEVEL_WORLD_NEAR) G.back = LEVEL_WORLD_NEAR; /* only in pictures made of nothing but layers */
    return G.back;
}

static void add_region(void) {
    for (int i = 0; i < G.num_regions; i++) {
        const int16_t *r = G.region[i];
        if (r[0] <= G.sc_x0 && r[1] <= G.sc_y0 && r[2] >= G.sc_x1 && r[3] >= G.sc_y1) return;
    }
    int i = G.num_regions < 8 ? G.num_regions++ : 7;
    G.region[i][0] = G.sc_x0, G.region[i][1] = G.sc_y0, G.region[i][2] = G.sc_x1, G.region[i][3] = G.sc_y1;
    G.overlay = 1;
}

/* ---------------------------------------------------------------- combiner and render mode */

/* Values of the combiner's inputs, 255 = 1. Texels are taken as grey. */
typedef struct {
    int t0, t1, t0a, t1a, s, sa;
} CombineIn;

/* out: r, g, b, a */
static void combine(const CombineIn *in, uint32_t w0, uint32_t w1, int two_cycles, uint32_t prim, uint32_t env, int *out) {
    int comb[4] = { 0, 0, 0, 0 };
    int pa = prim & 255, ea = env & 255;
    for (int cycle = two_cycles ? 0 : 1; cycle < 2; cycle++) { /* one-cycle mode uses the second half */
        int a, b, c, d, aa, ab, ac, ad, r[4];
        if (cycle == 0) {
            a = w0 >> 20 & 15, c = w0 >> 15 & 31, aa = w0 >> 12 & 7, ac = w0 >> 9 & 7;
            b = w1 >> 28, d = w1 >> 15 & 7, ab = w1 >> 12 & 7, ad = w1 >> 9 & 7;
        } else {
            a = w0 >> 5 & 15, c = w0 & 31, aa = w1 >> 21 & 7, ac = w1 >> 18 & 7;
            b = w1 >> 24 & 15, d = w1 >> 6 & 7, ab = w1 >> 3 & 7, ad = w1 & 7;
        }
        for (int k = 0; k < 3; k++) {
            int shift = 24 - 8 * k;
            int v[8] = { comb[k], in->t0, in->t1, prim >> shift & 255, in->s, env >> shift & 255, 255, 0 };
            int va = a < 7 ? v[a] : 0, vb = b < 6 ? v[b] : 0, vd = v[d], vc;
            switch (c) {
                case 6: vc = 255; break;
                case 7: vc = comb[3]; break;
                case 8: vc = in->t0a; break;
                case 9: vc = in->t1a; break;
                case 10: vc = pa; break;
                case 11: vc = in->sa; break;
                case 12: vc = ea; break;
                default: vc = c < 6 ? v[c] : 0; break;
            }
            r[k] = (va - vb) * vc / 255 + vd;
        }
        int v[8] = { comb[3], in->t0a, in->t1a, pa, in->sa, ea, 255, 0 };
        r[3] = (v[aa] - v[ab]) * (ac == 0 || ac == 6 ? 0 : v[ac]) / 255 + v[ad];
        for (int k = 0; k < 4; k++) comb[k] = r[k] < 0 ? 0 : r[k] > 255 ? 255 : r[k];
    }
    memcpy(out, comb, sizeof comb);
}

static uint16_t to_bgr555(const int *c) {
    return c[0] >> 3 | c[1] >> 3 << 5 | c[2] >> 3 << 10;
}

/* Reference grey for combiners that add something to the texture, which the DS cannot: the vertex colour is chosen so
 * that a texel of this brightness comes out right. */
#define REF 160

static void derive_mode(Mode *m) {
    uint32_t cc0 = m->key[0], cc1 = m->key[1], prim = m->key[2], env = m->key[3], mh = m->key[4], ml = m->key[5],
             gm = m->key[6];
    int cycle = mh & MH_CYCLE, two = cycle == MH_2CYCLE;

    /* blinking lights: (tile 1 - tile 0) * primitive + tile 0 is drawn as two polygons */
    m->blend_tiles = two && (cc0 >> 20 & 15) == 2 && (cc0 >> 15 & 31) == 3 && cc1 >> 28 == 1 && (cc1 >> 15 & 7) == 1;

    /* colour: out[texel 0, 1, REF][shade][shade alpha] */
    int out[3][2][2][4];
    static const uint8_t level[3] = { 0, 255, REF };
    for (int t = 0; t < 3; t++)
        for (int s = 0; s < 2; s++)
            for (int a = 0; a < 2; a++) {
                /* a second texture is the highlight of the waves, except in blinking lights */
                CombineIn in = { level[t], m->blend_tiles ? level[t] : 200, 255, 255, s * 255, a * 255 };
                combine(&in, cc0, cc1, two, prim, env, out[t][s][a]);
            }
    int uses_tex = 0, additive = 0, uses_s = 0, uses_a = 0;
    for (int k = 0; k < 3; k++)
        for (int s = 0; s < 2; s++)
            for (int a = 0; a < 2; a++) {
                uses_tex |= out[0][s][a][k] != out[1][s][a][k];
                additive |= out[0][s][a][k] != 0;
                for (int t = 0; t < 2; t++) {
                    uses_s |= out[t][0][a][k] != out[t][1][a][k];
                    uses_a |= out[t][s][0][k] != out[t][s][1][k];
                }
            }
    m->ramp = uses_tex && additive && !uses_s && !uses_a;
    m->c0 = to_bgr555(out[0][0][0]);
    m->c1 = to_bgr555(out[1][0][0]);
    int pass = 1;
    for (int k = 0; k < 3; k++) {
        int v[2][2];
        for (int s = 0; s < 2; s++)
            for (int a = 0; a < 2; a++) v[s][a] = additive && uses_tex ? out[2][s][a][k] * 255 / REF : out[1][s][a][k];
        m->base[k] = v[0][0];
        m->ds[k] = v[1][0] - v[0][0];
        m->da[k] = v[0][1] - v[0][0];
        m->dsa[k] = v[1][1] - v[1][0] - v[0][1] + v[0][0];
        if (v[0][0] || v[1][0] != 255 || v[0][1] || v[1][1] != 255) pass = 0;
    }
    m->vertex = uses_a ? 3 : !uses_s ? 0 : pass ? 1 : 2;

    /* blender: which cycle's settings count, and whether it mixes with the frame buffer */
    int xlu, cutout;
    if (cycle == MH_COPY || cycle == MH_FILL) {
        xlu = 0;
        cutout = cycle == MH_COPY;
    } else {
        int second = two ? ml >> 16 & 3 : ml >> 18 & 3; /* 0 = 1 - alpha */
        int with = two ? ml >> 20 & 3 : ml >> 22 & 3;   /* 1 = frame buffer */
        int factor = two ? ml >> 24 & 3 : ml >> 26 & 3; /* 0 = pixel alpha */
        xlu = (ml & ML_FORCE_BL) && second == 0 && with == 1 && factor == 0;
        cutout = !xlu && (ml & ML_CVG_X_ALPHA);
    }

    /* alpha */
    int tex_alpha = 0, poly[2];
    for (int a = 0; a < 2; a++) {
        int o0[4], o1[4];
        CombineIn in = { 255, 255, 0, 0, 255, a * 255 };
        combine(&in, cc0, cc1, two, prim, env, o0);
        in.t0a = in.t1a = 255;
        combine(&in, cc0, cc1, two, prim, env, o1);
        tex_alpha |= o0[3] != o1[3];
        poly[a] = o1[3];
    }
    if (cycle == MH_COPY) tex_alpha = 1;
    m->opaque = !xlu;
    if (!xlu) poly[0] = poly[1] = 255;
    if (!xlu && !cutout) tex_alpha = 0;
    m->alpha0 = poly[0];
    m->alpha1 = poly[1];
    m->variant = tex_alpha ? 0 : TEXV_OPAQUE;
    m->texture = uses_tex ? 1 : tex_alpha ? 2 : 0;
    if (cycle == MH_FILL) m->texture = 0;

    m->no_depth = !(gm & GM_ZBUFFER) || !(ml & (ML_Z_CMP | ML_Z_UPD));
    /* Shadows lie a hair above the ground in the ordinary translucent mode, and drown in it at this resolution. */
    m->decal = (ml & ML_ZMODE_DEC) == ML_ZMODE_DEC || (xlu && !(ml & ML_Z_UPD));
    /* fog: first cycle mixes the fog colour in with the shade's alpha, which the microcode sets from the depth */
    m->fog = two && (gm & GM_FOG) && ml >> 30 == 3 && (ml >> 26 & 3) == 2;
    m->attr = GX_POLY_FAR_CLIP | GX_POLY_1DOT;
    if (m->fog && !m->no_depth) m->attr |= GX_POLY_FOG;
    if ((ml & ML_Z_UPD) || cutout) m->attr |= GX_POLY_XLU_DEPTH;
}

static void ITCM_CODE update_mode(void) {
    uint32_t key[7] = { G.cc0, G.cc1, G.prim, G.env, G.mode_h & MH_CYCLE, G.mode_l,
                        G.geometry & (GM_ZBUFFER | GM_FOG) };
    uint32_t h = key[0] ^ key[1] * 3 ^ key[2] * 5 ^ key[3] * 7 ^ key[5] * 9 ^ key[4] >> 16 ^ key[6];
    h ^= h >> 16;
    h ^= h >> 8;
    Mode *m = &modes[h & (NUM_MODE - 1)];
    G.mode_dirty = 0;
    for (int i = 0; i < 7; i++)
        if (m->key[i] != key[i]) {
            memcpy(m->key, key, sizeof key);
            derive_mode(m);
            G.mode = NULL;
            break;
        }
    if (m != G.mode) {
        G.mode = m;
        G.colors_dirty = 1;
    }
}

static inline int clamp255(int v) {
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static uint32_t constant_color(const Mode *m) {
    /* shade is taken as white and solid */
    int c[3];
    for (int k = 0; k < 3; k++) c[k] = clamp255(m->base[k] + m->ds[k] + m->da[k] + m->dsa[k]);
    return to_bgr555(c);
}

static __attribute__((noinline)) void ITCM_CODE update_colors(const Mode *m, int count) {
    if (m->vertex == 0) {
        uint32_t c = constant_color(m);
        for (int i = 0; i < count; i++) vtx[i].color = c;
    } else if (m->vertex == 1) {
        for (int i = 0; i < count; i++) {
            uint32_t v = vtx_rgba[i];
            vtx[i].color = (v >> 3 & 0x1F) | (v >> 6 & 0x3E0) | (v >> 9 & 0x7C00);
        }
    } else {
        for (int i = 0; i < count; i++) {
            uint32_t v = vtx_rgba[i], c = 0;
            int a = m->vertex == 3 ? v >> 24 : 0;
            a += a >> 7; /* 255 to 256 */
            for (int k = 0; k < 3; k++) {
                int s = v >> (8 * k) & 255;
                s += s >> 7;
                int o = m->base[k] + (m->ds[k] * s >> 8) + (a * (m->da[k] + (m->dsa[k] * s >> 8)) >> 8);
                c |= clamp255(o) >> 3 << (5 * k);
            }
            vtx[i].color = c;
        }
    }
}

/* ---------------------------------------------------------------- textures */

/* What tile 0 or 1 shows, from the last SetTile, SetTileSize and load commands. */
static int resolve_tile(int tile, TexDesc *d) {
    const Tile *t = &tiles[tile];
    int tmem = t->w0 & 0x1FF;
    const Load *l = NULL;
    for (int i = 0; i < 4; i++)
        if (loads[i].used && loads[i].tmem == tmem) l = &loads[i];
    memset(d, 0, sizeof *d);
    if (!l) return 0;
    d->img = l->img;
    d->fmt = t->w0 >> 21 & 7;
    d->siz = t->w0 >> 19 & 3;
    d->stride = (t->w0 >> 9 & 0x1FF) * (d->siz == 3 ? 16 : 8);
    d->swapped = l->swapped;
    d->uls = t->size0 >> 12 & 0xFFF;
    d->ult = t->size0 & 0xFFF;
    d->w = (int)((t->size1 >> 12 & 0xFFF) - d->uls) >> 2;
    d->h = (int)((t->size1 & 0xFFF) - d->ult) >> 2;
    d->cm_t = t->w1 >> 18 & 3;
    d->mask_t = t->w1 >> 14 & 15;
    d->cm_s = t->w1 >> 8 & 3;
    d->mask_s = t->w1 >> 4 & 15;
    return d->fmt == 0 || d->fmt == 3 || d->fmt == 4;
}

static void load_block(uint32_t w0, uint32_t w1) {
    int tmem = tiles[w1 >> 24 & 7].w0 & 0x1FF, slot = 0;
    for (int i = 3; i >= 0; i--) {
        if (!loads[i].used) slot = i;
        if (loads[i].used && loads[i].tmem == tmem) {
            slot = i;
            break;
        }
    }
    (void)w0;
    loads[slot] = (Load){ G.image, tmem, (w1 & 0xFFF) == 0, 1 };
}

/* The part of the RDP's texture commands that only sets state. Returns 0 for any other command. */
static int texture_command(uint32_t w0, uint32_t w1) {
    switch (w0 >> 24) {
        case 0xFD:
            G.image = (const uint8_t *)(uintptr_t)w1;
            G.image_w0 = w0;
            return 1;
        case 0xF5:
            tiles[w1 >> 24 & 7].w0 = w0;
            tiles[w1 >> 24 & 7].w1 = w1;
            return 1;
        case 0xF2:
            tiles[w1 >> 24 & 7].size0 = w0;
            tiles[w1 >> 24 & 7].size1 = w1;
            return 1;
        case 0xF3:
            load_block(w0, w1);
            return 1;
        case 0xF4: { /* LoadTile: lines as they are in the picture, starting at the tile's corner */
            int width = (G.image_w0 & 0xFFF) + 1, siz = G.image_w0 >> 19 & 3;
            G.image += ((w0 & 0xFFF) >> 2) * (width << siz >> 1) + ((w0 >> 14 & 0x3FF) << siz >> 1);
            load_block(w0, w1 | 1);
            return 1;
        }
        case 0xE6:
        case 0xE7:
        case 0xE8:
        case 0xE9:
            return 1;
    }
    return 0;
}

static inline TexList *list_slot(uint32_t ptr) {
    return &lists[(ptr >> 3 ^ ptr >> 12) & (NUM_LIST - 1)];
}

void gfx_tex_lists_invalidate(uintptr_t start, uint32_t size) {
    for (int i = 0; i < NUM_LIST; i++) {
        TexList *l = &lists[i];
        if (l->ptr && (l->ptr - start < size || (uintptr_t)l->desc.img - start < size)) {
            l->ptr = 0;
            if (G.list == l) G.list = NULL;
        }
    }
}

/* NULL if tile 0 shows nothing that can be drawn. */
static const TexDesc *current_desc(void) {
    if (G.list) return &G.list->desc;
    if (G.desc_dirty) {
        G.desc_dirty = 0;
        if (!resolve_tile(0, &G.desc)) G.desc.img = NULL;
    }
    return G.desc.img ? &G.desc : NULL;
}

static TexEntry *get_texture(int variant) {
    TexList *l = G.list;
    if (l) {
        TexEntry *e = l->serial[variant] ? tex_entry(l->entry[variant], l->serial[variant]) : NULL;
        if (e) {
            if (e->last_used != tex_frame && !tex_touch(e)) gfx_stats.tex_failed++;
            return e;
        }
        e = tex_get(&l->desc, variant);
        if (e) {
            l->entry[variant] = tex_index(e);
            l->serial[variant] = e->serial;
        }
        return e;
    }
    return current_desc() ? tex_get(&G.desc, variant) : NULL;
}

/* Binds the texture. Returns the colour the vertices must have: -1 their own, else BGR555. *entry is NULL if the polygon
 * must be drawn without texture. */
static int bind_texture(const Mode *m, int variant, TexEntry **entry) {
    TexEntry *e;
    int color = -1;
    const TexDesc *d = current_desc();
    int intensity = d && tex_is_intensity(d);
    variant |= m->variant;
    if (m->texture == 2 && !intensity) variant |= TEXV_WHITE;
    *entry = e = get_texture(variant);
    if (!e || e->vram < 0) {
        *entry = NULL;
        if (G.hw_tex) gx_teximage(G.hw_tex = 0);
        return m->texture == 2 || !e ? -1 : e->average;
    }
    uint32_t pal = e->palbase;
    if (e->ramp) {
        if (m->texture == 2) {
            pal = tex_ramp(0x7FFF, 0x7FFF, e->ramp);
        } else if (m->ramp) {
            pal = tex_ramp(m->c0, m->c1, e->ramp);
            color = 0x7FFF;
        } else {
            pal = tex_ramp(0, 0x7FFF, e->ramp);
        }
    }
    if (G.hw_tex != e->teximage) gx_teximage(G.hw_tex = e->teximage);
    if (G.hw_pal != pal) gx_palbase(G.hw_pal = pal);
    return color;
}

/* ---------------------------------------------------------------- triangles */

static inline int alpha5(int a) {
    return (a * 31 + 127) / 255;
}

/* A row of 32 white texels, from clear to solid. The DS has one alpha per polygon; for polygons without a texture this
 * one stands in for the alpha of the corners. */
static TexEntry *alpha_ramp(void) {
    static uint8_t img[64] __attribute__((aligned(8)));
    static const TexDesc d = { .img = img, .stride = 64, .w = 31, .h = 0, .fmt = 3, .siz = 2, .cm_s = 2, .cm_t = 2 };
    for (int i = 0; i < 32 && !img[62]; i++) img[i * 2] = 255, img[i * 2 + 1] = i * 255 / 31;
    TexEntry *e = tex_get(&d, 0);
    if (!e || e->vram < 0) return NULL;
    if (G.hw_tex != e->teximage) gx_teximage(G.hw_tex = e->teximage);
    uint32_t pal = tex_ramp(0x7FFF, 0x7FFF, e->ramp);
    if (G.hw_pal != pal) gx_palbase(G.hw_pal = pal);
    return e;
}

static void begin(uint32_t attr, int prim) {
    if (attr != G.hw_attr) {
        gx_polyattr(attr);
        gx_begin(prim);
        G.hw_attr = attr;
        G.hw_prim = prim;
    } else if (prim != G.hw_prim) {
        gx_begin(prim);
        G.hw_prim = prim;
    }
}

static int next_poly_id(void) {
    if (++G.poly_id > 62) G.poly_id = 1;
    return G.poly_id;
}

static void capture_fog(void) {
    /* The DS has one fog setting per frame: that of the first polygons with fog counts. */
    int32_t mul = G.fog_mul, ofs = G.fog_ofs;
    if (frame.fog || mul <= 0) return;
    frame.fog = 1;
    frame.fog_color = (G.fog_color >> 27) | (G.fog_color >> 19 & 31) << 5 | (G.fog_color >> 11 & 31) << 10;
    static struct {
        int32_t mul, ofs;
        uint8_t fog, shift, table[32];
        uint16_t offset;
    } last; /* 34 divisions, and the fog seldom changes */
    if (mul == last.mul && ofs == last.ofs) {
        frame.fog = last.fog;
        frame.fog_shift = last.shift;
        frame.fog_offset = last.offset;
        memcpy(frame.fog_table, last.table, sizeof last.table);
        return;
    }
    last.mul = mul, last.ofs = ofs, last.fog = 0;
    /* depth where the fog starts and is full: z/w = -ofs/mul and (256 - ofs)/mul. In steps of the depth buffer, 8 more
     * fraction bits. */
    int64_t scale = (int64_t)Z_SCALE << 6;
    int32_t start = (int32_t)(-ofs * scale / mul) + (Z_OFFSET << 6), end = (int32_t)((256 - ofs) * scale / mul) + (Z_OFFSET << 6);
    start += 0x3FFF << 8;
    end += 0x3FFF << 8;
    int shift = 0;
    while (shift < 10 && (32 << 8) * (0x400 >> (shift + 1)) >= end - start) shift++;
    int32_t step = (0x400 >> shift) << 8, first = start - step;
    if (first < 0) first = 0;
    if (first > 0x7FFF << 8) {
        frame.fog = 0;
        return;
    }
    frame.fog_shift = shift;
    frame.fog_offset = first >> 8;
    for (int i = 0; i < 32; i++) {
        int64_t d = (int64_t)(frame.fog_offset << 8) + (int64_t)step * (i + 1) - start;
        frame.fog_table[i] = d <= 0 ? 0 : d >= end - start ? 127 : d * 127 / (end - start);
    }
    last.fog = 1;
    last.shift = frame.fog_shift;
    last.offset = frame.fog_offset;
    memcpy(last.table, frame.fog_table, sizeof last.table);
}

static inline int32_t dot(int v, const int32_t *r0, const int32_t *r1, const int32_t *r2, const int32_t *r3) {
    return (int32_t)(((int64_t)(int16_t)vtx[v].xy * *r0 + (int64_t)(int16_t)(vtx[v].xy >> 16) * *r1 +
                      (int64_t)(int16_t)vtx[v].z * *r2) >> 12) + *r3;
}

/* How many depth levels a batch must come forward to be in front of the surface it lies on. The plane through the eye
 * space corners gives 1/w as a linear function of the position on the screen, and z/w = constant - 20 / w. */
static __attribute__((noinline)) int ITCM_CODE decal_offset(const uint8_t *tri, int n) {
    int32_t clip[32][3]; /* each vertex is transformed once */
    uint32_t done = 0;
    int most = 0;
    for (; n > 0; n--, tri += 16) {
        int32_t p[3][3], all = 0;
        for (int k = 0; k < 3; k++) {
            int v = tri[1 + k] & 31;
            int32_t *c = clip[v];
            if (!(done >> v & 1)) {
                Inst *t = &inst[vtx[v].inst];
                done |= 1u << v;
                fit_view(t);
                c[0] = dot(v, &t->sx[0], &t->sx[1], &t->sx[2], &t->sx[3]);
                c[1] = dot(v, &t->sy[0], &t->sy[1], &t->sy[2], &t->sy[3]);
                c[2] = dot(v, &t->m[0][3], &t->m[1][3], &t->m[2][3], &t->m[3][3]);
            }
            for (int i = 0; i < 3; i++) p[k][i] = c[i], all |= c[i] ^ c[i] >> 31;
        }
        int shift = 0;
        while (all >> shift >= 0x4000) shift++;
        for (int k = 0; k < 3; k++)
            for (int i = 0; i < 3; i++) p[k][i] >>= shift;
        for (int i = 0; i < 3; i++) p[1][i] -= p[0][i], p[2][i] -= p[0][i];
        int32_t nx = p[1][1] * p[2][2] - p[1][2] * p[2][1], ny = p[1][2] * p[2][0] - p[1][0] * p[2][2],
                nw = p[1][0] * p[2][1] - p[1][1] * p[2][0];
        int64_t d = (int64_t)nx * p[0][0] + (int64_t)ny * p[0][1] + (int64_t)nw * p[0][2];
        if (nx < 0) nx = -nx;
        if (ny < 0) ny = -ny;
        if (d < 0) d = -d;
        int64_t num = nx * G.decal_x + ny * G.decal_y;
        d <<= shift;
        /* only a larger quotient than the largest so far matters, and few are possible */
        if (num < d * (most + 1)) continue;
        if (num >= d * LEVEL_DECAL_MAX) return LEVEL_DECAL_MAX;
        int offset = 0;
        for (int bit = 64; bit; bit >>= 1)
            if (num >= d * (offset + bit)) offset += bit;
        most = offset;
    }
    return most + LEVEL_DECAL;
}

/* The usual case, more than nine tenths of all triangles: one alpha, one matrix. */
static __attribute__((noinline)) void ITCM_CODE draw_plain(const uint8_t *tri, int n, uint32_t attr, uint32_t back, int textured,
                                                           int uofs, int vofs, int fixed) {
    const uint32_t *p = (const uint32_t *)tri, *end = p + 4 * n;
    int inst0 = vtx[tri[1] & 31].inst;
    if (inst0 != G.hw_inst) send_matrix(inst0);
    uint32_t color = G.hw_color, current = G.hw_attr;
    if (G.hw_prim != GX_TRIANGLES) current = ~attr & ~back; /* neither of the two */
    if (fixed >= 0) {
        gx_color(fixed);
        color = fixed;
    }
    while (p < end) {
        uint32_t v = *p++, a = v & 0x40 ? attr | back : attr;
        if (a != current) {
            gx_polyattr(a);
            gx_begin(GX_TRIANGLES);
            current = a;
        }
        for (int k = 0; k < 3; k++) {
            v >>= 8;
            const Vertex *t = &vtx[v & 31];
            uint32_t uv = *p++;
            if (textured)
                gx_texcoord((uint32_t)((uofs + ((int32_t)(uv << 16) >> 17)) & 0xFFFF) |
                            (uint32_t)(vofs + ((int32_t)uv >> 17)) << 16);
            if (fixed < 0 && t->color != color) gx_color(color = t->color);
            gx_vertex(t->xy, t->z);
        }
    }
    G.hw_color = color;
    G.hw_attr = current;
    G.hw_prim = GX_TRIANGLES;
}

/* One batch is `n` triangles of 16 bytes: flags, 3 vertex numbers, 3 pairs of 10.5 texture coordinates. */
static __attribute__((noinline)) void ITCM_CODE draw_triangles(const uint8_t *tri, int n, int textured) {
    if (G.mode_dirty) update_mode();
    if (G.view_dirty) update_view();
    if (G.sc_x1 <= G.sc_x0 || G.sc_y1 <= G.sc_y0) return;
    const Mode *m = G.mode;
    const Inst *first = &inst[vtx[tri[1]].inst];
    int layer = m->no_depth || first->flat;
    gfx_stats.batches++;
    if (!layer && gx_polygon_count() > G.polygon_limit) {
        gfx_stats.skipped_full++;
        if (G.scenery < 0) G.others_skipped += n;
        return;
    }
    gfx_stats.triangles += n;

    /* depth */
    int32_t zmul, zadd;
    if (layer) {
        G.flat += n;
        zmul = 0;
        zadd = next_level(3) << 6;
    } else {
        zmul = Z_SCALE << 4;
        zadd = (Z_OFFSET << 4) - (m->decal ? decal_offset(tri, n) << 6 : 0);
        add_region();
    }
    if (zmul != G.hw_zmul || zadd != G.hw_zadd) {
        G.hw_zmul = zmul;
        G.hw_zadd = zadd;
        G.hw_inst = -1;
    }
    if (G.viewport != G.hw_viewport) {
        gx_viewport(G.hw_viewport = G.viewport);
        G.hw_inst = -1;
    }

    /* texture */
    TexEntry *tex = NULL, *shaded = NULL;
    int fixed = -1, scaled = 0;
    if (textured && m->texture) {
        int variant = 0;
        if (first->flat && !m->blend_tiles) {
            /* pictures drawn with triangles at their size on the N64's screen: use the filtered version */
            const TexDesc *d = current_desc();
            int32_t unit = first->m[0][0] < 0 ? -first->m[0][0] : first->m[0][0], w = first->m[3][3] >> 8;
            if (d && !(d->mask_s && !(d->cm_s & 2)) && !(d->mask_t && !(d->cm_t & 2)) && w > 0) {
                /* N64 pixels per model unit, Q8: m * vscale / w */
                int px = (int)((int64_t)unit * (G.vscale[0] < 0 ? -G.vscale[0] : G.vscale[0]) >> 14) / w;
                if (px > 200 && px < 290) variant = TEXV_SCREEN;
            }
        }
        fixed = bind_texture(m, variant, &tex);
        scaled = tex && (tex->variant & TEXV_SCREEN);
    } else if (m->alpha0 != m->alpha1 && (shaded = alpha_ramp()) != NULL) {
        /* bound */
    } else if (G.hw_tex) {
        gx_teximage(G.hw_tex = 0);
    }
    if (G.colors_dirty) {
        update_colors(m, G.num_vtx);
        G.colors_dirty = 0;
    }

    uint32_t attr = m->attr;
    if (layer) attr &= ~GX_POLY_FOG;
    if (attr & GX_POLY_FOG) capture_fog();
    int xlu = !m->opaque || shaded || (tex && ((tex->teximage >> 26 & 7) == GX_FMT_A3I5 || (tex->teximage >> 26 & 7) == GX_FMT_A5I3));
    if (xlu) attr |= GX_POLY_ID(next_poly_id());
    int alpha = shaded ? 31 : alpha5(m->alpha1), vary = m->alpha0 != m->alpha1 && !shaded;
    if (!vary && alpha == 0) return;

    int uofs = 0, vofs = 0;
    if (tex) {
        int half = G.mode_h & MH_FILTER ? 16 : 0; /* filtered texels are centred on whole coordinates */
        uofs = half - tex->d.uls * 8;
        vofs = half - tex->d.ult * 8;
    }
    uint32_t back = GX_POLY_BACK, front = GX_POLY_FRONT;
    if (G.geometry & GM_CULL_FRONT) back = GX_POLY_FRONT, front = GX_POLY_BACK;
    G.drawn = 1;
    int pass = 0;
again:
    if (!vary && !shaded && !scaled && !G.mixed) {
        draw_plain(tri, n, attr | front | GX_POLY_ALPHA(alpha), back, tex != NULL, uofs >> 1, vofs >> 1, fixed);
        tri += 16 * n;
    } else
    for (int i = 0; i < n; i++, tri += 16) {
        uint32_t a = attr | front;
        if (tri[0] & 0x40) a |= back;
        if (vary) {
            int sa = ((vtx_rgba[tri[1] & 31] >> 24) + (vtx_rgba[tri[2] & 31] >> 24) + (vtx_rgba[tri[3] & 31] >> 24)) * 85 >> 8;
            alpha = alpha5(m->alpha0 + (m->alpha1 - m->alpha0) * sa / 255);
            if (alpha == 0) continue;
        }
        a |= GX_POLY_ALPHA(alpha);
        begin(a, GX_TRIANGLES);
        const int16_t *uv = (const int16_t *)(tri + 4);
        for (int k = 1; k <= 3; k++, uv += 2) {
            int v = tri[k] & 31;
            if ((int)vtx[v].inst != G.hw_inst) send_matrix(vtx[v].inst);
            if (tex) {
                int s = uv[0] + uofs, t = uv[1] + vofs;
                if (scaled) s = s * 4 / 5, t = t * 4 / 5;
                gx_texcoord((s >> 1 & 0xFFFF) | (uint32_t)t >> 1 << 16);
            }
            if (shaded) {
                int a = m->alpha0 + (m->alpha1 - m->alpha0) * (int)(vtx_rgba[v] >> 24) / 255;
                gx_texcoord(8 + (a * 31 * 16 + 127) / 255);
            }
            G.hw_color = 0xFFFFFFFF;
            gx_color(fixed < 0 ? vtx[v].color : (uint32_t)fixed);
            gx_vertex(vtx[v].xy, vtx[v].z);
        }
    }
    if (m->blend_tiles && tex && !pass++) {
        /* the second picture on top, with the primitive colour as its alpha */
        TexDesc d;
        alpha = alpha5(G.prim >> 24);
        if (!alpha || !resolve_tile(1, &d) || !(tex = tex_get(&d, TEXV_OPAQUE)) || tex->vram < 0) return;
        if (G.hw_tex != tex->teximage) gx_teximage(G.hw_tex = tex->teximage);
        if (G.hw_pal != tex->palbase) gx_palbase(G.hw_pal = tex->palbase);
        attr |= GX_POLY_ID(next_poly_id()) | GX_POLY_DEPTH_EQUAL;
        vary = 0;
        tri -= 16 * n;
        goto again;
    }
}

/* ---------------------------------------------------------------- vertices */

static __attribute__((noinline)) void ITCM_CODE load_vertices(const uint8_t *src, int n, int append) {
    int at = append ? G.num_base : 0, slot = G.slot[G.cur_slot];
    if (!append) {
        G.num_base = n;
        G.mixed = 0;
        G.bb_inst = -1;
    }
    if (G.billboard) {
        if (G.bb_inst < 0) G.bb_inst = billboard_inst();
        slot = G.bb_inst;
    }
    if (at + n > 32) n = 32 - at;
    if (at && slot != (int)vtx[0].inst) G.mixed = 1;
    G.num_vtx = at + n;
    for (; n > 0; n--, at++, src += 10) {
        const uint16_t *p = (const uint16_t *)src; /* always even */
        vtx[at].xy = p[0] | (uint32_t)p[1] << 16;
        vtx[at].z = p[2];
        vtx_rgba[at] = p[3] | (uint32_t)p[4] << 16;
        vtx[at].inst = slot;
    }
    G.colors_dirty = 1;
}

/* ---------------------------------------------------------------- rectangles */

/* Whole DS pixels are vertex units; z is two units per depth level. */
static void send_rect_matrix(void) {
    if (G.hw_viewport != 0xBFFF0000) gx_viewport(G.hw_viewport = 0xBFFF0000);
    static const int32_t m[16] = { 384 << 12, 0, 0, 0, 0, -512 << 12, 0, 0, 0, 0, 6144, 0, -49152, 49152, 0, 49152 };
    for (int i = 0; i < 16; i++) gx_mtx_word(m[i]);
    G.hw_inst = -2;
}

static void quad(int x0, int y0, int x1, int y1, uint32_t color, const TexEntry *tex, const int *st) {
    uint32_t z = (uint16_t)(next_level(1) * 2);
    if (G.hw_inst != -2 || G.hw_viewport != 0xBFFF0000) send_rect_matrix();
    gx_color(G.hw_color = color);
    if (tex) gx_texcoord((st[0] & 0xFFFF) | (uint32_t)st[1] << 16);
    gx_vertex(x0 | y0 << 16, z);
    if (tex) gx_texcoord((st[0] & 0xFFFF) | (uint32_t)st[3] << 16);
    gx_vertex(x0 | y1 << 16, z);
    if (tex) gx_texcoord((st[2] & 0xFFFF) | (uint32_t)st[3] << 16);
    gx_vertex(x1 | y1 << 16, z);
    if (tex) gx_texcoord((st[2] & 0xFFFF) | (uint32_t)st[1] << 16);
    gx_vertex(x1 | y0 << 16, z);
    G.drawn = 1;
    gfx_stats.rects++;
    G.flat++;
}

/* Clips to the scissor. Returns 0 if nothing is left. */
static int rect_pixels(uint32_t w0, uint32_t w1, int inclusive, int *r) {
    int x1 = (w0 >> 12 & 0xFFF) + inclusive, y1 = (w0 & 0xFFF) + inclusive;
    int x0 = w1 >> 12 & 0xFFF, y0 = w1 & 0xFFF;
    if (x1 <= x0 || y1 <= y0) return 0;
    if (x1 >= 319 * 4) x1 = 320 * 4 > x1 ? 320 * 4 : x1;
    if (y1 >= 239 * 4) y1 = 240 * 4 > y1 ? 240 * 4 : y1;
    r[0] = to_ds(x0), r[1] = to_ds(y0), r[2] = to_ds(x1), r[3] = to_ds(y1);
    if (r[2] == r[0]) r[2]++;
    if (r[3] == r[1]) r[3]++;
    if (r[0] < G.sc_x0) r[0] = G.sc_x0;
    if (r[1] < G.sc_y0) r[1] = G.sc_y0;
    if (r[2] > G.sc_x1) r[2] = G.sc_x1;
    if (r[3] > G.sc_y1) r[3] = G.sc_y1;
    return r[0] < r[2] && r[1] < r[3];
}

static void fill_rectangle(uint32_t w0, uint32_t w1) {
    int r[4], cycle = G.mode_h & MH_CYCLE;
    if (G.color_is_depth || !rect_pixels(w0, w1, cycle == MH_FILL ? 4 : 0, r)) return;
    uint32_t color;
    int alpha = 31;
    if (cycle == MH_FILL) {
        uint32_t c = G.fill >> 16;
        color = c >> 11 | (c >> 6 & 31) << 5 | (c >> 1 & 31) << 10;
    } else {
        if (G.mode_dirty) update_mode();
        color = constant_color(G.mode);
        alpha = alpha5(G.mode->alpha1);
        if (alpha == 0) return;
    }
    if (alpha == 31 && !G.drawn && r[0] == 0 && r[1] == 0 && r[2] == 256 && r[3] == 192) {
        frame.clear_color = color;
        return;
    }
    if (G.hw_tex) gx_teximage(G.hw_tex = 0);
    begin(GX_POLY_FRONT | GX_POLY_BACK | GX_POLY_1DOT | GX_POLY_FAR_CLIP | GX_POLY_ALPHA(alpha) |
              (alpha < 31 ? GX_POLY_ID(next_poly_id()) : 0),
          GX_QUADS);
    quad(r[0], r[1], r[2], r[3], color, NULL, NULL);
}

static void texture_rectangle(uint32_t w0, uint32_t w1, uint32_t start, uint32_t delta) {
    int r[4], cycle = G.mode_h & MH_CYCLE, copy = cycle == MH_COPY;
    if (!rect_pixels(w0, w1, copy ? 4 : 0, r)) return;
    if (G.mode_dirty) update_mode();
    const Mode *m = G.mode;
    int alpha = alpha5(m->alpha1);
    if (alpha == 0) return;
    int dsdx = (int16_t)(delta >> 16), dtdy = (int16_t)delta;
    if (copy) dsdx >>= 2; /* four pixels at a time */
    int s = (int16_t)(start >> 16), t = (int16_t)start, x = w1 >> 12 & 0xFFF, y = w1 & 0xFFF;
    /* Texture coordinates (10.5, 5 more bits) at the DS pixels' centres. An N64 pixel at x shows the texel of x itself, so
     * half a pixel is taken off: DS pixel p shows x = (p + 0.5) * 1.25 - 0.5. In quarter pixels: 5p + 0.5. */
    int st[4] = { (s << 5) + ((10 * r[0] + 1 - 2 * x) * dsdx >> 3), (t << 5) + ((10 * r[1] + 1 - 2 * y) * dtdy >> 3),
                  (s << 5) + ((10 * r[2] + 1 - 2 * x) * dsdx >> 3), (t << 5) + ((10 * r[3] + 1 - 2 * y) * dtdy >> 3) };
    int variant = 0;
    if ((dsdx >= 900 || dsdx <= -900) && (dtdy >= 900 || dtdy <= -900)) {
        const TexDesc *d = current_desc();
        /* not if the rectangle repeats the texture */
        int w = d ? (d->w + 1) << 10 : 0, h = d ? (d->h + 1) << 10 : 0;
        if (d && st[0] > -1024 && st[2] > -1024 && st[1] > -1024 && st[3] > -1024 && st[0] <= w + 1024 &&
            st[2] <= w + 1024 && st[1] <= h + 1024 && st[3] <= h + 1024)
            variant = TEXV_SCREEN;
    }
    TexEntry *tex = NULL;
    int color = m->texture ? bind_texture(m, variant, &tex) : -1;
    if (!m->texture && G.hw_tex) gx_teximage(G.hw_tex = 0);
    if (tex)
        for (int i = 0; i < 4; i++) {
            st[i] -= (i & 1 ? tex->d.ult : tex->d.uls) << 8;
            /* the middle of the area that became one pixel of the smaller picture */
            if (tex->variant & TEXV_SCREEN) st[i] = (st[i] + 384) * 4 / 5;
            st[i] >>= 6;
        }
    if (color < 0) color = constant_color(m);
    begin(GX_POLY_FRONT | GX_POLY_BACK | GX_POLY_1DOT | GX_POLY_FAR_CLIP | GX_POLY_XLU_DEPTH | GX_POLY_ALPHA(alpha) |
              GX_POLY_ID(next_poly_id()),
          GX_QUADS);
    quad(r[0], r[1], r[2], r[3], color, tex, st);
}

/* A letter or a part of the HUD, at its own size instead of 4/5. */
static void text_rectangle(uint32_t w0, uint32_t w1, uint32_t start, uint32_t delta) {
    int x = (int)(w1 >> 14 & 0x3FF), y = (int)(w1 >> 2 & 0x3FF), w = (int)(w0 >> 14 & 0x3FF) - x, h = (int)(w0 >> 2 & 0x3FF) - y;
    if ((G.mode_h & MH_CYCLE) == MH_COPY) w++, h++; /* the last pixel is part of the rectangle */
    int x0 = G.text_to + (((x - G.text_from) * G.text_scale + 128) >> 8);
    int y0 = (G.text_yc * 4 + 2) / 5 + y - G.text_yc;
    int r[4] = { x0, y0, x0 + w, y0 + h };
    if (r[0] < G.sc_x0) r[0] = G.sc_x0;
    if (r[1] < G.sc_y0) r[1] = G.sc_y0;
    if (r[2] > G.sc_x1) r[2] = G.sc_x1;
    if (r[3] > G.sc_y1) r[3] = G.sc_y1;
    if (r[0] >= r[2] || r[1] >= r[3]) return;
    if (G.mode_dirty) update_mode();
    const Mode *m = G.mode;
    int alpha = alpha5(m->alpha1);
    if (alpha == 0 || !m->texture) return;
    TexEntry *tex = NULL;
    int color = bind_texture(m, 0, &tex);
    if (!tex) return;
    int s = ((int16_t)(start >> 16) >> 1) - (tex->d.uls << 2), t = ((int16_t)start >> 1) - (tex->d.ult << 2);
    /* 12.4, a quarter texel in so that rounding cannot reach the neighbour */
    int dsdx = (int16_t)(delta >> 16), dtdy = (int16_t)delta; /* 1024 = a texel per pixel */
    if ((G.mode_h & MH_CYCLE) == MH_COPY) dsdx >>= 2;
    int st[4] = { s + ((r[0] - x0) * dsdx >> 6) + 4, t + ((r[1] - y0) * dtdy >> 6) + 4,
                  s + ((r[2] - x0) * dsdx >> 6) + 4, t + ((r[3] - y0) * dtdy >> 6) + 4 };
    if (color < 0) color = constant_color(m);
    begin(GX_POLY_FRONT | GX_POLY_BACK | GX_POLY_1DOT | GX_POLY_FAR_CLIP | GX_POLY_XLU_DEPTH | GX_POLY_ALPHA(alpha) |
              GX_POLY_ID(next_poly_id()),
          GX_QUADS);
    quad(r[0], r[1], r[2], r[3], color, tex, st);
}

/* ---------------------------------------------------------------- display lists */

static void rdp_command(uint32_t w0, uint32_t w1) {
    switch (w0 >> 24) {
        case 0xEF:
            G.mode_h = w0 & 0xFFFFFF;
            G.mode_l = w1;
            G.mode_dirty = 1;
            break;
        case 0xFC:
            G.cc0 = w0 & 0xFFFFFF;
            G.cc1 = w1;
            G.mode_dirty = 1;
            break;
        case 0xFA:
            G.prim = w1;
            G.mode_dirty = 1;
            break;
        case 0xFB:
            G.env = w1;
            G.mode_dirty = 1;
            break;
        case 0xF8:
            G.fog_color = w1;
            break;
        case 0xF7:
            G.fill = w1;
            break;
        case 0xED:
            set_scissor(w0, w1);
            break;
        case 0xF6:
            fill_rectangle(w0, w1);
            break;
        case 0xFF:
            G.color_is_depth = w1 == 2u << 24;
            break;
        case 0xFD:
        case 0xF5:
        case 0xF2:
        case 0xF3:
        case 0xF4:
            texture_command(w0, w1);
            G.list = NULL;
            G.desc_dirty = 1;
            break;
    }
}

/* A list of RDP commands (07). The ones that load a texture are recognised by their address. */
static void ITCM_CODE rdp_list(const Cmd *c, int n) {
    uint32_t op = c->w0 >> 24, ptr = (uint32_t)(uintptr_t)c;
    if (op == 0xFD) {
        TexList *l = list_slot(ptr);
        if (l->ptr != ptr || l->n != (uint32_t)n) {
            int i = 0;
            memset(loads, 0, sizeof loads);
            while (i < n && texture_command(c[i].w0, c[i].w1)) i++;
            G.list = NULL;
            G.desc_dirty = 1;
            if (i < n || !resolve_tile(0, &l->desc)) {
                l->ptr = 0;
                for (; i < n; i++) rdp_command(c[i].w0, c[i].w1);
                return;
            }
            l->ptr = ptr;
            l->n = n;
            memset(l->serial, 0, sizeof l->serial);
        }
        G.list = l;
        return;
    }
    for (int i = 0; i < n; i++) rdp_command(c[i].w0, c[i].w1);
}

static void other_mode(uint32_t *rsp, uint32_t w0, uint32_t w1) {
    int shift = w0 >> 8 & 0xFF;
    uint32_t len = w0 & 0xFF, mask = (len >= 32 ? 0xFFFFFFFF : (1u << len) - 1) << shift;
    *rsp = (*rsp & ~mask) | w1;
    G.mode_h = G.rsp_h & 0xFFFFFF; /* the RSP sends both words */
    G.mode_l = G.rsp_l;
    G.mode_dirty = 1;
}

static __attribute__((noinline)) void ITCM_CODE run_list(const Cmd *c) {
    const Cmd *stack[10];
    int depth = 0;
    for (;; c++) {
        uint32_t w0 = c->w0, w1 = c->w1;
        const void *ptr = (const void *)(uintptr_t)w1;
        switch (w0 >> 24) {
            case 0x05:
                draw_triangles(ptr, (w0 >> 20 & 15) + 1, w0 >> 16 & 1);
                break;
            case 0x04:
                load_vertices(ptr, (w0 >> 19 & 31) + 1, w0 >> 16 & 1);
                break;
            case 0x07:
                rdp_list(ptr, w0 >> 16 & 255);
                break;
            case 0x01: {
                int slot = w0 >> 22 & 3;
                if (slot < 3) load_matrix(ptr, slot);
                break;
            }
            case 0x03: {
                const int16_t *vp = ptr;
                if ((w0 >> 16 & 255) != 0x80) break;
                G.vscale[0] = vp[0], G.vscale[1] = vp[1];
                G.vtrans[0] = vp[4], G.vtrans[1] = vp[5];
                G.view_dirty = 1;
                break;
            }
            case 0x06:
                if (w0 >> 16 & 1) {
                    c = (const Cmd *)ptr - 1;
                } else if (depth < 10) {
                    stack[depth++] = c;
                    c = (const Cmd *)ptr - 1;
                }
                break;
            case 0xB8:
                if (depth == 0) return;
                c = stack[--depth];
                break;
            case 0xB6:
                G.geometry &= ~w1;
                G.mode_dirty = 1;
                break;
            case 0xB7:
                G.geometry |= w1;
                G.mode_dirty = 1;
                break;
            case 0xB9:
                other_mode(&G.rsp_l, w0, w1);
                break;
            case 0xBA:
                other_mode(&G.rsp_h, w0, w1);
                break;
            case 0xBC:
                switch (w0 & 0xFF) {
                    case 0x02:
                        G.billboard = w1 & 1;
                        G.bb_inst = -1;
                        break;
                    case 0x08:
                        G.fog_mul = w1 >> 16;
                        G.fog_ofs = w1;
                        break;
                    case 0x0A:
                        if (w1 >> 6 < 3) G.cur_slot = w1 >> 6;
                        G.bb_inst = -1;
                        break;
                }
                break;
            case 0xE1: /* G_DKR_PORT_TEXT */
                G.text_scale = w0 >> 12 & 0xFFF;
                G.text_yc = (int16_t)(w0 << 4) >> 4;
                G.text_from = w1 >> 16;
                G.text_to = w1;
                break;
            case 0xE0: { /* G_DKR_PORT_SCENERY */
                int count = gx_polygon_count();
                G.polygon_limit = MAX_POLYGONS - G.reserved;
                if (G.scenery >= 0) {
                    G.scenery_total += count - G.scenery;
                    G.scenery = -1;
                }
                if (w0 & 1) {
                    int left = G.others - (count - G.scenery_total); /* what is still to come */
                    if (left > OTHERS_POLYGONS) left = OTHERS_POLYGONS;
                    if (left + SPARE_POLYGONS > G.reserved) G.polygon_limit = MAX_POLYGONS - SPARE_POLYGONS - left;
                    G.scenery = count;
                }
                break;
            }
            case 0xE4:
            case 0xE5: /* flipped rectangles do not occur */
                G.rect_w0 = w0;
                G.rect_w1 = w1;
                break;
            case 0xB3:
                G.half1 = w1;
                break;
            case 0xB1:
            case 0xB2:
                if (G.text_scale) text_rectangle(G.rect_w0, G.rect_w1, G.half1, w1);
                else texture_rectangle(G.rect_w0, G.rect_w1, G.half1, w1);
                break;
            default:
                if (w0 >> 24 >= 0xC0) rdp_command(w0, w1);
                break;
        }
    }
}

/* ---------------------------------------------------------------- entry points */

void gfx_init(void) {
    gx_init();
    tex_init();
    memset(&G, 0, sizeof G);
    memset(lists, 0, sizeof lists);
    memset(modes, 0, sizeof modes);
    for (int i = 0; i < NUM_MODE; i++) modes[i].key[5] = 0xFFFFFFFF; /* no render mode looks like this */
    G.prim = 0xFFFFFFFF;
    G.env = 0xFFFFFF00;
    G.reserved = RESERVED_POLYGONS;
    G.vscale[0] = 640, G.vscale[1] = 480, G.vtrans[0] = 640, G.vtrans[1] = 480;
}

int gfx_crowded(void) {
    return G.crowded != 0;
}

void gfx_run(void *dl) {
    gx_frame_begin();
    tex_frame_begin();
    memset(&gfx_stats, 0, sizeof gfx_stats);
    frame.clear_color = 0;
    frame.fog = 0;
    G.back = LEVEL_BACK;
    G.front = LEVEL_WORLD_NEAR;
    G.num_regions = 0;
    G.overlay = 0;
    G.drawn = 0;
    G.poly_id = 0;
    G.billboard = 0;
    G.color_is_depth = 0;
    G.text_scale = 0;
    G.scenery = -1;
    G.scenery_total = 0;
    G.others_skipped = 0;
    G.flat = 0;
    G.polygon_limit = MAX_POLYGONS - G.reserved;
    G.cur_slot = 0;
    G.bb_inst = -1;
    G.view_serial++;
    G.mode_dirty = G.view_dirty = 1;
    G.list = NULL;
    G.desc_dirty = 1;
    G.hw_inst = -1;
    G.hw_viewport = 0;
    G.hw_attr = G.hw_tex = G.hw_pal = 0xFFFFFFFF;
    G.hw_prim = -1;
    G.hw_color = 0xFFFFFFFF;
    set_scissor(0, 1280 << 12 | 960);
    run_list(dl);
    G.reserved = G.flat + SPARE_POLYGONS / 2 < RESERVED_POLYGONS * 2 ? G.flat + SPARE_POLYGONS / 2 : RESERVED_POLYGONS * 2;
    G.others = gx_polygon_count() - G.scenery_total + G.others_skipped;
    /* Some more frames after the last one that was too full, so that what is drawn does not change back and forth */
    G.crowded = gfx_stats.skipped_full ? 30 : G.crowded - (G.crowded != 0);
    gx_frame_end(&frame);
}
