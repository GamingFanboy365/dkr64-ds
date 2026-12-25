/* Debug aid for test runs; does nothing unless DKR_DEBUG is set. The DSi program contains it only when built with
 * DEBUG_SCRIPT='...' (see port/nds/Makefile). The script: "frame:command[:arg...],..." with decimal numbers:
 *   bot:1        from now on the game's own computer player holds controller 1 whenever a race runs (0: off)
 *   level:N[:V]  fades out, then loads level N (AssetLevelHeadersEnum) with vehicle V, as the game's own teleport does
 *   balloons:N   every world has N golden balloons;  flags:N:F sets the course flags of level N (1 seen, 2 won, 4 silver)
 *   silver:N     level N is a silver coin race from now on;  taj:V  Taj's race with vehicle V, in the central area
 *   bananas:N, item:T:L  for player 1's racer: bananas; balloon type T (0 red.. 4 rainbow) at level L
 *   clock:N      the current lap has taken N sixtieths of a second so far
 *   drive:X:Z    steers player 1 to a place; the next one follows when it is reached
 *   win:0        player 1 has done all laps of the race
 *   warp:B:N     puts player 1 at the Nth object (from 0) with behaviour B (ObjectBehaviours, e.g. 7 exit, 77 golden balloon)
 *   keys:N       bits of the keys to the challenges that the player has
 *   door:N       every exit of this level leads to level N
 *   say:N        shows text N of the game (as in set_current_text());  talk:N  calls Taj, who begins with page -N (menu.c)
 *   amulet:K:N   the scene with piece N (1-4) of Wizpig's (K = 0) or T.T.'s (K = 1) amulet, then the central area
 *   racer        prints player 1's state;  objects  lists what lies around: balloons, exits, characters */
#include "structs.h"
#include "enums.h"
#include "game_ui.h"
#include "thread3_main.h"
#include "objects.h"
#include "racer.h"
#include "game.h"
#include "asset_loading.h"
#include "asset_enums.h"
#include "object_functions.h"
#include "math_util.h"
#include <PR/os_cont.h>
#include "port.h"
#ifdef DKR_DEBUG_SCRIPT
#define SCRIPT DKR_DEBUG_SCRIPT
#else
char *getenv(const char *);
#define SCRIPT getenv("DKR_DEBUG")
#endif
char *strchr(const char *, int);
int sscanf(const char *, const char *, ...);

extern s32 gCurrentRacerInput, gCurrentStickX, gCurrentStickY;
extern u32 gCurrentButtonsPressed;
extern s8 gIsPaused;
void set_current_text(s32);
void set_next_taj_challenge_menu(s32);
static int sBot;
static struct {
    int x, z;
} sWay[32];
static int sWayFirst, sWayLast;

static Object *player_one(void) {
    s32 n;
    Object **r;
    if (get_game_mode() != GAMEMODE_INGAME || (r = get_racer_objects(&n)) == NULL) {
        return NULL;
    }
    for (int i = 0; i < n; i++) {
        if (r[i]->racer->playerIndex == PLAYER_ONE) {
            return r[i];
        }
    }
    return NULL;
}

static void command(const char *s, unsigned frame) {
    char name[16];
    int a = 0, b = -1;
    Settings *set = get_settings();
    Object *p = player_one();
    if (sscanf(s, "%*u:%15[a-z]:%d:%d", name, &a, &b) < 1) {
        return;
    }
    plat_log("%06u: debug %s %d %d\n", frame, name, a, b);
    switch (name[0] << 8 | name[1]) {
        case 'b' << 8 | 'o':
            sBot = a;
            break;
        case 'l' << 8 | 'e':
            begin_level_teleport(a);
            set_level_default_vehicle(b >= 0 ? b : leveltable_vehicle_default(a));
            break;
        case 'b' << 8 | 'a':
            if (name[2] == 'l') {
                for (int i = 0; i < 6; i++) set->balloonsPtr[i] = a;
            } else if (p != NULL) {
                p->racer->bananas = a;
            }
            break;
        case 'f' << 8 | 'l':
            set->courseFlagsPtr[a] |= b;
            break;
        case 'c' << 8 | 'l':
            if (p != NULL) {
                p->racer->lap_times[p->racer->lap] = a;
            }
            break;
        case 's' << 8 | 'i':
            set->courseFlagsPtr[a] = 3;
            set->bosses |= 0x3E;
            break;
        case 's' << 8 | 'a':
            set_current_text(a);
            break;
        case 'a' << 8 | 'm':
            if (a) {
                set->ttAmulet = b;
            } else {
                set->wizpigAmulet = b;
            }
            level_properties_push(ASSET_LEVEL_CENTRALAREAHUB, 0, VEHICLE_CAR, CUTSCENE_ID_NONE);
            level_properties_push(a ? ASSET_LEVEL_TTAMULETSEQUENCE : ASSET_LEVEL_WIZPIGAMULETSEQUENCE, 0, -1, b - 1);
            level_transition_begin(0);
            break;
        case 't' << 8 | 'a':
            if (name[2] == 'l') {
                set_next_taj_challenge_menu(a);
                set_taj_status(TAJ_TELEPORT);
                break;
            }
            init_racer_for_challenge(a);
            break;
        case 'i' << 8 | 't':
            if (p != NULL) {
                p->racer->balloon_type = a;
                p->racer->balloon_level = b;
                p->racer->balloon_quantity = ((s8 *) get_misc_asset(ASSET_MISC_BALLOON_DATA))[a * 10 + b * 2 + 1];
            }
            break;
        case 'd' << 8 | 'r':
            sWay[sWayLast % 32].x = a;
            sWay[sWayLast++ % 32].z = b;
            break;
        case 'k' << 8 | 'e':
            set->keys = a;
            break;
        case 'w' << 8 | 'i':
            if (p != NULL) {
                p->racer->lap = level_header()->laps;
            }
            break;
        case 'w' << 8 | 'a': {
            s32 first, count, nth = b < 0 ? 0 : b;
            Object **list = objGetObjList(&first, &count);
            for (int i = first; i < count && p != NULL; i++) {
                if (list[i]->behaviorId == a && nth-- == 0) {
                    p->trans.x_position = list[i]->trans.x_position;
                    p->trans.y_position = list[i]->trans.y_position;
                    p->trans.z_position = list[i]->trans.z_position;
                    break;
                }
            }
            break;
        }
        case 'd' << 8 | 'o': {
            s32 first, count;
            Object **list = objGetObjList(&first, &count);
            for (int i = first; i < count; i++) {
                if (list[i]->behaviorId == BHV_EXIT) {
                    ((s8 *) list[i]->level_entry)[8] = a;
                }
            }
            break;
        }
        case 'o' << 8 | 'b': {
            s32 first, count;
            Object **list = objGetObjList(&first, &count);
            for (int i = first; i < count; i++) {
                Object *o = list[i];
                if (o->behaviorId == BHV_GOLDEN_BALLOON || o->behaviorId == BHV_EXIT || o->behaviorId == BHV_PARK_WARDEN ||
                    o->behaviorId == BHV_TROPHY_CABINET || o->behaviorId == BHV_RACER) {
                    plat_log("  behaviour %d at %d %d %d", o->behaviorId, (int) o->trans.x_position, (int) o->trans.y_position,
                             (int) o->trans.z_position);
                    if (o->behaviorId == BHV_EXIT) {
                        plat_log(" to level %d", ((s8 *) o->level_entry)[8]);
                    }
                    plat_log("\n");
                }
            }
            break;
        }
        case 'r' << 8 | 'a':
            if (p != NULL) {
                Object_Racer *r = p->racer;
                plat_log("  level %d type %d at %d %d %d, lap %d, place %d, finished %d, bananas %d, balloon %d x%d l%d\n", level_id(),
                         level_type(), (int) p->trans.x_position, (int) p->trans.y_position, (int) p->trans.z_position,
                         r->lap, r->racePosition, r->raceFinished, r->bananas, r->balloon_type, r->balloon_quantity, r->balloon_level);
            }
            break;
    }
}

