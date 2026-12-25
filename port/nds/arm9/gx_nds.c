/* The part of gx.h that is not a plain register write: set-up, texture memory and handing over frames.
 *
 * A frame is shown by SWAP_BUFFERS, which the hardware carries out at the start of a vertical blank; it starts to draw 22
 * lines (1.4 ms) later. Texture memory can only be written while it is not mapped to the 3D engine, that is, in this gap.
 * So uploads are queued and copied there by the interrupt handler, and a frame that needs more than one gap can take is
 * held back until the rest fits. The previous frame stays on the screen meanwhile. */
#include <nds.h>

#include "gx.h"
#include "platform_nds.h"
#include "port.h"

#define QUEUE 2048 /* a power of two; at most two entries for each texture of a frame */
/* What DMA surely copies between lines 192 and 213, with reserve for a late interrupt. */
#define BYTES_PER_VBLANK (40 * 1024)
#define LAST_LINE 212
#define CHUNK 4096

typedef struct {
    const uint8_t *src;
    uint32_t dst; /* offset in the LCD mapping of VRAM */
    uint32_t size;
} Upload;

static Upload queue[QUEUE];
static volatile uint32_t head, tail, queued_bytes;
static volatile uint8_t state;
enum {
    BUILDING, /* or idle */
    HELD,     /* finished, but uploads are missing or the last picture has not been shown for long enough */
    SWAPPING  /* SWAP_BUFFERS was sent */
};
static GxFrame next;

static void set_banks(bool texture) {
    if (texture) {
        VRAM_A_CR = VRAM_ENABLE | VRAM_A_TEXTURE_SLOT0;
        VRAM_B_CR = VRAM_ENABLE | VRAM_B_TEXTURE_SLOT1;
        VRAM_C_CR = VRAM_ENABLE | VRAM_C_TEXTURE_SLOT2;
        VRAM_D_CR = VRAM_ENABLE | VRAM_D_TEXTURE_SLOT3;
        VRAM_E_CR = VRAM_ENABLE | VRAM_E_TEX_PALETTE;
        VRAM_F_CR = VRAM_ENABLE | VRAM_F_TEX_PALETTE_SLOT4;
        VRAM_G_CR = VRAM_ENABLE | VRAM_G_TEX_PALETTE_SLOT5;
    } else {
        /* mapped to the LCD controller, A to G follow each other from 0x06800000 */
        VRAM_A_CR = VRAM_ENABLE;
        VRAM_B_CR = VRAM_ENABLE;
        VRAM_C_CR = VRAM_ENABLE;
        VRAM_D_CR = VRAM_ENABLE;
        VRAM_E_CR = VRAM_ENABLE;
        VRAM_F_CR = VRAM_ENABLE;
        VRAM_G_CR = VRAM_ENABLE;
    }
}

static void copy_uploads(bool all) {
    if (tail == head) return;
    set_banks(false);
    while (tail != head) {
        Upload *u = &queue[tail & (QUEUE - 1)];
        uint32_t n = u->size < CHUNK ? u->size : CHUNK;
        /* only between the last visible line and the start of drawing */
        if (!all && (REG_VCOUNT < 192 || REG_VCOUNT >= LAST_LINE)) break;
        dmaCopyWords(0, u->src, (void *) (0x06800000 + u->dst), n);
        u->src += n;
        u->dst += n;
        u->size -= n;
        queued_bytes -= n;
        if (u->size == 0) tail++;
    }
    set_banks(true);
}

static void send_swap(void) {
    state = SWAPPING;
    GFX_FLUSH = GL_TRANS_MANUALSORT;
}

static void set_frame_registers(void) {
    uint32_t control = GL_TEXTURE_2D | GL_BLEND;
    if (next.fog) control |= GL_FOG | (uint32_t) next.fog_shift << 8;
    GFX_CONTROL = control;
    GFX_CLEAR_COLOR = next.clear_color | 31 << 16 | 63u << 24;
    GFX_CLEAR_DEPTH = 0x7FFF;
    GFX_FOG_COLOR = next.fog_color | 31 << 16;
    GFX_FOG_OFFSET = next.fog_offset;
    for (int i = 0; i < 32; i++) GFX_FOG_TABLE[i] = next.fog_table[i];
}

static bool busy(void) {
    return (GFX_STATUS & 1u << 27) != 0;
}

/* A picture stays for two vertical blanks at least. The game may be done with the next one earlier: see thread_block(). */
#define MIN_VBLANKS 2
static uint32_t vblanks, last_swap;

static bool may_swap(void) {
    return queued_bytes <= BYTES_PER_VBLANK && vblanks + 1 - last_swap >= MIN_VBLANKS;
}

static void on_vblank(void) {
    vblanks++;
    if (state == SWAPPING) {
        /* The swap takes 392 cycles from the start of the vertical blank. The engine stays busy for longer if it still
         * had commands to work off: then the swap comes a frame later. */
        for (int i = 0; i < 200 && busy(); i++) {}
        if (!busy()) {
            set_frame_registers();
            copy_uploads(true);
            state = BUILDING;
            last_swap = vblanks;
            return;
        }
    }
    copy_uploads(false);
    if (state == HELD && may_swap()) send_swap();
}

void gx_init(void) {
    powerOn(POWER_ALL_2D | POWER_3D_CORE | POWER_MATRIX);
    lcdMainOnTop();
    videoSetMode(MODE_0_3D);
    GFX_STATUS |= 1 << 15 | 1 << 29; /* acknowledge a matrix stack error, clear the FIFO */
    while (busy()) {}
    set_banks(true);
    next = (GxFrame) { 0 };
    set_frame_registers();
    GFX_FLUSH = GL_TRANS_MANUALSORT;
    while (busy()) {}

    MATRIX_CONTROL = GL_TEXTURE;
    MATRIX_IDENTITY = 0;
    MATRIX_CONTROL = GL_MODELVIEW; /* position and direction matrix */
    MATRIX_IDENTITY = 0;
    MATRIX_CONTROL = GL_PROJECTION; /* holds the complete transformation from now on */
    nds_set_vblank_hook(on_vblank);
}

bool nds_gx_idle(void) {
    return state == BUILDING && !busy();
}

int gx_ready(void) {
    return state == BUILDING;
}

void gx_frame_begin(void) {
    while (state != BUILDING) plat_wait_vblank();
}

void gx_frame_end(const GxFrame *frame) {
    int irq = enterCriticalSection();
    next = *frame;
    if (may_swap()) send_swap();
    else state = HELD;
    leaveCriticalSection(irq);
}

static void upload(uint32_t dst, const void *src, uint32_t size) {
    if (head - tail >= QUEUE) plat_panic("gx: upload queue is full");
    DC_FlushRange(src, size);
    int irq = enterCriticalSection();
    queue[head & (QUEUE - 1)] = (Upload) { src, dst, size };
    head++;
    queued_bytes += size;
    leaveCriticalSection(irq);
}

void gx_upload_tex(uint32_t offset, const void *src, uint32_t size) {
    upload(offset, src, size);
}

void gx_upload_pal(uint32_t offset, const void *src, uint32_t size) {
    upload(GX_TEX_SIZE + offset, src, size); /* bank E comes right after D */
}

int gx_uploads_pending(void) {
    return head != tail;
}
