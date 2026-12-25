/* Texture cache: converts N64 textures to DS formats and manages texture memory. */
#include "gfx_dkr.h"
#include "gx.h"
#include "bottom_screen.h"

/* the game's own headers of these names leave some out */
#include <stdlib.h>
#include <string.h>
void *malloc(size_t);
void free(void *);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);

#define NUM_TEX 1024
#define HASH 512
#define TEX_UNIT 512
#define TEX_UNITS (GX_TEX_SIZE / TEX_UNIT)
#define PAL_UNIT 32
#define PAL_UNITS (GX_PAL_SIZE / PAL_UNIT)
#define NUM_RAMP 128 /* at the start of palette memory, 64 bytes each */
#define RAMP_UNITS (NUM_RAMP * 64 / PAL_UNIT)
#define MAX_TEXELS 8192 /* TMEM holds 4 KB, so this many with 4 bits */

GfxStats gfx_stats;
uint32_t tex_frame;

static GX_FAR_BSS TexEntry entries[NUM_TEX];
static int16_t hash_head[HASH];
static uint32_t next_serial;
static int num_dead;
static uint16_t tex_owner[TEX_UNITS], pal_owner[PAL_UNITS]; /* entry + 1, 0 = free */
static int tex_rover, pal_rover;

static struct {
    uint32_t key, last_used;
    uint8_t n;
} ramps[NUM_RAMP];
static uint16_t ramp_data[NUM_RAMP][32] __attribute__((aligned(32)));

/* Used by the frame being built or the one on the screen. */
static inline int in_use(uint32_t last_used) {
    return last_used + 1 >= tex_frame;
}

/* ---------------------------------------------------------------- memory */

static void release_units(uint16_t *owner, int first, int count) {
    memset(owner + first, 0, count * sizeof *owner);
}
static int units(uint32_t size, int unit) {
    return (size + unit - 1) / unit;
}

static void evict(TexEntry *e) {
    if (e->vram >= 0) release_units(tex_owner, e->vram, units(e->tex_size, TEX_UNIT));
    if (e->pal >= 0) release_units(pal_owner, e->pal, units(e->pal_size, PAL_UNIT));
    e->vram = e->pal = -1;
}

/* Finds `count` free units in a row, if necessary by evicting the least recently used textures in the way. */
static int allocate(uint16_t *owner, int total, int first, int count, int *rover, int id) {
    int pos = *rover, run = 0;
    if (pos < first || pos >= total) pos = first;
    for (int scanned = 0; scanned < total - first + count; scanned++, pos++) {
        if (pos == total) pos = first, run = 0;
        run = owner[pos] ? 0 : run + 1;
        if (run == count) {
            pos++;
            goto found;
        }
    }
    /* No gap. Take the window whose most recently used texture is the oldest. */
    int best = -1;
    uint32_t best_age = 0;
    for (int start = first; start + count <= total;) {
        uint32_t newest = 0;
        int i, last = start;
        for (i = start; i < start + count; i++) {
            if (!owner[i]) continue;
            uint32_t used = entries[owner[i] - 1].last_used;
            if (in_use(used)) break;
            if (used > newest) newest = used;
            last = i;
        }
        if (i < start + count) {
            start = i + 1;
            continue;
        }
        if (best < 0 || newest < best_age) best = start, best_age = newest;
        start = last + 1 > start ? last + 1 : start + 1;
    }
    if (best < 0) return -1;
    for (int i = best; i < best + count; i++)
        if (owner[i]) evict(&entries[owner[i] - 1]);
    pos = best + count;
found:
    *rover = pos;
    for (int i = pos - count; i < pos; i++) owner[i] = id;
    return pos - count;
}

/* ---------------------------------------------------------------- conversion */

static GX_FAR_BSS uint8_t texels[MAX_TEXELS][4]; /* RGBA, or intensity in the first byte */
static GX_FAR_BSS uint16_t color_index[32768];   /* scratch: 1 + position in the colour list, zero between conversions */
typedef struct {
    uint16_t c, count;
} Color;
static GX_FAR_BSS Color colors[MAX_TEXELS];

