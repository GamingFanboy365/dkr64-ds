#ifndef BOTTOM_SCREEN_H
#define BOTTOM_SCREEN_H
/* The touch screen. It only shows things: the game has no touch controls. */
#include <stdint.h>

#define BOTTOM_W 256
#define BOTTOM_H 192

/* Name entry: call every frame while it is open. `position` is the letter in the middle of the row, with a fraction while
 * it scrolls; `selected` is the chosen one of the 31 (letters, then SP, DEL, OK). */
void bottom_name_entry(const char *title, const char *name, const char *letters, float position, int selected);
/* The letters of the magic codes in 4 rows of 7, and what has been entered: call every frame while they are to be seen. The
 * chosen one is on a light key; there is none if row is negative. */
void bottom_keyboard(const char *entered, int row, int column);
/* Lines of text in the middle of the screen; gaps[i] is extra space above line i. Call every frame while they are to be seen;
 * the strings must stay where they are. */
void bottom_dialogue(char *const *lines, const int16_t *gaps, int count);
/* The race HUD. The game's HUD code hands over what it would have drawn; whatever changed is drawn at the next
 * bottom_update(). Each part of the screen is one region. */
enum { HUD_REGION_BANANAS, HUD_REGION_TIME, HUD_REGION_STANDINGS, HUD_REGION_MAP,
       HUD_REGION_RECORDS, HUD_REGION_CHOICE, /* before a race: best times, vehicles; with a background of their own */
       HUD_REGION_RESULT_TIMES, HUD_REGION_RESULT_RECORDS, HUD_REGION_RESULT_ORDER, /* after a race; as well */
       HUD_REGION_BALLOONS, /* Taj hands over a balloon */
       HUD_REGION_DIALOGUE, /* the text about a piece of an amulet; with a background of its own */
       HUD_REGIONS };
struct TextureHeader;
struct Sprite;
typedef struct {
    const struct TextureHeader *texture; /* either this, with its upper left corner at x, y, */
    const struct Sprite *sprite;         /* or this, with its anchor there, */
    const char *text;                    /* or this, left end and middle of the line there */
    int32_t font;                        /* 0: the small one, all in `colour`; or 1 + the number of a font */
    int32_t tint;                        /* how much of `colour` the letters of the other fonts take on, 0-255 */
    int32_t centred;                     /* x is the middle of the text */
    uint32_t hash;                       /* of the text, set by bottom_hud() */
    int32_t plate;                       /* or a plain bar this high, from there to the region's right edge */
    int32_t plate_width;                 /* unless this is not 0 */
    int32_t frame;
    int32_t x, y;
    int32_t scale;   /* 256 = one texel per pixel */
    int32_t angle;   /* 65536 = a full turn, counterclockwise */
    int32_t flip;    /* left to right */
    uint32_t colour; /* RGBA, multiplies the picture */
} HudItem;
void bottom_hud(int region, const HudItem *item);
/* At the end of a level, before its pictures are freed: forgets what was handed over and removes the panels. A region
 * gets its panel when something first appears in it. */
void bottom_hud_reset(void);
/* After the finish: what the race's HUD shows stays as it is, except in regions that get new items. True until
 * bottom_hud_reset(). Call it every frame. */
int bottom_hud_keep(void);
/* The heading above the regions for the results. Call it before anything is put there. */
void bottom_results_title(const char *title);
/* The course map: fits it into its region. After that, bottom_hud_marker() places things on it; their position is in
 * the map sprite's own coordinates, y up. wide: there are no standings, so it takes up their place as well. */
void bottom_hud_map(const struct Sprite *map, uint32_t colour, int flip, int wide);
void bottom_hud_marker(HudItem *item, float x, float y);

/* When memory that held textures gets new contents. */
void bottom_texture_invalidate(const void *start, uint32_t size);


/* Once per frame, after the menus. Shows the placeholder picture when nothing else was drawn. */
void bottom_update(void);

/* Platform: copies part of a picture of BOTTOM_W x BOTTOM_H palette indices (BGR555 palette of 256) to the screen. x and w
 * are multiples of 4. */
void plat_bottom_show(const uint8_t *pixels, const uint16_t *palette, int x, int y, int w, int h);

#endif
