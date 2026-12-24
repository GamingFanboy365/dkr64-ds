/* See ds_model.h. The console stands open, as if held: x to the right, y up, the screens face +z. Each half is described
 * lying flat: u along the hinge, v from the hinge outwards, w out of the inner face. */
#include <string.h>
#include <math.h>
#include "ds_model.h"
#include "structs.h"
#include "textures_sprites.h"
void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t); /* the game's headers lack these */
float floorf(float);

#define MAX_VERTICES 800
#define MAX_TRIANGLES 480
#define MAX_BATCHES 64
#define BATCH_VERTICES 24 /* what the display list commands can load and draw at a time */
#define BATCH_TRIANGLES 16

typedef struct {
    float ux;     /* 1 or -1: which way u goes along x, so that (u, v, w) is always right-handed */
    float y, z;   /* where the hinge edge of the inner face is */
    float vy, vz; /* direction of v */
    float wy, wz; /* direction of w */
} Half;

static struct {
    Vertex *vertices;
    Triangle *triangles;
    TriangleBatchInfo *batches;
    int num_vertices, num_triangles, num_batches;
} B;

/* silver, and the greys of the parts that are not */
static const uint8_t kShell[3] = { 202, 206, 214 }, kPanel[3] = { 178, 182, 192 }, kDark[3] = { 34, 35, 42 },
                     kKey[3] = { 126, 129, 138 }, kGroove[3] = { 96, 99, 110 }, kUnder[3] = { 52, 53, 60 };

int ds_model_size(void) {
    return sizeof(ObjectModel) + MAX_VERTICES * sizeof(Vertex) + MAX_TRIANGLES * sizeof(Triangle) +
           (MAX_BATCHES + 1) * sizeof(TriangleBatchInfo);
}

static void new_batch(void) {
    TriangleBatchInfo *b = &B.batches[B.num_batches++];
    memset(b, 0, sizeof(*b));
    b->textureIndex = 0xFF;
    b->miscData = 0xFF; /* vertex colours */
    b->flags = RENDER_ANTI_ALIASING | RENDER_Z_COMPARE;
    b->verticesOffset = B.num_vertices;
    b->facesOffset = B.num_triangles;
}

/* Starts a polygon and returns the number of its first vertex in the batch. */
static int room_for(int vertices, int triangles) {
    TriangleBatchInfo *b = B.num_batches != 0 ? &B.batches[B.num_batches - 1] : NULL;
    if (b == NULL || B.num_vertices - b->verticesOffset + vertices > BATCH_VERTICES ||
        B.num_triangles - b->facesOffset + triangles > BATCH_TRIANGLES) {
        new_batch();
        b = &B.batches[B.num_batches - 1];
    }
    return B.num_vertices - b->verticesOffset;
}

static void vertex(const Half *h, float u, float v, float w, const uint8_t *colour, float light) {
    Vertex *out = &B.vertices[B.num_vertices++];
    out->x = (s16) floorf(u * h->ux + 0.5f);
    out->y = (s16) floorf(h->y + v * h->vy + w * h->wy + 0.5f);
    out->z = (s16) floorf(h->z + v * h->vz + w * h->wz + 0.5f);
    if (light > 1.18f) light = 1.18f; /* the shell does not exceed 255 */
    out->r = colour[0] * light;
    out->g = colour[1] * light;
    out->b = colour[2] * light;
    out->a = 255;
}

static void triangle(int a, int b, int c) {
    Triangle *t = &B.triangles[B.num_triangles++];
    memset(t, 0, sizeof(*t));
    t->vi0 = a;
    t->vi1 = b;
    t->vi2 = c;
}

/* Light from the upper left front; (u, v, w) is the surface normal. */
static float light(const Half *h, float u, float v, float w) {
    float y = v * h->vy + w * h->wy, z = v * h->vz + w * h->wz;
    float d = -0.35f * u * h->ux + 0.65f * y + 0.67f * z;
    return 0.80f + 0.24f * d;
}

