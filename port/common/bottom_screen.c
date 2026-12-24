/* Draws the touch screen in software, 256 colours, with the game's fonts. The picture for when there is nothing to show
 * is a placeholder. */
#include <string.h>
int strcmp(const char *, const char *);
char *strncpy(char *, const char *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t); /* the game's string.h lacks these */
#include "bottom_screen.h"
#include "font.h"
#include "asset_enums.h"
#include "structs.h"
#include "gx.h"
#include "f3ddkr.h"
#include "math_util.h"
#include "textures_sprites.h"

extern FontData *gFonts;
extern s32 gNumberOfFonts;

#define SQUARE 8           /* of the chequered bands */
#define BAND (2 * SQUARE)
#define LETTER_SPACING 40

static GX_FAR_BSS uint8_t sPixels[BOTTOM_W * BOTTOM_H] __attribute__((aligned(32)));
static GX_FAR_BSS uint8_t sColourIndex[32768]; /* palette entry + 1 of a colour, 0 if it has none */
static uint16_t sPalette[256] __attribute__((aligned(32)));
static int sNumColours;
static enum { SHOWS_NOTHING, SHOWS_PLACEHOLDER, SHOWS_NAME_ENTRY, SHOWS_HUD } sShown;
static int sDrawn;

typedef struct {
    uint8_t r, g, b;
    uint8_t tint;    /* how much of the colour replaces the letters' own, 0-255 */
    uint8_t opacity;
} TextColour;

static int colour_index(unsigned c) {
    if (sColourIndex[c] != 0) {
        return sColourIndex[c] - 1;
    }
    if (sNumColours < 255) {
        sPalette[sNumColours] = c;
        sColourIndex[c] = ++sNumColours;
        return sNumColours - 1;
    }
    int best = 0, distance = 1 << 30;
    for (int i = 0; i < 255; i++) {
        int r = (int) (sPalette[i] & 31) - (int) (c & 31), g = (int) (sPalette[i] >> 5 & 31) - (int) (c >> 5 & 31);
        int b = (int) (sPalette[i] >> 10 & 31) - (int) (c >> 10 & 31), d = r * r * 2 + g * g * 3 + b * b;
        if (d < distance) {
            distance = d;
            best = i;
        }
    }
    sColourIndex[c] = best + 1;
    return best;
}

static void begin_picture(void) {
    static const uint16_t deep = 0x3022, light = 0x6D49; /* top and bottom of the gradient, BGR555 */
    memset(sColourIndex, 0, sizeof(sColourIndex));
    sNumColours = 0;
    int black = colour_index(0), white = colour_index(0x7FFF);
    for (int y = 0; y < BOTTOM_H; y++) {
        uint8_t *line = sPixels + y * BOTTOM_W;
        int edge = y < BAND ? y : y >= BOTTOM_H - BAND ? y - (BOTTOM_H - BAND) : -1;
        if (edge >= 0) {
            for (int x = 0; x < BOTTOM_W; x += SQUARE) {
                memset(line + x, ((x + edge / SQUARE * SQUARE) / SQUARE) & 1 ? black : white, SQUARE);
            }
        } else {
            unsigned c = 0;
            for (int shift = 0; shift < 15; shift += 5) {
                int a = deep >> shift & 31, b = light >> shift & 31;
                c |= (unsigned) (a + (b - a) * (y - BAND) / (BOTTOM_H - 2 * BAND)) << shift;
            }
            memset(line, colour_index(c), BOTTOM_W);
        }
    }
}

