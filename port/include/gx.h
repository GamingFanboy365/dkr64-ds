#ifndef GX_H
#define GX_H
/* Thin interface to the DS 3D engine. On the DSi (port/nds/arm9/gx_nds.c) the per-vertex part is inline register
 * writes; on the host (port/host/gx_soft.c) it feeds a software model of the same hardware. Values passed here are in
 * the format of the hardware registers, see GBATEK "DS 3D". */
#include <stdint.h>

/* Memory for textures (VRAM A-D as texture slots 0-3) and texture palettes (VRAM E, F, G as slots 0-5). */
#define GX_TEX_SIZE 0x80000
#define GX_PAL_SIZE 0x18000

/* POLYGON_ATTR */
#define GX_POLY_BACK (1 << 6)
#define GX_POLY_FRONT (1 << 7)
#define GX_POLY_XLU_DEPTH (1 << 11) /* translucent pixels update the depth buffer */
#define GX_POLY_FAR_CLIP (1 << 12)
#define GX_POLY_1DOT (1 << 13)
#define GX_POLY_DEPTH_EQUAL (1 << 14)
#define GX_POLY_FOG (1 << 15)
#define GX_POLY_ALPHA(a) ((uint32_t)(a) << 16)
#define GX_POLY_ID(i) ((uint32_t)(i) << 24)

/* TEXIMAGE_PARAM */
#define GX_TEX_REPEAT_S (1 << 16)
#define GX_TEX_REPEAT_T (1 << 17)
#define GX_TEX_FLIP_S (1 << 18)
#define GX_TEX_FLIP_T (1 << 19)
#define GX_TEX_SIZE_S(n) ((uint32_t)(n) << 20) /* 8 << n */
#define GX_TEX_SIZE_T(n) ((uint32_t)(n) << 23)
#define GX_TEX_FORMAT(f) ((uint32_t)(f) << 26)
#define GX_TEX_COLOR0_CLEAR (1u << 29)
enum { GX_FMT_NONE, GX_FMT_A3I5, GX_FMT_PAL4, GX_FMT_PAL16, GX_FMT_PAL256, GX_FMT_4X4, GX_FMT_A5I3, GX_FMT_DIRECT };

enum { GX_TRIANGLES, GX_QUADS };

/* Registers that belong to a whole frame; they take effect together with its polygons. */
typedef struct {
    uint16_t clear_color; /* BGR555 */
    uint8_t fog;          /* 1 = enable */
    uint8_t fog_shift;    /* step = 0x400 >> shift */
    uint16_t fog_color;   /* BGR555 */
    uint16_t fog_offset;  /* 0..0x7FFF */
    uint8_t fog_table[32];
} GxFrame;

void gx_init(void);
/* 1 if the frame handed over last is on its way to the screen, so that gx_frame_begin() will not wait. */
int gx_ready(void);
/* Waits for the previous frame to be swapped in; after this the geometry engine is empty. */
void gx_frame_begin(void);
/* Ends the frame: it is shown from the next vertical blank on which all its uploads fit. */
void gx_frame_end(const GxFrame *frame);
/* Queue a copy to texture or palette memory. It is carried out in a vertical blank before the frame being built is
 * shown. `src` must stay unchanged until gx_uploads_pending() is 0. Sizes and offsets are multiples of 4. */
void gx_upload_tex(uint32_t offset, const void *src, uint32_t size);
void gx_upload_pal(uint32_t offset, const void *src, uint32_t size);
int gx_uploads_pending(void);

#ifdef ARM9
#include <nds/ndstypes.h>
/* Large buffers go behind the first 4 MB, which hold code and must not fill up (docs/port/dsi.md). */
#define GX_FAR_BSS TWL_BSS
#define GX_REG(a) (*(volatile uint32_t *)(0x04000000 + (a)))

/* 16 words, row by row; a vertex is a row vector multiplied from the left. */
#define gx_mtx_word(v) (GX_REG(0x458) = (uint32_t)(v))
#define gx_polyattr(v) (GX_REG(0x4A4) = (v)) /* takes effect at the next gx_begin */
#define gx_teximage(v) (GX_REG(0x4A8) = (v))
#define gx_palbase(v) (GX_REG(0x4AC) = (v)) /* offset / 16, or / 8 for GX_FMT_PAL4 */
#define gx_begin(t) (GX_REG(0x500) = (t))
#define gx_color(c) (GX_REG(0x480) = (c))
#define gx_texcoord(st) (GX_REG(0x488) = (st)) /* 12.4 s | t << 16 */
/* Command and parameters in one burst to the FIFO: a single access to an I/O register costs 16 cycles, a further word of a
 * burst 4. According to GBATEK a burst must not hold more than one command. */
static inline __attribute__((always_inline)) void gx_vertex(uint32_t xy, uint32_t z) {
    register uint32_t command asm("r1") = 0x23, a asm("r2") = xy, b asm("r3") = z;
    asm volatile("stmia %0, {%1, %2, %3}" : : "r"(0x04000400), "r"(command), "r"(a), "r"(b) : "memory");
}
/* x1 | y1 << 8 | x2 << 16 | y2 << 24, inclusive, y counted from the bottom */
#define gx_viewport(v) (GX_REG(0x580) = (v))
/* Polygons stored so far. Lags behind by what is still in the FIFO. */
#define gx_polygon_count() (GX_REG(0x604) & 0xFFF)
#else
#define ITCM_CODE
#define DTCM_BSS
#define DTCM_DATA
#define GX_FAR_BSS

void gx_mtx_word(int32_t v);
void gx_polyattr(uint32_t v);
void gx_teximage(uint32_t v);
void gx_palbase(uint32_t v);
void gx_begin(int type);
void gx_color(uint32_t bgr555);
void gx_texcoord(uint32_t st);
void gx_vertex(uint32_t xy, uint32_t z);
void gx_viewport(uint32_t v);
int gx_polygon_count(void);

/* The finished frame (port/host/gx_soft.c). */
typedef struct {
    int polygons, vertices; /* stored after clipping and culling; limits 2048 and 6144 */
    int submitted;          /* polygons sent */
    int dropped;            /* polygons lost to the limits */
    int uploads, upload_bytes;
    int max_line_pixels;    /* most polygon pixels in one scanline: a measure of the rendering load */
} GxStats;
/* 256 x 192 pixels, 3 bytes each. */
const uint8_t *gx_soft_frame(void);
const GxStats *gx_soft_stats(void);
int gx_soft_png(const char *path);
/* A second 256 x 192 picture that gx_soft_png() puts below the frame, or NULL. */
void gx_soft_set_bottom(const uint8_t *rgb);
#endif

#endif