static void decode(const TexDesc *d, int cw, int ch) {
    int w = d->w + 1, h = d->h + 1;
    int flip = !d->swapped ? 0 : d->siz == 3 ? 8 : 4;
    uint8_t *out = texels[0];
    for (int y = 0; y < ch; y++) {
        const uint8_t *line = d->img + (y < h ? y : h - 1) * d->stride;
        int f = y & 1 ? flip : 0;
        for (int x = 0; x < cw; x++, out += 4) {
            int sx = x < w ? x : w - 1, v, i, a;
            switch (d->siz) {
                case 3:
                    memcpy(out, line + ((sx * 4) ^ f), 4);
                    continue;
                case 2:
                    v = (sx * 2) ^ f;
                    v = line[v] << 8 | line[v + 1];
                    if (d->fmt == 0) {
                        int r = v >> 11, g = v >> 6 & 31, b = v >> 1 & 31;
                        out[0] = r << 3 | r >> 2, out[1] = g << 3 | g >> 2, out[2] = b << 3 | b >> 2;
                        out[3] = v & 1 ? 255 : 0;
                        continue;
                    }
                    i = v >> 8, a = v & 255;
                    break;
                case 1:
                    v = line[sx ^ f];
                    if (d->fmt == 3) i = (v >> 4) * 17, a = (v & 15) * 17;
                    else i = a = v;
                    break;
                default:
                    v = line[(sx >> 1) ^ f] >> (sx & 1 ? 0 : 4) & 15;
                    if (d->fmt == 3) i = (v >> 1) * 73 >> 1, a = v & 1 ? 255 : 0;
                    else i = a = v * 17;
                    break;
            }
            out[0] = i;
            out[3] = a;
        }
    }
}

/* Reduces the decoded picture to 4/5 in place. Colours are weighted with their alpha. */
static void shrink(int cw, int ch, int nw, int nh, int binary_alpha) {
    static GX_FAR_BSS uint8_t copy[MAX_TEXELS][4];
    memcpy(copy, texels, cw * ch * 4);
    uint8_t *out = texels[0];
    for (int y = 0; y < nh; y++) {
        /* output pixel y covers 5y/4 to 5(y+1)/4: weights in quarters */
        int y0 = y * 5 >> 2, wy = 4 - (y * 5 & 3), y1 = y0 + 1 < ch ? y0 + 1 : ch - 1;
        for (int x = 0; x < nw; x++, out += 4) {
            int x0 = x * 5 >> 2, wx = 4 - (x * 5 & 3), x1 = x0 + 1 < cw ? x0 + 1 : cw - 1;
            const uint8_t *p[4] = { copy[y0 * cw + x0], copy[y0 * cw + x1], copy[y1 * cw + x0], copy[y1 * cw + x1] };
            int m[4] = { wx * wy, (5 - wx) * wy, wx * (5 - wy), (5 - wx) * (5 - wy) };
            int a = 0, c[3] = { 0, 0, 0 };
            for (int i = 0; i < 4; i++) {
                int wa = m[i] * p[i][3];
                a += wa;
                for (int k = 0; k < 3; k++) c[k] += wa * p[i][k];
            }
            for (int k = 0; k < 3; k++) out[k] = a ? c[k] / a : copy[y0 * cw + x0][k];
            a /= 25;
            out[3] = binary_alpha ? (a >= 128 ? 255 : 0) : a;
        }
    }
}

static inline int to555(const uint8_t *p) {
    return p[0] >> 3 | p[1] >> 3 << 5 | p[2] >> 3 << 10;
}