/* A convex polygon parallel to the inner face. Points are counterclockwise as seen from +w; `up` tells which side shows. */
static void flat(const Half *h, const float (*p)[2], int n, float w, int up, const uint8_t *colour) {
    int first = room_for(n, n - 2);
    float l = light(h, 0, 0, up ? 1 : -1);
    for (int i = 0; i < n; i++) {
        vertex(h, p[i][0], p[i][1], w, colour, l);
    }
    for (int i = 1; i < n - 1; i++) {
        triangle(first, first + (up ? i : i + 1), first + (up ? i + 1 : i));
    }
}

static void rect(const Half *h, float u0, float v0, float u1, float v1, float w, const uint8_t *near, const uint8_t *far) {
    int first = room_for(4, 2);
    vertex(h, u0, v0, w, near, 1);
    vertex(h, u1, v0, w, near, 1);
    vertex(h, u1, v1, w, far, 1);
    vertex(h, u0, v1, w, far, 1);
    triangle(first, first + 1, first + 2);
    triangle(first, first + 2, first + 3);
}

static void disc(const Half *h, float u, float v, float radius, float w, const uint8_t *colour) {
    static const float unit[8][2] = { { 1, 0 },  { .707f, .707f },   { 0, 1 },  { -.707f, .707f },
                                      { -1, 0 }, { -.707f, -.707f }, { 0, -1 }, { .707f, -.707f } };
    float p[8][2];
    for (int i = 0; i < 8; i++) {
        p[i][0] = u + unit[i][0] * radius;
        p[i][1] = v + unit[i][1] * radius;
    }
    flat(h, p, 8, w, 1, colour);
}

/* A plate with cut corners and a sloping rim, from w = 0 down to w = -thickness. */
static void slab(const Half *h, float half_width, float v0, float v1, float cut, float thickness, const uint8_t *back) {
    enum { RINGS = 3 };
    const float inset[RINGS] = { 14, 0, 6 }, depth[RINGS] = { 0, -16, -thickness };
    float p[RINGS][8][2];
    for (int k = 0; k < RINGS; k++) {
        const float x = half_width - inset[k], a = v0 + inset[k], b = v1 - inset[k], c = cut;
        const float q[8][2] = { { -x + c, a }, { x - c, a }, { x, a + c }, { x, b - c },
                                { x - c, b },  { -x + c, b }, { -x, b - c }, { -x, a + c } };
        memcpy(p[k], q, sizeof(q));
    }
    flat(h, p[0], 8, 0, 1, kShell);
    flat(h, p[2], 8, -thickness, 0, back);
    for (int k = 0; k < RINGS - 1; k++) {
        for (int i = 0; i < 8; i++) {
            const float *a = p[k + 1][i], *b = p[k + 1][(i + 1) % 8], *c = p[k][(i + 1) % 8], *d = p[k][i];
            float du = b[0] - a[0], dv = b[1] - a[1], n = 1.0f / sqrtf(du * du + dv * dv), slope = k == 0 ? 0.7f : 0;
            float l = light(h, dv * n * (1 - slope * 0.3f), -du * n * (1 - slope * 0.3f), slope) + (k == 0 ? 0.06f : -0.06f);
            const uint8_t *colour = k == 0 ? kShell : back;
            int first = room_for(4, 2);
            vertex(h, a[0], a[1], depth[k + 1], k == 0 ? kShell : colour, l);
            vertex(h, b[0], b[1], depth[k + 1], k == 0 ? kShell : colour, l);
            vertex(h, c[0], c[1], depth[k], kShell, l);
            vertex(h, d[0], d[1], depth[k], kShell, l);
            triangle(first, first + 1, first + 2);
            triangle(first, first + 2, first + 3);
        }
    }
}

