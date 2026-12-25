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
static enum { SHOWS_NOTHING, SHOWS_PLACEHOLDER, SHOWS_NAME_ENTRY, SHOWS_KEYBOARD, SHOWS_HUD } sShown;
static int sDrawn;

typedef struct {
    uint8_t r, g, b;
    uint8_t tint;    /* how much of the colour replaces the letters' own, 0-255 */
    uint8_t opacity;
} TextColour;

static int nearest_colour(unsigned c, int *distance) {
    int best = 0, least = 1 << 30, r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    for (int i = 0; i < sNumColours; i++) {
        int p = sPalette[i], dg = (p >> 5 & 31) - g, d = dg * dg * 3;
        if (d >= least) continue;
        int dr = (p & 31) - r, db = (p >> 10 & 31) - b;
        d += dr * dr * 2 + db * db;
        if (d < least) {
            least = d;
            best = i;
        }
    }
    *distance = least;
    return best;
}

/* The palette entry for a BGR555 colour: an existing one if it is at most `tolerance` away, otherwise a new one. */
static int colour_within(unsigned c, int tolerance) {
    if (sColourIndex[c] == 0) {
        int distance, best = sNumColours < 255 && tolerance == 0 ? 0 : nearest_colour(c, &distance);
        if (sNumColours < 255 && (tolerance == 0 || distance > tolerance)) {
            best = sNumColours++;
            sPalette[best] = c;
        }
        sColourIndex[c] = best + 1;
    }
    return sColourIndex[c] - 1;
}

static int colour_index(unsigned c) {
    return colour_within(c, 0);
}

/* For pictures. They have more colours than fit, so the fuller the palette is, the less a new one may resemble those it
 * has. Blends, the edges of letters and icons, matter less. */