/* Lists the distinct colours of all visible texels; color_index maps a colour to its place + 1. */
static int count_colors(int n, int ignore_alpha) {
    int num = 0;
    for (int i = 0; i < n; i++) {
        if (!ignore_alpha && texels[i][3] < 8) continue;
        int c = to555(texels[i]);
        if (!color_index[c]) {
            colors[num].c = c;
            colors[num].count = 0;
            color_index[c] = ++num;
        }
        colors[color_index[c] - 1].count++;
    }
    return num;
}

typedef struct {
    uint16_t start, len;
    uint32_t weight;
    uint8_t shift, range; /* widest channel */
} Box;

static void measure(Box *b) {
    unsigned r0 = 0x1F, g0 = 0x3E0, b0 = 0x7C00, r1 = 0, g1 = 0, b1 = 0;
    uint32_t weight = 0;
    for (const Color *p = colors + b->start, *end = p + b->len; p < end; p++) {
        unsigned c = p->c, v = c & 0x1F;
        weight += p->count;
        if (v < r0) r0 = v;
        if (v > r1) r1 = v;
        v = c & 0x3E0;
        if (v < g0) g0 = v;
        if (v > g1) g1 = v;
        v = c & 0x7C00;
        if (v < b0) b0 = v;
        if (v > b1) b1 = v;
    }
    b->weight = weight;
    r1 -= r0, g1 = (g1 - g0) >> 5, b1 = (b1 - b0) >> 10;
    b->range = r1, b->shift = 0;
    if (g1 > b->range) b->range = g1, b->shift = 5;
    if (b1 > b->range) b->range = b1, b->shift = 10;
}

/* The order in which boxes are cut: the highest score first, then the lowest number. At most 8192 * 31 * 31 << 8. */
static uint32_t box_key(const Box *b, int number) {
    return (b->weight * b->range * b->range) << 8 | (255 - number);
}

/* Reduces the colour list to at most `max` (median cut), fills the palette and makes color_index map to palette
 * entry + 1. Returns the number of palette entries. */
static int make_palette(int num, int max, uint16_t *pal) {
    static Box box[256];
    static GX_FAR_BSS Color sorted[MAX_TEXELS];
    uint32_t heap[257]; /* from 1 on, the largest key first */
    int boxes = 1;
    if (num <= max) {
        for (int i = 0; i < num; i++) pal[i] = colors[i].c;
        return num;
    }
    box[0].start = 0;
    box[0].len = num;
    measure(&box[0]);
    heap[1] = box_key(&box[0], 0);
    while (boxes < max) {
        if (heap[1] < 256) break; /* score 0: every box has a single colour */
        /* counting sort along the widest channel, then cut where half of the texels are */
        int number = 255 - (heap[1] & 255), len, shift;
        Box *b = &box[number], *c = &box[boxes];
        Color *list = colors + b->start;
        len = b->len, shift = b->shift;
        if (len > 2) {
            uint16_t at[33] = { 0 };
            for (int i = 0; i < len; i++) at[(list[i].c >> shift & 31) + 1]++;
            for (int i = 0, sum = 0; i < 32; i++) at[i] = sum += at[i];
            for (int i = 0; i < len; i++) sorted[at[list[i].c >> shift & 31]++] = list[i];
            memcpy(list, sorted, len * sizeof *sorted);
        } else if ((list[0].c >> shift & 31) > (list[1].c >> shift & 31)) {
            Color swap = list[0];
            list[0] = list[1], list[1] = swap;
        }
        uint32_t sum = list[0].count, half = b->weight / 2;
        int cut = 1;
        while (cut < len - 1 && sum + list[cut].count / 2 < half) sum += list[cut++].count;
        c->start = b->start + cut;
        c->len = len - cut;
        b->len = cut;
        measure(b);
        measure(c);
        /* the cut box moves down, the new one up from the end */
        uint32_t key = box_key(b, number);
        int at = 1;
        for (int child; (child = at * 2) <= boxes; at = child) {
            if (child < boxes && heap[child + 1] > heap[child]) child++;
            if (heap[child] <= key) break;
            heap[at] = heap[child];
        }
        heap[at] = key;
        key = box_key(c, boxes);
        for (at = ++boxes; at > 1 && heap[at / 2] < key; at /= 2) heap[at] = heap[at / 2];
        heap[at] = key;
    }
    for (int i = 0; i < boxes; i++) {
        uint32_t c[3] = { 0, 0, 0 }, w = box[i].weight;
        for (int j = box[i].start; j < box[i].start + box[i].len; j++) {
            for (int k = 0; k < 3; k++) c[k] += (colors[j].c >> (5 * k) & 31) * colors[j].count;
            color_index[colors[j].c] = i + 1;
        }
        pal[i] = (c[0] + w / 2) / w | (c[1] + w / 2) / w << 5 | (c[2] + w / 2) / w << 10;
    }
    return boxes;
}

