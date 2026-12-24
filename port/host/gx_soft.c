/* Software model of the DS geometry and rendering engines for the host build. It keeps the limits of the hardware that
 * matter for the port: 20.12 matrices, 4.12 vertices, 12.4 texture coordinates, 24-bit w, 15-bit z/w depth steps, screen
 * positions in whole pixels, 2048 polygons and 6144 vertices, one alpha per polygon, opaque polygons sorted by y and drawn
 * before translucent ones, polygon ids, the texture formats read from modelled VRAM, and the fog table. Written from the
 * description in GBATEK. Not modelled: anti-aliasing, edge marking, toon shading, shadow polygons, wire frames, the exact
 * edge rules, cycle counts. */
#include "gx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 256
#define H 192
#define MAX_POLY 2048
#define MAX_VERT 6144

typedef struct {
    int32_t p[4]; /* clip x, y, z, w */
    int32_t col[3]; /* 0..63, 12 fraction bits */
    int32_t st[2];
} Vtx;

typedef struct {
    int x, y;
    int32_t z, w; /* 24-bit depth, normalised w */
    int32_t col[3], st[2];
} SVtx;

typedef struct {
    SVtx v[10];
    int n, ymin, ymax, order;
    uint32_t attr, tex, pal;
} Poly;

static uint8_t tex_mem[GX_TEX_SIZE], pal_mem[GX_PAL_SIZE];
static Poly polys[MAX_POLY];
static int num_poly, num_vert;
static GxStats stats, last_stats;
static uint8_t frame_rgb[W * H * 3];

static int32_t mtx[16];
static int mtx_pos;
static uint32_t attr_next, attr, teximage, palbase, viewport;
static int prim, prim_n;
static Vtx prim_v[4], cur;

typedef struct {
    uint8_t *dst;
    const void *src;
    uint32_t size;
} Upload;
static Upload uploads[4096];
static int num_uploads;

void gx_init(void) {
    viewport = 0xBFFF0000;
}
int gx_ready(void) {
    return 1;
}
int gx_uploads_pending(void) {
    return num_uploads;
}
void gx_frame_begin(void) {
    num_poly = num_vert = 0;
    memset(&stats, 0, sizeof stats);
}

static void upload(uint8_t *dst, const void *src, uint32_t size) {
    if (num_uploads == 4096 || (size & 3)) {
        fprintf(stderr, "gx_soft: bad upload\n");
        abort();
    }
    uploads[num_uploads++] = (Upload){ dst, src, size };
    stats.uploads++;
    stats.upload_bytes += size;
}
void gx_upload_tex(uint32_t offset, const void *src, uint32_t size) {
    if (offset + size > GX_TEX_SIZE) abort();
    upload(tex_mem + offset, src, size);
}
void gx_upload_pal(uint32_t offset, const void *src, uint32_t size) {
    if (offset + size > GX_PAL_SIZE) abort();
    upload(pal_mem + offset, src, size);
}

/* ---------------------------------------------------------------- geometry engine */

void gx_mtx_word(int32_t v) {
    mtx[mtx_pos++ & 15] = v;
}
void gx_polyattr(uint32_t v) {
    attr_next = v;
}
void gx_teximage(uint32_t v) {
    teximage = v;
}
void gx_palbase(uint32_t v) {
    palbase = v & 0x1FFF; /* the register has 13 bits */
}
void gx_viewport(uint32_t v) {
    viewport = v;
}
int gx_polygon_count(void) {
    return num_poly;
}
void gx_begin(int type) {
    if (prim_n) {
        fprintf(stderr, "gx_soft: incomplete polygon, this would hang the hardware\n");
        abort();
    }
    if (mtx_pos & 15) {
        fprintf(stderr, "gx_soft: incomplete matrix\n");
        abort();
    }
    prim = type;
    attr = attr_next;
}
static int expand6(int c) {
    return c ? c * 2 + 1 : 0;
}
void gx_color(uint32_t c) {
    cur.col[0] = expand6(c & 31) << 12;
    cur.col[1] = expand6(c >> 5 & 31) << 12;
    cur.col[2] = expand6(c >> 10 & 31) << 12;
}
void gx_texcoord(uint32_t st) {
    cur.st[0] = (int16_t)st;
    cur.st[1] = (int16_t)(st >> 16);
}

static int32_t mix(int32_t a, int32_t b, int64_t num, int64_t den) {
    return a + (int32_t)((b - a) * num / den);
}