typedef struct {
    int16_t x, y, w, h;
} Rect;
static Rect sClip = { 0, 0, BOTTOM_W, BOTTOM_H };
static void put(int x, int y, const uint8_t *rgba, const TextColour *t) {
    int a = t->opacity == 255 ? rgba[3] : rgba[3] * t->opacity / 255;
    if (a < 8 || x < sClip.x || x >= sClip.x + sClip.w || y < sClip.y || y >= sClip.y + sClip.h) {
        return;
    }
    uint8_t *at = &sPixels[y * BOTTOM_W + x];
    if (a >= 250 && t->tint == 0) {
        *at = colour_index(rgba[0] >> 4 << 1 | rgba[1] >> 4 << 6 | rgba[2] >> 4 << 11);
        return;
    }
    unsigned under = sPalette[*at];
    const uint8_t *tint = &t->r;
    unsigned c = 0;
    for (int k = 0; k < 3; k++) {
        int v = rgba[k] + (tint[k] - rgba[k]) * t->tint / 255;
        int u = (under >> (5 * k) & 31) * 255 / 31;
        c |= (unsigned) ((u + (v - u) * a / 255) >> 3) << (5 * k);
    }
    /* 3 bits per channel for blends and tinted letters, 4 for the others: that keeps most colours within the palette */
    c &= a < 250 || t->tint != 0 ? 0x739C : 0x7BDE;
    *at = colour_index(c);
}

/* Font textures are RGBA32 or IA8, line by line; the N64 swaps every second line only when it loads them. */
static void glyph(const FontData *font, const FontCharData *g, int x, int y, const TextColour *colour) {
    const TextureHeader *tex = font->texturePointers[g->textureID];
    const uint8_t *data = (const uint8_t *) (tex + 1);
    int format = tex->format & 15;
    if (format != TEX_FORMAT_RGBA32 && format != TEX_FORMAT_IA8) {
        return;
    }
    int bytes = format == TEX_FORMAT_RGBA32 ? 4 : 1, stride = (tex->width * bytes + 7) & ~7;
    for (int j = 0; j < g->lry; j++) {
        for (int i = 0; i < g->lrx; i++) {
            const uint8_t *p = data + (g->t + j) * stride + (g->s + i) * bytes;
            uint8_t rgba[4];
            if (bytes == 4) {
                memcpy(rgba, p, 4);
            } else {
                rgba[0] = rgba[1] = rgba[2] = (*p >> 4) * 17;
                rgba[3] = (*p & 15) * 17;
            }
            put(x + g->width + i, y + g->height + j, rgba, colour);
        }
    }
}

/* Draws one line of text around (x, y). */
static void text_at(int font_id, const char *s, int x, int y, const TextColour *colour, int centred) {
    if (font_id >= gNumberOfFonts || gFonts[font_id].loadedFonts[0] == 0) {
        return;
    }
    const FontData *font = &gFonts[font_id];
    int width = 0;
    for (int pass = 0; pass < 2; pass++) {
        int at = centred ? x - width / 2 : x;
        for (const char *p = s; *p != '\0'; p++) {
            int c = (uint8_t) *p, advance = font->charWidth;
            if (c > 0x20 && c < 0x80 && font->letter[c - 0x20].textureID != 0xFF) {
                const FontCharData *g = &font->letter[c - 0x20];
                advance = font->x == 0 ? g->ulx : font->x;
                if (pass == 1) {
                    glyph(font, g, at, y - font->y / 2, colour);
                }
            }
            at += advance;
            width += pass == 0 ? advance : 0;
        }
    }
}

static void text(int font_id, const char *s, int x, int y, const TextColour *colour) {
    text_at(font_id, s, x, y, colour, 1);
}

static void shadowed(int font, const char *s, int x, int y, TextColour colour) {
    static const TextColour shadow = { 0, 0, 0, 255, 128 };
    text(font, s, x + 2, y + 2, &shadow);
    text(font, s, x, y, &colour);
}

void bottom_name_entry(const char *title, const char *name, const char *letters, float position, int selected) {
    static const TextColour plain = { 255, 255, 255, 0, 255 }, dim = { 0, 0, 0, 128, 255 };
    static struct {
        int first, offset, selected;
        char name[8];
    } shown;
    int first = (int) position, offset = (int) ((position - first) * LETTER_SPACING);

    sDrawn = 1;
    if (sShown == SHOWS_NAME_ENTRY && first == shown.first && offset == shown.offset && selected == shown.selected &&
        strcmp(name, shown.name) == 0) {
        return;
    }
    shown.first = first;
    shown.offset = offset;
    shown.selected = selected;
    strncpy(shown.name, name, sizeof(shown.name) - 1);

    begin_picture();
    /* The large letters come first: they have the most colours, and what is drawn first gets them exactly. */
    shadowed(ASSET_FONTS_BIGFONT, name, BOTTOM_W / 2, 78, plain);
    for (int i = -4; i <= 4; i++) {
        int which = (first + i + 31) % 31, x = BOTTOM_W / 2 + i * LETTER_SPACING - offset;
        const TextColour *colour = which == selected ? &plain : &dim;
        char letter[2] = { letters[which], '\0' };
        if (which < 28) {
            text(ASSET_FONTS_BIGFONT, letter, x, 132, colour);
        } else {
            text(ASSET_FONTS_FUNFONT, which == 28 ? "SP" : which == 29 ? "DEL" : "OK", x, 132, colour);
        }
    }
    shadowed(ASSET_FONTS_FUNFONT, title, BOTTOM_W / 2, 40, (TextColour) { 255, 128, 255, 96, 255 });
    plat_bottom_show(sPixels, sPalette, 0, 0, BOTTOM_W, BOTTOM_H);
    sShown = SHOWS_NAME_ENTRY;
}

