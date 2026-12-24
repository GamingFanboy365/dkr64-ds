#ifndef HUD_ART_H
#define HUD_ART_H
/* Pictures of the upper screen's HUD, drawn by tools/port/make_hud_art.py for one texel per pixel. */
#include <stdint.h>
extern const uint8_t gHudArtPlace[8][32 * 40 * 2];     /* 1 to 8 */
extern const uint8_t gHudArtSuffix[4][32 * 16 * 2];    /* ST, ND, RD, TH */
extern const uint8_t gHudArtLap[1][32 * 16 * 2];       /* LAP */
extern const uint8_t gHudArtLapDigit[10][16 * 24 * 2]; /* 1 to 9, / */
#endif