static int log2_size(int n) {
    int s = 0;
    while ((8 << s) < n) s++;
    return s;
}

static uint32_t texture_flags(const TexDesc *d, int wrap_s, int wrap_t, int cw, int ch, int clear, int format) {
    uint32_t flags = GX_TEX_SIZE_S(log2_size(cw)) | GX_TEX_SIZE_T(log2_size(ch)) | GX_TEX_FORMAT(format);
    if (clear) flags |= GX_TEX_COLOR0_CLEAR;
    /* a size below 8 is unfolded, mirroring included */
    if (wrap_s) flags |= GX_TEX_REPEAT_S | (d->cm_s & 1 && cw >= 8 ? GX_TEX_FLIP_S : 0);
    if (wrap_t) flags |= GX_TEX_REPEAT_T | (d->cm_t & 1 && ch >= 8 ? GX_TEX_FLIP_T : 0);
    return flags;
}

/* convert() for 16 bit colours as they are, which is what most textures have: the same result in a fraction of the time.
 * Textures are converted when they are first drawn, so this decides how long the game stops then. Returns 0 without memory
 * and -1 if the texture needs convert(). */
static int convert_rgba16(TexEntry *e, int cw, int ch, int wrap_s, int wrap_t) {
    static GX_FAR_BSS uint16_t direct[MAX_TEXELS]; /* BGR555, with bit 15 for a transparent texel */
    const TexDesc *d = &e->d;
    int w = d->w + 1, h = d->h + 1, n = cw * ch, num = 0, clear = 0;
    uint16_t *out = direct;
    if ((uintptr_t) d->img & 1 || d->stride & 1) return -1;
    for (int y = 0; y < ch; y++) {
        const uint16_t *line = (const uint16_t *) (d->img + (y < h ? y : h - 1) * d->stride);
        int flip = y & 1 && d->swapped ? 2 : 0;
        for (int x = 0; x < cw; x++) {
            unsigned v = line[(x < w ? x : w - 1) ^ flip];
            v = (v << 8 | v >> 8) & 0xFFFF;
            unsigned c = v >> 11 | (v >> 1 & 0x3E0) | (v & 0x3E) << 9;
            if (!(v & 1)) {
                clear++;
                *out++ = c | 0x8000;
                continue;
            }
            *out++ = c;
            int at = color_index[c];
            if (at) {
                colors[at - 1].count++;
            } else {
                colors[num].c = c;
                colors[num].count = 1;
                color_index[c] = ++num;
            }
        }
    }
    int count = num;
    if (clear && e->variant & TEXV_OPAQUE) {
        for (int i = 0; i < count; i++) color_index[colors[i].c] = 0;
        return -1;
    }
    gfx_stats.tex_conversions++;
    uint32_t sum[3] = { 0, 0, 0 }, visible = clear < n ? n - clear : 1;
    for (int i = 0; i < num; i++) {
        for (int k = 0; k < 3; k++) {
            int v = colors[i].c >> (5 * k) & 31;
            sum[k] += (v << 3 | v >> 2) * colors[i].count;
        }
    }
    e->average = sum[0] / visible >> 3 | sum[1] / visible >> 3 << 5 | sum[2] / visible >> 3 << 10;
    e->has_alpha = clear != 0;
    e->ramp = 0;
    int spare = clear != 0; /* index 0 is transparent */
    int format = num + spare <= 4 ? GX_FMT_PAL4 : num + spare <= 16 ? GX_FMT_PAL16 : GX_FMT_PAL256;
    uint16_t pal[256];
    num = make_palette(num, 256 - spare, pal + spare) + spare;
    if (spare) pal[0] = 0;
    int bits = format == GX_FMT_PAL4 ? 2 : format == GX_FMT_PAL16 ? 4 : 8, sw = 8 << log2_size(cw), sh = 8 << log2_size(ch);
    e->tex_size = (sw * sh * bits / 8 + 3) & ~3;
    e->pal_size = (num * 2 + 3) & ~3;
    e->data = malloc(e->tex_size + e->pal_size);
    if (e->data) {
        uint8_t *to = e->data;
        for (int y = 0; y < sh; y++) {
            int sy = y < ch ? y : wrap_t ? y % ch : ch - 1, acc = 0, have = 0;
            if (y >= ch && (d->cm_t & 1) && wrap_t && (y / ch & 1)) sy = ch - 1 - sy;
            const uint16_t *line = direct + sy * cw;
            for (int x = 0; x < sw; x++) {
                int sx = x;
                if (x >= cw) {
                    sx = wrap_s ? x % cw : cw - 1;
                    if ((d->cm_s & 1) && wrap_s && (x / cw & 1)) sx = cw - 1 - sx;
                }
                unsigned c = line[sx];
                int v = c & 0x8000 ? 0 : color_index[c] - 1 + spare;
                if (bits == 8) {
                    *to++ = v;
                    continue;
                }
                acc |= v << have;
                have += bits;
                if (have == 8) *to++ = acc, acc = have = 0;
            }
        }
        memcpy(e->data + e->tex_size, pal, num * 2);
        e->teximage = texture_flags(d, wrap_s, wrap_t, cw, ch, spare, format);
    }
    for (int i = 0; i < count; i++) color_index[colors[i].c] = 0;
    return e->data != NULL;
}

