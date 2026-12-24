/* Test program: reads a converted asset image through the game's structs on a 32-bit little-endian host
   and writes what it finds as s32 values. test_convert_assets.py compares them with the ROM.

   dump_assets <image> <section>

   Unpacking uses the game's gzip.c and places compressed data where the game's loaders do. With PORT_INFLATE the
   decoder is the port's; otherwise a simple one that measures how close the output gets to the unread input. */
#include "types.h"
#include "structs.h"
#include "asset_enums.h"
#include "level_object_entries.h"
#include "font.h"
#include "gzip.h"
#include "lights.h"
#include "objects.h"
#include "particles.h"
#include "racer.h"
#include "textures_sprites.h"

/* game/include/libc hides the headers of the host, so its functions are declared here. */
typedef struct _IO_FILE FILE;
extern FILE *stdout, *stderr;
FILE *fopen(const char *, const char *);
int fseek(FILE *, long, int);
long ftell(FILE *);
size_t fread(void *, size_t, size_t, FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *);
int fprintf(FILE *, const char *, ...);
void exit(int);
void *memalign(size_t, size_t);
void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);
int strcmp(const char *, const char *);
size_t strlen(const char *);

#undef assert
#define assert(x) ((x) ? (void) 0 : (fprintf(stderr, "%s:%d: %s", __FILE__, __LINE__, #x), exit(1)))

/* From objects.c, passed in by the test: decrypt_magic_codes. */
#include "decrypt_magic_codes.inc"


AIBehaviourTable *keep_ai; RacerShieldGfx *keep_shield; Object_Boost *keep_boost; TTGhostTable *keep_ghosts;
MiscAssetObjectHeader24 *keep_light; PulsatingLightData *keep_pulse; LevelObjectEntry *keep_entry; LevelObjectEntry_Boost2 *keep_boost2; SpriteAsset *keep_sprite;
ParticleBehaviour *keep_behaviour; ParticleDescriptor *keep_particle; FontData *keep_font; ColorLoopEntry *keep_loop;
GhostHeader *keep_ghost; GhostNode *keep_node; CollisionFacetPlanes *keep_facets; BspTreeNode *keep_bsp;
LevelModelSegmentBoundingBox *keep_box; ObjHeaderParticleEntry *keep_particles; LevelModel *keep_level;
LevelHeader *keep_header; ObjectHeader *keep_object; ObjectModel *keep_model; LevelHeader_70 *keep_colours;
ObjectHeader24 *keep_24; TextureHeader *keep_texture;
enum BehaviourProbe { PROBE = BHV_RACER };

static u8 *image;

static u8 *bank(s32 n) {
    u32 *lut = (u32 *) image;
    return image + 4 * (lut[0] + 2) + lut[1 + n];
}

static void out(s32 v) {
    fwrite(&v, 4, 1, stdout);
}

static void out_f(f32 v) {
    fwrite(&v, 4, 1, stdout);
}

static void out_bytes(void *data, s32 size) {
    static u8 zero[4];
    fwrite(data, 1, size, stdout);
    fwrite(zero, 1, -size & 3, stdout);
}

static s32 count_entries(s32 *table) {
    s32 n = 0;
    while (table[n] != -1) {
        n++;
    }
    return n - 1;
}

/* ------------------------------------------------------------------ inflate */

extern huft *gHuftTable;
extern s32 gHuftTablePos;
#define HUFTS (0x2800 / sizeof(huft)) /* gzip_init */
extern u8 *gzip_inflate_input, *gzip_inflate_output;
extern u32 gzip_bit_buffer, gzip_num_bits;
#define input gzip_inflate_input
#define output gzip_inflate_output
#define bits gzip_bit_buffer
#define num_bits gzip_num_bits
static u8 *output_start, *input_end;
static s32 most_hufts, gap;

void *mempool_alloc_safe(s32 size, UNUSED u32 tag) {
    return memset(memalign(16, size), 0, size);
}
s32 asset_load(UNUSED u32 a, UNUSED u32 b, UNUSED s32 c, UNUSED s32 d) {
    exit(2);
}

#ifndef PORT_INFLATE /* a decoder that reads as few bytes as possible, and measures */
static u32 need(u32 n) {
    while (num_bits < n) {
        bits |= *input++ << num_bits;
        num_bits += 8;
    }
    return bits & ((1u << n) - 1);
}
static u32 take(u32 n) {
    u32 v = need(n);
    bits >>= n;
    num_bits -= n;
    return v;
}
static void put(u8 v) {
    *output++ = v;
    if (input < input_end && input - output < gap) {
        gap = input - output; /* unread input starts at `input` */
    }
}

