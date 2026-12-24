#ifndef GFX_DKR_H
#define GFX_DKR_H
/* Display list interpreter (gfx_dkr.c) and its texture cache (gfx_tex.c). See docs/port/graphics.md. The entry points
 * gfx_init() and gfx_run() are declared in port.h. */
#include <stdint.h>

/* Call when memory that held textures gets new contents: cached textures and texture load lists in it are dropped. */
void gfx_texture_invalidate(void *start, uint32_t size);

typedef struct {
    int batches, triangles, rects;
    int tex_misses;      /* textures sent to VRAM this frame */
    int tex_conversions; /* textures converted from N64 formats this frame */
    int tex_failed;      /* textures that found no room in VRAM: drawn in their average colour */
    int tex_bytes;       /* VRAM of all textures used in this frame */
    int skipped_full;    /* triangle batches left out to keep the polygon list from overflowing */
} GfxStats;
extern GfxStats gfx_stats;

/* ---- between gfx_dkr.c and gfx_tex.c ---- */

/* What a render tile refers to, derived from the texture load commands. */
typedef struct {
    const uint8_t *img;
    uint16_t stride; /* bytes per line */
    uint16_t w, h; /* size - 1 */
    uint8_t fmt, siz;
    uint8_t mask_s, mask_t;
    uint8_t cm_s, cm_t;  /* 1 mirror, 2 clamp */
    uint8_t swapped;     /* halves of 64-bit words in odd lines are swapped */
    uint8_t pad;
    int16_t uls, ult;    /* 10.2 */
} TexDesc;

enum {
    TEXV_OPAQUE = 1, /* texture alpha is ignored */
    TEXV_WHITE = 2,  /* only texture alpha matters */
    TEXV_SCREEN = 4, /* reduced to 4/5 with a box filter, for pictures drawn 1:1 on the N64's screen */
    TEXV_COUNT = 8
};

typedef struct TexEntry {
    TexDesc d;
    uint32_t last_used;
    uint32_t serial;   /* changes when the entry is reused, 0 = free */
    uint32_t teximage; /* TEXIMAGE_PARAM, with the address while resident */
    uint32_t palbase;  /* PLTT_BASE while resident */
    uint8_t *data;     /* converted texels, followed by the palette */
    uint32_t tex_size, pal_size;
    int16_t vram, pal; /* first unit, -1 = none */
    int16_t next;      /* hash chain */
    uint16_t average;  /* BGR555 */
    uint8_t variant;
    uint8_t ramp;      /* 8, 16, 32: colour index is an intensity and the palette comes from tex_ramp(); 0: own palette */
    uint8_t has_alpha;
    uint8_t dead;      /* source is gone; kept only until it is off the screen */
} TexEntry;

void tex_init(void);
void tex_frame_begin(void);
/* Finds or converts the texture and makes sure it will be in VRAM. NULL if that is impossible. */
TexEntry *tex_get(const TexDesc *d, int variant);
int tex_touch(TexEntry *e);
/* The entry with that number, if it is still the same texture and its source still exists. */
TexEntry *tex_entry(int index, uint32_t serial);
int tex_index(const TexEntry *e);
/* Forgets cached 07 lists in this memory (gfx_dkr.c). */
void gfx_tex_lists_invalidate(uintptr_t start, uint32_t size);
/* Palette with n colours between c0 (intensity 0) and c1 (full), as PLTT_BASE. */
uint32_t tex_ramp(uint16_t c0, uint16_t c1, int n);
extern uint32_t tex_frame;

static inline int tex_is_intensity(const TexDesc *d) {
    return d->fmt >= 3; /* IA and I; the game has no colour-indexed textures */
}
#endif