/* Fills in everything of the entry that depends on the texels. */
static int convert(TexEntry *e) {
    const TexDesc *d = &e->d;
    int variant = e->variant, w = d->w + 1, h = d->h + 1;
    int wrap_s = d->mask_s && !(d->cm_s & 2) && !(variant & TEXV_SCREEN);
    int wrap_t = d->mask_t && !(d->cm_t & 2) && !(variant & TEXV_SCREEN);
    int cw = wrap_s ? 1 << d->mask_s : w, ch = wrap_t ? 1 << d->mask_t : h;
    if (d->fmt == 0 && d->siz == 2 && !(variant & (TEXV_SCREEN | TEXV_WHITE))) {
        int done = convert_rgba16(e, cw, ch, wrap_s, wrap_t);
        if (done >= 0) return done;
    }
    gfx_stats.tex_conversions++;
    decode(d, cw, ch);
    int intensity = tex_is_intensity(d);
    if (variant & TEXV_SCREEN) {
        int nw = (cw * 4 + 4) / 5, nh = (ch * 4 + 4) / 5;
        if (intensity)
            for (int i = 0; i < cw * ch; i++) texels[i][1] = texels[i][2] = texels[i][0];
        if (variant & TEXV_OPAQUE)
            for (int i = 0; i < cw * ch; i++) texels[i][3] = 255;
        shrink(cw, ch, nw, nh, d->siz == 2 && d->fmt == 0);
        cw = nw, ch = nh;
    }
    int n = cw * ch, ls = log2_size(cw), lt = log2_size(ch), sw = 8 << ls, sh = 8 << lt;
    int lowest = 255, partial = 0;
    uint32_t sum[3] = { 0, 0, 0 }, visible = 0;
    for (int i = 0; i < n; i++) {
        int a = texels[i][3];
        if (a < lowest) lowest = a;
        if (a >= 8 && a < 247) partial++;
        if (a >= 8) {
            visible++;
            for (int k = 0; k < 3; k++) sum[k] += texels[i][intensity ? 0 : k];
        }
    }
    e->has_alpha = lowest < 247;
    if (!visible) visible = 1;
    e->average = sum[0] / visible >> 3 | sum[1] / visible >> 3 << 5 | sum[2] / visible >> 3 << 10;
    int use_alpha = e->has_alpha && !(variant & TEXV_OPAQUE), format, num = 0, bits;
    uint16_t pal[256];
    e->ramp = 0;
    if (intensity) {
        int extreme = 1;
        for (int i = 0; i < n && extreme; i++)
            if (texels[i][3] >= 8 && texels[i][0] > 8 && texels[i][0] < 247) extreme = 0;
        if (!use_alpha) format = GX_FMT_PAL16, e->ramp = 16;
        else if (extreme) format = GX_FMT_A5I3, e->ramp = 8;
        else format = GX_FMT_A3I5, e->ramp = 32;
    } else {
        if (variant & TEXV_WHITE)
            for (int i = 0; i < n; i++) texels[i][0] = texels[i][1] = texels[i][2] = 255;
        num = count_colors(n, !use_alpha);
        int count = num;
        if (use_alpha && partial) {
            format = num <= 8 ? GX_FMT_A5I3 : GX_FMT_A3I5;
            num = make_palette(num, 32, pal);
        } else {
            int spare = use_alpha; /* index 0 is transparent */
            format = num + spare <= 4 ? GX_FMT_PAL4 : num + spare <= 16 ? GX_FMT_PAL16 : GX_FMT_PAL256;
            num = make_palette(num, 256 - spare, pal + spare) + spare;
            if (spare) pal[0] = 0;
            else
                for (int i = 0; i < count; i++) color_index[colors[i].c]--; /* now 0-based */
        }
    }
    bits = format == GX_FMT_PAL4 ? 2 : format == GX_FMT_PAL16 ? 4 : 8;
    e->tex_size = (sw * sh * bits / 8 + 3) & ~3;
    e->pal_size = (num * 2 + 3) & ~3;
    e->data = malloc(e->tex_size + e->pal_size);
    if (e->data) {
        uint8_t *out = e->data;
        for (int y = 0; y < sh; y++) {
            int sy = y < ch ? y : wrap_t ? y % ch : ch - 1, acc = 0, have = 0;
            if (y >= ch && (d->cm_t & 1) && wrap_t && (y / ch & 1)) sy = ch - 1 - sy;
            const uint8_t(*line)[4] = texels + sy * cw;
            for (int x = 0; x < sw; x++) {
                int sx = x < cw ? x : wrap_s ? x % cw : cw - 1, v;
                if (x >= cw && (d->cm_s & 1) && wrap_s && (x / cw & 1)) sx = cw - 1 - sx;
                const uint8_t *p = line[sx];
                if (e->ramp) {
                    v = e->ramp == 16 ? p[0] >> 4
                        : e->ramp == 32 ? (p[0] * 31 + 127) / 255 | (p[3] * 7 + 127) / 255 << 5
                                        : (p[0] * 7 + 127) / 255 | (p[3] * 31 + 127) / 255 << 3;
                } else if (format == GX_FMT_A3I5 || format == GX_FMT_A5I3) {
                    v = p[3] < 8 ? 0 : color_index[to555(p)] - 1;
                    v |= format == GX_FMT_A3I5 ? (p[3] * 7 + 127) / 255 << 5 : (p[3] * 31 + 127) / 255 << 3;
                } else {
                    v = use_alpha && p[3] < 128 ? 0 : color_index[to555(p)];
                }
                acc |= v << have;
                have += bits;
                if (have == 8) *out++ = acc, acc = have = 0;
            }
        }
        memcpy(e->data + e->tex_size, pal, num * 2);
        e->teximage = texture_flags(d, wrap_s, wrap_t, cw, ch,
                                    use_alpha && !e->ramp && (format == GX_FMT_PAL4 || format == GX_FMT_PAL16 || format == GX_FMT_PAL256),
                                    format);
    }
    if (!intensity)
        for (int i = 0; i < n; i++) color_index[to555(texels[i])] = 0;
    return e->data != NULL;
}