/* ---- race HUD ---- */

#define HUD_ITEMS 40
#define HUD_PATIENCE 10 /* frames without a HUD before the placeholder comes back */

static const Rect kRegions[HUD_REGIONS] = {
    [HUD_REGION_BANANAS] = { 11, 11, 66, 34 },
    [HUD_REGION_ITEM] = { 88, 11, 40, 34 },
    [HUD_REGION_TIME] = { 139, 11, 106, 34 },
    [HUD_REGION_STANDINGS] = { 11, 56, 104, 128 },
    [HUD_REGION_MAP] = { 126, 56, 119, 128 },
};
typedef struct {
    int count;
    HudItem items[HUD_ITEMS];
} HudList;
static GX_FAR_BSS HudList sHud[HUD_REGIONS], sHudShown[HUD_REGIONS];
static GX_FAR_BSS uint8_t sBase[BOTTOM_W * BOTTOM_H] __attribute__((aligned(4))); /* the picture without the items */
static Rect sBounds[HUD_REGIONS][HUD_ITEMS];
static int sHudUsed, sHudMissing, sMapUsed;
static struct {
    const Sprite *sprite;
    uint32_t colour;
    int flip;
} sMap, sMapShown;
static int sMapX, sMapY, sMapScale; /* where the map's anchor is, and 256 = one texel per pixel */

static unsigned mix555(unsigned a, unsigned b, int t, int of) {
    unsigned c = 0;
    for (int shift = 0; shift < 15; shift += 5) {
        int u = a >> shift & 31, v = b >> shift & 31;
        c |= (unsigned) (u + (v - u) * t / of) << shift;
    }
    return c;
}

/* The background: a chequered flag along the edges, warm diagonal stripes, and a dark blue panel for each region. Few
 * colours, as the items need most of the palette. */
static void hud_background(void) {
    enum { FLAG = 4, STEPS = 6, FRAME = 3 };
    static const uint16_t warm_top = 0x0E7F, warm_low = 0x10B7, panel_top = 0x3065, panel_low = 0x1C42;
    memset(sColourIndex, 0, sizeof(sColourIndex));
    sNumColours = 0;
    int black = colour_index(0), white = colour_index(0x7FFF), gold = colour_index(0x1F7F), shade = colour_index(0x0C49);
    for (int y = 0; y < BOTTOM_H; y++) {
        unsigned base = mix555(warm_top, warm_low, y * STEPS / BOTTOM_H, STEPS - 1);
        int light = colour_index(base), dark = colour_index(mix555(base, 0, 1, 7));
        for (int x = 0; x < BOTTOM_W; x++) {
            int edge = y < FLAG || y >= BOTTOM_H - FLAG;
            sPixels[y * BOTTOM_W + x] = edge ? ((x ^ y) & 4 ? white : black) : (x + y) & 16 ? light : dark;
        }
    }
    for (int i = 0; i < HUD_REGIONS; i++) {
        const Rect *p = &kRegions[i];
        for (int pass = 0; pass < 2; pass++) { /* first a shadow, 2 pixels down and right */
            for (int y = p->y - FRAME; y < p->y + p->h + FRAME; y++) {
                int fill = colour_index(mix555(panel_top, panel_low, (y - p->y + FRAME) * 4 / (p->h + 2 * FRAME), 3));
                for (int x = p->x - FRAME; x < p->x + p->w + FRAME; x++) {
                    int from_x = x < p->x ? p->x - x : x - (p->x + p->w - 1);
                    int from_y = y < p->y ? p->y - y : y - (p->y + p->h - 1);
                    if (from_x < 0) from_x = 0;
                    if (from_y < 0) from_y = 0;
                    if (from_x + from_y > 4) continue; /* cut corners */
                    if (pass == 0) {
                        sPixels[(y + 2) * BOTTOM_W + x + 2] = shade;
                    } else {
                        sPixels[y * BOTTOM_W + x] = from_x >= 2 || from_y >= 2 || from_x + from_y >= 3 ? gold : fill;
                    }
                }
            }
        }
    }
}

