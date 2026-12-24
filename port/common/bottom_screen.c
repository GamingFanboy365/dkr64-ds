/* Draws the touch screen in software, 256 colours, with the game's fonts. The picture for when there is nothing to show
 * is a placeholder. */
#include <string.h>
int strcmp(const char *, const char *);
char *strncpy(char *, const char *, size_t);
void *memset(void *, int, size_t); /* the game's string.h lacks these */
#include "bottom_screen.h"
#include "font.h"
#include "asset_enums.h"
#include "structs.h"
#include "gx.h"

extern FontData *gFonts;
extern s32 gNumberOfFonts;

#define SQUARE 8           /* of the chequered bands */
#define BAND (2 * SQUARE)
#define LETTER_SPACING 40

static GX_FAR_BSS uint8_t sPixels[BOTTOM_W * BOTTOM_H] __attribute__((aligned(32)));
static GX_FAR_BSS uint8_t sColourIndex[32768]; /* palette entry + 1 of a colour, 0 if it has none */
static uint16_t sPalette[256] __attribute__((aligned(32)));
static int sNumColours;
static enum { SHOWS_NOTHING, SHOWS_PLACEHOLDER, SHOWS_NAME_ENTRY } sShown;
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

static void put(int x, int y, const uint8_t *rgba, const TextColour *t) {
    int a = rgba[3] * t->opacity / 255;
    if (a < 8 || x < 0 || x >= BOTTOM_W || y < 0 || y >= BOTTOM_H) {
        return;
    }
    uint8_t *at = &sPixels[y * BOTTOM_W + x];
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
static void text(int font_id, const char *s, int x, int y, const TextColour *colour) {
    if (font_id >= gNumberOfFonts || gFonts[font_id].loadedFonts[0] == 0) {
        return;
    }
    const FontData *font = &gFonts[font_id];
    int width = 0;
    for (int pass = 0; pass < 2; pass++) {
        int at = x - width / 2;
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
    plat_bottom_show(sPixels, sPalette);
    sShown = SHOWS_NAME_ENTRY;
}

void bottom_update(void) {
    if (!sDrawn && sShown != SHOWS_PLACEHOLDER && gFonts != NULL && gFonts[ASSET_FONTS_FUNFONT].loadedFonts[0] != 0) {
        begin_picture();
        shadowed(ASSET_FONTS_FUNFONT, "DIDDY KONG RACING", BOTTOM_W / 2, 80, (TextColour) { 255, 255, 255, 0, 255 });
        shadowed(ASSET_FONTS_SMALLFONT, "Placeholder", BOTTOM_W / 2, 112, (TextColour) { 255, 255, 255, 0, 255 });
        plat_bottom_show(sPixels, sPalette);
        sShown = SHOWS_PLACEHOLDER;
    }
    sDrawn = 0;
}