/* ---------------------------------------------------------------- lookup */

static unsigned hash_of(const TexDesc *d) {
    uint32_t p = (uint32_t)(uintptr_t)d->img;
    return (p >> 4 ^ p >> 13) & (HASH - 1);
}

static void drop(TexEntry *e) {
    int id = e - entries;
    int16_t *link = &hash_head[hash_of(&e->d)];
    while (*link >= 0 && *link != id) link = &entries[*link].next;
    if (*link == id) *link = e->next;
    evict(e);
    num_dead -= e->dead;
    e->dead = 0;
    free(e->data);
    e->data = NULL;
    e->serial = 0;
}

void tex_init(void) {
    memset(entries, 0, sizeof entries);
    for (int i = 0; i < HASH; i++) hash_head[i] = -1;
    for (int i = 0; i < NUM_TEX; i++) entries[i].vram = entries[i].pal = -1;
    memset(tex_owner, 0, sizeof tex_owner);
    memset(pal_owner, 0, sizeof pal_owner);
    memset(ramps, 0, sizeof ramps);
    memset(color_index, 0, sizeof color_index);
    num_dead = 0;
    tex_frame = 2;
}

void tex_frame_begin(void) {
    tex_frame++;
    /* uploads of a texture are over when it can be dropped: they come from the frame that used it last */
    for (int i = 0; i < NUM_TEX && num_dead; i++) {
        TexEntry *e = &entries[i];
        if (e->serial && e->dead && !in_use(e->last_used)) drop(e);
    }
}