/* Cut the polygon at sign * p[axis] <= w. */
static int clip_plane(Vtx *v, int n, int axis, int sign) {
    Vtx out[12];
    int m = 0;
    for (int i = 0; i < n; i++) {
        const Vtx *a = &v[i], *b = &v[(i + 1) % n];
        int64_t da = (int64_t)a->p[3] - (int64_t)sign * a->p[axis], db = (int64_t)b->p[3] - (int64_t)sign * b->p[axis];
        if (da >= 0) out[m++] = *a;
        if ((da >= 0) != (db >= 0)) {
            /* always from the inner to the outer point, so that shared edges get the same new vertex */
            const Vtx *in = da >= 0 ? a : b, *ex = da >= 0 ? b : a;
            int64_t di = da >= 0 ? da : db, den = di - (da >= 0 ? db : da);
            while (den > 0xFFFFFFF) den >>= 1, di >>= 1;
            if (den == 0) den = 1;
            Vtx *o = &out[m++];
            for (int k = 0; k < 4; k++) o->p[k] = in->p[k] + (int32_t)(((int64_t)ex->p[k] - in->p[k]) * di / den);
            o->p[axis] = sign * o->p[3];
            for (int k = 0; k < 3; k++) o->col[k] = mix(in->col[k], ex->col[k], di, den);
            for (int k = 0; k < 2; k++) o->st[k] = mix(in->st[k], ex->st[k], di, den);
        }
    }
    memcpy(v, out, m * sizeof *v);
    return m;
}

static void submit(int n) {
    Vtx v[12];
    memcpy(v, prim_v, n * sizeof *v);
    stats.submitted++;

    /* The sign of the determinant of x, y, w tells which side is visible, also with vertices behind the camera. */
    __float128 det = 0;
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3, k = (i + 2) % 3;
        det += (__float128)v[i].p[0] * ((__float128)v[j].p[1] * v[k].p[3] - (__float128)v[k].p[1] * v[j].p[3]);
    }
    if (det > 0 && !(attr & GX_POLY_FRONT)) return;
    if (det < 0 && !(attr & GX_POLY_BACK)) return;

    if (!(attr & GX_POLY_FAR_CLIP))
        for (int i = 0; i < n; i++)
            if (v[i].p[2] > v[i].p[3]) return;
    static const int8_t planes[6][2] = { { 2, 1 }, { 2, -1 }, { 1, 1 }, { 1, -1 }, { 0, 1 }, { 0, -1 } };
    for (int i = 0; i < 6; i++) {
        n = clip_plane(v, n, planes[i][0], planes[i][1]);
        if (n == 0) return;
    }
    if (n > 10) n = 10;
    if (num_poly >= MAX_POLY || num_vert + n > MAX_VERT) {
        stats.dropped++;
        return;
    }
    Poly *p = &polys[num_poly];
    p->order = num_poly++;
    num_vert += n;
    p->n = n;
    p->attr = attr;
    p->tex = teximage;
    p->pal = palbase;
    p->ymin = 999;
    p->ymax = -1;
    int vx = viewport & 255, vy = 191 - (viewport >> 24), vw = (viewport >> 16 & 255) - vx + 1,
        vh = (viewport >> 24) - (viewport >> 8 & 255) + 1;
    int shift = 0;
    for (int i = 0; i < n; i++)
        while ((uint32_t)(v[i].p[3] & 0xFFFFFF) >> shift) shift += 4;
    for (int i = 0; i < n; i++) {
        SVtx *s = &p->v[i];
        uint32_t w = v[i].p[3] & 0xFFFFFF; /* w is a 24-bit number from here on */
        if (w == 0) {
            s->x = s->y = 0;
            s->z = 0x7FFE00;
        } else {
            uint32_t x = v[i].p[0] + w, y = w - v[i].p[1], den = w;
            if (w > 0xFFFF) x >>= 1, y >>= 1, den >>= 1; /* the divider has 32 bits */
            s->x = (int)(x * vw / (den * 2)) + vx;
            s->y = (int)(y * vh / (den * 2)) + vy;
            int64_t z = ((int64_t)v[i].p[2] * 0x4000 / (int32_t)w + 0x3FFF) * 0x200;
            s->z = z < 0 ? 0 : z > 0xFFFFFF ? 0xFFFFFF : (int32_t)z;
        }
        s->w = shift < 16 ? w << (16 - shift) : w >> (shift - 16);
        memcpy(s->col, v[i].col, sizeof s->col);
        memcpy(s->st, v[i].st, sizeof s->st);
        if (s->y < p->ymin) p->ymin = s->y;
        if (s->y > p->ymax) p->ymax = s->y;
    }
}