void debug_hook(unsigned frame, uint16_t *buttons, int8_t *stick_x, int8_t *stick_y) {
    static unsigned done;
    const char *s = SCRIPT;
    unsigned at;
    if (s == NULL) {
        return;
    }
    while (s != NULL && done < frame) {
        if (sscanf(s, "%u:", &at) == 1 && at > done && at <= frame) {
            command(s, frame);
        }
        s = strchr(s, ',');
        s = s ? s + 1 : NULL;
    }
    done = frame;
    Object *p = sBot || sWayFirst != sWayLast ? player_one() : NULL;
    if (p == NULL || gIsPaused || p->racer->raceFinished || p->racer->exitObj != NULL || get_race_countdown() != 0) {
        return;
    }
    if (sWayFirst != sWayLast || is_in_time_trial()) { /* the computer only accelerates to keep up with others */
        float x = sWay[sWayFirst % 32].x, z = sWay[sWayFirst % 32].z;
        if (is_in_time_trial()) {
            CheckpointNode *next = find_next_checkpoint_node(p->racer->nextCheckpoint, 0);
            x = next->x, z = next->z;
        }
        x -= p->trans.x_position, z -= p->trans.z_position;
        s16 turn = (s16) (arctan2_f(x, z) - 0x8000 - p->racer->steerVisualRotation);
        int stick = -turn >> 4;
        if (!is_in_time_trial() && x * x + z * z < 60 * 60) {
            sWayFirst++;
            plat_log("%06u: at %d %d\n", frame, sWay[(sWayFirst - 1) % 32].x, sWay[(sWayFirst - 1) % 32].z);
        }
        *stick_x = stick > 70 ? 70 : stick < -70 ? -70 : stick;
        if (p->racer->velocity > -(turn > 0x1800 || turn < -0x1800 ? 2.0f : is_in_time_trial() ? 20.0f : 8.0f)) {
            *buttons |= A_BUTTON;
        }
        return;
    }
    s32 keep[4] = { gCurrentRacerInput, gCurrentStickX, gCurrentStickY, gCurrentButtonsPressed };
    racer_AI_pathing_inputs(p, p->racer, 2);
    *buttons |= gCurrentRacerInput | (gCurrentButtonsPressed & Z_TRIG);
    *stick_x = gCurrentStickX > 0 ? gCurrentStickX + 8 : gCurrentStickX < 0 ? gCurrentStickX - 8 : 0;
    *stick_y = gCurrentStickY > 0 ? gCurrentStickY + 8 : gCurrentStickY < 0 ? gCurrentStickY - 8 : 0;
    gCurrentRacerInput = keep[0], gCurrentStickX = keep[1], gCurrentStickY = keep[2], gCurrentButtonsPressed = keep[3];
}

#ifdef DKR_DEBUG_SCRIPT
/* Linked with --wrap=plat_pad */
int __real_plat_pad(int port, uint16_t *buttons, int8_t *stick_x, int8_t *stick_y);
int __wrap_plat_pad(int port, uint16_t *buttons, int8_t *stick_x, int8_t *stick_y) {
    int there = __real_plat_pad(port, buttons, stick_x, stick_y);
    if (port == 0) {
        debug_hook(plat_vblank_count(), buttons, stick_x, stick_y);
    }
    return there;
}
#endif