/* A texel as RGBA. The formats are the N64's; with RENDER_LINE_SWAP the halves of the 64-bit words in odd lines are swapped. */
static void texel(const TextureHeader *tex, int x, int y, uint8_t *out) {
    static const uint8_t bits[] = { 32, 16, 8, 4, 16, 8, 4 };
    int format = tex->format & 15;
    if (format > TEX_FORMAT_IA4) {
        memset(out, 0, 4);
        return;
    }
    const uint8_t *p = (const uint8_t *) (tex + 1) + y * ((tex->width * bits[format] / 8 + 7) & ~7);
    int swap = tex->flags & RENDER_LINE_SWAP && y & 1 ? bits[format] == 32 ? 8 : 4 : 0, v, i, a;
    switch (format) {
        case TEX_FORMAT_RGBA32:
            memcpy(out, p + ((x * 4) ^ swap), 4);
            return;
        case TEX_FORMAT_RGBA16:
            p += (x * 2) ^ swap;
            v = p[0] << 8 | p[1];
            out[0] = (v >> 11) * 255 / 31;
            out[1] = (v >> 6 & 31) * 255 / 31;
            out[2] = (v >> 1 & 31) * 255 / 31;
            out[3] = v & 1 ? 255 : 0;
            return;
        case TEX_FORMAT_IA16:
            p += (x * 2) ^ swap;
            i = p[0], a = p[1];
            break;
        case TEX_FORMAT_IA8:
            v = p[x ^ swap];
            i = (v >> 4) * 17, a = (v & 15) * 17;
            break;
        case TEX_FORMAT_I8:
            i = a = p[x ^ swap];
            break;
        default:
            v = p[(x >> 1) ^ swap] >> (x & 1 ? 0 : 4) & 15;
            if (format == TEX_FORMAT_IA4) i = (v >> 1) * 255 / 7, a = v & 1 ? 255 : 0;
            else i = a = v * 17;
            break;
    }
    out[0] = out[1] = out[2] = i;
    out[3] = a;
}

