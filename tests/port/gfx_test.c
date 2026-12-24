/* Draws display lists built with the game's own macros and material code through port/common/gfx_dkr.c and the host's
 * model of the DS 3D engine. Pictures land in build/port/test/. Run tests/port/gfx_test.sh.
 * Checks named values with CHECK() and leaves the rest to the eye. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>

/* <string.h> clashes with the game's headers */
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);

#include "types.h"
#include "macros.h"
#include "f3ddkr.h"
#include "structs.h"
#include "textures_sprites.h"
#include "rcp_dkr.h"
#include "gx.h"
#include "port.h"
#include "../../port/common/gfx_dkr.h"

void bottom_texture_invalidate(const void *start, unsigned size) { /* no bottom screen here */
    (void) start, (void) size;
}

extern void material_init(TextureHeader *tex, Gfx *dList);
extern s32 gForceFlags, gUsingTexture;

/* what the linked game files need */
s32 fb_size(void) {
    return 240 << 16 | 320;
}
void plat_log(const char *f, ...) {
    va_list a;
    va_start(a, f);
    vfprintf(stderr, f, a);
    va_end(a);
}

static int failures;
#define CHECK(c)                                                  \
    do {                                                          \
        if (!(c)) {                                               \
            printf("FAILED line %d: %s\n", __LINE__, #c);         \
            failures++;                                           \
        }                                                         \
    } while (0)

static Gfx list[20000], *gfx;
static Mtx matrices[4000];
static int num_mtx;

/* ---------------------------------------------------------------- files from gfx_extract.py */

typedef struct {
    s16 texture, vertex, vertices, triangle;
    u32 flags;
    s32 triangles;
} TestBatch;
typedef struct {
    int nv, nt, nb, opaque;
    Vertex *v;
    Triangle *t;
    TestBatch *b;
} TestMesh;
typedef struct {
    int ntex, nmesh;
    s16 start[3], fog[5];
    TextureHeader *tex[256];
    TestMesh mesh[128];
} TestModel;

static TestModel *load(const char *name) {
    char path[200];
    snprintf(path, sizeof path, "build/port/test/%s", name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("%s is missing: run gfx_extract.py\n", path);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    u8 *p = aligned_alloc(16, (size + 31) & ~15);
    if (fread(p, 1, size, f) != (size_t) size) exit(1);
    fclose(f);
    TestModel *m = calloc(1, sizeof *m);
    m->ntex = ((int *) p)[0];
    m->nmesh = ((int *) p)[1];
    memcpy(m->start, p + 8, 16);
    p += 24;
    for (int i = 0; i < m->ntex; i++) {
        int n = *(int *) p;
        m->tex[i] = aligned_alloc(16, n);
        memcpy(m->tex[i], p + 4, n);
        p += 4 + n;
        u8 *q = (u8 *) m->tex[i];
        for (int k = 0, frames = m->tex[i]->numOfTextures; k < frames; k++) {
            TextureHeader *t = (TextureHeader *) q;
            q += t->textureSize;
            material_init(t, malloc(24 * sizeof(Gfx)));
        }
    }
    for (int i = 0; i < m->nmesh; i++) {
        TestMesh *s = &m->mesh[i];
        memcpy(s, p, 16);
        p += 16;
        s->v = malloc(s->nv * 10);
        memcpy(s->v, p, s->nv * 10), p += s->nv * 10;
        s->t = malloc(s->nt * 16);
        memcpy(s->t, p, s->nt * 16), p += s->nt * 16;
        s->b = malloc(s->nb * sizeof(TestBatch));
        memcpy(s->b, p, s->nb * sizeof(TestBatch)), p += s->nb * sizeof(TestBatch);
    }
    return m;
}

/* ---------------------------------------------------------------- matrices: row vectors, like the game */

typedef float M4[4][4];

static void mul(M4 o, M4 a, M4 b) {
    M4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
    memcpy(o, r, sizeof r);
}
static Mtx *fixed(M4 m) {
    Mtx *r = &matrices[num_mtx++];
    s32 *w = (s32 *) r;
    for (int i = 0; i < 8; i++) {
        s32 a = m[i / 2][i % 2 * 2] * 65536.0f, b = m[i / 2][i % 2 * 2 + 1] * 65536.0f;
        w[i] = (a & 0xFFFF0000) | (b >> 16 & 0xFFFF);
        w[i + 8] = a << 16 | (b & 0xFFFF);
    }
    return r;
}
static void identity(M4 m) {
    memset(m, 0, sizeof(M4));
    for (int i = 0; i < 4; i++) m[i][i] = 1;
}
static void place(M4 m, float x, float y, float z, float yaw, float scale) {
    identity(m);
    float c = cosf(yaw) * scale, s = sinf(yaw) * scale;
    m[0][0] = c, m[0][2] = -s, m[2][0] = s, m[2][2] = c, m[1][1] = scale;
    m[3][0] = x, m[3][1] = y, m[3][2] = z;
}
static M4 view_proj, view_only;
static float eye[3];
/* yaw 0 looks along -z */
static void camera(float x, float y, float z, float yaw, float pitch, float fov) {
    M4 t, ry, rx, p;
    identity(t);
    t[3][0] = -x, t[3][1] = -y, t[3][2] = -z;
    identity(ry);
    ry[0][0] = ry[2][2] = cosf(yaw), ry[0][2] = sinf(yaw), ry[2][0] = -sinf(yaw);
    identity(rx);
    rx[1][1] = rx[2][2] = cosf(pitch), rx[1][2] = sinf(pitch), rx[2][1] = -sinf(pitch);
    memset(p, 0, sizeof p);
    float cot = 1 / tanf(fov * M_PI / 360), n = 10, f = 15000;
    p[0][0] = cot * 3 / 4, p[1][1] = cot, p[2][2] = (n + f) / (n - f), p[2][3] = -1, p[3][2] = 2 * n * f / (n - f);
    mul(view_only, t, ry);
    mul(view_only, view_only, rx);
    mul(view_proj, view_only, p);
    eye[0] = x, eye[1] = y, eye[2] = z;
}

/* ---------------------------------------------------------------- scenes */

static Vp viewports[64];
static int num_vp;

/* centre and half size in pixels */
static void viewport(int x0, int y0, int x1, int y1, int cx, int cy, int hw, int hh) {
    Vp *v = &viewports[num_vp++ & 63];
    v->vp.vscale[0] = hw * 4, v->vp.vscale[1] = hh * 4;
    v->vp.vtrans[0] = cx * 4, v->vp.vtrans[1] = cy * 4;
    gDPSetScissor(gfx++, 0, x0, y0, x1, y1);
    gSPViewport(gfx++, v);
}

static void start(int r, int g, int b) {
    gfx = list;
    num_mtx = 0;
    rdp_init(&gfx);
    rsp_init(&gfx);
    /* as bgdraw_render does */
    gDPSetScissor(gfx++, 0, 0, 0, 319, 239);
    gDPSetCycleType(gfx++, G_CYC_FILL);
    gDPSetColorImage(gfx++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 320, 0x02000000);
    gDPSetFillColor(gfx++, 0xFFFCFFFC);
    gDPFillRectangle(gfx++, 0, 0, 319, 239);
    gDPPipeSync(gfx++);
    gDPSetColorImage(gfx++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 320, 0x01000000);
    gDPSetFillColor(gfx++, GPACK_RGBA5551(r, g, b, 1) << 16 | GPACK_RGBA5551(r, g, b, 1));
    gDPFillRectangle(gfx++, 0, 0, 319, 239);
    gDPPipeSync(gfx++);
    viewport(0, 0, 320, 240, 160, 120, 160, 120);
    rendermode_reset(&gfx);
    gDPSetPrimColor(gfx++, 0, 0, 255, 255, 255, 255);
    gDPSetEnvColor(gfx++, 255, 255, 255, 0);
    gSPFogPosition(gfx++, 1018, 1023);
}

static void finish(const char *name) {
    char path[200];
    gDPFullSync(gfx++);
    gSPEndDisplayList(gfx++);
    CHECK(gfx < list + ARRAY_COUNT(list));
    gfx_run(list);
    snprintf(path, sizeof path, "build/port/test/%s.png", name);
    gx_soft_png(path);
    const GxStats *s = gx_soft_stats();
    printf("%-14s batches %3d triangles %4d rects %3d | polygons %4d vertices %4d lost %d line %4d | new textures %3d "
           "converted %3d failed %d VRAM %3d KB sent %3d KB\n",
           name, gfx_stats.batches, gfx_stats.triangles, gfx_stats.rects, s->polygons, s->vertices, s->dropped,
           s->max_line_pixels, gfx_stats.tex_misses, gfx_stats.tex_conversions, gfx_stats.tex_failed,
           gfx_stats.tex_bytes >> 10, s->upload_bytes >> 10);
}

static void pixel(int x, int y, int *rgb) {
    for (int i = 0; i < 3; i++) rgb[i] = gx_soft_frame()[(y * 256 + x) * 3 + i];
}
static int is(int x, int y, int r, int g, int b) {
    int p[3];
    pixel(x, y, p);
    int ok = abs(p[0] - r) < 14 && abs(p[1] - g) < 14 && abs(p[2] - b) < 14;
    if (!ok) printf("  pixel %d,%d is %d %d %d, not %d %d %d\n", x, y, p[0], p[1], p[2], r, g, b);
    return ok;
}

static void draw_mesh(TestModel *m, TestMesh *s, int from, int to, int flags, int pass) {
    for (int i = from; i < to; i++) {
        TestBatch *b = &s->b[i];
        TextureHeader *tex = b->texture == 255 || b->texture >= m->ntex ? NULL : m->tex[b->texture];
        int f = b->flags | flags, tf = tex ? tex->flags : 0;
        if (b->flags & RENDER_HIDDEN) continue;
        if (pass >= 0) {
            int opaque = (!(tf & RENDER_SEMI_TRANSPARENT) && !(f & RENDER_WATER)) || (f & RENDER_DECAL);
            if (opaque == pass) continue;
        }
        gDPSetEnvColor(gfx++, 255, 255, 255, 0);
        if (f & RENDER_PULSING_LIGHTS) {
            gDPSetPrimColor(gfx++, 0, 0, 128, 128, 128, 128);
            material_set_blinking_lights(&gfx, tex, f, 0);
        } else {
            material_set(&gfx, tex, f, 0);
        }
        gSPVertexDKR(gfx++, &s->v[b->vertex], b->vertices, 0);
        gSPPolygon(gfx++, &s->t[b->triangle], b->triangles, tex != NULL);
        if (f & RENDER_PULSING_LIGHTS) gDPSetPrimColor(gfx++, 0, 0, 255, 255, 255, 255);
    }
}

/* Leaves out segments the camera cannot see, roughly as the game does. */
static int visible(TestMesh *s) {
    int behind = 1, left = 1, right = 1;
    for (int i = 0; i < s->nv; i++) {
        float p[4], v[4] = { s->v[i].x, s->v[i].y, s->v[i].z, 1 };
        for (int k = 0; k < 4; k++) p[k] = v[0] * view_proj[0][k] + v[1] * view_proj[1][k] + v[2] * view_proj[2][k] + view_proj[3][k];
        behind &= p[3] < 0;
        left &= p[0] < -p[3];
        right &= p[0] > p[3];
    }
    return !behind && !left && !right;
}

static void draw_level(TestModel *level, TestModel *sky) {
    M4 m;
    if (sky) {
        place(m, eye[0], eye[1], eye[2], 0, 1);
        mul(m, m, view_proj);
        gSPMatrixDKR(gfx++, fixed(m), 0);
        draw_mesh(sky, &sky->mesh[0], 0, sky->mesh[0].nb, 0, -1);
    }
    gSPMatrixDKR(gfx++, fixed(view_proj), 0);
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < level->nmesh; i++) {
            TestMesh *s = &level->mesh[i];
            if (!visible(s)) continue;
            draw_mesh(level, s, pass ? s->opaque : 0, pass ? s->nb : s->opaque, RENDER_FOG_ACTIVE | RENDER_Z_COMPARE | RENDER_ANTI_ALIASING, pass);
        }
}

static void fog(TestModel *l) {
    gDPSetFogColor(gfx++, l->fog[2], l->fog[3], l->fog[4], 255);
    gSPFogPosition(gfx++, l->fog[0], l->fog[1]);
}

static void set_vertex(Vertex *v, int x, int y, int z, u32 rgba) {
    v->x = x, v->y = y, v->z = z;
    v->r = rgba >> 24, v->g = rgba >> 16, v->b = rgba >> 8, v->a = rgba;
}
/* two triangles over vertices 0..3 (around the quad) */
static void set_quad(Triangle *t, int first, int w, int h) {
    s16 uv[4][2] = { { 0, 0 }, { w * 32, 0 }, { w * 32, h * 32 }, { 0, h * 32 } };
    static const u8 idx[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
    for (int i = 0; i < 2; i++) {
        u8 *b = (u8 *) &t[i];
        s16 *s = (s16 *) &t[i];
        b[0] = 0x40;
        for (int k = 0; k < 3; k++) {
            b[1 + k] = first + idx[i][k];
            s[2 + k * 2] = uv[idx[i][k]][0], s[3 + k * 2] = uv[idx[i][k]][1];
        }
    }
}

static void quad_batch(Vertex *v, Triangle *t, u32 rgba, float x, float y, float z, float half) {
    set_vertex(&v[0], x - half, y - half, z, rgba);
    set_vertex(&v[1], x + half, y - half, z, rgba);
    set_vertex(&v[2], x + half, y + half, z, rgba);
    set_vertex(&v[3], x - half, y + half, z, rgba);
    set_quad(t, 0, 32, 32);
    gSPVertexDKR(gfx++, v, 4, 0);
    gSPPolygon(gfx++, t, 2, 0);
}

/* Depth, decals, translucency, billboards and append with colours that can be calculated. */
static void test_shapes(TestModel *level) {
    static Vertex v[16][25] __attribute__((aligned(8)));
    static Triangle t[16][8];
    M4 m, b;
    start(0, 0, 0);
    camera(0, 0, 0, 0, 0, 60);
    gSPMatrixDKR(gfx++, fixed(view_proj), 0);
    int z = RENDER_Z_COMPARE;
    /* a far background without depth, drawn first, must stay behind everything */
    material_set(&gfx, NULL, 0, 0);
    quad_batch(v[0], t[0], 0x000080FF, 0, 0, -100, 200);
    /* near red over far green, drawn near first */
    material_set(&gfx, NULL, z, 0);
    quad_batch(v[1], t[1], 0xFF0000FF, -300, 150, -1000, 100);
    quad_batch(v[2], t[2], 0x00FF00FF, -260, 190, -1100, 100);
    /* decal on a wall that runs away from the camera */
    quad_batch(v[3], t[3], 0x808080FF, 300, 150, -1000, 100);
    v[3][1].z = v[3][2].z = -2000;
    v[3][1].x = v[3][2].x = 1000;
    gDPSetCombineMode(gfx++, G_CC_SHADE, G_CC_SHADE);
    gDPSetOtherMode(gfx++, DKR_OMH_1CYC_BILERP, DKR_OML_COMMON | G_RM_AA_ZB_OPA_DECAL | G_RM_AA_ZB_OPA_DECAL2);
    quad_batch(v[4], t[4], 0xFFFF00FF, 300, 150, -1000, 100);
    v[4][1].z = v[4][2].z = -1500;
    v[4][1].x = v[4][2].x = 600;
    v[4][0].y = v[4][1].y = 100, v[4][2].y = v[4][3].y = 200;
    /* half transparent white over blue, the two triangles in one batch; then a second one over it */
    material_set(&gfx, NULL, z | RENDER_SEMI_TRANSPARENT | RENDER_VTX_ALPHA, 0);
    quad_batch(v[5], t[5], 0xFFFFFF80, -300, -150, -1000, 100);
    quad_batch(v[6], t[6], 0xFF000080, -250, -150, -900, 50);
    /* hidden behind the red one */
    quad_batch(v[7], t[7], 0xFFFFFFFF, -300, 150, -1200, 60);
    /* billboard: anchor from slot 0, corners with slot 2 */
    material_set(&gfx, NULL, z, 0);
    set_vertex(&v[8][0], 0, -150, -1000, 0xFFFFFFFF);
    gSPVertexDKR(gfx++, v[8], 1, 0);
    memset(b, 0, sizeof b); /* what mtxf_billboard gives: view-space offsets through the projection only */
    b[0][0] = view_proj[0][0], b[1][1] = view_proj[1][1];
    gDkrEnableBillboard(gfx++);
    gSPMatrixDKR(gfx++, fixed(b), 2);
    set_vertex(&v[8][1], -50, -50, 0, 0xFF00FFFF);
    set_vertex(&v[8][2], 50, -50, 0, 0xFF00FFFF);
    set_vertex(&v[8][3], 50, 50, 0, 0xFF00FFFF);
    set_vertex(&v[8][4], -50, 50, 0, 0xFF00FFFF);
    set_quad(t[8], 1, 32, 32);
    gSPVertexDKR(gfx++, &v[8][1], 4, G_VTX_APPEND);
    gSPPolygon(gfx++, t[8], 2, 0);
    gDkrDisableBillboard(gfx++);
    /* one quad whose upper corners use another matrix, moved up by 100 */
    gSPSelectMatrixDKR(gfx++, 0);
    set_vertex(&v[9][0], 200, -200, -1000, 0x00FFFFFF);
    set_vertex(&v[9][1], 300, -200, -1000, 0x00FFFFFF);
    gSPVertexDKR(gfx++, v[9], 2, 0);
    place(m, 0, 100, 0, 0, 1);
    mul(m, m, view_proj);
    gSPMatrixDKR(gfx++, fixed(m), 1);
    set_vertex(&v[9][2], 300, -200, -1000, 0x00FFFFFF);
    set_vertex(&v[9][3], 200, -200, -1000, 0x00FFFFFF);
    gSPVertexDKR(gfx++, &v[9][2], 2, G_VTX_APPEND);
    set_quad(t[9], 0, 32, 32);
    gSPPolygon(gfx++, t[9], 2, 0);
    /* an overlay without depth, drawn last at a large distance, must be in front */
    gSPSelectMatrixDKR(gfx++, 0);
    material_set(&gfx, NULL, 0, 0);
    quad_batch(v[10], t[10], 0xFFFFFFFF, 0, 1500, -10000, 800);
    finish("shapes");
    /* x = 128 + X / -Z * cot30 * 3/4 * 128, y = 96 - Y / -Z * cot30 * 96 */
    CHECK(is(5, 5, 0, 0, 132));
    CHECK(is(70, 68, 255, 0, 0));
    CHECK(is(85, 57, 255, 0, 0));
    CHECK(is(95, 55, 0, 255, 0));
    CHECK(is(170, 72, 255, 255, 0));
    CHECK(is(170, 85, 132, 132, 132));
    CHECK(is(62, 130, 129, 129, 193));
    CHECK(is(82, 124, 190, 64, 96));
    CHECK(is(128, 121, 255, 0, 255));
    CHECK(is(121, 116, 255, 0, 255));
    CHECK(is(117, 121, 0, 0, 132));
    CHECK(is(169, 121, 0, 255, 255));
    CHECK(is(169, 110, 0, 0, 132));
    CHECK(is(128, 70, 255, 255, 255));
    (void) level;
}

/* Orientation of texture rectangles, with a picture of four coloured quarters. */
static void test_rects(void) {
    static struct {
        TextureHeader h;
        u16 p[32 * 32];
    } pic __attribute__((aligned(16)));
    static Gfx cmd[24];
    static DrawTexture d[2];
    static const u16 col[4] = { 0xF801, 0x07C1, 0x003F, 0xFFC1 }; /* red, green, blue, yellow */
    memset(&pic, 0, sizeof pic);
    pic.h.width = pic.h.height = 32;
    pic.h.format = 1 | 1 << 4;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            u16 c = col[(y >= 16) * 2 + (x >= 16)];
            pic.p[y * 32 + x] = c << 8 | c >> 8;
        }
    material_init(&pic.h, cmd);
    d[0].texture = &pic.h;
    start(0, 0, 0);
    texrect_draw(&gfx, d, 20, 20, 255, 255, 255, 255);          /* DS 16..41 */
    texrect_draw_scaled(&gfx, d, 100, 20, 2, 2, 0xFFFFFFFF, 0); /* DS 80..131, 16..67 */
    texrect_draw_scaled(&gfx, d, 264, 20, 2, 2, 0xFFFFFFFF, TEXRECT_FLIP_X); /* from 200 to 264: DS 160..211 */
    texrect_draw_scaled(&gfx, d, 20, 184, 2, 2, 0xFFFFFFFF, TEXRECT_FLIP_Y); /* DS 16..67, 96..147 */
    texrect_draw_scaled(&gfx, d, 100, 120, 1, 1, 0xFFFFFF80, 0); /* translucent */
    texrect_draw(&gfx, d, -16, 200, 255, 255, 255, 255);        /* half off the left */
    texrect_draw(&gfx, d, 304, 200, 0, 255, 0, 255);            /* half off the right, tinted */
    finish("rects");
    CHECK(is(20, 20, 255, 0, 0) && is(36, 20, 0, 255, 0) && is(20, 36, 0, 0, 255) && is(36, 36, 255, 255, 0));
    CHECK(is(90, 30, 255, 0, 0) && is(120, 30, 0, 255, 0) && is(90, 60, 0, 0, 255) && is(120, 60, 255, 255, 0));
    CHECK(is(170, 30, 0, 255, 0) && is(200, 30, 255, 0, 0) && is(170, 60, 255, 255, 0) && is(200, 60, 0, 0, 255));
    CHECK(is(26, 105, 0, 0, 255) && is(56, 105, 255, 255, 0) && is(26, 135, 255, 0, 0) && is(56, 135, 0, 255, 0));
    CHECK(is(84, 100, 130, 0, 0));
    CHECK(is(5, 165, 0, 255, 0) && is(250, 165, 0, 0, 0) && is(250, 180, 0, 0, 0));

    /* new contents at the same address */
    for (int i = 0; i < 32 * 32; i++) pic.p[i] = 0xFFFF;
    gfx_texture_invalidate(&pic, sizeof pic);
    start(0, 0, 0);
    texrect_draw(&gfx, d, 20, 20, 255, 255, 255, 255);
    finish("invalidate");
    CHECK(is(20, 20, 255, 255, 255) && is(36, 36, 255, 255, 255));
}

static void ortho(void) {
    M4 o = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 160 } };
    viewport(0, 0, 320, 240, 160, 120, 160, 160);
    gSPMatrixDKR(gfx++, fixed(o), 0);
}

