/* The time trial ghosts, in the save file behind the EEPROM: the fastest one for every track and vehicle. On the N64 they
 * are on a Controller Pak, which has room for six. Each has sectors of its own, so a write that is cut off can damage only
 * the ghost that is being written; that one then counts as missing. */
#include <ultra64.h>
#include "structs.h"
#include "macros.h"
#include "port.h"
#include "ghosts.h"

#define MAGIC 0x31474B44 /* "DKG1" */
#define SLOT_BYTES 4608
#define SLOTS PLAT_GHOSTS
#define NODES 360 /* as in racer.c */

typedef struct {
    u32 magic, sum; /* sum: of everything behind it */
    s16 level, vehicle, character, time, count, unused;
    GhostNode nodes[NODES];
} Ghost;
#define NODES_AT __builtin_offsetof(Ghost, nodes)

_Static_assert(sizeof(Ghost) <= SLOT_BYTES, "a ghost does not fit into its slot");
_Static_assert(PLAT_EEPROM_BYTES + SLOTS * SLOT_BYTES == PLAT_SAVE_BYTES, "size of the save file");

static Ghost sGhost;

static u32 ghost_sum(void) {
    const u8 *p = (const u8 *) &sGhost.level, *end = (const u8 *) &sGhost.nodes[sGhost.count];
    u32 sum = 1;
    while (p < end) {
        sum = sum * 31 + *p++;
    }
    return sum;
}

/* The slot of a ghost, which is then in sGhost; or -1, and a free one in *empty. */
static s32 slot_find(s32 level, s32 vehicle, s32 *empty) {
    s32 i;
    *empty = -1;
    for (i = 0; i < SLOTS; i++) {
        u32 at = PLAT_EEPROM_BYTES + i * SLOT_BYTES;
        plat_eeprom_read(at, &sGhost, NODES_AT);
        if (sGhost.magic == MAGIC && sGhost.count >= 0 && sGhost.count <= NODES) {
            if (sGhost.level != level || sGhost.vehicle != vehicle) {
                continue;
            }
            plat_eeprom_read(at + NODES_AT, sGhost.nodes, sGhost.count * sizeof(GhostNode));
            if (sGhost.sum == ghost_sum()) {
                return i;
            }
        }
        if (*empty < 0) {
            *empty = i;
        }
    }
    return -1;
}

s32 port_ghost_load(s32 level, s32 vehicle, s16 *character, s16 *time, s16 *count, GhostNode *nodes) {
    s32 empty;
    if (slot_find(level, vehicle, &empty) < 0) {
        return FALSE;
    }
    *character = sGhost.character;
    *time = sGhost.time;
    *count = sGhost.count;
    bcopy(sGhost.nodes, nodes, sGhost.count * sizeof(GhostNode));
    return TRUE;
}

void port_ghost_save(s32 level, s32 vehicle, s32 character, s32 time, s32 count, const GhostNode *nodes) {
    s32 empty, i = slot_find(level, vehicle, &empty);
    if (i >= 0 && sGhost.time <= time) {
        return; /* it is faster */
    }
    if (i < 0) {
        i = empty;
    }
    if (i < 0 || count < 0 || count > NODES) {
        plat_log("ghost of level %d not saved\n", (int) level);
        return;
    }
    sGhost.magic = MAGIC;
    sGhost.level = level;
    sGhost.vehicle = vehicle;
    sGhost.character = character;
    sGhost.time = time;
    sGhost.count = count;
    sGhost.unused = 0;
    bcopy(nodes, sGhost.nodes, count * sizeof(GhostNode));
    sGhost.sum = ghost_sum();
    plat_eeprom_write(PLAT_EEPROM_BYTES + i * SLOT_BYTES, &sGhost, NODES_AT + count * sizeof(GhostNode));
}

void port_ghosts_erase(void) {
    static const u32 none = 0xFFFFFFFF;
    s32 i;
    for (i = 0; i < SLOTS; i++) {
        plat_eeprom_read(PLAT_EEPROM_BYTES + i * SLOT_BYTES, &sGhost.magic, sizeof(sGhost.magic));
        if (sGhost.magic == MAGIC) {
            plat_eeprom_write(PLAT_EEPROM_BYTES + i * SLOT_BYTES, &none, sizeof(none));
        }
    }
}