static u16 length_base[] = { 3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27, 31,
                             35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258, 0,  0 };
static u8 length_bits[] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0, 99, 99 };
static u16 dist_base[] = { 1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                           193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static u8 dist_bits[] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static huft *decode(huft *table, u32 size) {
    huft *t = table + need(size);
    while (t->e > 16) {
        assert(t->e != 99);
        take(t->b);
        t = t->v.t + need(t->e - 16);
    }
    take(t->b);
    return t;
}

/* gzip_inflate_block, _stored, _fixed, _dynamic and _codes from hasm/gzip_asm.s */
s32 gzip_inflate_block(void) {
    u32 ll[288 + 32], i, n, last = take(1), type = take(2), nl = 288, nd = 30;
    s32 bl = 7, bd = 5;
    huft *tl, *td, *t;
    static u8 order[] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

    gHuftTablePos = 0;
    if (type == 0) {
        take(num_bits & 7);
        n = take(16);
        assert((take(16) ^ 0xFFFF) == n);
        while (n--) {
            put(take(8));
        }
        return !last;
    }
    if (type == 1) {
        for (i = 0; i < 288; i++) {
            ll[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        }
        gzip_huft_build(ll, 288, 257, length_base, (u16 *) length_bits, &tl, &bl);
        for (i = 0; i < 30; i++) {
            ll[i] = 5;
        }
        gzip_huft_build(ll, 30, 0, dist_base, (u16 *) dist_bits, &td, &bd);
    } else {
        nl = take(5) + 257;
        nd = take(5) + 1;
        n = take(4) + 4;
        for (i = 0; i < 19; i++) {
            ll[order[i]] = i < n ? take(3) : 0;
        }
        gzip_huft_build(ll, 19, 19, NULL, NULL, &tl, &bl);
        for (i = 0; i < nl + nd;) {
            t = decode(tl, bl);
            if (t->v.n < 16) {
                ll[i++] = t->v.n;
            } else {
                u32 v = t->v.n == 16 ? ll[i - 1] : 0;
                n = t->v.n == 16 ? 3 + take(2) : t->v.n == 17 ? 3 + take(3) : 11 + take(7);
                while (n--) {
                    ll[i++] = v;
                }
            }
        }
        bl = 9;
        gzip_huft_build(ll, nl, 257, length_base, (u16 *) length_bits, &tl, &bl);
        bd = 6;
        gzip_huft_build(ll + nl, nd, 0, dist_base, (u16 *) dist_bits, &td, &bd);
    }
    if (gHuftTablePos > most_hufts) {
        most_hufts = gHuftTablePos;
    }
    while (TRUE) {
        t = decode(tl, bl);
        if (t->e == 16) {
            put(t->v.n);
        } else if (t->e == 15) {
            return !last;
        } else {
            n = t->v.n + take(t->e);
            t = decode(td, bd);
            i = t->v.n + take(t->e);
            assert((s32) i <= output - output_start);
            while (n--) {
                put(output[-(s32) i]);
            }
        }
    }
}

#endif

static void inflate_at(u8 *entry, u8 *end, u8 *to) {
    s32 full = byteswap32(entry);

    assert(entry[4] == 9);
    input_end = end;
    output_start = to;
    gzip_inflate(entry, to);
    assert(output - to == full);
}

/* Unpack in place like the game: the entry ends `slack` bytes after the output. */
static void *unpack(u8 *entry, s32 size, s32 capacity, s32 slack) {
    s32 full = byteswap32(entry);
    u8 *buffer, *start;

    if (capacity == 0) {
        capacity = full + slack;
    }
    buffer = memalign(16, capacity + 16);
    memset(buffer, 0xA5, capacity + 16);
    start = buffer + capacity - size;
    if (slack == 0) {
        start -= (u32) start % 16; /* generate_track */
    }
    memcpy(start, entry, size);
    inflate_at(start, start + size, buffer);
    return buffer;
}

#define TO_POINTER(base, field) ((field) = (void *) ((u8 *) (base) + (u32) (field)))

/* ------------------------------------------------------------------ sections */

static void textures(s32 data, s32 table) {
    s32 *offsets = (s32 *) bank(table), n = count_entries(offsets), i, f, frames, full;

    out(n);
    for (i = 0; i < n; i++) {
        u8 *entry = bank(data) + offsets[i];
        s32 size = offsets[i + 1] - offsets[i];
        TempTexHeader *temp = (TempTexHeader *) entry;
        TextureHeader *tex;

        if (temp->header.isCompressed) {
            /* load_texture: the whole entry with its raw header is placed, rounded down to 16 bytes */
            full = byteswap32((u8 *) &temp->uncompressedSize);
            tex = memalign(16, full + 0x40);
            {
                u8 *start = (u8 *) (((u32) tex + full + 0x20 - size) & ~15);
                memcpy(start, entry, size);
                inflate_at(start + 0x20, start + size, (u8 *) tex);
            }
        } else {
            full = size;
            tex = memalign(16, size);
            memcpy(tex, entry, size);
        }
        frames = temp->header.numOfTextures >> 8;
        out(frames);
        out(full);
        for (f = 0; f < frames; f++) {
            TextureHeader *t = tex;
            s32 step = f + 1 < frames ? t->textureSize : full;
            out(t->width), out(t->height), out(t->format & 15), out((u8) t->format >> 4);
            out(t->posX), out(t->posY), out((u16) t->flags), out(t->frameAdvanceDelay);
            out(t->numOfTextures >> 8), out(t->textureSize);
            out_bytes((u8 *) t + 0x20, step - 0x20);
            full -= step;
            tex = (TextureHeader *) ((u8 *) tex + step);
        }
        /* never freed: the program ends soon */
    }
}

static void level_headers(void) {
    s32 *offsets = (s32 *) bank(ASSET_LEVEL_HEADERS_TABLE), n = count_entries(offsets), i;

    out(n);
    for (i = 0; i < n; i++) {
        LevelHeader *h = (LevelHeader *) (bank(ASSET_LEVEL_HEADERS) + offsets[i]);
        out(h->world), out(h->race_type), out(h->laps), out(h->vehicle), out(h->available_vehicles);
        out(h->geometry), out(h->collectables), out(h->unkBA), out(h->skybox), out(h->music), out(h->instruments);
        out(h->fogNear), out(h->fogFar), out(h->fogR), out(h->fogG), out(h->fogB);
        out(h->weatherEnable), out(h->cameraFOV), out(h->bossRaceID);
    }
}

static void object_headers(void) {
    s32 *offsets = (s32 *) bank(ASSET_OBJECT_HEADERS_TABLE), n = count_entries(offsets), i, j;

    out(n);
    for (i = 0; i < n; i++) {
        ObjectHeader *h = (ObjectHeader *) (bank(ASSET_OBJECTS) + offsets[i]);
        s32 *ids = (s32 *) ((u8 *) h + (u32) h->modelIds);
        out(h->behaviorId), out(h->modelType), out_f(h->scale), out(h->drawDistance), out(h->numberOfModelIds);
        for (j = 0; j < h->numberOfModelIds; j++) {
            out(ids[j]);
        }
    }
}

static void object_maps(void) {
    s32 *offsets = (s32 *) bank(ASSET_LEVEL_OBJECT_MAPS_TABLE), n = count_entries(offsets), i, pos, size;

    out(n);
    for (i = 0; i < n; i++) {
        u8 *map;
        if (offsets[i] == offsets[i + 1]) {
            out(-1);
            continue;
        }
        map = unpack(bank(ASSET_LEVEL_OBJECT_MAPS) + offsets[i], offsets[i + 1] - offsets[i], 0, 0x20);
        out(size = *(s32 *) map);
        for (pos = 0; pos < size;) {
            LevelObjectEntryCommon *e = (LevelObjectEntryCommon *) (map + 0x10 + pos);
            out(e->objectID | (e->size & 0x80) << 1), out(e->size & 0x3F), out(e->x), out(e->y), out(e->z);
            pos += e->size & 0x3F;
        }
    }
}

static void mesh(Vertex *v, s32 nv, Triangle *t, s32 nt, TriangleBatchInfo *b, s32 nb) {
    s32 i;

    out(nv);
    for (i = 0; i < nv; i++) {
        out(v[i].x), out(v[i].y), out(v[i].z), out(v[i].r), out(v[i].g), out(v[i].b), out(v[i].a);
    }
    out(nt);
    for (i = 0; i < nt; i++) {
        out(t[i].flags), out(t[i].vi0), out(t[i].vi1), out(t[i].vi2);
        out(t[i].uv0.u), out(t[i].uv0.v), out(t[i].uv1.u), out(t[i].uv1.v), out(t[i].uv2.u), out(t[i].uv2.v);
    }
    out(nb);
    for (i = 0; i < nb; i++) {
        out(b[i].textureIndex), out(b[i].vertOverride), out(b[i].verticesOffset), out(b[i + 1].verticesOffset);
        out(b[i].facesOffset), out(b[i + 1].facesOffset), out(b[i].miscData), out(b[i].texOffset), out(b[i].flags);
    }
}

static void level_models(void) {
    s32 *offsets = (s32 *) bank(ASSET_LEVEL_MODELS_TABLE), n = count_entries(offsets), i, j, k, l;

    out(n);
    for (i = 0; i < n; i++) {
        LevelModel *m = unpack(bank(ASSET_LEVEL_MODELS) + offsets[i], offsets[i + 1] - offsets[i], 0x82A00, 0);
        TO_POINTER(m, m->textures), TO_POINTER(m, m->segments), TO_POINTER(m, m->segmentsBoundingBoxes);
        out(m->numberOfTextures);
        for (j = 0; j < m->numberOfTextures; j++) {
            out((s32) m->textures[j].texture), out(m->textures[j].surfaceType);
        }
        out(m->minimapSpriteIndex), out(m->minimapRotation), out_f(m->minimapXScale), out_f(m->minimapYScale);
        out(m->minimapOffsetXAdv1), out(m->minimapOffsetYAdv1), out(m->minimapOffsetXAdv2), out(m->minimapOffsetYAdv2);
        out(m->minimapColor);
        out(m->lowerXBounds), out(m->upperXBounds), out(m->lowerYBounds), out(m->upperYBounds);
        out(m->lowerZBounds), out(m->upperZBounds);
        out(m->numberOfSegments);
        for (j = 0; j < m->numberOfSegments; j++) {
            LevelModelSegment *s = &m->segments[j];
            LevelModelSegmentBoundingBox *box = &m->segmentsBoundingBoxes[j];
            out(box->x1), out(box->y1), out(box->z1), out(box->x2), out(box->y2), out(box->z2);
            out(s->numberofOpaqueBatches);
            TO_POINTER(m, s->vertices), TO_POINTER(m, s->triangles), TO_POINTER(m, s->batches);
            for (k = 0; k < s->numberOfBatches; k++) { /* end of generate_track */
                for (l = s->batches[k].verticesOffset; l < s->batches[k + 1].verticesOffset; l++) {
                    Vertex *v = &s->vertices[l];
                    if (v->r == 1 && v->g == 1) {
                        v->a = v->b;
                        v->r = v->g = v->b = 0x80;
                        s->batches[k].flags |= 0x08000000;
                    }
                }
            }
            mesh(s->vertices, s->numberOfVertices, s->triangles, s->numberOfTriangles, s->batches, s->numberOfBatches);
        }
    }
}

static void object_models(void) {
    s32 *offsets = (s32 *) bank(ASSET_OBJECT_MODELS_TABLE), n = count_entries(offsets), i, j;

    out(n);
    for (i = 0; i < n; i++) {
        ObjectModel *m = unpack(bank(ASSET_OBJECT_MODELS) + offsets[i], offsets[i + 1] - offsets[i], 0, 0x80);
        s16 *slots;
        TO_POINTER(m, m->textures), TO_POINTER(m, m->vertices), TO_POINTER(m, m->triangles), TO_POINTER(m, m->batches);
        TO_POINTER(m, m->attachPoints), TO_POINTER(m, m->collisionSpheres), TO_POINTER(m, m->animatedVertexIndices);
        out(m->numberOfTextures);
        for (j = 0; j < m->numberOfTextures; j++) {
            out((s32) m->textures[j].texture), out(m->textures[j].surfaceType);
        }
        mesh(m->vertices, m->numberOfVertices, m->triangles, m->numberOfTriangles, m->batches, m->numberOfBatches);
        out_f(m->unk3C);
        out(m->numberOfAttachPoints);
        for (j = 0; j < m->numberOfAttachPoints; j++) {
            out(m->attachPoints[j]);
        }
        out(m->collisionSpheresSize);
        for (j = 0; j < m->collisionSpheresSize; j++) {
            out(m->collisionSpheres[j]);
        }
        out(m->numberOfAnimatedVertices);
        slots = (s16 *) m->animatedVertexIndices; /* obj_animate reads them with lh */
        for (j = 0; m->numberOfAnimatedVertices && j < m->numberOfVertices; j++) {
            out(slots[j]);
        }
    }
}

static void animations(void) {
    s16 *first = (s16 *) bank(ASSET_ANIMATION_IDS);
    s32 *offsets = (s32 *) bank(ASSET_OBJECT_ANIMATIONS_TABLE), *models = (s32 *) bank(ASSET_OBJECT_MODELS_TABLE);
    s32 n = count_entries(models), i, j, k, a, slots;

    for (i = 0; i < n; i++) {
        ObjectModel *m = unpack(bank(ASSET_OBJECT_MODELS) + models[i], models[i + 1] - models[i], 0, 0x80);
        slots = m->numberOfAnimatedVertices;
        for (a = first[i]; a < first[i + 1]; a++) {
            s32 *anim = unpack(bank(ASSET_OBJECT_ANIMATIONS) + offsets[a], offsets[a + 1] - offsets[a], 0, 0x80);
            s32 length = *anim++;
            s16 *sum = (s16 *) ((u8 *) anim + 12), head[6];
            s8 *next = (s8 *) (sum + slots * 3);
            out(length);
            memcpy(head, anim, 12);
            for (k = 0; k < length; k++) {
                if (k) {
                    memcpy(head, next, 12); /* may be at an odd address */
                    next += 12;
                    for (j = 0; j < slots * 3; j++) {
                        sum[j] += *next++;
                    }
                }
                out(head[0]), out(head[1]), out(head[2]), out(head[5]);
                for (j = 0; j < slots * 3; j++) {
                    out(sum[j]);
                }
            }
        }
    }
}

static void particles(void) {
    s32 *offsets = (s32 *) bank(ASSET_PARTICLES_TABLE), n = count_entries(offsets), i;

    for (i = 0; i < n; i++) {
        ParticleDescriptor *p = (ParticleDescriptor *) (bank(ASSET_PARTICLES) + offsets[i]);
        out(p->kind), out(p->flags), out(p->lifeTimeRange), out(p->lineOrientation), out(p->line_unused_B);
        out(p->unused_point_field), out(p->colour.word), out(p->colour.r);
    }
}

static void cheats(void) {
    s32 *table = (s32 *) bank(ASSET_MISC_TABLE), *misc = (s32 *) bank(ASSET_MISC), i, n;
    s32 size = (table[ASSET_MISC_TITLE_SCREEN_DEMO_IDS] - table[ASSET_MISC_MAGIC_CODES]) * 4;
    u16 *data = (u16 *) &misc[table[ASSET_MISC_MAGIC_CODES]];

    decrypt_magic_codes((s32 *) data, size);
    out(n = data[0]);
    for (i = 0; i < n * 3; i++) {
        char *string = (char *) data + data[1 + i];
        out(strlen(string));
        out_bytes(string, strlen(string));
    }
}

int main(s32 argc, char **argv) {
    FILE *f;
    s32 size;

    assert(argc == 3);
    f = fopen(argv[1], "rb");
    assert(f);
    fseek(f, 0, 2);
    size = ftell(f);
    fseek(f, 0, 0);
    image = memalign(16, size);
    assert(fread(image, 1, size, f) == (size_t) size);
    gzip_init();
    gap = 0x7FFFFFFF;

#define SECTION(name, call)             \
    if (strcmp(argv[2], name) == 0) {   \
        call;                           \
    }
    SECTION("textures_3d", textures(ASSET_TEXTURES_3D, ASSET_TEXTURES_3D_TABLE));
    SECTION("textures_2d", textures(ASSET_TEXTURES_2D, ASSET_TEXTURES_2D_TABLE));
    SECTION("level_headers", level_headers());
    SECTION("object_headers", object_headers());
    SECTION("object_maps", object_maps());
    SECTION("level_models", level_models());
    SECTION("object_models", object_models());
    SECTION("animations", animations());
    SECTION("particles", particles());
    SECTION("cheats", cheats());
    fprintf(stderr, "%d %d %d", most_hufts, (s32) HUFTS, gap);
    return 0;
}