/* Draws a texture whose upper left corner is at (left, top) from the item's position, before scale and rotation. */
static void tile(const TextureHeader *tex, int left, int top, const HudItem *item, const Rect *clip) {
    int w = tex->width, h = tex->height, scale = item->scale, smooth = scale != 256 || (item->angle & 0xFFFF) != 0;
    if (scale < 16) return;
    int32_t c = 65536, s = 0; /* 16.16 */
    if (item->angle & 0xFFFF) {
        c = (int32_t) (coss_f(item->angle) * 65536.0f);
        s = (int32_t) (sins_f(item->angle) * 65536.0f);
    }
    int x0 = 9999, y0 = 9999, x1 = -9999, y1 = -9999;
    for (int i = 0; i < 4; i++) {
        int u = left + (i & 1 ? w : 0), v = top + (i & 2 ? h : 0);
        if (item->flip) u = -u;
        int x = (int) (((int64_t) u * c + (int64_t) v * s) * scale >> 24), y = (int) (((int64_t) v * c - (int64_t) u * s) * scale >> 24);
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x > x1) x1 = x;
        if (y > y1) y1 = y;
    }
    x0 += item->x - 1, y0 += item->y - 1, x1 += item->x + 2, y1 += item->y + 2;
    if (x0 < clip->x) x0 = clip->x;
    if (y0 < clip->y) y0 = clip->y;
    if (x1 > clip->x + clip->w) x1 = clip->x + clip->w;
    if (y1 > clip->y + clip->h) y1 = clip->y + clip->h;
    int32_t inverse = 65536 / scale; /* 8.8 */
    int32_t cu = (int32_t) ((int64_t) c * inverse >> 8), su = (int32_t) ((int64_t) s * inverse >> 8);
    static const TextColour plain = { 0, 0, 0, 0, 255 };
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            /* the pixel's centre, in half pixels from the item's position */
            int px = 2 * (x - item->x) + 1, py = 2 * (y - item->y) + 1;
            int32_t u = (px * cu - py * su) >> 1, v = (py * cu + px * su) >> 1; /* 16.16 */
            if (item->flip) u = -u;
            u -= left * 65536, v -= top * 65536;
            uint8_t out[4];
            if (!smooth) {
                if (u < 0 || v < 0 || u >> 16 >= w || v >> 16 >= h) continue;
                texel(tex, u >> 16, v >> 16, out);
            } else {
                u -= 32768, v -= 32768;
                int iu = u >> 16, iv = v >> 16, fu = u >> 12 & 15, fv = v >> 12 & 15, sum[4] = { 0, 0, 0, 0 };
                if (iu < -1 || iv < -1 || iu >= w || iv >= h) continue;
                for (int i = 0; i < 4; i++) {
                    int tu = iu + (i & 1), tv = iv + (i >> 1), f = (i & 1 ? fu : 16 - fu) * (i & 2 ? fv : 16 - fv);
                    if (f == 0 || tu < 0 || tv < 0 || tu >= w || tv >= h) continue;
                    texel(tex, tu, tv, out);
                    for (int k = 0; k < 3; k++) sum[k] += out[k] * out[3] * f;
                    sum[3] += out[3] * f;
                }
                if (sum[3] < 8 * 256) continue;
                for (int k = 0; k < 3; k++) out[k] = sum[k] / sum[3];
                out[3] = sum[3] >> 8;
            }
            if (item->colour != 0xFFFFFFFF)
                for (int k = 0; k < 4; k++) out[k] = out[k] * (item->colour >> (24 - 8 * k) & 255) / 255;
            put(x, y, out, &plain);
        }
    }
}

/* The textures of a frame: the display list has one call per texture. Their places are in the vertices, which lie right
 * before the list of textures. */
static int frame_tiles(const Sprite *sprite, int frame, int *first) {
    int count = 0;
    *first = 0;
    for (int f = 0; f <= frame; f++) {
        *first += count;
        count = 0;
        for (const Gfx *g = sprite->frames[f]; g->words.w0 >> 24 != 0xB8; g++) count += g->words.w0 >> 24 == 0x07;
    }
    return count;
}

static void draw_item(const HudItem *item, const Rect *clip) {
    if (item->plate != 0) {
        int fill = colour_index(item->colour >> 27 | (item->colour >> 19 & 31) << 5 | (item->colour >> 11 & 31) << 10);
        for (int y = item->y; y < item->y + item->plate; y++) {
            if (y < clip->y || y >= clip->y + clip->h) continue;
            for (int x = item->x > clip->x ? item->x : clip->x; x < clip->x + clip->w; x++) sPixels[y * BOTTOM_W + x] = fill;
        }
        return;
    }
    if (item->texture != NULL) {
        tile(item->texture, 0, 0, item, clip);
        return;
    }
    if (item->text != NULL) {
        TextColour colour = { item->colour >> 24, item->colour >> 16, item->colour >> 8, 255, 255 };
        sClip = *clip;
        text_at(ASSET_FONTS_SMALLFONT, item->text, item->x, item->y, &colour, 0);
        sClip = (Rect) { 0, 0, BOTTOM_W, BOTTOM_H };
        return;
    }
    const Sprite *sprite = item->sprite;
    const Vertex *corners = (const Vertex *) sprite->textures - 4 * sprite->numberOfTextures;
    int first, frame = item->frame < sprite->numberOfFrames ? item->frame : sprite->numberOfFrames - 1;
    for (int n = frame_tiles(sprite, frame, &first); n > 0; n--, first++) {
        tile(sprite->textures[first], corners[first * 4].x, -(corners[first * 4].y + 1), item, clip);
    }
}