/* Marks the texture as used by this frame, and gives it room in VRAM if it has none. */
int tex_touch(TexEntry *e) {
    if (e->vram < 0) {
        int id = e - entries + 1, n = units(e->tex_size, TEX_UNIT);
        e->last_used = tex_frame;
        e->vram = allocate(tex_owner, TEX_UNITS, 0, n, &tex_rover, id);
        if (e->vram < 0) return 0;
        if (e->pal_size) {
            /* the palette base register reaches only the first 64 KB with 4-colour textures */
            int four = (e->teximage >> 26 & 7) == GX_FMT_PAL4;
            e->pal = allocate(pal_owner, four ? 0x10000 / PAL_UNIT : PAL_UNITS, RAMP_UNITS,
                              units(e->pal_size, PAL_UNIT), &pal_rover, id);
            if (e->pal < 0) {
                evict(e);
                return 0;
            }
            gx_upload_pal(e->pal * PAL_UNIT, e->data + e->tex_size, e->pal_size);
            e->palbase = e->pal * PAL_UNIT >> (four ? 3 : 4);
        }
        gx_upload_tex(e->vram * TEX_UNIT, e->data, e->tex_size);
        e->teximage = (e->teximage & ~0xFFFF) | e->vram * TEX_UNIT >> 3;
        gfx_stats.tex_misses++;
        gfx_stats.tex_bytes += n * TEX_UNIT;
    } else if (e->last_used != tex_frame) {
        e->last_used = tex_frame;
        gfx_stats.tex_bytes += units(e->tex_size, TEX_UNIT) * TEX_UNIT;
    }
    return 1;
}

static int texels_of(const TexDesc *d) {
    int w = d->mask_s && !(d->cm_s & 2) ? 1 << d->mask_s : d->w + 1;
    int h = d->mask_t && !(d->cm_t & 2) ? 1 << d->mask_t : d->h + 1;
    return w * h;
}

