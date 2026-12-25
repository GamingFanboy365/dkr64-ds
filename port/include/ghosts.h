#ifndef GHOSTS_H
#define GHOSTS_H
/* The player's time trial ghosts in the save file (port/common/ghosts.c). */
#include "structs.h"

/* The ghost for this track and vehicle; returns whether there is one. nodes has room for 360. */
s32 port_ghost_load(s32 level, s32 vehicle, s16 *character, s16 *time, s16 *count, GhostNode *nodes);
/* Keeps this one, unless the one that is there is faster. */
void port_ghost_save(s32 level, s32 vehicle, s32 character, s32 time, s32 count, const GhostNode *nodes);
void port_ghosts_erase(void);

#endif