void gx_vertex(uint32_t xy, uint32_t z) {
    int64_t in[4] = { (int16_t)xy, (int16_t)(xy >> 16), (int16_t)z, 0x1000 };
    for (int c = 0; c < 4; c++) {
        int64_t sum = 0;
        for (int r = 0; r < 4; r++) sum += in[r] * mtx[r * 4 + c];
        cur.p[c] = (int32_t)(sum >> 12);
    }
    prim_v[prim_n++] = cur;
    int n = prim == GX_QUADS ? 4 : 3;
    if (prim_n == n) {
        prim_n = 0;
        submit(n);
    }
}

/* ---------------------------------------------------------------- rendering engine */

static uint8_t buf_col[H][W][3], buf_alpha[H][W], buf_id[H][W], buf_fog[H][W];
static int32_t buf_z[H][W];
static int line_pixels[H];

static int pal16(uint32_t off) {
    off %= GX_PAL_SIZE;
    return pal_mem[off] | pal_mem[off + 1] << 8;
}

/* Returns BGR555 and sets the 5-bit alpha. */
static int texel(uint32_t tex, uint32_t pal, int s, int t, int *alpha) {
    int sw = 8 << (tex >> 20 & 7), th = 8 << (tex >> 23 & 7), x = s >> 4, y = t >> 4;
    if (tex & GX_TEX_REPEAT_S) {
        if ((tex & GX_TEX_FLIP_S) && (x & sw)) x = ~x;
        x &= sw - 1;
    } else {
        x = x < 0 ? 0 : x >= sw ? sw - 1 : x;
    }
    if (tex & GX_TEX_REPEAT_T) {
        if ((tex & GX_TEX_FLIP_T) && (y & th)) y = ~y;
        y &= th - 1;
    } else {
        y = y < 0 ? 0 : y >= th ? th - 1 : y;
    }
    uint32_t base = (tex & 0xFFFF) << 3, i = y * sw + x, mask = GX_TEX_SIZE - 1;
    int v, clear0 = tex >> 29 & 1;
    *alpha = 31;
    switch (tex >> 26 & 7) {
        case GX_FMT_A3I5:
            v = tex_mem[(base + i) & mask];
            *alpha = (v >> 5) * 4 + (v >> 5) / 2;
            return pal16(pal * 16 + (v & 31) * 2);
        case GX_FMT_A5I3:
            v = tex_mem[(base + i) & mask];
            *alpha = v >> 3;
            return pal16(pal * 16 + (v & 7) * 2);
        case GX_FMT_PAL4:
            v = tex_mem[(base + i / 4) & mask] >> (i % 4 * 2) & 3;
            if (!v && clear0) *alpha = 0;
            return pal16(pal * 8 + v * 2);
        case GX_FMT_PAL16:
            v = tex_mem[(base + i / 2) & mask] >> (i % 2 * 4) & 15;
            if (!v && clear0) *alpha = 0;
            return pal16(pal * 16 + v * 2);
        case GX_FMT_PAL256:
            v = tex_mem[(base + i) & mask];
            if (!v && clear0) *alpha = 0;
            return pal16(pal * 16 + v * 2);
        case GX_FMT_DIRECT:
            v = tex_mem[(base + i * 2) & mask] | tex_mem[(base + i * 2 + 1) & mask] << 8;
            if (!(v & 0x8000)) *alpha = 0;
            return v;
        default:
            fprintf(stderr, "gx_soft: texture format %u is not modelled\n", tex >> 26 & 7);
            abort();
    }
}

typedef struct {
    int x;
    int32_t z, w, col[3], st[2];
} Edge;

/* Interpolates at i of n steps: depth linearly, the rest corrected for perspective with a factor of `bits` bits. */
static void lerp_edge(Edge *o, const Edge *a, const Edge *b, int i, int n, int bits) {
    if (n <= 0) {
        *o = *a;
        return;
    }
    int64_t num = (int64_t)i * a->w, den = num + (int64_t)(n - i) * b->w;
    int f = den ? (int)((num << bits) / den) : 0;
    if (a->w == b->w) f = (i << bits) / n;
    o->z = a->z + (int32_t)((int64_t)(b->z - a->z) * i / n);
    o->w = a->w + (int32_t)((int64_t)(b->w - a->w) * f >> bits);
    for (int k = 0; k < 3; k++) o->col[k] = a->col[k] + (int32_t)((int64_t)(b->col[k] - a->col[k]) * f >> bits);
    for (int k = 0; k < 2; k++) o->st[k] = a->st[k] + (int32_t)((int64_t)(b->st[k] - a->st[k]) * f >> bits);
}

