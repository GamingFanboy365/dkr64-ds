/* See ds_model.h. The console stands open, as if held: x to the right, y up, the screens face +z. Each half is described
 * lying flat: u along the hinge, v from the hinge outwards, w out of the inner face. */
#include <string.h>
#include <math.h>
#include "ds_model.h"
#include "structs.h"
#include "textures_sprites.h"
void *memset(void *, int, size_t); /* the game's headers lack these */
float floorf(float);

#define MAX_VERTICES 400
#define MAX_TRIANGLES 260
#define MAX_BATCHES 48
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

static const uint8_t kShell[3] = { 226, 228, 234 }, kInner[3] = { 208, 211, 220 }, kDark[3] = { 38, 40, 48 },
                     kKey[3] = { 246, 246, 250 }, kGroove[3] = { 120, 124, 136 };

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
    return 0.84f + 0.16f * d;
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

/* A plate with cut corners from w = 0 down to w = -thickness. */
static void slab(const Half *h, float half_width, float v0, float v1, float cut, float thickness) {
    const float x = half_width, c = cut;
    const float p[8][2] = { { -x + c, v0 }, { x - c, v0 }, { x, v0 + c }, { x, v1 - c },
                            { x - c, v1 },  { -x + c, v1 }, { -x, v1 - c }, { -x, v0 + c } };
    flat(h, p, 8, 0, 1, kInner);
    flat(h, p, 8, -thickness, 0, kShell);
    for (int i = 0; i < 8; i++) {
        const float *a = p[i], *b = p[(i + 1) % 8];
        float du = b[0] - a[0], dv = b[1] - a[1], n = 1.0f / sqrtf(du * du + dv * dv);
        float l = light(h, dv * n, -du * n, 0);
        int first = room_for(4, 2);
        vertex(h, a[0], a[1], -thickness, kShell, l);
        vertex(h, b[0], b[1], -thickness, kShell, l);
        vertex(h, b[0], b[1], 0, kShell, l);
        vertex(h, a[0], a[1], 0, kShell, l);
        triangle(first, first + 1, first + 2);
        triangle(first, first + 2, first + 3);
    }
}

void ds_model_build(ObjectModel *model) {
    static const uint8_t sand[3] = { 236, 196, 92 }, dune[3] = { 206, 152, 58 }, sky[3] = { 58, 128, 236 },
                         haze[3] = { 190, 226, 255 }, sun[3] = { 255, 236, 120 }, deep[3] = { 18, 14, 96 },
                         blue[3] = { 66, 74, 214 }, white[3] = { 255, 255, 255 }, black[3] = { 16, 16, 20 };
    /* cos and sin of the angles by which the halves lean out of the vertical: 8 degrees back, 52 forward */
    static const Half top = { 1, 26, -12, 0.990f, -0.139f, 0.139f, 0.990f };
    static const Half bottom = { -1, -14, -8, -0.616f, 0.788f, 0.788f, 0.616f };
    static const Half hinge = { 1, 0, 0, 1, 0, 0, 1 };

    memset(model, 0, ds_model_size());
    B.vertices = (Vertex *) (model + 1);
    B.triangles = (Triangle *) (B.vertices + MAX_VERTICES);
    B.batches = (TriangleBatchInfo *) (B.triangles + MAX_TRIANGLES);
    B.num_vertices = B.num_triangles = B.num_batches = 0;

    /* upper half: the screen shows a beach */
    slab(&top, 372, 24, 400, 44, 52);
    rect(&top, -212, 52, 212, 372, 5, kDark, kDark);
    rect(&top, -184, 74, 184, 170, 10, sand, dune);
    rect(&top, -184, 170, 184, 350, 10, haze, sky);
    disc(&top, 112, 296, 26, 15, sun);
    for (int side = -1; side <= 1; side += 2) { /* speakers */
        for (int i = 0; i < 3; i++) {
            rect(&top, side * 292 - 34, 176 + i * 34, side * 292 + 34, 188 + i * 34, 5, kGroove, kGroove);
        }
    }

    /* hinge */
    for (int i = 0; i < 8; i++) {
        static const float ring[9][2] = { { 1, 0 },  { .707f, .707f },   { 0, 1 },  { -.707f, .707f }, { -1, 0 },
                                          { -.707f, -.707f }, { 0, -1 }, { .707f, -.707f }, { 1, 0 } };
        const float r = 38, *a = ring[i], *b = ring[i + 1]; /* (z, y) */
        int first = room_for(4, 2);
        vertex(&hinge, -300, a[1] * r + 4, a[0] * r - 30, kShell, light(&hinge, 0, a[1], a[0]));
        vertex(&hinge, 300, a[1] * r + 4, a[0] * r - 30, kShell, light(&hinge, 0, a[1], a[0]));
        vertex(&hinge, 300, b[1] * r + 4, b[0] * r - 30, kShell, light(&hinge, 0, b[1], b[0]));
        vertex(&hinge, -300, b[1] * r + 4, b[0] * r - 30, kShell, light(&hinge, 0, b[1], b[0]));
        triangle(first, first + 1, first + 2);
        triangle(first, first + 2, first + 3);
    }

    /* lower half; positive u is left */
    slab(&bottom, 372, 24, 400, 44, 60);
    rect(&bottom, -212, 48, 212, 368, 5, kDark, kDark);
    rect(&bottom, -184, 70, 184, 346, 10, deep, blue);
    for (int i = 0; i < 8; i++) { /* chequered band, like the placeholder on the real one */
        rect(&bottom, -184 + i * 46, 300 + (i & 1) * 23, -138 + i * 46, 323 + (i & 1) * 23, 15, white, white);
    }
    rect(&bottom, 262, 152, 318, 264, 14, kDark, kDark); /* directional pad */
    rect(&bottom, 234, 180, 346, 236, 16, kDark, kDark);
    disc(&bottom, -292, 160, 22, 14, kKey);
    disc(&bottom, -292, 256, 22, 14, kKey);
    disc(&bottom, -244, 208, 22, 14, kKey);
    disc(&bottom, -340, 208, 22, 14, kKey);
    rect(&bottom, -312, 306, -272, 318, 12, black, black); /* start, select */
    rect(&bottom, -312, 336, -272, 348, 12, black, black);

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
    model->unk3C = 82 * DS_MODEL_FINENESS; /* radius */
    model->fileSize = ds_model_size();
}