void ds_model_build(ObjectModel *model) {
    static const uint8_t glass_low[3] = { 44, 45, 50 }, glass_high[3] = { 84, 86, 94 };
    /* cos and sin of the angles by which the halves lean out of the vertical: 8 degrees back, 52 forward */
    static const Half top = { 1, -27.7f, 4.2f, 0.990f, -0.139f, 0.139f, 0.990f };
    static const Half bottom = { -1, 27.4f, -24.9f, -0.616f, 0.788f, 0.788f, 0.616f };

    memset(model, 0, ds_model_size());
    B.vertices = (Vertex *) (model + 1);
    B.triangles = (Triangle *) (B.vertices + MAX_VERTICES);
    B.batches = (TriangleBatchInfo *) (B.triangles + MAX_TRIANGLES);
    B.num_vertices = B.num_triangles = B.num_batches = 0;

    /* upper half */
    slab(&top, 380, 30, 404, 40, 48, kShell);
    rect(&top, -206, 48, 206, 370, 14, kDark, kDark);
    rect(&top, -172, 78, 172, 340, 28, glass_low, glass_high);
    for (int side = -1; side <= 1; side += 2) {
        for (int i = 0; i < 12; i++) { /* speakers */
            float u = side * 290 - 48 + i % 4 * 32, v = 116 + i / 4 * 34;
            rect(&top, u - 7, v - 7, u + 7, v + 7, 14, kGroove, kGroove);
        }
        rect(&top, side * 262 - 10, 352, side * 262 + 10, 372, 16, kPanel, kPanel); /* rubber feet */
        rect(&top, side * 262 - 10, 62, side * 262 + 10, 82, 16, kPanel, kPanel);
    }

    /* lower half; positive u is left */
    slab(&bottom, 392, 24, 416, 44, 74, kUnder);
    rect(&bottom, -186, 56, 186, 338, 14, kDark, kDark);
    rect(&bottom, -172, 68, 172, 326, 28, glass_high, glass_low);
    for (int side = -1; side <= 1; side += 2) { /* sunken panels */
        rect(&bottom, side * 290 - 78, 62, side * 290 + 78, 372, 14, kGroove, kGroove);
        rect(&bottom, side * 290 - 72, 68, side * 290 + 72, 372, 24, kPanel, kShell);
    }
    rect(&bottom, 262, 84, 318, 106, 30, kDark, kDark); /* power */
    rect(&bottom, 272, 150, 308, 262, 32, kDark, kDark); /* directional pad */
    rect(&bottom, 234, 188, 346, 224, 44, kDark, kDark);
    rect(&bottom, -284, 88, -238, 108, 30, kDark, kDark); /* select, start */
    rect(&bottom, -342, 88, -296, 108, 30, kDark, kDark);
    disc(&bottom, -290, 166, 23, 32, kDark); /* X, Y, A, B */
    disc(&bottom, -244, 212, 23, 32, kDark);
    disc(&bottom, -336, 212, 23, 32, kKey);
    disc(&bottom, -290, 258, 23, 32, kKey);

    /* the halves meet along the fold; this closes the gap behind it */
    int first = room_for(4, 2);
    vertex(&bottom, -342, 30, -74, kUnder, 1);
    vertex(&bottom, 342, 30, -74, kUnder, 1);
    vertex(&top, -342, 36, -48, kShell, 0.8f);
    vertex(&top, 342, 36, -48, kShell, 0.8f);
    triangle(first, first + 1, first + 2);
    triangle(first, first + 2, first + 3);

    model->numberOfBatches = B.num_batches;
    new_batch(); /* marks the end */
    for (int i = 0; i < model->numberOfBatches; i++) {
        B.batches[i].vertOverride = B.batches[i + 1].verticesOffset - B.batches[i].verticesOffset;
    }
    model->numberOfVertices = B.num_vertices;
    model->numberOfTriangles = B.num_triangles;
    model->vertices = B.vertices;
    model->triangles = B.triangles;
    model->batches = B.batches;
    model->textures = (TextureInfo *) B.batches; /* none */
    model->references = 1;
    model->unk3C = 82 * 8; /* radius */
    model->fileSize = ds_model_size();
}