/* Fog against the N64's formula, on grey walls at known distances. */
static void test_fog(void) {
    static Vertex v[4][4];
    static Triangle t[4][2];
    static const int near[2] = { 991, 960 }, far[2] = { 1003, 1010 };
    for (int k = 0; k < 2; k++) {
        start(0, 0, 0);
        gDPSetFogColor(gfx++, 0, 0, 255, 255);
        gSPFogPosition(gfx++, near[k], far[k]);
        camera(0, 0, 0, 0, 0, 60);
        gSPMatrixDKR(gfx++, fixed(view_proj), 0);
        material_set(&gfx, NULL, RENDER_Z_COMPARE | RENDER_FOG_ACTIVE, 0);
        for (int i = 0; i < 4; i++) {
            float d = 700 << i;
            quad_batch(v[i], t[i], 0xFF0000FF, d * (i * 0.3f - 0.45f), 0, -d, d * 0.1f);
        }
        finish(k ? "fog_wide" : "fog");
        for (int i = 0; i < 4; i++) {
            float d = 700 << i, zn = 15010 / 14990.0f - 300000 / 14990.0f / d;
            int mul = 128000 / (far[k] - near[k]), ofs = (500 - near[k]) * 256 / (far[k] - near[k]), p[3];
            float a = (zn * mul + ofs) / 256;
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            pixel(128 + (i * 0.3f - 0.45f) * 166, 96, p);
            CHECK(abs(p[2] - (int) (255 * a)) < 16 && abs(p[0] - (int) (255 * (1 - a))) < 16);
        }
    }
}