static void draw_poly(const Poly *p) {
    int alpha = p->attr >> 16 & 31, fmt = p->tex >> 26 & 7, id = p->attr >> 24 & 63, fog = p->attr >> 15 & 1;
    int xlu = alpha < 31; /* these polygons include their right edge */
    int ymax = p->ymax == p->ymin ? p->ymin + 1 : p->ymax;
    for (int y = p->ymin; y < ymax && y < H; y++) {
        Edge l = { 9999 }, r = { -9999 };
        int upright = 0; /* the right edge is vertical */
        for (int i = 0; i < p->n; i++) {
            const SVtx *a = &p->v[i], *b = &p->v[(i + 1) % p->n];
            if (a->y > b->y) {
                const SVtx *t = a;
                a = b, b = t;
            }
            if (p->ymax != p->ymin && (y < a->y || y >= b->y)) continue;
            Edge ea = { a->x, a->z, a->w, { a->col[0], a->col[1], a->col[2] }, { a->st[0], a->st[1] } };
            Edge eb = { b->x, b->z, b->w, { b->col[0], b->col[1], b->col[2] }, { b->st[0], b->st[1] } }, e;
            lerp_edge(&e, &ea, &eb, y - a->y, b->y - a->y, 9);
            e.x = a->y == b->y ? a->x : a->x + (int)((int64_t)(b->x - a->x) * (y - a->y) / (b->y - a->y));
            if (e.x < l.x) l = e;
            if (e.x > r.x) r = e, upright = a->x == b->x;
            else if (e.x == r.x) upright |= a->x == b->x;
            if (a->y == b->y) {
                if (eb.x < l.x) l = eb;
                if (eb.x > r.x) r = eb;
            }
        }
        if (l.x > r.x) continue;
        /* A vertical right edge is never part of the polygon, another one only if it is translucent; but at least one
         * pixel is drawn. */
        int xend = r.x + (xlu && !upright), xstart = l.x;
        if (xend <= xstart) {
            if (upright && xend > 0) xstart = xend - 1;
            else xend = xstart + 1;
        }
        for (int x = xstart < 0 ? 0 : xstart; x < xend && x < W; x++) {
            Edge e;
            line_pixels[y]++;
            lerp_edge(&e, &l, &r, x - l.x, r.x - l.x, 8);
            int32_t old = buf_z[y][x];
            if (p->attr & GX_POLY_DEPTH_EQUAL ? abs(old - e.z) > 0x200 : e.z >= old) continue;
            int c[3] = { e.col[0] >> 12, e.col[1] >> 12, e.col[2] >> 12 }, a = alpha;
            if (fmt) {
                int ta, tc = texel(p->tex, p->pal, e.st[0], e.st[1], &ta);
                for (int k = 0; k < 3; k++) c[k] = ((expand6(tc >> (5 * k) & 31) + 1) * (c[k] + 1) - 1) >> 6;
                a = ((ta + 1) * (alpha + 1) - 1) >> 5;
            }
            if (a == 0) continue;
            if (a == 31) {
                for (int k = 0; k < 3; k++) buf_col[y][x][k] = c[k];
                buf_alpha[y][x] = 31;
                buf_z[y][x] = e.z;
                buf_fog[y][x] = fog;
                buf_id[y][x] = 255; /* only translucent pixels count for the comparison below */
            } else {
                if (buf_id[y][x] == id) continue;
                for (int k = 0; k < 3; k++)
                    buf_col[y][x][k] = buf_alpha[y][x] ? (c[k] * (a + 1) + buf_col[y][x][k] * (31 - a)) >> 5 : c[k];
                if (a > buf_alpha[y][x]) buf_alpha[y][x] = a;
                buf_fog[y][x] &= fog;
                buf_id[y][x] = id;
                if (p->attr & GX_POLY_XLU_DEPTH) buf_z[y][x] = e.z;
            }
        }
    }
}

static int is_xlu(const Poly *p) {
    int a = p->attr >> 16 & 31, f = p->tex >> 26 & 7;
    return a < 31 || f == GX_FMT_A3I5 || f == GX_FMT_A5I3;
}

static int by_y(const void *pa, const void *pb) {
    const Poly *a = pa, *b = pb;
    int xa = is_xlu(a), xb = is_xlu(b);
    if (xa != xb) return xa - xb;
    if (!xa) { /* opaque polygons are always sorted; translucent ones keep their order in manual mode */
        if (a->ymax != b->ymax) return a->ymax - b->ymax;
        if (a->ymin != b->ymin) return a->ymin - b->ymin;
    }
    return a->order - b->order;
}