TexEntry *tex_get(const TexDesc *d, int variant) {
    unsigned h = hash_of(d);
    TexEntry *e;
    if (texels_of(d) > MAX_TEXELS) return NULL;
    for (int i = hash_head[h]; i >= 0; i = e->next) {
        e = &entries[i];
        if (e->dead || memcmp(&e->d, d, sizeof *d)) continue;
        /* without transparent texels it makes no difference whether alpha is used */
        if (e->variant == variant || ((e->variant ^ variant) == TEXV_OPAQUE && !e->has_alpha)) goto found;
    }
    int slot = -1, oldest = -1;
    for (int i = 0; i < NUM_TEX && slot < 0; i++) {
        if (!entries[i].serial) slot = i;
        else if (!in_use(entries[i].last_used) && (oldest < 0 || entries[i].last_used < entries[oldest].last_used))
            oldest = i;
    }
    if (slot < 0) {
        if (oldest < 0) return NULL;
        drop(&entries[slot = oldest]);
    }
    e = &entries[slot];
    e->d = *d;
    e->variant = variant;
    e->dead = 0;
    e->palbase = 0;
    e->last_used = 0;
    while (!convert(e)) {
        /* out of memory: give up the copy of the texture that was not needed for the longest time */
        oldest = -1;
        for (int i = 0; i < NUM_TEX; i++)
            if (entries[i].serial && !in_use(entries[i].last_used) &&
                (oldest < 0 || entries[i].last_used < entries[oldest].last_used))
                oldest = i;
        if (oldest < 0) {
            gfx_stats.tex_failed++;
            return NULL;
        }
        drop(&entries[oldest]);
    }
    if (!++next_serial) ++next_serial;
    e->serial = next_serial;
    e->next = hash_head[h];
    hash_head[h] = slot;
found:
    if (!tex_touch(e)) gfx_stats.tex_failed++;
    return e;
}

uint32_t tex_ramp(uint16_t c0, uint16_t c1, int n) {
    uint32_t key = c0 | (uint32_t)c1 << 16;
    int start = (key ^ key >> 7 ^ key >> 16 ^ key >> 21 ^ n) & (NUM_RAMP - 1), victim = -1;
    for (int i = 0; i < NUM_RAMP; i++) {
        int s = (start + i) & (NUM_RAMP - 1);
        if (ramps[s].n == n && ramps[s].key == key) {
            ramps[s].last_used = tex_frame;
            return s * 4;
        }
        if (!ramps[s].n) {
            victim = s;
            break;
        }
        if (!in_use(ramps[s].last_used) && (victim < 0 || ramps[s].last_used < ramps[victim].last_used)) victim = s;
    }
    if (victim < 0) return start * 4; /* more than 128 colour pairs in two frames: take a wrong one */
    ramps[victim].key = key;
    ramps[victim].n = n;
    ramps[victim].last_used = tex_frame;
    for (int i = 0; i < n; i++) {
        int c = 0;
        for (int k = 0; k < 15; k += 5) {
            int a = c0 >> k & 31, b = c1 >> k & 31;
            c |= (a * (n - 1 - i) + b * i + (n - 1) / 2) / (n - 1) << k;
        }
        ramp_data[victim][i] = c;
    }
    gx_upload_pal(victim * 64, ramp_data[victim], n * 2);
    return victim * 4;
}

TexEntry *tex_entry(int index, uint32_t serial) {
    TexEntry *e = &entries[index];
    return e->serial == serial && !e->dead ? e : NULL;
}
int tex_index(const TexEntry *e) {
    return e - entries;
}

void gfx_texture_invalidate(void *start, uint32_t size) {
    bottom_texture_invalidate(start, size);
    uintptr_t s = (uintptr_t)start;
    for (int i = 0; i < NUM_TEX; i++) {
        TexEntry *e = &entries[i];
        if (e->serial && !e->dead && (uintptr_t)e->d.img - s < size) e->dead = 1, num_dead++;
    }
    gfx_tex_lists_invalidate(s, size);
}