/* Combiners with more than one term. */
static void test_modes(void) {
    static Vertex v[8][4];
    static Triangle t[8][2];
    TestModel *s = load("special.bin");
    start(40, 40, 90);
    camera(0, 0, 0, 0, 0, 60);
    gSPMatrixDKR(gfx++, fixed(view_proj), 0);
    for (int i = 0; i < 4; i++) { /* blinking lights at four brightnesses */
        gDPSetPrimColor(gfx++, 0, 0, i * 85, i * 85, i * 85, i * 85);
        material_set_blinking_lights(&gfx, s->tex[0], RENDER_Z_COMPARE, 0);
        quad_batch(v[i], t[i], 0xFFFFFFFF, i * 230 - 345, 200, -1000, 100);
        ((Gfx *) gfx)[-1].words.w0 |= 1 << 16; /* textured */
    }
    /* directional lighting: primitive = shadow, environment = light, shade alpha chooses */
    rendermode_reset(&gfx);
    directional_lighting_on();
    gDPSetPrimColor(gfx++, 0, 0, 60, 60, 120, 255);
    gDPSetEnvColor(gfx++, 255, 255, 200, 255);
    for (int i = 0; i < 2; i++) {
        material_set(&gfx, s->tex[1], RENDER_Z_COMPARE, 0);
        quad_batch(v[4 + i], t[4 + i], i ? 0x404040FF : 0x40404000, i * 230 - 345, -50, -1000, 100);
        gfx[-1].words.w0 |= 1 << 16;
        v[4 + i][1].a = v[4 + i][2].a ^= 0xFF;
    }
    directional_lighting_off();
    finish("modes");
}

