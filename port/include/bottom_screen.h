#ifndef BOTTOM_SCREEN_H
#define BOTTOM_SCREEN_H
/* The touch screen. It only shows things: the game has no touch controls. */
#include <stdint.h>

#define BOTTOM_W 256
#define BOTTOM_H 192

/* Name entry: call every frame while it is open. `position` is the letter in the middle of the row, with a fraction while
 * it scrolls; `selected` is the chosen one of the 31 (letters, then SP, DEL, OK). */
void bottom_name_entry(const char *title, const char *name, const char *letters, float position, int selected);
/* Once per frame, after the menus. Shows the placeholder picture when nothing else was drawn. */
void bottom_update(void);

/* Platform: copies a picture of BOTTOM_W x BOTTOM_H palette indices (BGR555 palette of 256) to the screen. */
void plat_bottom_show(const uint8_t *pixels, const uint16_t *palette);

#endif