/* A rectangle that holds the item, within its region. */
static Rect item_bounds(const HudItem *item, const Rect *region) {
    int x0 = item->x, y0 = item->y, x1, y1;
    if (item->plate != 0) {
        x1 = region->x + region->w, y1 = y0 + item->plate;
    } else if (item->text != NULL) {
        x1 = region->x + region->w;
        y0 -= 10, y1 = item->y + 10;
    } else if (item->texture != NULL && item->angle == 0) {
        x1 = x0 + (item->texture->width * item->scale >> 8) + 2;
        y1 = y0 + (item->texture->height * item->scale >> 8) + 2;
        x0--, y0--;
    } else {
        int reach = 0;
        if (item->texture != NULL) {
            reach = item->texture->width + item->texture->height;
        } else {
            const Sprite *sprite = item->sprite;
            const Vertex *v = (const Vertex *) sprite->textures - 4 * sprite->numberOfTextures;
            int first, frame = item->frame < sprite->numberOfFrames ? item->frame : sprite->numberOfFrames - 1;
            for (int n = 4 * frame_tiles(sprite, frame, &first), i = first * 4; n > 0; n--, i++) {
                int x = v[i].x < 0 ? -v[i].x : v[i].x, y = v[i].y < 0 ? -v[i].y : v[i].y;
                int far = item->angle != 0 ? x + y : x > y ? x : y;
                if (far > reach) reach = far;
            }
        }
        reach = ((reach + 1) * item->scale >> 8) + 2;
        x0 -= reach, y0 -= reach;
        x1 = item->x + reach, y1 = item->y + reach;
    }
    if (x0 < region->x) x0 = region->x;
    if (y0 < region->y) y0 = region->y;
    if (x1 > region->x + region->w) x1 = region->x + region->w;
    if (y1 > region->y + region->h) y1 = region->y + region->h;
    return (Rect) { x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0 };
}

static void unite(Rect *all, const Rect *r) {
    if (r->w == 0 || r->h == 0) return;
    if (all->w == 0) {
        *all = *r;
        return;
    }
    int x1 = all->x + all->w, y1 = all->y + all->h;
    if (r->x + r->w > x1) x1 = r->x + r->w;
    if (r->y + r->h > y1) y1 = r->y + r->h;
    if (r->x < all->x) all->x = r->x;
    if (r->y < all->y) all->y = r->y;
    all->w = x1 - all->x, all->h = y1 - all->y;
}

void bottom_hud(int region, const HudItem *item) {
    HudList *list = &sHud[region];
    sHudUsed = 1;
    if (list->count < HUD_ITEMS) {
        list->items[list->count++] = *item;
    }
}

void bottom_hud_map(const Sprite *map, uint32_t colour, int flip) {
    const Rect *r = &kRegions[HUD_REGION_MAP];
    const Vertex *corners = (const Vertex *) map->textures - 4 * map->numberOfTextures;
    int left = 9999, right = -9999, top = 9999, bottom = -9999, first;
    sHudUsed = sMapUsed = 1;
    if (sMap.sprite == map && sMap.flip == flip && sMap.colour == colour) {
        return;
    }
    sMap.sprite = map;
    sMap.colour = colour;
    sMap.flip = flip;
    for (int n = frame_tiles(map, 0, &first); n > 0; n--, first++) {
        int x = corners[first * 4].x, y = -(corners[first * 4].y + 1);
        if (x < left) left = x;
        if (y < top) top = y;
        if (x + map->textures[first]->width > right) right = x + map->textures[first]->width;
        if (y + map->textures[first]->height > bottom) bottom = y + map->textures[first]->height;
    }
    if (flip) {
        int t = left;
        left = -right, right = -t;
    }
    int by_w = (r->w - 20) * 256 / (right - left), by_h = (r->h - 20) * 256 / (bottom - top);
    sMapScale = by_w < by_h ? by_w : by_h;
    if (sMapScale > 512) sMapScale = 512;
    sMapX = r->x + r->w / 2 - ((left + right) * sMapScale >> 9);
    sMapY = r->y + r->h / 2 - ((top + bottom) * sMapScale >> 9);
}