/* A string the way font.c draws it, over a picture and with a colour of its own. */
static void test_font(void) {
    TestModel *f = load("font.bin");
    start(40, 40, 90);
    for (int i = 0; i < 6; i++) {
        TextureHeader *tex = f->tex[i % f->ntex];
        static const u8 env[3][4] = { { 255, 255, 255, 0 }, { 255, 64, 64, 255 }, { 64, 255, 64, 128 } };
        gDPSetCombineMode(gfx++, G_CC_BLENDT_ENV_ALPHA_A_TxP, G_CC_BLENDT_ENV_ALPHA_A_TxP);
        gDPSetOtherMode(gfx++, DKR_OMH_1CYC_POINT_NOPERSP, DKR_OML_COMMON | G_RM_XLU_SURF | G_RM_XLU_SURF2);
        gDPSetPrimColor(gfx++, 0, 0, 255, 255, 255, i < 3 ? 255 : 160);
        gDPSetEnvColor(gfx++, env[i % 3][0], env[i % 3][1], env[i % 3][2], env[i % 3][3]);
        gDkrDmaDisplayList(gfx++, tex->cmd, tex->numberOfCommands);
        gSPTextureRectangle(gfx++, 10 * 4, (10 + i * 36) * 4, (10 + tex->width) * 4, (10 + i * 36 + tex->height) * 4, 0, 0, 0,
                            1024, 1024);
    }
    finish("font");
}