static int picture_colour(unsigned c, int blend) {
    int used = sNumColours;
    int tolerance = used < 96 ? 3 : used < 144 ? 6 : used < 192 ? 12 : used < 224 ? 24 : 48;
    return colour_within(c, blend ? tolerance * 3 : tolerance);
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
            int at = y < BAND ? 0 : y >= BOTTOM_H - BAND ? BOTTOM_H - 2 * BAND - 1 : y - BAND;
            for (int shift = 0; shift < 15; shift += 5) {
                int a = deep >> shift & 31, b = light >> shift & 31;
                c |= (unsigned) (a + (b - a) * at / (BOTTOM_H - 2 * BAND)) << shift;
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
        *at = picture_colour(rgba[0] >> 3 | rgba[1] >> 3 << 5 | rgba[2] >> 3 << 10, 0);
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
    *at = picture_colour(c, 1);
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

/* The row of letters moves in every frame. So each letter is drawn only once, with the background, and then copied. */
void bottom_name_entry(const char *title, const char *name, const char *letters, float position, int selected) {
    enum { LETTERS = 31, NAME_Y = 60, NAME_H = 38, ROW_Y = 112, ROW_H = 40 };
    static const TextColour colours[2] = { { 0, 0, 0, 128, 255 }, { 255, 255, 255, 0, 255 } }; /* others, selected */
    static GX_FAR_BSS uint8_t cells[LETTERS][2][ROW_H][LETTER_SPACING];
    static uint8_t have[LETTERS], line_colour[BOTTOM_H];
    static struct {
        int first, offset, selected;
        char name[8];
    } shown;
    int first = (int) position, offset = (int) ((position - first) * LETTER_SPACING);
    int fresh = sShown != SHOWS_NAME_ENTRY, renamed = fresh || strcmp(name, shown.name) != 0;

    sDrawn = 1;
    if (!renamed && first == shown.first && offset == shown.offset && selected == shown.selected) {
        return;
    }
    if (fresh) {
        begin_picture();
        memset(have, 0, sizeof(have));
        for (int y = 0; y < BOTTOM_H; y++) {
            line_colour[y] = sPixels[y * BOTTOM_W];
        }
    }
    for (int i = -4; i <= 4; i++) { /* the large letters come first: what is drawn first gets its colours exactly */
        int which = (first + i + LETTERS) % LETTERS;
        if (have[which]) continue;
        have[which] = 1;
        char letter[2] = { letters[which], '\0' };
        for (int k = 0; k < 2; k++) {
            sClip = (Rect) { 0, ROW_Y, LETTER_SPACING, ROW_H };
            for (int y = ROW_Y; y < ROW_Y + ROW_H; y++) {
                memset(sPixels + y * BOTTOM_W, line_colour[y], LETTER_SPACING);
            }
            if (which < 28) {
                text(ASSET_FONTS_BIGFONT, letter, LETTER_SPACING / 2, 132, &colours[k]);
            } else {
                text(ASSET_FONTS_FUNFONT, which == 28 ? "SP" : which == 29 ? "DEL" : "OK", LETTER_SPACING / 2, 132, &colours[k]);
            }
            for (int y = 0; y < ROW_H; y++) {
                memcpy(cells[which][k][y], sPixels + (ROW_Y + y) * BOTTOM_W, LETTER_SPACING);
            }
        }
    }
    sClip = (Rect) { 0, 0, BOTTOM_W, BOTTOM_H };
    for (int i = -4; i <= 4; i++) {
        int which = (first + i + LETTERS) % LETTERS, x = BOTTOM_W / 2 + i * LETTER_SPACING - offset - LETTER_SPACING / 2;
        int from = x < 0 ? -x : 0, to = x + LETTER_SPACING > BOTTOM_W ? BOTTOM_W - x : LETTER_SPACING;
        for (int y = 0; y < ROW_H && from < to; y++) {
            memcpy(sPixels + (ROW_Y + y) * BOTTOM_W + x + from, cells[which][which == selected][y] + from, to - from);
        }
    }
    if (renamed) {
        for (int y = NAME_Y; y < NAME_Y + NAME_H; y++) {
            memset(sPixels + y * BOTTOM_W, line_colour[y], BOTTOM_W);
        }
        shadowed(ASSET_FONTS_BIGFONT, name, BOTTOM_W / 2, 78, colours[1]);
    }
    if (fresh) {
        shadowed(ASSET_FONTS_FUNFONT, title, BOTTOM_W / 2, 40, (TextColour) { 255, 128, 255, 96, 255 });
        plat_bottom_show(sPixels, sPalette, 0, 0, BOTTOM_W, BOTTOM_H);
    } else {
        plat_bottom_show(sPixels, sPalette, 0, ROW_Y, BOTTOM_W, ROW_H);
        if (renamed) {
            plat_bottom_show(sPixels, sPalette, 0, NAME_Y, BOTTOM_W, NAME_H);
        }
    }
    shown.first = first;
    shown.offset = offset;
    shown.selected = selected;
    strncpy(shown.name, name, sizeof(shown.name) - 1);
    sShown = SHOWS_NAME_ENTRY;
}

void bottom_keyboard(const char *entered, int row, int column) {
    enum { SLOT_X = 24, SLOT_Y = 26, SLOT_H = 26, KEYS_Y = 76, KEY_W = 34, KEY_H = 27 };
    static const TextColour plain = { 255, 255, 255, 0, 255 }, dim = { 16, 16, 64, 90, 255 };
    static struct {
        int row, column;
        char entered[32];
    } shown;

    sDrawn = 1;
    if (sShown == SHOWS_KEYBOARD && row == shown.row && column == shown.column && strcmp(entered, shown.entered) == 0) {
        return;
    }
    shown.row = row;
    shown.column = column;
    strncpy(shown.entered, entered, sizeof(shown.entered) - 1);

    begin_picture();
    int slot = colour_index(0x1C42), rim = colour_index(0x1F7F), key = colour_index(0x6FBF), edge = colour_index(0x0819);
    for (int y = 0; y < SLOT_H; y++) {
        uint8_t *line = sPixels + (SLOT_Y + y) * BOTTOM_W + SLOT_X;
        memset(line, rim, BOTTOM_W - 2 * SLOT_X);
        if (y >= 2 && y < SLOT_H - 2) {
            memset(line + 2, slot, BOTTOM_W - 2 * SLOT_X - 4);
        }
    }
    text(ASSET_FONTS_FUNFONT, entered, BOTTOM_W / 2, SLOT_Y + SLOT_H / 2 + 2, &plain);
    for (int i = 0; i < 28; i++) {
        int x = BOTTOM_W / 2 + (i % 7 - 3) * KEY_W, y = KEYS_Y + i / 7 * KEY_H;
        char letter[2] = { 'A' + i, '\0' };
        int chosen = i == row * 7 + column && row >= 0;
        if (chosen) { /* a key behind it */
            for (int v = -12; v < 12; v++) {
                for (int u = -17; u < 17; u++) {
                    int from_u = u < 0 ? u + 17 : 16 - u, from_v = v < 0 ? v + 12 : 11 - v; /* to the edge */
                    if (from_u + from_v >= 2) {
                        sPixels[(y - 1 + v) * BOTTOM_W + x + u] = from_u < 2 || from_v < 2 || from_u + from_v < 5 ? edge : key;
                    }
                }
            }
        }
        text(ASSET_FONTS_FUNFONT, i == 26 ? "DEL" : i == 27 ? "OK" : letter, x, y, chosen || row < 0 ? &plain : &dim);
    }
    plat_bottom_show(sPixels, sPalette, 0, 0, BOTTOM_W, BOTTOM_H);
    sShown = SHOWS_KEYBOARD;
}

/* ---- race HUD ---- */

#define HUD_ITEMS 40
#define HUD_PATIENCE 10 /* frames without a HUD before the placeholder comes back */

static const Rect kRegions[HUD_REGIONS] = {
    [HUD_REGION_BANANAS] = { 11, 11, 104, 34 },
    [HUD_REGION_TIME] = { 126, 11, 119, 34 },
    [HUD_REGION_STANDINGS] = { 11, 56, 104, 128 },
    [HUD_REGION_MAP] = { 126, 56, 119, 128 },
    [HUD_REGION_RECORDS] = { 20, 16, 216, 42 },
    [HUD_REGION_CHOICE] = { 20, 77, 216, 101 },
    [HUD_REGION_RESULT_TIMES] = { 14, 30, 228, 88 },
    [HUD_REGION_RESULT_RECORDS] = { 14, 133, 228, 44 },
    [HUD_REGION_RESULT_ORDER] = { 14, 30, 228, 147 },
    [HUD_REGION_BALLOONS] = { 40, 52, 176, 88 },
    [HUD_REGION_DIALOGUE] = { 20, 16, 216, 160 },
};
typedef struct {
    int count;
    HudItem items[HUD_ITEMS];
} HudList;
static GX_FAR_BSS HudList sHud[HUD_REGIONS], sHudShown[HUD_REGIONS];
static GX_FAR_BSS uint8_t sBase[BOTTOM_W * BOTTOM_H] __attribute__((aligned(4))); /* the picture without the items */
static Rect sBounds[HUD_REGIONS][HUD_ITEMS];
static int sHudUsed, sHudMissing, sMapUsed, sKeep;
static const char *sResultsTitle;
static int sPanels; /* bit mask of the regions that have been used in this level */
static struct {
    const Sprite *sprite;
    uint32_t colour;
    int flip;
    int wide; /* nothing else is down there: the map gets the place of the standings too */
} sMap, sMapShown;
static const Rect kWideMap = { 11, 56, 234, 128 };
static int sMapX, sMapY, sMapScale; /* where the map's anchor is, and 256 = one texel per pixel */

static const Rect *region_rect(int region) {
    return region == HUD_REGION_MAP && sMap.wide ? &kWideMap : &kRegions[region];
}

static unsigned mix555(unsigned a, unsigned b, int t, int of) {
    unsigned c = 0;
    for (int shift = 0; shift < 15; shift += 5) {
        int u = a >> shift & 31, v = b >> shift & 31;
        c |= (unsigned) (u + (v - u) * t / of) << shift;
    }
    return c;
}

/* The background: a chequered flag along the edges and warm diagonal stripes in races, blue chevrons where a vehicle is
 * chosen, a green chequered flag behind the results; and a dark blue panel for each region. Few colours, as the items need
 * most of the palette. */
static void forget_drawn(void);
static void hud_background(void) {
    enum { FLAG = 4, STEPS = 6, FRAME = 3 };
    int select = sPanels >> HUD_REGION_RECORDS & 3, results = sPanels >> HUD_REGION_RESULT_TIMES & 7;
    int dialogue = sPanels >> HUD_REGION_DIALOGUE & 1; /* purple chevrons */
    unsigned warm_top = results ? 0x3EC8 : select ? 0x6E08 : dialogue ? 0x6194 : 0x0E7F;
    unsigned warm_low = results ? 0x3182 : select ? 0x4CA5 : dialogue ? 0x40AC : 0x10B7;
    select |= dialogue;
    static const uint16_t panel_top = 0x3065, panel_low = 0x1C42;
    forget_drawn(); /* they use the old palette */
    memset(sColourIndex, 0, sizeof(sColourIndex));
    sNumColours = 0;
    int black = colour_index(0), white = colour_index(0x7FFF), gold = colour_index(0x1F7F), shade = colour_index(0x0C49);
    for (int y = 0; y < BOTTOM_H; y++) {
        unsigned base = mix555(warm_top, warm_low, y * STEPS / BOTTOM_H, STEPS - 1);
        int light = colour_index(base), dark = colour_index(mix555(base, 0, 1, 7));
        for (int x = 0; x < BOTTOM_W; x++) {
            int edge = !results && (y < FLAG || y >= BOTTOM_H - FLAG);
            sPixels[y * BOTTOM_W + x] = edge ? ((x ^ y) & 4 ? white : black)
                                        : (results ? ((x + y / 6) ^ (y - x / 10 + 32)) & 32 : select ? (x + (y < BOTTOM_H / 2 ? BOTTOM_H - 1 - y : y)) & 32 : (x + y) & 16) ? light : dark;
        }
    }
    if (results && sResultsTitle != NULL) {
        shadowed(ASSET_FONTS_FUNFONT, sResultsTitle, BOTTOM_W / 2, 16, (TextColour) { 255, 255, 255, 0, 255 });
    }
    for (int i = 0; i < HUD_REGIONS; i++) {
        const Rect *p = region_rect(i);
        if (!(sPanels >> i & 1)) continue;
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

/* Pictures as tile_slow() draws them, since the same digits, faces and dots come again and again. Valid as long as the
 * palette and the textures are. */
#define DRAWN_PIXELS 2304
#define DRAWN_SLOTS 128
#define DRAWN_POOL (192 * 1024) /* bytes */
typedef struct {
    const TextureHeader *tex;
    int16_t left, top;
    int32_t scale, angle, flip;
    uint32_t tint;
    int16_t x, y;    /* from the item's position */
    uint8_t w, h;    /* w = 0: too large */
    uint8_t *alpha;
    uint8_t *index;   /* where opaque */
    uint16_t *colour; /* BGR555 */
} Drawn;
static Drawn sDrawnTiles[DRAWN_SLOTS];
static GX_FAR_BSS uint16_t sDrawnPixels[DRAWN_POOL / 2]; /* handed out in order, and all taken back when it is full */
static int sDrawnUsed;

static void forget_drawn(void) {
    for (int i = 0; i < DRAWN_SLOTS; i++) sDrawnTiles[i].tex = NULL;
    sDrawnUsed = 0;
}

void bottom_texture_invalidate(const void *start, uint32_t size) {
    for (int i = 0; i < DRAWN_SLOTS; i++) {
        if ((uintptr_t) sDrawnTiles[i].tex - (uintptr_t) start < size) sDrawnTiles[i].tex = NULL;
    }
}

/* Draws a texture whose upper left corner is at (left, top) from the item's position, before scale and rotation. */
static void tile_slow(const TextureHeader *tex, int left, int top, const HudItem *item, const Rect *clip, Drawn *keep) {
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
    if (keep != NULL) {
        int w = x1 > x0 ? x1 - x0 : 0, h = y1 > y0 ? y1 - y0 : 0;
        if (w > 255 || h > 255 || w * h > DRAWN_PIXELS) return;
        if (sDrawnUsed + w * h * 4 > DRAWN_POOL) {
            const TextureHeader *this = keep->tex;
            forget_drawn();
            keep->tex = this;
        }
        keep->colour = sDrawnPixels + sDrawnUsed / 2;
        keep->alpha = (uint8_t *) (keep->colour + w * h);
        keep->index = keep->alpha + w * h;
        sDrawnUsed += w * h * 4;
        keep->x = x0 - item->x, keep->y = y0 - item->y;
        keep->w = w, keep->h = h;
        memset(keep->alpha, 0, w * h);
    }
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
            if (keep == NULL) {
                put(x, y, out, &plain);
            } else if (out[3] >= 8) {
                int at = (y - y0) * (x1 - x0) + x - x0;
                keep->alpha[at] = out[3];
                keep->colour[at] = out[0] >> 3 | out[1] >> 3 << 5 | out[2] >> 3 << 10;
                if (out[3] >= 250) keep->index[at] = picture_colour(keep->colour[at], 0);
            }
        }
    }
}

static void tile(const TextureHeader *tex, int left, int top, const HudItem *item, const Rect *clip) {
    static const Rect everywhere = { -16384, -16384, 32767, 32767 };
    int angle = (item->angle + 512) & 0xFC00; /* 64 directions */
    uint32_t hash = (uint32_t) (uintptr_t) tex >> 4 ^ (uint32_t) item->scale * 37 ^ (uint32_t) angle >> 6 ^ item->colour >> 16 ^
                    item->colour >> 9 ^ (uint32_t) left * 5 ^ (uint32_t) top * 11;
    hash = (hash * 0x9E3779B1u >> 25) & ~3u; /* sets of 4 */
    Drawn *d = NULL;
    static unsigned victim;
    for (int i = 0; i < 4 && d == NULL; i++) {
        Drawn *t = &sDrawnTiles[hash + i];
        if (t->tex == tex && t->left == left && t->top == top && t->scale == item->scale && t->angle == angle &&
            t->flip == item->flip && t->tint == item->colour) {
            d = t;
        }
    }
    if (d == NULL) {
        d = &sDrawnTiles[hash + (victim++ & 3)];
        HudItem turned = *item;
        turned.angle = angle;
        d->tex = tex, d->left = left, d->top = top, d->scale = item->scale, d->angle = angle, d->flip = item->flip;
        d->tint = item->colour, d->w = d->h = 0;
        tile_slow(tex, left, top, &turned, &everywhere, d);
    }
    if (d->w == 0) {
        tile_slow(tex, left, top, item, clip, NULL);
        return;
    }
    int at_x = item->x + d->x, at_y = item->y + d->y;
    int from = clip->x > at_x ? clip->x - at_x : 0, to = clip->x + clip->w - at_x < d->w ? clip->x + clip->w - at_x : d->w;
    for (int j = clip->y > at_y ? clip->y - at_y : 0; j < d->h && at_y + j < clip->y + clip->h; j++) {
        const uint8_t *alpha = d->alpha + j * d->w, *index = d->index + j * d->w;
        uint8_t *line = sPixels + (at_y + j) * BOTTOM_W + at_x;
        for (int i = from; i < to; i++) {
            int a = alpha[i];
            if (a >= 250) {
                line[i] = index[i];
            } else if (a != 0) {
                static const TextColour plain = { 0, 0, 0, 0, 255 };
                unsigned c = d->colour[j * d->w + i];
                uint8_t rgba[4] = { (c & 31) * 255 / 31, (c >> 5 & 31) * 255 / 31, (c >> 10 & 31) * 255 / 31, a };
                put(at_x + i, at_y + j, rgba, &plain);
            }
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
            int end = clip->x + clip->w;
            if (item->plate_width != 0 && item->x + item->plate_width < end) end = item->x + item->plate_width;
            for (int x = item->x > clip->x ? item->x : clip->x; x < end; x++) sPixels[y * BOTTOM_W + x] = fill;
        }
        return;
    }
    if (item->texture != NULL) {
        tile(item->texture, 0, 0, item, clip);
        return;
    }
    if (item->text != NULL) {
        TextColour colour = { item->colour >> 24, item->colour >> 16, item->colour >> 8, item->font == 0 ? 255 : item->tint, 255 };
        sClip = *clip;
        text_at(item->font == 0 ? ASSET_FONTS_SMALLFONT : item->font - 1, item->text, item->x, item->y, &colour, item->centred);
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
        x1 = item->plate_width != 0 ? x0 + item->plate_width : region->x + region->w;
        y1 = y0 + item->plate;
    } else if (item->text != NULL) {
        x1 = region->x + region->w;
        if (item->centred) x0 = region->x;
        int half = item->font == 0 ? 10 : 20;
        y0 -= half, y1 = item->y + half;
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
        HudItem *copy = &list->items[list->count++];
        *copy = *item;
        copy->hash = 0;
        for (const char *c = item->text; c != NULL && *c != '\0'; c++) copy->hash = copy->hash * 31 + (uint8_t) *c;
    }
}

void bottom_dialogue(char *const *lines, const int16_t *gaps, int count) {
    enum { LINE = 18, TIGHT = 14, ROOM = 146 };
    const Rect *r = &kRegions[HUD_REGION_DIALOGUE];
    int line = LINE, extra = 0;
    for (int i = 1; i < count; i++) extra += gaps[i];
    while (line > TIGHT && count * line + extra * 3 / 4 > ROOM) line--;
    int room = ROOM - count * line; /* for the gaps */
    if (room > extra) room = extra;
    if (room < 0) room = 0;
    int y = r->y + r->h / 2 - ((count - 1) * line + room) / 2 + 1;
    for (int i = 0; i < count; i++) {
        if (i > 0) y += line + (extra != 0 ? gaps[i] * room / extra : 0);
        HudItem item = { .text = lines[i], .font = 1 + ASSET_FONTS_FUNFONT, .centred = 1, .x = r->x + r->w / 2, .y = y, .colour = 0xFFFFFFFF };
        bottom_hud(HUD_REGION_DIALOGUE, &item);
    }
}

int bottom_hud_keep(void) {
    if (sShown != SHOWS_HUD || !(sPanels >> HUD_REGION_STANDINGS & 1)) {
        return 0;
    }
    sKeep = 1;
    sHudMissing = 0;
    return 1;
}

void bottom_results_title(const char *title) {
    sResultsTitle = title;
}

void bottom_hud_map(const Sprite *map, uint32_t colour, int flip, int wide) {
    const Rect *r;
    const Vertex *corners = (const Vertex *) map->textures - 4 * map->numberOfTextures;
    int left = 9999, right = -9999, top = 9999, bottom = -9999, first;
    sHudUsed = sMapUsed = 1;
    if (sMap.sprite == map && sMap.flip == flip && sMap.colour == colour && sMap.wide == wide) {
        return;
    }
    sMap.sprite = map;
    sMap.colour = colour;
    sMap.flip = flip;
    sMap.wide = wide;
    r = region_rect(HUD_REGION_MAP);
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

/* The markers are small and far apart, so each has its own rectangle on the screen. */
static void markers_update(HudList *now, HudList *shown) {
    const Rect *region = region_rect(HUD_REGION_MAP);
    Rect *bounds = sBounds[HUD_REGION_MAP], before[HUD_ITEMS];
    int old = shown->count;
    for (int k = 0; k < old; k++) {
        const Rect *r = &bounds[k];
        before[k] = *r;
        for (int y = r->y; y < r->y + r->h; y++) memcpy(sPixels + y * BOTTOM_W + r->x, sBase + y * BOTTOM_W + r->x, r->w);
    }
    for (int k = 0; k < now->count; k++) {
        bounds[k] = item_bounds(&now->items[k], region);
        draw_item(&now->items[k], region);
    }
    for (int k = 0; k < old || k < now->count; k++) {
        Rect r = { 0, 0, 0, 0 };
        if (k < old) unite(&r, &before[k]);
        if (k < now->count) unite(&r, &bounds[k]);
        int x = r.x & ~3;
        if (r.w != 0) plat_bottom_show(sPixels, sPalette, x, r.y, (r.x + r.w - x + 3) & ~3, r.h);
    }
    shown->count = now->count;
    memcpy(shown->items, now->items, now->count * sizeof(HudItem));
}

void bottom_hud_reset(void) {
    for (int i = 0; i < HUD_REGIONS; i++) sHud[i].count = 0;
    sMap.sprite = NULL;
    sMap.wide = 0;
    sPanels = sHudUsed = sMapUsed = sKeep = 0;
}

static void hud_update(void) {
    static int odd;
    int panels = sPanels;
    odd = !odd;
    for (int i = 0; i < HUD_REGIONS; i++) {
        if (sHud[i].count != 0) panels |= 1 << i;
    }
    if (sMap.sprite != NULL) panels |= 1 << HUD_REGION_MAP;
    int fresh = sShown != SHOWS_HUD || panels != sPanels || memcmp(&sMap, &sMapShown, sizeof(sMap)) != 0;
    sPanels = panels;
    if (fresh) {
        hud_background();
        if (sMap.sprite != NULL) {
            HudItem map = { .sprite = sMap.sprite, .x = sMapX, .y = sMapY, .scale = sMapScale, .flip = sMap.flip, .colour = sMap.colour };
            draw_item(&map, region_rect(HUD_REGION_MAP));
        }
        memcpy(sBase, sPixels, sizeof(sBase));
        sMapShown = sMap;
        sShown = SHOWS_HUD;
    }
    for (int i = 0; i < HUD_REGIONS; i++) {
        const Rect *region = region_rect(i);
        HudList *now = &sHud[i], *shown = &sHudShown[i];
        Rect dirty = { 0, 0, 0, 0 }; /* holds everything that changed */
        if (!(panels >> i & 1)) { /* a region of the other layout: its place belongs to someone else */
            shown->count = 0;
            continue;
        }
        if (!fresh && sKeep && now->count == 0) {
            continue;
        }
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
        if (i == HUD_REGION_MAP && !fresh) {
            if (dirty.w != 0) markers_update(now, shown);
            now->count = 0;
            continue;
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

#ifdef DKR_FPS_LOG
void fps_log(void);
#endif

void bottom_update(void) {
#ifdef DKR_FPS_LOG
    fps_log();
#endif
    if (sHudUsed) {
        sHudUsed = sHudMissing = 0;
        if (!sMapUsed && !sKeep) sMap.sprite = NULL; /* there is none here */
        sMapUsed = 0;
        hud_update();
        sDrawn = sKeep = 0;
        return;
    }
    if (sShown == SHOWS_HUD && !sDrawn && ++sHudMissing < HUD_PATIENCE) {
        sKeep = 0;
        return;
    }
    sMap.sprite = NULL;
    if (!sDrawn && sShown != SHOWS_PLACEHOLDER && gFonts != NULL &&
        gFonts[ASSET_FONTS_FUNFONT].loadedFonts[0] != 0) {
        begin_picture();
        shadowed(ASSET_FONTS_FUNFONT, "DIDDY KONG RACING", BOTTOM_W / 2, BOTTOM_H / 2, (TextColour) { 255, 255, 255, 0, 255 });
        plat_bottom_show(sPixels, sPalette, 0, 0, BOTTOM_W, BOTTOM_H);
        sShown = SHOWS_PLACEHOLDER;
    }
    sDrawn = sKeep = 0;
}