void bottom_hud_marker(HudItem *item, float x, float y) {
    item->x = sMapX + ((int) (x * sMapScale) >> 8);
    item->y = sMapY - ((int) (y * sMapScale) >> 8);
    bottom_hud(HUD_REGION_MAP, item);
}

static void hud_update(void) {
    static int odd;
    odd = !odd;
    int fresh = sShown != SHOWS_HUD || memcmp(&sMap, &sMapShown, sizeof(sMap)) != 0;
    if (fresh) {
        hud_background();
        if (sMap.sprite != NULL) {
            HudItem map = { .sprite = sMap.sprite, .x = sMapX, .y = sMapY, .scale = sMapScale, .flip = sMap.flip, .colour = sMap.colour };
            draw_item(&map, &kRegions[HUD_REGION_MAP]);
        }
        memcpy(sBase, sPixels, sizeof(sBase));
        sMapShown = sMap;
        sShown = SHOWS_HUD;
    }
    for (int i = 0; i < HUD_REGIONS; i++) {
        const Rect *region = &kRegions[i];
        HudList *now = &sHud[i], *shown = &sHudShown[i];
        Rect dirty = { 0, 0, 0, 0 }; /* holds everything that changed */
        if (!fresh && (i == HUD_REGION_MAP) == odd) { /* by turns, which halves the work */
            now->count = 0;
            continue;
        }
        if (fresh) {
            dirty = *region;
        } else {
            for (int k = 0; k < now->count || k < shown->count; k++) {
                if (k < now->count && k < shown->count && memcmp(&now->items[k], &shown->items[k], sizeof(HudItem)) == 0) {
                    continue;
                }
                if (k < shown->count) unite(&dirty, &sBounds[i][k]);
                if (k < now->count) {
                    Rect b = item_bounds(&now->items[k], region);
                    unite(&dirty, &b);
                }
            }
        }
        if (dirty.w != 0) {
            for (int y = dirty.y; y < dirty.y + dirty.h; y++) {
                memcpy(sPixels + y * BOTTOM_W + dirty.x, sBase + y * BOTTOM_W + dirty.x, dirty.w);
            }
            for (int k = 0; k < now->count; k++) {
                Rect b = item_bounds(&now->items[k], region);
                sBounds[i][k] = b; /* kept, for the picture may be gone by the time the item changes */
                if (b.x < dirty.x + dirty.w && dirty.x < b.x + b.w && b.y < dirty.y + dirty.h && dirty.y < b.y + b.h) {
                    draw_item(&now->items[k], &dirty);
                }
            }
            shown->count = now->count;
            memcpy(shown->items, now->items, now->count * sizeof(HudItem));
            if (!fresh) {
                int x = dirty.x & ~3;
                plat_bottom_show(sPixels, sPalette, x, dirty.y, (dirty.x + dirty.w - x + 3) & ~3, dirty.h);
            }
        }
        now->count = 0;
    }
    if (fresh) {
        plat_bottom_show(sPixels, sPalette, 0, 0, BOTTOM_W, BOTTOM_H);
    }
}

void bottom_update(void) {
    if (sHudUsed) {
        sHudUsed = sHudMissing = 0;
        if (!sMapUsed) sMap.sprite = NULL; /* there is none here */
        sMapUsed = 0;
        hud_update();
        sDrawn = 0;
        return;
    }
    if (sShown == SHOWS_HUD && !sDrawn && ++sHudMissing < HUD_PATIENCE) {
        return;
    }
    sMap.sprite = NULL;
    if (!sDrawn && sShown != SHOWS_PLACEHOLDER && gFonts != NULL && gFonts[ASSET_FONTS_FUNFONT].loadedFonts[0] != 0) {
        begin_picture();
        shadowed(ASSET_FONTS_FUNFONT, "DIDDY KONG RACING", BOTTOM_W / 2, 80, (TextColour) { 255, 255, 255, 0, 255 });
        shadowed(ASSET_FONTS_SMALLFONT, "Placeholder", BOTTOM_W / 2, 112, (TextColour) { 255, 255, 255, 0, 255 });
        plat_bottom_show(sPixels, sPalette, 0, 0, BOTTOM_W, BOTTOM_H);
        sShown = SHOWS_PLACEHOLDER;
    }
    sDrawn = 0;
}