/* More textures than fit, in changing sets: whatever is evicted and sent again, a frame must look the same. */
static void test_vram(void) {
    TestModel *m = load("many.bin");
    static u8 first[8][256 * 192 * 3];
    int failed = 0, misses = 0;
    for (int round = 0; round < 40; round++) {
        int set = (round * 5) % 8;
        start(0, 0, 0);
        ortho();
        for (int i = 0; i < 60; i++) {
            DrawTexture d[2] = { { m->tex[(set * 31 + i) % m->ntex], 0, 0 }, { NULL, 0, 0 } };
            texrect_draw_scaled(&gfx, d, i % 10 * 32, i / 10 * 40, 28.0f / d[0].texture->width,
                                36.0f / d[0].texture->height, 0xFFFFFFFF, 0);
        }
        gDPFullSync(gfx++);
        gSPEndDisplayList(gfx++);
        gfx_run(list);
        failed += gfx_stats.tex_failed;
        misses += gfx_stats.tex_misses;
        int differ = 0;
        for (int i = 0; i < 256 * 192 * 3; i++) {
            differ |= round >= 8 && first[set][i] != gx_soft_frame()[i];
            first[set][i] = gx_soft_frame()[i];
        }
        CHECK(!differ);
        if (round == 0) gx_soft_png("build/port/test/vram.png");
    }
    printf("vram: %d textures sent in 40 frames, %d found no room\n", misses, failed);
    CHECK(failed == 0);
}