static int fog_density(const GxFrame *f, int32_t z) {
    int step = 0x400 >> f->fog_shift, d = (z >> 9) - f->fog_offset - step, density;
    if (d <= 0) {
        density = f->fog_table[0];
    } else if (step == 0 || d >= step * 31) {
        density = f->fog_table[31];
    } else {
        int i = d / step, r = d % step;
        density = (f->fog_table[i] * (step - r) + f->fog_table[i + 1] * r) / step;
    }
    return density >= 127 ? 128 : density;
}

void gx_frame_end(const GxFrame *f) {
    if (prim_n) {
        fprintf(stderr, "gx_soft: frame ends inside a polygon, this would hang the hardware\n");
        abort();
    }
    for (int i = 0; i < num_uploads; i++) memcpy(uploads[i].dst, uploads[i].src, uploads[i].size);
    num_uploads = 0;
    memset(line_pixels, 0, sizeof line_pixels);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            for (int k = 0; k < 3; k++) buf_col[y][x][k] = expand6(f->clear_color >> (5 * k) & 31);
            buf_alpha[y][x] = 31;
            buf_id[y][x] = 255;
            buf_fog[y][x] = 0;
            buf_z[y][x] = 0xFFFFFF;
        }
    qsort(polys, num_poly, sizeof *polys, by_y);
    for (int i = 0; i < num_poly; i++) draw_poly(&polys[i]);
    for (int y = 0; y < H; y++) {
        if (line_pixels[y] > stats.max_line_pixels) stats.max_line_pixels = line_pixels[y];
        for (int x = 0; x < W; x++) {
            int d = f->fog && buf_fog[y][x] ? fog_density(f, buf_z[y][x]) : 0;
            for (int k = 0; k < 3; k++) {
                int c = (expand6(f->fog_color >> (5 * k) & 31) * d + buf_col[y][x][k] * (128 - d)) >> 7;
                frame_rgb[(y * W + x) * 3 + k] = c << 2 | c >> 4;
            }
        }
    }
    stats.polygons = num_poly;
    stats.vertices = num_vert;
    last_stats = stats;
}

/* ---------------------------------------------------------------- output */

const uint8_t *gx_soft_frame(void) {
    return frame_rgb;
}
const GxStats *gx_soft_stats(void) {
    return &last_stats;
}

static uint32_t crc(uint32_t c, const uint8_t *p, int n) {
    c = ~c;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0);
    }
    return ~c;
}
static void be32(uint8_t *p, uint32_t v) {
    p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
}
static void chunk(FILE *f, const char *tag, uint8_t *body, int n) {
    uint8_t b[4];
    be32(b, n);
    fwrite(b, 1, 4, f);
    for (int i = 0; i < 4; i++) body[i - 4] = tag[i];
    fwrite(body - 4, 1, n + 4, f);
    be32(b, crc(0, body - 4, n + 4));
    fwrite(b, 1, 4, f);
}

static const uint8_t *bottom_rgb;
void gx_soft_set_bottom(const uint8_t *rgb) {
    bottom_rgb = rgb;
}

int gx_soft_png(const char *path) {
    int lines = bottom_rgb ? 2 * H : H;
    /* deflate with stored blocks, one per line */
    static uint8_t raw[4 + 2 + 2 * H * (5 + 1 + W * 3) + 4];
    uint8_t *body = raw + 4, *o = body, head[4 + 13] = { 0 };
    uint32_t a = 1, b = 0;
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    be32(head + 4, W);
    be32(head + 8, lines);
    head[12] = 8;
    head[13] = 2;
    chunk(f, "IHDR", head + 4, 13);
    *o++ = 0x78;
    *o++ = 1;
    for (int y = 0; y < lines; y++) {
        int n = 1 + W * 3;
        *o++ = y == lines - 1;
        *o++ = n & 255, *o++ = n >> 8, *o++ = ~n & 255, *o++ = ~n >> 8 & 255;
        uint8_t *line = o;
        *o++ = 0;
        memcpy(o, y < H ? frame_rgb + y * W * 3 : bottom_rgb + (y - H) * W * 3, W * 3);
        o += W * 3;
        for (; line < o; line++) a = (a + *line) % 65521, b = (b + a) % 65521;
    }
    be32(o, b << 16 | a);
    o += 4;
    chunk(f, "IDAT", body, o - body);
    uint8_t end[4];
    chunk(f, "IEND", end + 4, 0);
    fclose(f);
    return 1;
}