static void test_pictures(void) {
    TestModel *p = load("pictures.bin");
    start(40, 40, 90);
    int x = 4, y = 4, line = 0;
    for (int i = 0; i < p->ntex; i++) {
        DrawTexture d[2] = { { p->tex[i], 0, 0 }, { NULL, 0, 0 } };
        if (x + p->tex[i]->width > 316) x = 4, y += line + 4, line = 0;
        texrect_draw(&gfx, d, x, y, 255, 255, 255, 255);
        x += p->tex[i]->width + 4;
        if (p->tex[i]->height > line) line = p->tex[i]->height;
    }
    finish("pictures");
}

int main(void) {
    char name[40];
    gfx_init();
    test_shapes(NULL);
    test_rects();
    test_pictures();
    test_fog();
    test_modes();
    test_font();
    test_vram();

    TestModel *lake = load("level5.bin"), *lake_sky = load("sky5.bin"), *snow = load("level9.bin"),
              *snow_sky = load("sky9.bin");
    static const float views[][5] = { { -1550, 130, -6200, 0, -0.1f }, { -1550, 160, -7300, 0.6f, -0.12f }, { -3200, 420, -11000, -1.4f, -0.2f },
                                      { -4238, 140, -8813, -3.0f, -0.1f }, { -3298, 100, -5300, 2.6f, -0.1f } };
    for (int i = 0; i < 5; i++) {
        start(100, 150, 255);
        camera(views[i][0], views[i][1], views[i][2], views[i][3], views[i][4], 60);
        draw_level(lake, lake_sky);
        snprintf(name, sizeof name, "lake%d", i);
        finish(name);
        CHECK(gx_soft_stats()->dropped == 0);
    }
    finish("lake_again");
    CHECK(gfx_stats.tex_misses == 0);

    /* mirrored track: negative width, other side culled */
    start(100, 150, 255);
    camera(views[1][0], views[1][1], views[1][2], views[1][3], views[1][4], 60);
    viewport(0, 0, 320, 240, 160, 120, -160, 120);
    gSPSetGeometryMode(gfx++, G_CULL_FRONT);
    draw_level(lake, lake_sky);
    gSPClearGeometryMode(gfx++, G_CULL_FRONT);
    finish("mirrored");

    /* four players, each view with its own scissor; viewports reach over their edges */
    start(0, 0, 0);
    for (int i = 0; i < 4; i++) {
        int x = i & 1 ? 162 : 0, y = i & 2 ? 122 : 0;
        viewport(x, y, x + 158, y + 118, x + 79, y + 59, 80, 60);
        camera(views[i][0], views[i][1], views[i][2], views[i][3], views[i][4], 60);
        draw_level(lake, lake_sky);
    }
    finish("split4");
    start(0, 0, 0);
    for (int i = 0; i < 2; i++) {
        viewport(0, i * 122, 320, i * 122 + 118, 160, i * 122 + 59, 160, 120);
        camera(views[i][0], views[i][1], views[i][2], views[i][3], views[i][4], 60);
        draw_level(lake, lake_sky);
    }
    finish("split2");

    start(snow->fog[2], snow->fog[3], snow->fog[4]);
    fog(snow);
    camera(snow->start[0], snow->start[1] + 100, snow->start[2], 0, -0.1f, 60);
    draw_level(snow, snow_sky);
    finish("snow_fog");

    TestModel *kart = load("kart.bin");
    start(60, 60, 60);
    camera(0, 150, 900, 0, -0.1f, 60);
    M4 m;
    place(m, 0, 0, 0, 0.7f, 1);
    mul(m, m, view_proj);
    gSPMatrixDKR(gfx++, fixed(m), 0);
    draw_mesh(kart, &kart->mesh[0], 0, kart->mesh[0].nb, RENDER_Z_COMPARE | RENDER_ANTI_ALIASING, -1);
    finish("kart");
    printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
    return failures != 0;
}
