/* A test build's controller (N64_AUTOPLAY=1, n64/Makefile): controller 1's input from a script, for
 * checking in an emulator that the game plays. */
#ifdef N64_AUTOPLAY
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apart.h"
#include "types.h"
#include "level_table.h"
#include "object_fields.h"
#include "sm64.h"
#include "behavior_data.h"
#include "engine/math_util.h"
#include "engine/surface_collision.h"
#include "game/level_update.h"
#include "game/area.h"
#include "game/camera.h"
#include "game/ingame_menu.h"
#include "game/mario.h"
#include "game/mario_misc.h"
#include "game/object_helpers.h"
#include "game/object_list_processor.h"
#include "game/game_init.h"
#include "game/main.h"
#include "game/rumble_init.h"
#include "game/save_file.h"
#include "course_table.h"
#include "pc/network/network_player.h"
#include "pc/network/sync_object.h"
#include "pc/network/network.h"
#include "link.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_panel_playerlist.h"
#include "game/level_info.h"
#include "dialog_ids.h"
#include "lobby.h"
#include "game/interaction.h"
#include "game/obj_behaviors.h"
#include "game/hardcoded.h"
#include "mods.h"
#include "mods/horse.h"
#include "mods/hide_and_seek.h"
#include "host_settings.h"
#include "engine/surface_load.h"
#include "n64/regions.h"
#include "pc/lua/utils/smlua_level_utils.h"
#include "audio/internal.h"
#include "audio/heap.h"
#include "audio/load.h"
#include "audio/external.h"
#include "data/dynos.c.h"
#include "characters.h"
#include "behavior_table.h"
#include "mod_assets.h"
#include "paging.h"
s32 n64_save_read(u16 block, void *buffer, u32 bytes); /* n64/src/save.c */
void n64_save_write(u16 block, const void *buffer, u32 bytes);
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_obj_utils.h"
#include "goddard/gd_main.h"
#undef printf /* gd_main.h's: Goddard's own, which logs nothing */

extern u32 gGlobalTimer;
extern u32 gHeapUsed, gHeapPeak; /* n64/src/libc.c */
u32 n64_hud_lists(void); /* n64/src/hud_kept.c */
/* that, but for the lists the HUD's texts are kept as: a popup's goes up to 104 frames after it */
UNUSED static u32 heap_used(void) { return gHeapUsed - n64_hud_lists(); }
void n64_heap_log(void);
void n64_lua_heap_log(void); /* n64/src/lua_host.c */

#ifdef N64_AUTOPLAY_MODON
#include "laotmod.h"
#endif
#ifndef N64_AUTOPLAY_AREA
#define N64_AUTOPLAY_AREA 1 /* the one of each level's that the test goes to */
#endif
/* the tests of linked consoles (n64/tools/link_test.sh), which start in the menus, as a room does
 * (lobby_phase) */
#if defined(N64_AUTOPLAY_DO_goomba) || defined(N64_AUTOPLAY_DO_djui) || (defined(N64_AUTOPLAY_DO_fps) && N64_AUTOPLAY_PLAYERS != 1) \
    || defined(N64_AUTOPLAY_DO_coop) || defined(N64_AUTOPLAY_DO_leave) || defined(N64_AUTOPLAY_DO_vanish) || defined(N64_AUTOPLAY_DO_passon) \
    || defined(N64_AUTOPLAY_DO_kick) || defined(N64_AUTOPLAY_DO_bubble) || defined(N64_AUTOPLAY_DO_hostmods) \
    || defined(N64_AUTOPLAY_DO_stars) || defined(N64_AUTOPLAY_DO_menus) \
    || defined(N64_AUTOPLAY_DO_horse) || defined(N64_AUTOPLAY_DO_horsegame) || defined(N64_AUTOPLAY_DO_horseroutes) \
    || defined(N64_AUTOPLAY_DO_horselate) || defined(N64_AUTOPLAY_DO_hideseek) || defined(N64_AUTOPLAY_DO_luasync) \
    || defined(N64_AUTOPLAY_DO_moveslink) || defined(N64_AUTOPLAY_DO_worldlink) \
    || (defined(N64_AUTOPLAY_DO_flood) && N64_AUTOPLAY_PLAYERS != 1)
#define N64_AUTOPLAY_LINKED 1
#endif
/* the tests of a whole HORSE game, from its file select button and setup (lobby_phase) */
#if defined(N64_AUTOPLAY_DO_horsegame) || defined(N64_AUTOPLAY_DO_horseroutes) || defined(N64_AUTOPLAY_DO_horselate) \
    || defined(N64_AUTOPLAY_MOD_horse)
#define N64_AUTOPLAY_HORSE_GAME 1
#endif
/* the fps test with a mod's game on (N64_AUTOPLAY_MOD=hideseek|horse): the mod takes everyone to each course */
#if defined(N64_AUTOPLAY_MOD_hideseek) || defined(N64_AUTOPLAY_MOD_horse)
#define N64_AUTOPLAY_MOD_GAME 1
#endif

/* whether the console boots into its title screen and file select (n64/src/n64_main.c): the lobby's test
 * and the linked consoles' */
#if defined(N64_AUTOPLAY_DO_lobby) || defined(N64_AUTOPLAY_LINKED)
bool gN64AutoplayMenus = TRUE;
#else
bool gN64AutoplayMenus = FALSE;
#endif

/* whether the game's clock of thirtieths counts frames (n64/src/stubs.c's clock_elapsed_ticks): one console's
 * tests, whose sums compare builds (state_sum). The linked consoles' keep the real one, as a game. */
#ifdef N64_AUTOPLAY_LINKED
bool gN64AutoplayFrameClock = FALSE;
#else
bool gN64AutoplayFrameClock = TRUE;
#endif

/* N64_AUTOPLAY_BODY_AGAIN=N: every Mario's body, the local player's too and however near, drawn anew only every Nth
 * frame and as last drawn in between (src/game/rendering_graph_node.c's body_again), for its pictures; 0: as a
 * game has it */
#ifdef N64_AUTOPLAY_BODY_AGAIN
u8 gN64BodyAgainEvery = N64_AUTOPLAY_BODY_AGAIN;
#else
u8 gN64BodyAgainEvery = 0;
#endif

static const struct { u32 until; u16 button; s8 x, y; } sScript[] = {
    { 3000, 0, 0, 0 },          /* the intro and its dialogs: A every 20 frames (below) */
    { 3030, 0, 0, -80 },        /* run toward the camera, then stand facing it */
    { 3290, 0, 0, 0 },
    { 0xFFFFFFFF, 0, 0, 0 },
};

/* After the script: into the castle, a walk through each of its doors, a visit to each course (below),
 * then through the castle's front door and back every 300 frames, as a door does it (level_trigger_warp
 * with the door's warp node, 0, both ways), fades and all. */
#define TOUR_START 3450
#define DOOR_FRAMES 240
#define MAX_DOORS 40
#define AWAY 0xFFFFFFFF
static bool sTourDone, sCoursesDone;

static void door_warp(u8 node) {
    static struct Object sDoor; /* a stand-in for the door Mario used: its parameters name the node */
    static u32 sSwitches;
    sDoor.oBehParams = node << 16;
    gMarioStates[0].usedObj = &sDoor;
    level_trigger_warp(&gMarioStates[0], WARP_OP_WARP_DOOR);
    printf("autoplay: door %u from level %d, frame %u, heap %u\n", ++sSwitches, gCurrLevelNum, gGlobalTimer,
           gHeapUsed);
}

static void switch_levels(void) {
    if (gGlobalTimer == 3300 || (sCoursesDone && gGlobalTimer % 300 == 0)) { door_warp(0); }
}

/* The area's doors, ordered by position: the object list's order changes when the area loads again. */
static s32 find_doors(struct Object **doors) {
    struct ObjectNode *head = &gObjectLists[OBJ_LIST_SURFACE];
    s32 count = 0;
    for (struct ObjectNode *n = head->next; n != head && count < MAX_DOORS; n = n->next) {
        struct Object *o = (struct Object *) n;
        if (!obj_has_behavior(o, bhvDoor) && !obj_has_behavior(o, bhvStarDoor) && !obj_has_behavior(o, bhvDoorWarp)) {
            continue;
        }
        s32 i = count++;
        while (i > 0 && (doors[i - 1]->oPosX > o->oPosX
                         || (doors[i - 1]->oPosX == o->oPosX && doors[i - 1]->oPosZ > o->oPosZ))) {
            doors[i] = doors[i - 1];
            i--;
        }
        doors[i] = o;
    }
    return count;
}

/* Mario walks into each door of the castle's first area in turn: put 120 units in front of its middle
 * (a door's position is its hinge, the door 154 units along its x axis), the stick toward it, A for the
 * dialogs of the locked ones; if it's neither opened nor said it's locked in 100 frames, again from its
 * other side. When one takes him out of the area, he comes back through the area's warp
 * to it for the next. Each door's log says whether he opened it or got a dialog, and the room he's in. */
static void tour_doors(OSContPad *pad) {
    static s32 sDoor;
    static u32 sStepStart = TOUR_START, sWarpBackAt;
    static bool sOpened;
    static s32 sDialog;
    struct MarioState *m = &gMarioStates[0];
    if (sTourDone || gGlobalTimer < TOUR_START) { return; }
    if (gCurrLevelNum != LEVEL_CASTLE || gCurrAreaIndex != 1) {
        if (sStepStart != AWAY) { /* through a door out of the area: back once its fade in is done */
            printf("autoplay: door %d: opened, led to level %d area %d, frame %u\n", sDoor, gCurrLevelNum,
                   gCurrAreaIndex, gGlobalTimer);
            sDoor++;
            sStepStart = AWAY;
            sWarpBackAt = gGlobalTimer + 90;
        }
        if (gGlobalTimer == sWarpBackAt) { /* through the area's warp to the castle's first area */
            u8 node = 0;
            for (struct ObjectWarpNode *w = gCurrentArea ? gCurrentArea->warpNodes : NULL; w != NULL; w = w->next) {
                if ((w->node.destLevel & 0x7F) == LEVEL_CASTLE && w->node.destArea == 1) { node = w->node.id; }
            }
            door_warp(node);
        }
        return;
    }
    if (sStepStart == AWAY) { sStepStart = gGlobalTimer + 90; }
    if (gGlobalTimer < sStepStart) { return; }
    if (gGlobalTimer - sStepStart == DOOR_FRAMES) {
        printf("autoplay: door %d: %s, dialog %d, room %d\n", sDoor, sOpened ? "opened" : "not opened", sDialog,
               gMarioCurrentRoom);
        sDoor++;
        sStepStart = gGlobalTimer;
    }
    struct Object *doors[MAX_DOORS];
    s32 count = find_doors(doors);
    if (count == 0) { return; } /* the area's objects are gone: on the way out of it */
    if (sDoor >= count) {
        printf("autoplay: through all %d doors, frame %u, heap %u\n", count, gGlobalTimer, gHeapUsed);
        sTourDone = TRUE;
        return;
    }
    struct Object *door = doors[sDoor];
    s16 yaw = door->oFaceAngleYaw;
    f32 middleX = door->oPosX + 77 * coss(yaw), middleZ = door->oPosZ - 77 * sins(yaw);
    u32 t = gGlobalTimer - sStepStart;
    if (t == 0 && get_dialog_id() >= 0) { /* one still open (Bowser's welcome): its end first */
        sStepStart++;
        if (gGlobalTimer % 20 < 3) { pad->button |= A_BUTTON; }
        return;
    }
    if (t == 0) {
        sOpened = FALSE;
        sDialog = -1;
    }
    if (t == 0 || (t == 100 && !sOpened && sDialog < 0)) {
        s16 side = t == 0 ? yaw : yaw + 0x8000;
        m->pos[0] = middleX + 120 * sins(side);
        m->pos[1] = door->oPosY;
        m->pos[2] = middleZ + 120 * coss(side);
        m->faceAngle[1] = side + 0x8000;
        set_mario_action(m, ACT_IDLE, 0);
    }
    if (t == 0) {
        printf("autoplay: door %d of %d (%s) at %d %d %d yaw %04x params %08x, frame %u, heap %u\n", sDoor, count,
               obj_has_behavior(door, bhvDoor) ? "door" : obj_has_behavior(door, bhvStarDoor) ? "star door" : "warp door",
               (s32) door->oPosX, (s32) door->oPosY, (s32) door->oPosZ, (u16) yaw, door->oBehParams, gGlobalTimer,
               gHeapUsed);
    }
    if (t < 200 && !sOpened && m->area != NULL && m->area->camera != NULL) {
        s16 toward = atan2s(middleZ - m->pos[2], middleX - m->pos[0]) - m->area->camera->yaw;
        pad->stick_x = 80 * sins(toward);
        pad->stick_y = -80 * coss(toward);
    }
    if (m->action == ACT_PULLING_DOOR || m->action == ACT_PUSHING_DOOR || m->action == ACT_ENTERING_STAR_DOOR
        || m->action == ACT_UNLOCKING_KEY_DOOR || m->action == ACT_UNLOCKING_STAR_DOOR) {
        sOpened = TRUE;
    }
    if (get_dialog_id() >= 0 && sDialog < 0) { sDialog = get_dialog_id(); }
    if (get_dialog_id() >= 0 && gGlobalTimer % 20 < 3) { pad->button |= A_BUTTON; }
}

/* A warp as a painting does it: to the level's node, after a fade. Its play mode set here, as the end of
 * play_mode_normal would: this runs before the frame's play_mode_normal, whose warp_area would otherwise
 * take it for a warp within the area. */
static void warp_to(s16 level, s16 area, s16 node) {
    initiate_warp(level, area, node, 0);
    play_transition(WARP_TRANSITION_FADE_INTO_COLOR, 30, 0xFF, 0xFF, 0xFF);
    level_set_transition(30, NULL);
    set_play_mode(sWarpDest.type == WARP_TYPE_CHANGE_LEVEL ? PLAY_MODE_CHANGE_LEVEL : PLAY_MODE_CHANGE_AREA);
}

/* Each course, then Bowser's courses and fights, the cap and secret levels, for 600 frames each, from where
 * its painting or entrance leads: A for the act select and the first dialogs,
 * then Mario running in circles and the camera turned (C right) every 40 frames, so it looks all around,
 * but for a pause (pause_course);
 * each logs the most of the frame's gfx pool (n64/src/frame.c) and the heap it used, and the Mario objects
 * there (one, or the one of each connected player). PSS twice, as a player reloading it. Then back into
 * the castle, through its front door's node. */
#ifdef N64_AUTOPLAY_DO_star
#define COURSE_FRAMES 1800 /* the star's cutscenes, dance and exit */
#elif defined(N64_AUTOPLAY_DO_djui) || defined(N64_AUTOPLAY_DO_hostmods)
#define COURSE_FRAMES 1400 /* its steps */
#elif defined(N64_AUTOPLAY_DO_stars) || defined(N64_AUTOPLAY_DO_actselect)
#define COURSE_FRAMES 1500 /* its steps */
#elif defined(N64_AUTOPLAY_DO_coop)
#define COURSE_FRAMES 1500 /* the star's cutscenes, dance and exit */
#elif defined(N64_AUTOPLAY_DO_passon)
#define COURSE_FRAMES 1500 /* its steps */
#elif defined(N64_AUTOPLAY_DO_leave) || defined(N64_AUTOPLAY_DO_vanish) || defined(N64_AUTOPLAY_DO_kick)
#define COURSE_FRAMES 1500 /* its steps, the others' far into theirs */
#elif defined(N64_AUTOPLAY_DO_menus)
#define COURSE_FRAMES 1500 /* its steps */
#elif defined(N64_AUTOPLAY_DO_horse)
#define COURSE_FRAMES 2400 /* its steps, and its checks' last deadline */
#elif defined(N64_AUTOPLAY_DO_credits)
#define COURSE_FRAMES 1500 /* a few of its scenes */
#elif defined(N64_AUTOPLAY_DO_characters)
#define COURSE_FRAMES (240 + CT_MAX * CHARACTER_FRAMES + MENU_FRAMES + 60) /* each character's turn, the menu's */
#elif defined(N64_AUTOPLAY_DO_packs)
#define COURSE_FRAMES (240 + PACKS_FRAMES + 60) /* its steps */
#elif defined(N64_AUTOPLAY_DO_luapacks)
#define COURSE_FRAMES (240 + LUAPACKS_FRAMES + 60) /* its steps */
#elif defined(N64_AUTOPLAY_DO_modspanel)
#define COURSE_FRAMES 1200 /* its steps */
#elif defined(N64_AUTOPLAY_DO_tint)
#define COURSE_FRAMES (240 + TINT_FRAMES + 60) /* its steps */
#elif defined(N64_AUTOPLAY_DO_modmenu)
#define COURSE_FRAMES 2100 /* its steps */
#elif defined(N64_AUTOPLAY_DO_level)
#define COURSE_FRAMES (240 + LEVEL_FRAMES + 60) /* its steps */
#elif defined(N64_AUTOPLAY_DO_world) || defined(N64_AUTOPLAY_DO_worldlink)
#define WORLD_FRAMES 7000
#define COURSE_FRAMES (240 + WORLD_FRAMES + 60) /* its steps */
#elif defined(N64_AUTOPLAY_DO_luasync)
#define COURSE_FRAMES 4500 /* two goes of its mod's steps, or one that joins 70 seconds in */
#elif defined(N64_AUTOPLAY_DO_luarun)
#define COURSE_FRAMES (240 + 540) /* its frames */
#elif defined(N64_AUTOPLAY_DO_luamod)
#define COURSE_FRAMES (240 + LUAMOD_FRAMES + 400) /* its steps, and what its mods take to load */
#elif defined(N64_AUTOPLAY_DO_moves)
#define COURSE_FRAMES (240 + 1120) /* its buttons, twice */
#elif defined(N64_AUTOPLAY_DO_movestest)
#define COURSE_FRAMES (240 + 3100) /* its steps */
#elif defined(N64_AUTOPLAY_DO_movesapart)
#define COURSE_FRAMES (240 + 2900) /* its steps */
#elif defined(N64_AUTOPLAY_DO_moveslink)
#define COURSE_FRAMES 4500 /* one that joins 70 seconds in */
#else
#define COURSE_FRAMES 600
#endif
#ifdef N64_AUTOPLAY_LEVELS
/* A test of a few levels (n64/Makefile's N64_AUTOPLAY_LEVELS): only those, from the boot. */
static const u8 sCourses[] = { N64_AUTOPLAY_LEVELS };
#define LEVELS_START 200
#else
static const u8 sCourses[] = { LEVEL_BOB, LEVEL_WF,  LEVEL_JRB, LEVEL_CCM, LEVEL_BBH, LEVEL_HMC, LEVEL_LLL, LEVEL_SSL,
                               LEVEL_DDD, LEVEL_SL,  LEVEL_WDW, LEVEL_TTM, LEVEL_THI, LEVEL_TTC, LEVEL_RR,
                               LEVEL_BITDW, LEVEL_BOWSER_1, LEVEL_BITFS, LEVEL_BOWSER_2, LEVEL_BITS, LEVEL_BOWSER_3,
                               LEVEL_TOTWC, LEVEL_COTMC, LEVEL_VCUTM, LEVEL_WMOTR, LEVEL_SA, LEVEL_PSS, LEVEL_PSS };
#endif

/* the objects in the pool's lists (gObjectCounter, vanilla's, leaves out its spawner list's) */
static u32 count_objects(void) {
    u32 total = 0;
    for (s32 list = 0; list < NUM_OBJ_LISTS; list++) {
        struct ObjectNode *h = &gObjectLists[list];
        for (struct ObjectNode *n = h->next; n != h; n = n->next) { total++; }
    }
    return total;
}

/* what each object there collides with is a shape: a vanilla object's, in a level of a pack's, isn't where its own level has it (n64/tools/anywhere.py) */
static void check_shapes(void) {
    u32 have = 0, wrong = 0;
    for (u32 i = 0; i < OBJECT_POOL_CAPACITY; i++) {
        struct Object *o = &gObjectPool[i];
        if (o->activeFlags == ACTIVE_FLAG_DEACTIVATED || o->collisionData == NULL) { continue; }
        have++;
        if (*(const s16 *) o->collisionData == COL_INIT()) { continue; }
        wrong++;
        printf("autoplay: object of behavior %u has no shape at %p\n", get_id_from_behavior(o->behavior), o->collisionData);
    }
    printf("autoplay: check objects' shapes: %s (%u of %u wrong)\n", wrong == 0 ? "ok" : "FAIL", wrong, have);
}

static void log_marios(const char *when) {
    printf("autoplay: %s: %u objects in level %d\n", when, count_objects(), gCurrLevelNum);
    struct ObjectNode *head = &gObjectLists[OBJ_LIST_PLAYER];
    for (struct ObjectNode *n = head->next; n != head; n = n->next) {
        struct Object *o = (struct Object *) n;
        if (!obj_has_behavior(o, bhvMario)) { continue; }
        bool drawn = (o->header.gfx.node.flags & GRAPH_RENDER_ACTIVE) && !(o->header.gfx.node.flags & GRAPH_RENDER_INVISIBLE);
        printf("autoplay: %s: Mario object %08x at %d %d %d, %s (flags %04x), state %d\n", when, (u32) o, (s32) o->oPosX,
               (s32) o->oPosY, (s32) o->oPosZ, drawn ? "drawn" : "hidden", o->header.gfx.node.flags, o->oBehParams - 1);
    }
}

/* A pause in a course, u frames after it started: Start, then Start again to go on; in the last course,
 * "Exit course" instead (down, A), back to the castle. Each logs the play mode or level it got to. */
static void pause_course(OSContPad *pad, u32 u, bool exitCourse) {
    if (u < 3) { pad->button |= START_BUTTON; }
    if (u == 30) { printf("autoplay: paused: play mode %d, frame %u\n", sCurrPlayMode, gGlobalTimer); }
    if (!exitCourse) {
        if (u >= 60 && u < 63) { pad->button |= START_BUTTON; }
        if (u == 90) { printf("autoplay: unpaused: play mode %d\n", sCurrPlayMode); }
    } else {
        if (u >= 40 && u < 46) { pad->stick_y = -80; }
        if (u >= 60 && u < 63) { pad->button |= A_BUTTON; }
        if (u == 119) { printf("autoplay: exited the course: level %d\n", gCurrLevelNum); }
    }
}

static struct Object *find_object(const BehaviorScript *behavior) {
    for (s32 list = 0; list < NUM_OBJ_LISTS; list++) {
        struct ObjectNode *h = &gObjectLists[list];
        for (struct ObjectNode *n = h->next; n != h; n = n->next) {
            if (obj_has_behavior((struct Object *) n, behavior)) { return (struct Object *) n; }
        }
    }
    return NULL;
}

/* N64_AUTOPLAY_DO=star (in BOB): King Bob-omb's star as a player gets it. Him beaten (his last action, his
 * dialog, then the star's spawn and its cutscene), Mario next to him, then on the star once it's landed:
 * the star collected, the dance, the save and the exit back to the castle. A every 20 frames for the
 * dialogs. */
static void get_king_bobomb_star(OSContPad *pad, u32 t) {
    static bool sOnStar;
    struct MarioState *m = &gMarioStates[0];
    pad->button = gGlobalTimer % 20 < 3 ? A_BUTTON : 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 300) {
        struct Object *king = find_object(bhvKingBobomb);
        if (king == NULL) { printf("autoplay: no King Bob-omb\n"); return; }
        king->oAction = 7;
        vec3f_set(m->pos, king->oPosX + 200.0f, king->oPosY, king->oPosZ);
        set_mario_action(m, ACT_IDLE, 0);
        printf("autoplay: King Bob-omb beaten at %d %d %d, frame %u\n", (s32) king->oPosX, (s32) king->oPosY,
               (s32) king->oPosZ, gGlobalTimer);
    }
    struct Object *star = t > 300 && !sOnStar ? find_object(bhvStarSpawnCoordinates) : NULL;
    if (star != NULL && star->oAction == 3 && star->oTimer > 20) {
        vec3f_set(m->pos, star->oPosX, star->oPosY - 50.0f, star->oPosZ);
        sOnStar = TRUE;
        printf("autoplay: Mario on the star, frame %u\n", gGlobalTimer);
    }
    if (t > 300 && t % 30 == 0) {
        printf("autoplay: frame %u: level %d area %d, play mode %d, Mario's action %08x, transition %d\n",
               gGlobalTimer, gCurrLevelNum, gCurrAreaIndex, sCurrPlayMode, m->action, gWarpTransition.isActive);
    }
}

/* N64_AUTOPLAY_DO=klepto (in SSL's first act): the sync objects a player alone owns (all of them), then
 * Klepto punched, which drops his star: 30 frames later, what he holds and whether the star is out. */
static void hit_klepto(u32 t) {
    static struct Object *sKlepto;
    if (t == 300) {
        s32 count = 0, owned = 0;
        for (struct SyncObject *so = sync_object_get_first(); so != NULL; so = sync_object_get_next()) {
            count++;
            owned += sync_object_is_owned_locally(so->id);
        }
        printf("autoplay: %d sync objects, %d owned\n", count, owned);
        sKlepto = find_object(bhvKlepto);
        if (sKlepto == NULL) { printf("autoplay: no Klepto\n"); return; }
        printf("autoplay: Klepto holds %d; punched\n", sKlepto->oAnimState);
        sKlepto->oInteractStatus = INT_STATUS_INTERACTED | ATTACK_PUNCH;
    }
    if (t == 330 && sKlepto != NULL) {
        printf("autoplay: Klepto holds %d (nothing is %d), action %d; star %s\n", sKlepto->oAnimState,
               KLEPTO_ANIM_STATE_HOLDING_NOTHING, sKlepto->oAction,
               find_object(bhvStarSpawnCoordinates) != NULL ? "out" : "not out");
    }
}

/* N64_AUTOPLAY_DO=coins (in BOB): a coin formation's coins are there only near Mario, and those collected,
 * here or (as its respawn info says) by another player, don't come back. Mario taken to the formation
 * farthest from where he starts, one coin collected, Mario taken back, another marked collected as
 * another console's would be (network_receive_level_respawn_info), and Mario taken to the formation again,
 * its coins counted at each step. */
static s32 formation_coins(struct Object *formation, u32 *indexes) {
    s32 count = 0;
    *indexes = 0;
    struct ObjectNode *h = &gObjectLists[get_object_list_from_behavior(segmented_to_virtual(bhvYellowCoin))];
    for (struct ObjectNode *n = h->next; n != h; n = n->next) {
        struct Object *coin = (struct Object *) n;
        if (coin->parentObj == formation && coin->activeFlags != ACTIVE_FLAG_DEACTIVATED
            && (obj_has_behavior(coin, bhvYellowCoin) || obj_has_behavior(coin, bhvCoinFormationSpawn))) {
            count++;
            *indexes |= 1 << coin->oBehParams2ndByte;
        }
    }
    return count;
}

static void test_coin_formation(OSContPad *pad, u32 t) {
    static struct Object *sFormation;
    static Vec3f sHome;
    static u32 sRemote;
    struct MarioState *m = &gMarioStates[0];
    u32 indexes;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 300) {
        vec3f_copy(sHome, m->pos);
        f32 farthest = 0;
        struct ObjectNode *h = &gObjectLists[get_object_list_from_behavior(segmented_to_virtual(bhvCoinFormation))];
        for (struct ObjectNode *n = h->next; n != h; n = n->next) {
            struct Object *f = (struct Object *) n;
            f32 d = dist_between_object_and_point(f, sHome[0], sHome[1], sHome[2]);
            if (obj_has_behavior(f, bhvCoinFormation) && d > farthest) { farthest = d; sFormation = f; }
        }
        if (sFormation == NULL) { printf("autoplay: no coin formation\n"); return; }
        s32 c = formation_coins(sFormation, &indexes);
        printf("autoplay: coins: formation %d away, from the start: %d coins\n", (s32) farthest, c);
    }
    if (sFormation == NULL || t < 300) { return; }
    if (t == 300 || t == 420) {
        vec3f_set(m->pos, sFormation->oPosX, sFormation->oPosY + 300.0f, sFormation->oPosZ);
        set_mario_action(m, ACT_FREEFALL, 0);
    }
    if (t == 340 || t == 460) {
        s32 c = formation_coins(sFormation, &indexes);
        printf("autoplay: coins: at the formation: %d coins (indexes %x), collected %x\n", c, indexes,
               sFormation->oCoinUnkF4 & 0xFF);
    }
    if (t == 340) { /* onto a coin: collected */
        struct ObjectNode *h = &gObjectLists[get_object_list_from_behavior(segmented_to_virtual(bhvYellowCoin))];
        for (struct ObjectNode *n = h->next; n != h; n = n->next) {
            struct Object *coin = (struct Object *) n;
            if (coin->parentObj == sFormation && obj_has_behavior(coin, bhvYellowCoin)) {
                vec3f_set(m->pos, coin->oPosX, coin->oPosY, coin->oPosZ);
                break;
            }
        }
    }
    if (t == 370) {
        s32 c = formation_coins(sFormation, &indexes);
        printf("autoplay: coins: one collected: %d coins (indexes %x), collected %x\n", c, indexes,
               sFormation->oCoinUnkF4 & 0xFF);
        vec3f_copy(m->pos, sHome);
        set_mario_action(m, ACT_FREEFALL, 0);
        sRemote = indexes & -indexes; /* another of its coins, collected by another console */
    }
    if (t == 400) {
        s32 c = formation_coins(sFormation, &indexes);
        printf("autoplay: coins: away: %d coins; another console collects index bit %x\n", c, sRemote);
        if (sFormation->respawnInfo != NULL && sFormation->respawnInfoType == RESPAWN_INFO_TYPE_32) {
            *(u32 *) sFormation->respawnInfo |= sRemote << 8;
        } else if (sFormation->respawnInfo != NULL && sFormation->respawnInfoType == RESPAWN_INFO_TYPE_16) {
            *(u16 *) sFormation->respawnInfo |= sRemote << 8;
        }
    }
}

/* N64_AUTOPLAY_DO=goomba (in BOB, consoles linked, n64/tools/link_test.sh): a goomba's owner's moves show
 * on the other consoles, and when it's squished there, it dies on the others. The goomba is the one with the
 * lowest sync ID, the same on all. Player 1's Mario (the first to join) stands 400 units from it, player
 * 2's 600 units on the other side; the nearest player's console owns it, which its walk can change, and 80
 * frames later the console owning it squishes it as a stomp would (its attack status). The host's Mario
 * stays at the start, nearly 4000 units away: its copy of the goomba is too far to run (vanilla's rule), so
 * only the network moves it or ends it; the other player's gets the owner's packets through the host. Each logs the goomba as its console has it
 * (by its sync ID) every 30 frames. */
static struct Object *goomba_by_sync_id(u32 syncId) {
    struct ObjectNode *h = &gObjectLists[get_object_list_from_behavior(segmented_to_virtual(bhvGoomba))];
    struct Object *found = NULL;
    for (struct ObjectNode *n = h->next; n != h; n = n->next) {
        struct Object *g = (struct Object *) n;
        if (!obj_has_behavior(g, bhvGoomba) || g->oSyncID == 0) { continue; }
        if (syncId != 0 ? g->oSyncID == syncId : (found == NULL || g->oSyncID < found->oSyncID)) { found = g; }
    }
    return found;
}

static void squish_goomba(OSContPad *pad, u32 t) {
    static u32 sSyncId;
    static bool sGone, sSquished;
    struct MarioState *m = &gMarioStates[0];
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 250) {
        struct Object *g = goomba_by_sync_id(0);
        if (g == NULL) { printf("autoplay: goomba: none\n"); return; }
        sSyncId = g->oSyncID;
        if (player != 0) {
            vec3f_set(m->pos, g->oPosX + (player == 1 ? 400.0f : -600.0f), g->oPosY + 100.0f, g->oPosZ);
            set_mario_action(m, ACT_FREEFALL, 0);
        }
    }
    if (sSyncId == 0 || sGone) { return; }
    struct Object *g = goomba_by_sync_id(sSyncId);
    if (g == NULL) {
        printf("autoplay: goomba %u: frame %u (t %u): gone\n", sSyncId, gGlobalTimer, t);
        printf("autoplay: checks done\n"); /* its own results are the log's (checks.py: the lobby's, and no hang) */
        sGone = TRUE;
        return;
    }
    if (t >= 330 && !sSquished && sync_object_is_owned_locally(sSyncId)) {
        g->oInteractStatus = INT_STATUS_INTERACTED | INT_STATUS_WAS_ATTACKED | ATTACK_FROM_ABOVE;
        sSquished = TRUE;
        printf("autoplay: goomba %u: frame %u (t %u): squished\n", sSyncId, gGlobalTimer, t);
    }
    if (t % 30 == 0) {
        char away[40] = ""; /* each connected player's Mario's distance, by local index (0 is this console's) */
        for (s32 i = 0, n = 0; i < MAX_PLAYERS; i++) {
            if (gNetworkPlayers[i].connected && gMarioStates[i].marioObj != NULL) {
                n += snprintf(away + n, sizeof(away) - n, " %d", (s32) player_distance(&gMarioStates[i], g));
            }
        }
        printf("autoplay: goomba %u: frame %u (t %u): action %d, at %d %d %d, owned %d; Marios away:%s\n", sSyncId,
               gGlobalTimer, t, g->oAction, (s32) g->oPosX, (s32) g->oPosY, (s32) g->oPosZ,
               sync_object_is_owned_locally(sSyncId), away);
    }
}

/* Player k's Mario (k > 0) 250 * k units further than the last's ahead and to the right of where it stands,
 * on the floor there (unless there's none within 1000 units below: a course's gaps), so the first console's
 * camera sees the others. */
static void place_in_view(struct MarioState *m, u8 player) {
    s16 yaw = m->faceAngle[1] - 0x2000;
    f32 x = m->pos[0] + 250.0f * player * sins(yaw);
    f32 z = m->pos[2] + 250.0f * player * coss(yaw);
    f32 floor = find_floor_height(x, m->pos[1] + 1000.0f, z);
    if (floor < m->pos[1] - 1000.0f) { return; }
    vec3f_set(m->pos, x, floor + 100.0f, z);
    set_mario_action(m, ACT_FREEFALL, 0);
}

/* N64_AUTOPLAY_DO=djui (in BOB, consoles linked, n64/tools/link_test.sh): coopdx's menus and HUD text
 * (DJUI). Each player's Mario stands 250 units further than the last's ahead and to the right of the
 * start, so the host sees the others, nametags over them; their arrivals show as popups. Then the player
 * list (L held), the game paused, the pause panel (R), the player panel (A on its first button), the next
 * character (right on the player panel's first box: Luigi, whose preset the colors then are), the palette editor
 * (down twice, A), its part box left (to its last, the emblem) and right twice (the shirt), its red slider (down,
 * A: Luigi's shirt has none) moved up for 40 frames more for each player than the last's (the stick held right),
 * checked raised, and let go (B), the cap toggled (Z), and back to the game (B twice, then START, which
 * closes the panels and unpauses, as on PC). Each step logs its frame, for screenshots, and the heap; the
 * panels' state and the players' characters every 20 frames after, and from the editor on, their shirts
 * and caps. */
static void check(bool ok, const char *what, s32 value);
static void djui_steps(OSContPad *pad, u32 t) {
    /* its own results are the log's (checks.py: the lobby's, and no hang), the shirts there by now */
    if (t == 1340) { printf("autoplay: checks done\n"); }
    static const struct { u16 from, to, button; const char *what; } sSteps[] = {
        { 400, 460, L_TRIG, "player list" },
        { 500, 503, START_BUTTON, "paused" },
        { 560, 563, R_TRIG, "pause panel" },
        { 620, 623, A_BUTTON, "player panel" },
        { 680, 683, R_JPAD, "next character" },
        { 720, 723, D_JPAD, "to the palette preset" },
        { 740, 743, D_JPAD, "to edit palette" },
        { 760, 763, A_BUTTON, "palette editor" },
        { 800, 803, L_JPAD, "previous part (the emblem)" },
        { 810, 813, R_JPAD, "next part (the overalls)" },
        { 820, 823, R_JPAD, "next part (the shirt)" },
        { 830, 833, D_JPAD, "to red" },
        { 860, 863, A_BUTTON, "red focused" },
        { 1020, 1023, B_BUTTON, "red let go" },
        { 1060, 1063, Z_TRIG, "cap toggled" },
        { 1160, 1163, B_BUTTON, "back to the player panel" },
        { 1200, 1203, B_BUTTON, "back to the pause panel" },
        { 1240, 1243, START_BUTTON, "panels closed and unpaused" },
    };
    struct MarioState *m = &gMarioStates[0];
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 250 && player != 0) { place_in_view(m, player); }
    for (u32 i = 0; i < ARRAY_COUNT(sSteps); i++) {
        if (t < sSteps[i].from || t >= sSteps[i].to) { continue; }
        pad->button = sSteps[i].button;
        if (t == sSteps[i].from) {
            printf("autoplay: djui: %s, frame %u (t %u), heap %u\n", sSteps[i].what, gGlobalTimer, t, gHeapUsed);
        }
    }
    if (t >= 880 && t < 880 + 40 * (player + 1)) { pad->stick_x = 80; }
    if (t == 1010) { check(configPlayerPalette.parts[SHIRT][0] > 0, "the shirt's red raised", configPlayerPalette.parts[SHIRT][0]); }
    if (t >= 740 && t % 20 == 0) {
        extern struct DjuiText *gDjuiPaletteToggle;
        char shirts[48] = "", caps[24] = ""; /* each connected player's, by local index */
        for (s32 i = 0, n = 0, c = 0; i < MAX_PLAYERS; i++) {
            if (!gNetworkPlayers[i].connected) { continue; }
            u8 *shirt = gNetworkPlayers[i].palette.parts[SHIRT];
            u32 flags = gMarioStates[i].flags;
            n += snprintf(shirts + n, sizeof(shirts) - n, " %02x%02x%02x", shirt[0], shirt[1], shirt[2]);
            c += snprintf(caps + c, sizeof(caps) - c, " %s", (flags & MARIO_CAP_ON_HEAD) ? "head"
                                                              : (flags & MARIO_CAP_IN_HAND) ? "hand" : "off");
        }
        printf("autoplay: djui: t %u: shirts:%s, caps:%s, action %x, cutscene %d, toggle text %d\n", t, shirts, caps,
               m->action, gCamera ? gCamera->cutscene : -1,
               gDjuiPaletteToggle ? gDjuiPaletteToggle->base.visible : -1);
    }
    if (t >= 540 && t % 20 == 0) {
        extern bool gDjuiPanelPauseCreated, gInteractableOverridePad;
        extern struct DjuiBase *gDjuiHovered, *gInteractableFocus;
        extern s16 sCurrPlayMode;
        bool djui_panel_is_active(void);
        char models[24] = ""; /* each connected player's character, by local index (0 is this console's) */
        for (s32 i = 0, n = 0; i < MAX_PLAYERS; i++) {
            if (gNetworkPlayers[i].connected) {
                n += snprintf(models + n, sizeof(models) - n, " %u", gNetworkPlayers[i].overrideModelIndex);
            }
        }
        printf("autoplay: djui: t %u: panels %d, pause %d, override %d, hovered %p, focus %p, play mode %d, "
               "characters:%s\n", t, djui_panel_is_active(), gDjuiPanelPauseCreated, gInteractableOverridePad,
               (void *) gDjuiHovered, (void *) gInteractableFocus, sCurrPlayMode, models);
    }
}

/* N64_AUTOPLAY_DO=coop (in BOB, consoles linked, n64/tools/link_test.sh; n64/tools/checks.py checks the
 * logs): what players share. The second player (global index 1) collects the yellow coin nearest the start
 * and the third the red coin nearest it; then the host goes to King Bob-omb, which makes its console his
 * owner (the nearest player's), beats him and collects his star, which takes it out of the course (the
 * star's exit, the host's setting). At the course's end (the consoles' frames apart: the others join later),
 * each console checks what it sees: both coins gone, the star in its save and its count, the host gone from
 * BOB and the others still there; and logs its coin count, which every console's must equal (coopdx shares
 * coins; checks.py compares them). Then the others leave, back to their own games and saves (a guest
 * saves into the host's, in memory): each checks its own save, the others' without the star, the host's
 * with it. A every 20 frames from the beating on, for dialogs. */
static struct Object *nearest_object(const BehaviorScript *behavior, Vec3f pos) {
    struct Object *nearest = NULL;
    f32 best = 0;
    for (s32 list = 0; list < NUM_OBJ_LISTS; list++) {
        struct ObjectNode *h = &gObjectLists[list];
        for (struct ObjectNode *n = h->next; n != h; n = n->next) {
            struct Object *o = (struct Object *) n;
            if (o->activeFlags == ACTIVE_FLAG_DEACTIVATED || !obj_has_behavior(o, behavior)) { continue; }
            f32 d = dist_between_object_and_point(o, pos[0], pos[1], pos[2]);
            if (nearest == NULL || d < best) { nearest = o; best = d; }
        }
    }
    return nearest;
}

/* whether an object of the behavior is still where one was */
static bool object_at(const BehaviorScript *behavior, Vec3f pos) {
    struct Object *o = nearest_object(behavior, pos);
    return o != NULL && dist_between_object_and_point(o, pos[0], pos[1], pos[2]) < 50.0f;
}

static void check(bool ok, const char *what, s32 value) {
    printf("autoplay: check %s: %s (%d)\n", what, ok ? "ok" : "FAIL", value);
}

/* a value every console's must equal (checks.py) */
static void check_same(const char *what, s32 value) {
    printf("autoplay: same %s: %d\n", what, value);
}

/* A star's collection must stall no console (the save written to the EEPROM at the touch stopped the host's
 * game 0.4 s, a player's star 0.27 s, and with it what it passes on to the others): from the frame the star is in
 * this console's save (the collector's at the touch, the others' when its message comes), the longest of the
 * next 30 frames, which end before the collector's exit loads anything. */
static void check_star_stall(u32 collected) {
    extern u32 gN64FramePeriod; /* n64/src/frame.c */
    static u32 sSince, sLongest;
    if (!collected || sSince > 30) { return; }
    if (sSince == 0) { printf("autoplay: star in the save, frame %u\n", gGlobalTimer); }
    if (gN64FramePeriod > 46875 * 60) {
        printf("autoplay: star: a frame of %u ms, %u after it, frame %u\n", gN64FramePeriod / 46875, sSince, gGlobalTimer);
    }
    if (gN64FramePeriod > sLongest) { sLongest = gN64FramePeriod; }
    if (++sSince > 30) { check(sLongest < 46875 * 100, "no frame stalled at the star (its longest, ms)", sLongest / 46875); }
}

/* N64_AUTOPLAY_DO=modstorage (one console, in BOB: N64_AUTOPLAY_LEVELS=9, its save blank): packs' mods' storage
 * (n64/src/mods.c), mods coming as packs' do once the game's going: each saved in a place of its own past the game's
 * mods', found by its name when a mod of that name comes again (its pack delivered again, its next version); one that
 * has grown kept where it was with nothing after it, moved past the others with them after it (its old place given
 * up, so the next of its name has its newer). Then the chip itself has them. */
static u32 sStored[7][4];
static const struct BuiltinMod sStoring[7] = {
    { .name = "Storage A", .storage = sStored[0], .storageSize = 4 },
    { .name = "Storage B", .storage = sStored[1], .storageSize = 4 },
    { .name = "Storage A", .storage = sStored[2], .storageSize = 4 },  /* A again */
    { .name = "Storage B", .storage = sStored[3], .storageSize = 16 }, /* B grown, last */
    { .name = "Storage C", .storage = sStored[4], .storageSize = 4 },
    { .name = "Storage A", .storage = sStored[5], .storageSize = 16 }, /* A grown, B and C after it */
    { .name = "Storage A", .storage = sStored[6], .storageSize = 16 }, /* A again */
};

static void modstorage_steps(OSContPad *pad, u32 t) {
    const struct BuiltinMod *game[] = { &gModPersonalStarCount, &gModHorse, &gModHideAndSeek };
    u16 first = 72; /* past the game's mods' */
    for (u32 i = 0; i < ARRAY_COUNT(game); i++) { first += 1 + (game[i]->storageSize + 7) / 8; }
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t % 10 == 0 && t / 10 < ARRAY_COUNT(sStoring)) {
        u32 k = t / 10;
        if (k == 0) { sStored[0][0] = 0xAAAA0001; }
        if (k == 1) { sStored[1][0] = 0xBBBB0001; }
        n64_mod_add(&sStoring[k], 0x5700 + k);
        printf("autoplay: modstorage: %s (%u bytes) added: %08x %08x, frame %u\n", sStoring[k].name,
               sStoring[k].storageSize, sStored[k][0], sStored[k][1], gGlobalTimer);
        if (k == 0) {
            sStored[0][0] = 0xAAAA0002;
            n64_mod_storage_save(&sStoring[0]);
        }
        if (k == 2) { check(sStored[2][0] == 0xAAAA0002, "a mod of a name had again has what it saved", sStored[2][0]); }
        if (k == 3) {
            check(sStored[3][0] == 0xBBBB0001 && sStored[3][1] == 0, "a mod grown has what it saved, the rest its own",
                  sStored[3][0]);
        }
        if (k == 5) {
            check(sStored[5][0] == 0xAAAA0002, "a mod grown and moved has what it saved", sStored[5][0]);
            sStored[5][0] = 0xAAAA0003;
            n64_mod_storage_save(&sStoring[5]);
        }
        if (k == 6) { check(sStored[6][0] == 0xAAAA0003, "the next of its name has its newer", sStored[6][0]); }
    }
    if (t == 150) { /* a block written a frame: all of them by now */
        struct { u16 magic; u8 mod, sum; u16 size, name; } chip[10]; /* a block each: headers, and A's data's first */
        s32 status = n64_save_read(first, chip, sizeof(chip));
        u16 sizes[] = { chip[0].size, chip[2].size, chip[5].size, chip[7].size };
        printf("autoplay: modstorage: from block %u: sizes %u %u %u %u, the first place's %u %u\n", first, sizes[0],
               sizes[1], sizes[2], sizes[3], chip[0].mod, chip[0].name);
        check(status == 0 && chip[0].magic == 0x4D53 && chip[0].mod == 0 && chip[0].name == 0 && chip[0].size == 4,
              "the chip has A's first place given up", status);
        u32 newer = *(u32 *) &chip[8];
        check(chip[2].size == 16 && chip[5].size == 4 && chip[7].size == 16 && newer == 0xAAAA0003,
              "the chip has B grown in place, C, and A moved with its newer", newer);
        printf("autoplay: checks done\n");
    }
}

/* N64_AUTOPLAY_DO=lua (one console, in BOB): Lua programs compiled by the app, a pack's mod's scripts (netplay/app/src/
 * convert/lua_c.rs's test programs_for_the_console, build/lua_test), a few frames apart, each in a state of its own
 * (n64/src/lua_host.c), its code paged in from the cartridge: each prints what it does compiled for the computer, where that's what Lua itself
 * prints (the first line that isn't in the log), and gives the heap back. */
#ifdef N64_AUTOPLAY_DO_lua
#include "lauxlib.h"
#include "laotmod.h"
#include "characters.h"
#include "lua_host.h"
#include "lua_test.h"
static char sPrinted[0x8000];
static u32 sPrintedLength;

static void lua_printed(const char *s, size_t length) {
    length = MIN(length, sizeof(sPrinted) - 1 - sPrintedLength);
    memcpy(sPrinted + sPrintedLength, s, length);
    sPrintedLength += length;
    sPrinted[sPrintedLength] = '\0';
}

static int lua_print(lua_State *L) {
    for (s32 i = 1, n = lua_gettop(L); i <= n; i++) {
        size_t length;
        const char *s = luaL_tolstring(L, i, &length);
        if (i > 1) { lua_printed("\t", 1); }
        lua_printed(s, length);
        lua_pop(L, 1);
    }
    lua_printed("\n", 1);
    return 0;
}

static void lua_steps(OSContPad *pad, u32 t) {
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    s32 n = t / 5;
    const struct laot_Mod *mod = n64_lua_mod(0);
    if (t == 0) { check(mod != NULL && mod->count == gN64LuaTestCount, "the pack's programs", mod ? mod->count : 0); }
    if (t % 5 != 0 || n > gN64LuaTestCount || mod == NULL) { return; }
    if (n == gN64LuaTestCount) {
        printf("autoplay: checks done\n");
        return;
    }
    u32 heap = gHeapUsed, faults = gN64PagingFaults, start = osGetCount();
    sPrintedLength = 0;
    lua_State *L = n64_lua_open();
    lua_pushcfunction(L, lua_print);
    lua_setglobal(L, "print");
    s32 status = mod->scripts[n].load(L);
    if (status == LUA_OK) { /* its globals in a table of its own, _G behind it, as coopdx gives a mod's scripts (the app's tests too) */
        lua_newtable(L);
        lua_newtable(L);
        lua_pushglobaltable(L);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_setupvalue(L, -2, 1);
        status = lua_pcall(L, 0, 0, 0);
    }
    if (status != LUA_OK) {
        lua_printed("error: ", 7);
        lua_printed(luaL_tolstring(L, -1, NULL), strlen(lua_tostring(L, -1)));
        lua_printed("\n", 1);
    }
    u32 most = gN64LuaHeap;
    n64_lua_close(L);
    printf("autoplay: lua: program %d: %u us, %u page copies, %u bytes of the heap at its end\n", n,
           (osGetCount() - start) / 46875 * 1000, gN64PagingFaults - faults, most);
    const char *got = sPrinted, *wanted = gN64LuaTests[n];
    char what[48];
    snprintf(what, sizeof(what), "program %d prints what it should", (int) n);
    check(strcmp(got, wanted) == 0, what, sPrintedLength);
    for (s32 line = 1; *got != '\0' || *wanted != '\0'; line++) {
        const char *gotEnd = strchr(got, '\n'), *wantedEnd = strchr(wanted, '\n');
        s32 gotLength = gotEnd ? gotEnd - got : (s32) strlen(got), wantedLength = wantedEnd ? wantedEnd - wanted : (s32) strlen(wanted);
        if (gotLength != wantedLength || memcmp(got, wanted, gotLength) != 0) {
            printf("autoplay: lua: its line %d: %.200s\n", line, got);
            printf("autoplay: lua:   and should be: %.200s\n", wanted);
            break;
        }
        got = gotEnd ? gotEnd + 1 : got + gotLength;
        wanted = wantedEnd ? wantedEnd + 1 : wanted + wantedLength;
    }
    check(gHeapUsed == heap && gN64LuaHeap == 0, "its heap given back", gHeapUsed - heap);
}
#endif

static u32 sTestHeap; /* what a test itself has of the heap, to fill it */

/* N64_AUTOPLAY_DO=luarun (one console, in BOB): the ROM's packs' first Lua mod left on, for what its frames cost (the
 * log's `frames:` and `paging:` lines, and what Lua has made each second). Then the heap is filled until 24 KB are left or
 * something finds no room: copies of the mod's code (n64/src/lua_code.c) are given back, the mod still running, and made
 * again once there's room. */
#ifdef N64_AUTOPLAY_DO_luarun
#include "lprefix.h"
#include "lstate.h"
#include "laotmod.h"
#include "lua_host.h"
static void luarun_steps(OSContPad *pad, u32 t) {
    extern u32 gN64LuaMade; /* n64/src/lua_host.c */
    static u32 sMade;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 0) {
        u32 i = 0;
        while (strcmp(gBuiltinMods[i]->name, n64_lua_mod(0)->name) != 0) { i++; }
        gBuiltinModsEnabled |= 1u << i;
    }
    if (t % 60 == 10) {
        void n64_lua_code_log(void); /* n64/src/lua_code.c */
        n64_lua_code_log();
        extern u32 luaR_did[2]; /* n64/lua/lrows.c */
        printf("lua: %u bytes of the heap, %u made a frame; the game's heap %u; %u blocks of long lists packed, %u unpacked\n", gN64LuaHeap, (gN64LuaMade - sMade) / 60, gHeapUsed,
            luaR_did[0], luaR_did[1]);
        sMade = gN64LuaMade;
    }
    extern u8 _heapStart[], _heapEnd[];
    extern u32 gN64LuaCodeHeap; /* n64/src/lua_code.c */
    static u32 sCopies;
    static void **sFill; /* each the one before */
    if (t == 340) {
        sCopies = gN64LuaCodeHeap;
        for (void **p; _heapEnd - _heapStart - gHeapUsed > 0x6000 && gN64LuaCodeHeap == sCopies && (p = malloc(0x300)) != NULL; sFill = p) {
            *p = sFill;
            sTestHeap += 0x300 + 16;
        }
    }
    extern u32 gN64LuaCodeAsk;
    if (t == 376) { gN64LuaCodeAsk = 0x6000; }
    if (t == 378 && sCopies >= 0xA000) { /* (32 KB of them for it, which the game keeps: n64/src/lua_host.c) */
        check(gN64LuaCodeAsk == 1, "the heap full, 24 KB at once for a script as it runs", _heapEnd - _heapStart - gHeapUsed);
    }
    if (t == 380) {
        u32 left = _heapEnd - _heapStart - gHeapUsed;
        check(sCopies != 0 && gN64LuaCodeHeap < sCopies && left >= 0x8000, "the heap full, copies of the mod's code given back", left);
        while (sFill != NULL) {
            void **p = sFill;
            sFill = *p;
            free(p);
        }
        sTestHeap = 0;
        gHeapPeak = 0;
    }
    if (t == 530) {
        check(gN64LuaCodeHeap >= sCopies * 9 / 10 && gLuaState != NULL, "made again with room, the mod on all along", gN64LuaCodeHeap); /* (one that ran with none waits) */
    }
}
#endif

/* N64_AUTOPLAY_DO=moves (one console, in BOB): character N64_AUTOPLAY_CHARACTER with its own moves (n64/src/moves.c), its pack and its
 * mod's in the ROM's: what it does with each button is in the log, for any mod's. */
#ifdef N64_AUTOPLAY_DO_moves
#include "laotmod.h"
#include "moves.h"
#include "lua_host.h"
const char *smlua_anim_util_get_current_animation_name(struct Object *obj) __attribute__((long_call)); /* (paged) */
void obj_spawn_yellow_coins(struct Object *obj, s8 nCoins); /* src/game/obj_behaviors.c */
static u8 last_mod_named(const char *name);
static void moves_steps(OSContPad *pad, u32 t) {
    static const struct { u16 from, to, button; s8 y; } sInputs[] = {
        { 60, 130, 0, 80 }, { 130, 138, A_BUTTON, 80 }, { 142, 146, A_BUTTON, 80 }, { 146, 190, 0, 80 }, { 200, 206, B_BUTTON, 0 },
        { 230, 300, Z_TRIG, 0 }, { 240, 243, B_BUTTON, 0 }, { 250, 253, B_BUTTON, 0 }, { 260, 263, A_BUTTON, 0 }, { 300, 360, 0, 80 },
        { 370, 376, A_BUTTON, 0 }, { 382, 386, Z_TRIG, 0 }, { 420, 426, A_BUTTON, 40 }, { 430, 434, B_BUTTON, 40 }, { 460, 520, 0, 80 }, { 500, 504, B_BUTTON, 80 },
    };
    struct MarioState *m = &gMarioStates[0];
    static u32 sAction;
    static const char *sAnimation;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    for (u32 i = 0; i < ARRAY_COUNT(sInputs); i++) {
        if (t % 560 < sInputs[i].from || t % 560 >= sInputs[i].to) { continue; }
        pad->button |= sInputs[i].button;
        if (sInputs[i].y != 0) { pad->stick_y = sInputs[i].y; }
    }
    if (t == 0) { /* its moves on, and its colors, as the Player menu has them */
        const struct N64CharacterAsset *a = n64_character_asset(gNetworkPlayers[0].overrideModelIndex);
        n64_moves_switch(gNetworkPlayers[0].overrideModelIndex, true);
        for (u32 i = 0; a != NULL && a->hasPalette && i < 3 * PLAYER_PART_MAX; i++) {
            configPlayerPalette.parts[i / 3][i % 3] = a->palette[i / 3] >> (16 - i % 3 * 8);
        }
        gNetworkPlayers[0].palette = gNetworkPlayers[0].overridePalette = configPlayerPalette;
        for (u32 i = 0; n64_lua_mod(i) != NULL; i++) { /* and any other mod of the ROM's, on beside them */
            if (n64_lua_mod(i)->character_count == 0) { gBuiltinModsEnabled |= 1u << last_mod_named(n64_lua_mod(i)->name); }
        }
    }
    if (m->marioObj == NULL) { return; }
    if (t == 20) { obj_spawn_yellow_coins(m->marioObj, 6); }
    const char *animation = smlua_anim_util_get_current_animation_name(m->marioObj);
    if (m->action != sAction || animation != sAnimation) {
        printf("moves: %4u: action %08x, %s animation %s %d, %d a second forward, up %d\n", t, m->action, animation != NULL ? "its" : "Mario's",
               animation != NULL ? animation : "", m->marioObj->header.gfx.animInfo.animID, (s32) (m->forwardVel * 30), (s32) m->vel[1]);
        sAction = m->action;
        sAnimation = animation;
    }
    if (t % 150 == 149) { printf("lua: %u bytes of the heap; the game's heap %u; number %u\n", gN64LuaHeap, gHeapUsed, gN64Moves[0]); }
    /* where to look at it, in an emulator with a picture; its health meter once it's hurt */
    static const u16 sEyes[] = { 40, 90, 126, 136, 150, 250, 262, 300, 384, 400, 408, 640, 700, 760 };
    if (t == 600) { m->health = 0x480; }
    for (u32 i = 0; i < ARRAY_COUNT(sEyes); i++) {
        if (t == sEyes[i]) { printf("autoplay: eye %u\n", i + 1); }
    }
}
#endif

/* N64_AUTOPLAY_DO=movestest (one console, in BOB): n64/tools/lua_tests/moves's characters, their packs in the
 * ROM's (Test Hopper's, Test Plain's, the moves'): what their mod gives them, and the menus' switches for it. */
#if defined(N64_AUTOPLAY_DO_movestest) || defined(N64_AUTOPLAY_DO_moveslink) || defined(N64_AUTOPLAY_DO_movesapart)
#include "moves.h"
#include "lua_host.h"
const char *smlua_anim_util_get_current_animation_name(struct Object *obj) __attribute__((long_call)); /* (paged) */
static s32 moves_count(const char *name) { return gLuaState != NULL ? smlua_get_any_integer_mod_variable(name) : 0; }
static u8 sPlaysAs = CT_N64_PACK;
static void play_as(u8 character) { sPlaysAs = character; }
#endif
/* N64_AUTOPLAY_DO=movesapart (one console, in BOB): characters' moves (n64/tools/lua_tests/moves and moves2) loaded in the time the game's frames
 * have left (n64/src/apart.c), left at each place where they may be, alone and beside a mod that's on (n64/tools/lua_tests/apart); and stopped
 * in the middle. */
#ifdef N64_AUTOPLAY_DO_movesapart
#include "lua_calls.h"
/* each field of coopdx's objects found by its name's hash (n64/tools/lua_fields.py) as by its name, and none that isn't one */
static u32 fields_wrong(void) {
    extern struct LuaObjectTable sLuaObjectAutogenTable[];
    struct LuaObjectField *smlua_get_object_field(u16 lot, const char *key) __attribute__((long_call));
    extern __typeof__(n64_lua_field_find) n64_lua_field_find __attribute__((long_call));
    u32 count = 0, wrong = 0;
    for (u32 i = 0; i < LOT_AUTOGEN_MAX - LOT_AUTOGEN_MIN - 1; i++) {
        const struct LuaObjectTable *of = &sLuaObjectAutogenTable[i];
        for (u32 k = 0; k < of->fieldCount; k++) {
            struct LuaObjectField kept, *is = &of->fields[k];
            char other[80];
            struct LuaObjectField *found = n64_lua_field_find(of->lot, is->key, &kept);
            snprintf(other, sizeof(other), "%s%c", is->key, 'a' + (char) (k % 26));
            wrong += found == NULL || strcmp(found->key, is->key) != 0 || found->valueType != is->valueType || found->valueOffset != is->valueOffset
                     || found->immutable != is->immutable || found->lot != is->lot || (found != is && is->count > 1)
                     || (n64_lua_field_find(of->lot, other, &kept) != NULL) != (smlua_get_object_field(of->lot, other) != NULL);
            count++;
        }
    }
    printf("autoplay: %u fields looked for\n", count);
    return wrong + (count < 2000);
}
static void movesapart_steps(OSContPad *pad, u32 t) {
    enum { HOPPER = CT_N64_PACK, PLAIN, DROPPER };
    static u32 sErrors, sTurns, sUpdates, sFrames, sMissed, sEarly, sHeap, sLoads, sLongest, sLast;
    const struct BuiltinMod *mod = n64_mod_named("Apart Test");
    bool loads = n64_lua_more_goes();
    pad->button = 0;
    pad->stick_x = 0;
    pad->stick_y = 0;
    /* each frame: the mod that's on has been called once, and what's still loading not at all */
    u32 updates = moves_count("apartUpdates"), now = osGetCount();
    if (loads) {
        sFrames++;
        sLongest = MAX(sLongest, now - sLast);
        if (updates != 0 && sUpdates != 0 && updates != sUpdates + 1) { sMissed++; }
        if (gN64Moves[0] != 0 || (gLuaState != NULL && updates == 0)) { sEarly += sFrames > 1; }
    }
    sLast = now;
    sUpdates = updates;
#define LOADED(what, least)                                                                                                   \
    do {                                                                                                                      \
        check(!loads && gN64Moves[0] != 0, what, gN64Moves[0]);                                                               \
        check(sFrames > (least), "in the frames' time, not one's", sFrames);                                                  \
        check(gN64ApartTurns - sTurns >= sFrames && sMissed == 0 && sEarly == 0, "nothing of it seen before", sMissed + sEarly); \
        printf("autoplay: loaded in %u turns, the longest frame %u us\n", gN64ApartTurns - sTurns, sLongest / 47);             \
        sFrames = sMissed = sEarly = sLongest = 0;                                                                            \
        sTurns = gN64ApartTurns;                                                                                              \
    } while (0)
    switch (t) {
        case 1:
            check(mod != NULL && gN64MovesPacks == 2, "the test's mods", gN64MovesPacks);
            check(gLuaState == NULL, "Lua off", 0);
            check(fields_wrong() == 0, "its objects' fields found by their names' hashes", fields_wrong());
            sErrors = gN64LuaErrors;
            gN64ApartTurn = 1; /* (left at each place) */
            n64_moves_switch(HOPPER, true);
            sLast = osGetCount();
            break;
        case 740: /* (some 700 places, one a frame) */
            LOADED("a character's moves, Lua started for them", 60);
            check(moves_count("hopperUpdates") > 10, "its hooks called since", moves_count("hopperUpdates"));
            check(moves_count("hopperDraws") == 6, "what it set for its drawing its own meanwhile", moves_count("hopperDraws"));
            /* stopped in the middle, at different places, as it's another game's or the mods on change */
            gN64ApartTurn = 47 * 300;
            n64_moves_switch(HOPPER, false);
            play_as(PLAIN);
            break;
        case 1060:
            check(gLuaState == NULL, "Lua off again", 0);
            sHeap = heap_used();
            break;
        case 1061 ... 1220: /* begun each 8 frames, and stopped 1 to 7 after it began */
            if ((t - 1061) % 8 == 0) {
                n64_moves_switch(HOPPER, true);
                play_as(HOPPER);
                sLoads += loads;
            } else if ((t - 1061) % 8 == 1 + (t - 1061) / 8 % 7) {
                sLoads += n64_lua_more_goes();
                n64_moves_switch(HOPPER, false);
                play_as(PLAIN);
                smlua_shutdown();
            }
            break;
        case 1240:
            check(sLoads >= 10, "stopped as it was loading", sLoads);
            check(gLuaState == NULL && !gN64Apart && heap_used() <= sHeap + 64, "and nothing kept of it", heap_used() - sHeap);
            check(gN64LuaErrors == sErrors, "with no error", gN64LuaErrors - sErrors);
            sTurns = gN64ApartTurns;
            sFrames = sMissed = sEarly = sLongest = 0;
            gN64ApartTurn = 0; /* (as it is in a game) */
            n64_mod_enable(mod, true);
            break;
        case 1300:
            check(updates > 40, "a mod on", updates);
            gN64ApartTurn = 47 * 600;
            n64_moves_switch(HOPPER, true);
            play_as(HOPPER);
            break;
        case 2100:
            LOADED("moves beside it", 60);
            check(moves_count("hopperUpdates") > 20, "their hooks called since", moves_count("hopperUpdates"));
            gN64ApartTurn = 47 * 600;
            n64_moves_switch(DROPPER, true);
            play_as(DROPPER);
            break;
        case 2500:
            LOADED("another mod's, beside both", 3);
            check(moves_count("apartHooks") == 8, "what the one that's on hooked meanwhile", moves_count("apartHooks"));
            check(moves_count("apartWrong") == 0 && moves_count("apartMarios") > 0, "all it has as it left it", moves_count("apartWrong"));
            check(gN64LuaErrors == sErrors, "with no error", gN64LuaErrors - sErrors);
            check(lua_gettop(gLuaState) == 0, "nothing left on Lua's stack", lua_gettop(gLuaState));
            n64_mod_enable(mod, false);
            n64_moves_switch(HOPPER, false);
            n64_moves_switch(DROPPER, false);
            play_as(PLAIN);
            break;
        case 2850:
            check(gLuaState == NULL && heap_used() <= sHeap + 1024, "all off, and nothing kept", heap_used() - sHeap); /* (but what the other mods' first time leaves) */
            printf("autoplay: checks done\n");
            break;
    }
}
#endif
#ifdef N64_AUTOPLAY_DO_movestest
static bool animated(const char *name) {
    const char *now = smlua_anim_util_get_current_animation_name(gMarioStates[0].marioObj);
    return now != NULL && strcmp(now, name) == 0;
}
static void movestest_steps(OSContPad *pad, u32 t) {
    enum { HOPPER = CT_N64_PACK, PLAIN };
    static const struct { u16 at, button; } sPresses[] = { /* each for 3 frames */
        { 150, A_BUTTON },
        { 270, START_BUTTON }, { 300, R_TRIG }, { 330, A_BUTTON }, { 346, R_JPAD }, { 366, L_JPAD }, { 386, D_JPAD }, { 402, A_BUTTON }, { 430, A_BUTTON }, { 460, START_BUTTON }, /* Player */
        { 490, START_BUTTON }, { 520, R_TRIG }, { 540, D_JPAD }, { 556, D_JPAD }, { 572, A_BUTTON }, /* Mods, the row after the mods' */
        { 650, A_BUTTON }, { 690, A_BUTTON }, { 740, START_BUTTON },
        { 2090, START_BUTTON }, { 2120, R_TRIG }, { 2140, D_JPAD }, { 2156, D_JPAD }, { 2172, D_JPAD }, { 2188, A_BUTTON }, /* the Mod Menu */
        { 2220, A_BUTTON }, { 2240, A_BUTTON }, { 2256, D_JPAD }, { 2272, A_BUTTON }, { 2300, B_BUTTON },
        { 2320, U_JPAD }, { 2340, A_BUTTON }, { 2640, L_CBUTTONS }, { 2670, A_BUTTON }, { 2700, A_BUTTON }, { 2720, A_BUTTON }, { 2740, START_BUTTON }, /* Mods, that row */
    };
    extern u32 gHeapUsed; /* n64/src/libc.c */
    struct MarioState *m = &gMarioStates[0];
    static u32 sHeap;
    static s32 sHops;
    static bool sPlain;
    static bool sAgain; /* a second run with the first's save (n64/tools/icache/n64sim.c's SAVE) */
    const struct LuaHookedModMenuElement *row = gHookedModMenuElements;
    u32 size = 0, on = 0;
    u8 *saved;
    pad->button = 0;
    pad->stick_x = 0;
    pad->stick_y = t >= 100 && t < 140 ? 80 : 0;
    for (u32 i = 0; i < ARRAY_COUNT(sPresses); i++) {
        if (t >= sPresses[i].at && t < sPresses[i].at + 3u) { pad->button = sPresses[i].button; }
    }
    u32 down = t >= 2360 ? t - 2360 : t - 590; /* to the row after the mods' */
    if (t >= 590 && down < 8u * gBuiltinModCount && down % 8 < 3) { pad->button = D_JPAD; }
    if (t == 347 || t == 367) { /* a frame that takes long in the middle of a press, as one that loads something does */
        for (u32 start = osGetCount(); osGetCount() - start < 46875000 / 10 * 4;) {}
    }
    /* where to look at it, in an emulator with a picture */
    static const u16 sEyes[] = { 60, 80, 100, 158, 240, 262, 344, 416, 630, 674, 1290 };
    for (u32 i = 0; i < ARRAY_COUNT(sEyes); i++) {
        if (t == sEyes[i]) { printf("autoplay: eye %u\n", i + 1); }
    }
    if (m->marioObj == NULL) { return; }
    sPlain |= m->marioObj->header.gfx.sharedChild == dynos_model_get_geo(gCharacters[PLAIN].modelId) && gN64Moves[0] != 0;
    switch (t) {
        case 1:
            check(strcmp(gCharacters[HOPPER].name, "Test Hopper") == 0 && strcmp(gCharacters[PLAIN].name, "Test Plain") == 0, "the test's characters", 0);
            free(saved = n64_files_saved("characters' moves", &size));
            sAgain = saved != NULL;
            check(n64_moves_has(HOPPER) && n64_moves_on(HOPPER) == sAgain, sAgain ? "a mod's character has moves, on as saved" : "a mod's character has moves, off at first", 0);
            check(!n64_moves_has(PLAIN), "one with none hasn't", 0);
            check(n64_moves_has(CT_LUIGI) && !n64_moves_on(CT_LUIGI), "nor are Luigi's on, which one gives him", 0);
            check((gN64Moves[0] != 0) == sAgain && (gLuaState != NULL) == sAgain, sAgain ? "its scripts there" : "none of its scripts loaded", gN64Moves[0]);
            n64_moves_switch(HOPPER, true);
            break;
        case 90:
            check(moves_count("hopperUpdates") >= 60, "its hook called each frame, switched on", moves_count("hopperUpdates"));
            check(animated("test_hopper_still"), "standing as it does", m->marioObj->header.gfx.animInfo.animID);
            check(m->marioBodyState->eyeState == MARIO_EYES_DEAD, "with eyes of its own", m->marioBodyState->eyeState);
            break;
        case 138:
            check(animated("test_hopper_runs"), "running as it does, by a function", m->marioObj->header.gfx.animInfo.animID);
            check(m->marioBodyState->handState == MARIO_HAND_PEACE_SIGN, "with a hand of its own", m->marioBodyState->handState);
            break;
        case 145: sHops = moves_count("hopperHops"); break;
        case 162:
            check(moves_count("hopperHops") == sHops + 1, "its move in a jump's place", moves_count("hopperHops") - sHops);
            check(moves_count("hopperHopping") > 5 && m->pos[1] > m->floorHeight, "which it does", moves_count("hopperHopping"));
            break;
        case 220:
            check(moves_count("hopperShapes") > 150, "what it's drawn as its mod's to pick", moves_count("hopperShapes"));
            check(moves_count("hopperFaces") > 20 && moves_count("hopperTurns") > 20, "one's own functions too", moves_count("hopperFaces"));
            check(n64_moves_shapes() == 2, "two shapes read, one of them for two numbers", n64_moves_shapes());
            m->health = 0x500;
            break;
        case 262:
            check(n64_moves_shapes() == 3, "and one in one of them", n64_moves_shapes());
            check(gN64MovesMeter && moves_count("hopperMeter") > 20, "a health meter of its own", moves_count("hopperMeter"));
            check(moves_count("hopperOthers") == 0, "its hooks called for no one else", moves_count("hopperOthers"));
            break;
        case 362:
            check(configPlayerModel == PLAIN, "one step a press in the Player menu, though a frame took long", configPlayerModel);
            check(gN64Moves[0] == 0 && gLuaState != NULL, "another character there without, their mod still loaded", gN64Moves[0]);
            break;
        case 382: check(configPlayerModel == HOPPER && gN64Moves[0] != 0, "and back, with them again", configPlayerModel); break;
        case 420: check(!n64_moves_on(HOPPER) && gN64Moves[0] != 0, "switched off there, theirs till it closes", gN64Moves[0]); break;
        case 440: check(n64_moves_on(HOPPER) && gN64Moves[0] != 0, "and on again", gN64Moves[0]); break;
        case 484:
            free(saved = n64_files_saved("characters' moves", &size));
            check(saved != NULL && size == 2, "kept in the save", size);
            /* (loaded again as it came back in the menu it'd be under 140) */
            check(moves_count("hopperUpdates") > 300, "which go on with the game, loaded once in all", moves_count("hopperUpdates"));
            break;
        case 680: check(gN64HostMovesOff && gN64Moves[0] == 0, "the host's switch off, for all", gN64Moves[0]); break;
        case 730: check(!gN64HostMovesOff && gN64Moves[0] != 0, "and on", gN64Moves[0]); break;
        case 750: n64_moves_switch(HOPPER, false); break;
        case 760: check(gN64Moves[0] == 0 && gLuaState != NULL, "its own switch off, none", gN64Moves[0]); break;
        case 761: n64_moves_switch(HOPPER, true); break;
        case 800:
            check(gN64Moves[0] != 0, "and on", gN64Moves[0]);
            play_as(PLAIN);
            break;
        case 830: check(gN64Moves[0] == 0, "none for one with none", gN64Moves[0]); break;
        case 1130: check(gLuaState == NULL, "Lua's memory given back once no one's had them for a while, no mod on", gN64LuaHeap); break;
        case 1160: sHeap = heap_used(); play_as(CT_LUIGI); break;
        case 1190:
            check(gN64Moves[0] == 0, "nor for Luigi", gN64Moves[0]);
            n64_moves_switch(CT_LUIGI, true);
            break;
        case 1230:
            check(moves_count("luigiUpdates") > 10 && moves_count("hopperUpdates") == 0, "Luigi's, switched on (and loaded in the frames since)", moves_count("luigiUpdates"));
            check(gN64MovesMeter && moves_count("luigiMeter") == 64 + 32 + 32, "a health meter's parts that the mod leaves out", moves_count("luigiMeter"));
            n64_moves_switch(CT_LUIGI, false);
            n64_moves_switch(CT_LUIGI, true);
            play_as(HOPPER);
            break;
        case 1270:
            check(moves_count("hopperUpdates") > 20 && moves_count("hopperChanges") > 0, "another character, told to its mod", moves_count("hopperChanges"));
            sPlain = false;
            break;
        case 1630:
            check(sPlain, "another model for a while, as its mod said", 0);
            check(m->marioObj->header.gfx.sharedChild == dynos_model_get_geo(gCharacters[HOPPER].modelId), "then its own", 0);
            n64_moves_switch(CT_LUIGI, false);
            play_as(PLAIN);
            break;
        case 1990:
            check(gLuaState == NULL && heap_used() <= sHeap + 64, "no more of the heap kept than the first time", heap_used() - sHeap);
            for (u8 i = 0; i < CT_MAX; i++) { n64_moves_switch(i, true); }
            for (u8 i = 0; i < CT_MAX; i++) { on += n64_moves_on(i); }
            check(on == CT_MAX, "every character's switch remembered", on);
            play_as(HOPPER);
            break;
        case 2080: check(moves_count("hopperOptions") == (sAgain ? 21 : 1), sAgain ? "its mod's settings as saved" : "its mod's settings as they start", moves_count("hopperOptions")); break;
        case 2210:
            check(gHookedModMenuElementsCount == 2 && strcmp(row[0].name, sAgain ? "Hops: Highest" : "Hops: Low") == 0, "each a row of its mod's menu, with what it's at", gHookedModMenuElementsCount);
            check(strcmp(row[1].name, "Hosts: Host Only") == 0, "or why it's locked", 0);
            break;
        case 2236: check(strcmp(row[0].name, sAgain ? "Hops: Low" : "Hops: High") == 0, "pressed, the next", 0); break;
        case 2290: check(strcmp(row[1].name, "Hosts: Host Only") == 0, "a locked one left as it is", 0); break;
        case 2690: check(strcmp(row[0].name, sAgain ? "Hops: Highest" : "Hops: Low") == 0, "the same from the moves' row in Mods, the first after the last", 0); break;
        case 2800:
            check(moves_count("hopperOptions") == (sAgain ? 11 : 21), "and its mod's to read", moves_count("hopperOptions"));
            printf("autoplay: checks done\n");
            break;
    }
}
#endif

/* N64_AUTOPLAY_DO=moveslink (consoles linked, in BOB; checks.py): n64/tools/lua_tests/moves and moves2's characters, their packs in the
 * ROM's (Test Hopper's, Test Plain's, Test Dropper's, the moves' of both): the host a hopper, its guests droppers, each with its moves
 * on every console, and what they make with the same numbers; the host's switch off, and on; then the host a plain one, and one that
 * joins (RELAY_LATE=join2=70) with only the droppers' mod to load. A guest whose ROM hasn't the mods (link_test.sh's JOIN_ROM) goes
 * without, and goes on. */
#ifdef N64_AUTOPLAY_DO_moveslink
enum { HOPPER = CT_N64_PACK, PLAIN, DROPPER };
static void moves_numbers(const char *whose, const char *when) {
    char name[3][24];
    static const char *const sWhat[] = { "Action", "Behavior", "Model" };
    for (u32 i = 0; i < 3; i++) { sprintf(name[i], "%s%s", whose, sWhat[i]); }
    printf("autoplay: same the %s's numbers%s: %08x,%04x,%04x\n", whose, when, moves_count(name[0]), moves_count(name[1]), moves_count(name[2]));
}
static void moveslink_steps(OSContPad *pad, u32 t) {
    extern u32 gN64LuaErrors; /* n64/src/lua_host.c */
    static bool sHopped, sLate, sDone;
    static u32 sOffAt, sOnAt;
    bool host = gNetworkType == NT_SERVER, has = gN64MovesPacks != 0;
    s32 hopper = -1, dropper = -1, with = 0, players = 0;
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        if (i != 0 && !gNetworkPlayers[i].connected) { continue; }
        players++;
        if (gNetworkPlayers[i].overrideModelIndex == HOPPER && hopper < 0) { hopper = i; }
        if (gNetworkPlayers[i].overrideModelIndex == DROPPER && (dropper < 0 || dropper == 0)) { dropper = i; }
        with += gN64Moves[i] != 0;
    }
    pad->button = host && t >= 400 && t < 403 ? A_BUTTON : 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 240) {
        sLate = hopper < 0;
        if (host) { /* (the guests had theirs on as they joined) */
            check(gN64Moves[0] == 0, "its own off at first", gN64Moves[0]);
            n64_moves_switch(HOPPER, true);
        }
    }
    /* the host's Player menu, another character passed by in it: no console loads theirs again for it (their counts below would start again) */
    if (host && (t == 560 || t == 590)) { gDjuiInPlayerMenu = t == 560; }
    if (host && (t == 561 || t == 580)) { configPlayerModel = t == 561 ? PLAIN : HOPPER; }
    if (hopper > 0 && has) { sHopped |= gMarioStates[hopper].action == (u32) moves_count("hopperAction") && moves_count("hopperAction") != 0; }
    if (sDone) { return; }
    if (!has) {
        if (t == 640) { check(gLuaState == NULL && with == 0, "none without their mods", with); }
        if (t == 640) { check(hopper > 0 && gMarioStates[hopper].marioObj != NULL, "the host there all the same", hopper); }
        if (t == 1200) {
            check(gN64LuaErrors == 0, "no errors", gN64LuaErrors);
            printf("autoplay: checks done\n");
            sDone = true;
        }
        return;
    }
    if (t == 640 && !sLate) {
        s32 other = host ? dropper : hopper;
        check(gN64Moves[0] != 0, "its own moves", gN64Moves[0]);
        if (host && other > 0 && !gNetworkPlayers[other].moves) { /* its console hasn't the mods */
            check(gN64Moves[other] == 0, "none for one whose console hasn't them", gN64Moves[other]);
            printf("autoplay: checks done\n");
            sDone = true;
            return;
        }
        check(other > 0 && gN64Moves[other] != 0, "the other's, of another mod", with);
        check(moves_count(host ? "dropperRemote" : "hopperRemote") > 100, "whose hooks are called for them here", moves_count(host ? "dropperRemote" : "hopperRemote"));
        check(host || sHopped, "the host's hop seen as one", sHopped);
        check(moves_count("hopperRings") > 0, "with its ring", moves_count("hopperRings"));
        check(moves_count("dropperDrops") > 2, "the droppers' drops", moves_count("dropperDrops"));
        moves_numbers("hopper", "");
        moves_numbers("dropper", "");
    }
    if (host && (t == 700 || t == 800)) {
        gN64HostMovesOff = t == 700;
        n64_host_settings_keep();
    }
    if (gN64HostMovesOff && sOffAt == 0) { sOffAt = t; }
    if (!gN64HostMovesOff && sOffAt != 0 && sOnAt == 0) { sOnAt = t; }
    if (sOffAt != 0 && t == sOffAt + 60) { check(with == 0, "no one's, the host's switch off", with); }
    if (sOnAt != 0 && t == sOnAt + 240) {
        check(with == players, "on again, everyone's", with);
        moves_numbers("hopper", " again");
    }
    if (host && sOnAt != 0 && t == sOnAt + 300) { play_as(PLAIN); }
    if (t == (sLate ? 640 : sOnAt + 420) && (sLate || sOnAt != 0)) {
        check(dropper >= 0 && gN64Moves[dropper] != 0, "the droppers' moves", with);
        check(moves_count("dropperDrops") > 2, "the droppers' drops again", moves_count("dropperDrops"));
        check(moves_count("dropperWrong") == 0, "as they are, their numbers in a mod's own table too", moves_count("dropperWrong"));
        if (sLate) { check(moves_count("hopperAction") == 0, "without the hopper's mod, that no one is now", moves_count("hopperAction")); }
        check(moves_count("hopperOthers") == 0, "each one's hooks for its own", moves_count("hopperOthers"));
        moves_numbers("dropper", " as the last joins");
        check(gN64LuaErrors == 0, "no errors", gN64LuaErrors);
        printf("autoplay: checks done\n");
        sDone = true;
    }
}
#endif

/* N64_AUTOPLAY_DO=luamod (one console, in BOB): the ROM's packs' first Lua mod (the app's convert-lua) switched on: Lua
 * starts with it, each of its scripts loaded and run once, the game going on; then off, its memory given back; and on and
 * off again, which keeps no more than the first time did. The player's own save stays as it was, in the game's memory and
 * the cartridge's: a mod has the file's other copy (coopdx's backup slot). */
#ifdef N64_AUTOPLAY_DO_luamod
#include "lauxlib.h"
#include "laotmod.h"
#include "characters.h"
#include "lua_host.h"
#include "pc/mods/mods.h"
/* its frames: on, off, what it leaves looked at once its popups are gone (they last 6 seconds), and all that again; over
 * before the test's own last checks (timers_check, frame 900) */
/* (LOOK: what's kept of a HUD that's no longer drawn is given back within 104 frames, n64/src/hud_kept.c) */
enum { LUAMOD_OFF = 110, LUAMOD_LOOK = 218, LUAMOD_AGAIN = 221, LUAMOD_FRAMES = 2 * LUAMOD_AGAIN + 5 };
static bool sLuamodDone;

/* for n64/tools/lua_tests/hooks (whose frames these are): the hooks not seen in BOB's hundred frames, called as the game
 * does, what Lua gives taken; then to PSS (no act select), its warp, level and sync hooks the game's own, and back */
static void hook_steps(OSContPad *pad, u32 t) {
    struct MarioState *m = &gMarioStates[0];
    if (t == 10) {
        bool allow = true;
        smlua_call_event_hooks(HOOK_ON_DEATH, m, &allow);
        check(!allow, "a death a hook doesn't allow", allow);
        allow = true;
        smlua_call_event_hooks(HOOK_ON_PAUSE_EXIT, true, &allow);
        check(!allow, "an exit one doesn't", allow);
        allow = true;
        smlua_call_event_hooks(HOOK_ALLOW_HAZARD_SURFACE, m, HAZARD_TYPE_LAVA_FLOOR, &allow);
        check(!allow, "lava one doesn't", allow);
        allow = true;
        smlua_call_event_hooks(HOOK_ALLOW_HAZARD_SURFACE, m, HAZARD_TYPE_QUICKSAND, &allow);
        check(allow, "quicksand it does", allow);
        const char *text = NULL;
        smlua_call_event_hooks(HOOK_ON_DIALOG, 7, &allow, &text);
        check(!allow && text == NULL, "a dialog one doesn't", allow);
        smlua_call_event_hooks(HOOK_ON_DIALOG, 8, &allow, &text);
        check(allow && text != NULL && strcmp(text, "from Lua") == 0, "another its text of", allow);
        smlua_call_event_hooks(HOOK_ON_PLAYER_CONNECTED, &gMarioStates[1]);
        smlua_call_event_hooks(HOOK_ON_EXIT);
    }
    if (t == 45) { warp_to(LEVEL_PSS, 1, 0x0A); }
    if (t == LUAMOD_OFF + 2) { warp_to(LEVEL_BOB, 1, 0x0A); } /* (Lua off) */
    if (t > LUAMOD_OFF + 2 && t % 20 < 3) { pad->button = A_BUTTON; } /* its act select */
}

/* coopdx's gObjectAnimations, copies in the cartridge (n64/tools/object_anims.py): all of each list read, and those of an object that BOB has as its
 * level's are */
#include "pc/lua/utils/smlua_anim_utils.h"
#include "actors/common0.h"
static u32 anims_sum(const struct AnimationTable *list, bool paged, u32 *wrong) {
    u32 sum = list->count;
    for (u32 i = 0; i < list->count; i++) {
        const struct Animation *a = list->anims[i];
        if (a == NULL) { continue; }
        if (paged && ((u32) a >> 24 != 0x7F || (u32) a->values >> 24 != 0x7F || (u32) a->index >> 24 != 0x7F)) {
            (*wrong)++;
            continue;
        }
        sum = ((sum * 31 + a->flags) * 31 + a->loopEnd) * 31 + a->startFrame;
        for (u32 k = 0; k < a->valuesLength; k++) { sum = sum * 31 + a->values[k]; }
        for (u32 k = 0; k < a->indexLength; k++) { sum = sum * 31 + a->index[k]; }
    }
    return sum;
}
static void anims_check(void) {
    const struct AnimationTable *const *lists = (const struct AnimationTable *const *) &gGlobalObjectAnimations;
    u32 wrong = 0, count = sizeof(gGlobalObjectAnimations) / sizeof(lists[0]);
    for (u32 i = 0; i < count; i++) {
        if ((u32) lists[i] >> 24 != 0x7F || lists[i]->count == 0) { wrong++; } else { anims_sum(lists[i], true, &wrong); }
    }
    check(wrong == 0, "the animations of vanilla's objects in the cartridge", count);
    check(anims_sum(gGlobalObjectAnimations.goomba_seg8_anims_0801DA4C, true, &wrong) == anims_sum(&goomba_seg8_anims_0801DA4C, false, &wrong), "each as its level has it", wrong);
}

/* for n64/tools/lua_tests/leaves, which changes what a mod can of the game's own, and mode, a game mode: once it's off, all that is as it was,
 * but for what the host changed in the pause menu meanwhile */
static void leaves_steps(u32 t, bool mode) {
    void n64_host_settings_joined(void); /* n64/src/host_settings.c */
    static struct ServerSettings sSettings;
    static struct HostSettings sOwn;
    static s16 sStars;
    static const struct GraphNode *sModel;
    const struct MarioState *m = &gMarioStates[0];
    const struct NetworkPlayer *np = &gNetworkPlayers[0];
    if (t == 0) {
        sSettings = gServerSettings;
        n64_host_settings_own(&sOwn);
        sModel = m->marioObj->header.gfx.sharedChild;
        sStars = mode ? save_file_get_total_star_count(gCurrSaveFileNum - 1, COURSE_MIN - 1, COURSE_MAX - 1) : m->numStars; /* (as he starts anew) */
    }
    if (t == LUAMOD_AGAIN + LUAMOD_OFF - 3 && !mode) { /* the second time as if another's game is joined, whose settings these are (packet_join.c) */
        sSettings.playerInteractions = PLAYER_INTERACTIONS_NONE;
        gServerSettings = sSettings;
        n64_host_settings_joined();
    }
    t %= LUAMOD_AGAIN;
    if (t == LUAMOD_OFF - 5 && mode) { check(m->numStars == 120, "stars a mode gives", m->numStars); }
    if (t == LUAMOD_OFF - 5 && !mode) {
        check(gServerSettings.bubbleDeath != sSettings.bubbleDeath && !gServerSettings.enablePlayerList && gNametagsSettings.showSelfTag, "the settings a mod's",
            gServerSettings.bubbleDeath);
        check(m->character == &gCharacters[CT_LUIGI] && np->overridePalette.parts[PANTS][0] == 1 && m->marioObj->header.gfx.sharedChild != sModel, "the player as it has him",
            np->overrideModelIndex);
        check((m->action & ACT_FLAG_CUSTOM_ACTION) && gTimeStopState != 0, "in an action of its, time stopped", m->action);
        check(!gSequencePlayers[SEQ_PLAYER_LEVEL].enabled, "the level's music stopped", gSequencePlayers[SEQ_PLAYER_LEVEL].seqId);
        struct ServerSettings was = gServerSettings;
        sSettings.pvpType = sOwn.pvpType = gServerSettings.pvpType = !gServerSettings.pvpType;
        n64_host_settings_changed(&was);
        struct HostSettings own;
        n64_host_settings_own(&own);
        own.mods = sOwn.mods;
        check(memcmp(&own, &sOwn, sizeof(own)) == 0, "the host's own what it chose, not what a mod did", own.bubbleDeath);
    }
    if (t != LUAMOD_LOOK) { return; }
    check(memcmp(&gServerSettings, &sSettings, sizeof(sSettings)) == 0 && !gNametagsSettings.showHealth && !gNametagsSettings.showSelfTag, "off, the settings the host's",
        gServerSettings.bubbleDeath);
    check(np->overrideModelIndex == np->modelIndex && m->character == &gCharacters[np->modelIndex] && memcmp(&np->overridePalette, &np->palette, sizeof(np->palette)) == 0,
        "the player as he was", np->overrideModelIndex);
    check(m->marioObj->header.gfx.sharedChild == sModel, "his own model", (u32) m->marioObj->header.gfx.sharedChild);
    check(gTimeStopState == 0 && (m->action & ACT_FLAG_IDLE) && !(m->action & ACT_FLAG_CUSTOM_ACTION), "time going on, and he free", m->action);
    check(gCurrLevelNum == (mode ? LEVEL_CASTLE_GROUNDS : LEVEL_BOB), "where a mod that's off leaves him", gCurrLevelNum);
    check(m->numStars == sStars, "his stars his own", m->numStars);
    const struct SequencePlayer *level = &gSequencePlayers[SEQ_PLAYER_LEVEL];
    check(level->enabled && level->seqId == (mode ? SEQ_SOUND_PLAYER : SEQ_LEVEL_GRASS), "the level's music playing", level->seqId);
}

/* The sound test's tones (n64/tools/lua_tests/sounds), as loud as they are in the buffer the sound chip has now: each
 * side's part of each of five frequencies, whole periods of which fill 512 samples at 32 kHz. */
#include "audio/data.h"
#include "mod_sounds.h"
static const u8 sPeriods[] = { 16, 24, 32, 40, 48 }; /* 1000 Hz, 1500, 2000, 2500, 3000 */
static void listen(u32 loud[ARRAY_COUNT(sPeriods)][2]) {
    u32 now = (gCurrAiBufferIndex + NUMAIBUFFERS - 2) % NUMAIBUFFERS;
    const s16 *samples = (const s16 *) ((u32) gAiBuffers[now] | 0xA0000000); /* (the RSP wrote it) */
    for (u32 i = 0; i < ARRAY_COUNT(sPeriods); i++) {
        f32 turn = 2.0f * coss(sPeriods[i] * 128);
        for (u32 side = 0; side < 2; side++) {
            f32 a = 0, b = 0;
            for (u32 k = 0; k < 512; k++) {
                f32 c = samples[2 * k + side] + turn * a - b;
                b = a;
                a = c;
            }
            loud[i][side] = sqrtf(a * a + b * b - turn * a * b) / 256.0f;
        }
    }
}

static void sound_steps(u32 t) {
    static const struct { u8 at, tone; u16 left, right; const char *what; } sHeard[] = {
        /* 1.0 is 32767; the fourth's .2 is .17, at half the sound chip's rate, as the RSP makes its samples twice as many */
        { 38, 0, 16383, 16383, "a sound as loud as its file" }, { 47, 0, 0, 0, "stopped" },
        { 58, 0, 1, 8191, "to the right, half as loud" }, { 73, 3, 6553, 6553, "a stream, once though played twice" },
        { 82, 3, 3277, 3277, "made softer as it plays" }, { 97, 0, 0, 0, "the first of four gives way" }, { 97, 1, 6553, 6553, "the second" },
        { 97, 2, 6553, 6553, "the third" }, { 97, 4, 5450, 5450, "the fourth" }, { 108, 0, 16383, 16383, "on as the mod's turned off" },
        { LUAMOD_OFF + 8, 0, 0, 0, "and silent once it is" },
    };
    if (t == 3) { set_sequence_player_volume(SEQ_PLAYER_LEVEL, 0); } /* no music, whose notes have these too */
    if (t == LUAMOD_OFF + 9) { set_sequence_player_volume(SEQ_PLAYER_LEVEL, 1); }
    for (u32 i = 0; i < ARRAY_COUNT(sHeard); i++) {
        u32 wanted = sHeard[i].right, before = wanted == 0 ? 2 : 0;
        if (t + before < sHeard[i].at || t > sHeard[i].at) { continue; }
        u32 loud[ARRAY_COUNT(sPeriods)][2];
        listen(loud);
        u32 left = loud[sHeard[i].tone][0], right = loud[sHeard[i].tone][1];
        if (wanted == 0) { /* the quietest of three frames: the level's own sounds have some of it too, now and then */
            static u32 sLeast;
            u32 most = MAX(left, right);
            left = right = sLeast = t + 2 == sHeard[i].at ? most : MIN(sLeast, most);
            if (t != sHeard[i].at) { continue; }
        }
        bool as = wanted == 0 ? left < 300 && right < 300 : right > wanted * 9 / 10 && right < wanted * 11 / 10
                  && (sHeard[i].left == 1 ? left < right * 3 / 4 : left > wanted * 9 / 10 && left < wanted * 11 / 10);
        printf("autoplay: sounds: %s: %u left, %u right\n", sHeard[i].what, left, right);
        check(as, sHeard[i].what, right);
    }
    if (t == LUAMOD_OFF + 9) { check(!gN64ModSoundsOn, "none of its sounds left", 0); }
    extern struct SoundAllocPool gAudioInitPool;
    if (t == 4) { check(gAudioInitPool.cur <= gAudioInitPool.start + gAudioInitPool.size, "the bank table's room", gAudioInitPool.start + gAudioInitPool.size - gAudioInitPool.cur); }
}

/* The song test's (n64/tools/lua_tests/songs): the tone heard, and the note that plays it */
static void song_steps(u32 t) {
    static const struct { u16 at; u8 tone; f32 pitch; const char *what; } sHeard[] = {
        { 20, 0, 1, "a song's start" }, { 28, 1, 1, "its middle, past 20 seconds" }, { 42, 2, 1, "its end" }, { 70, 0, 1, "its start again" },
        { 103, 2, 1, "round its loop points" }, { 109, 3, 1.25f, "faster, higher" }, { LUAMOD_AGAIN + 28, 1, 1, "on again, from its middle" },
        { LUAMOD_AGAIN + 68, 1, 1, "on after a level's load" }, { LUAMOD_AGAIN + 88, 2, 1, "its end" },
    };
    if (t % LUAMOD_AGAIN < LUAMOD_OFF) { set_sequence_player_volume(SEQ_PLAYER_LEVEL, 0); }
    if (t % LUAMOD_AGAIN == LUAMOD_OFF + 9) {
        set_sequence_player_volume(SEQ_PLAYER_LEVEL, 1);
        check(!gN64ModSoundsOn, "no song left", 0);
    }
    if (t == LUAMOD_AGAIN + 100) { check(!gN64ModSoundsOn, "none once it's ended", 0); }
    if (t == 90 || t == LUAMOD_AGAIN + 60) { /* the stereo one, beside it */
        u32 loud[ARRAY_COUNT(sPeriods)][2];
        const struct Note *notes[2] = { NULL, NULL };
        s32 playing = 0;
        listen(loud);
        printf("autoplay: songs: left %u, %u; right %u, %u\n", loud[3][0], loud[4][0], loud[3][1], loud[4][1]);
        check(loud[3][0] > 6553 * 9 / 10 && loud[3][0] < 6553 * 11 / 10 && loud[4][0] < 200, "a stereo song's left side on the left alone", loud[3][0]);
        check(loud[4][1] > 6553 * 9 / 10 && loud[4][1] < 6553 * 11 / 10 && loud[3][1] < 200, "and its right one on the right", loud[4][1]);
        for (s32 k = 0; k < gMaxSimultaneousNotes; k++) {
            const struct Note *note = &gNotes[k];
            if (!note->enabled || !n64_mod_sound_memory(note->sound)) { continue; }
            const struct N64ModSound *of = &gN64ModSounds[((u32) note->sound - (u32) gN64ModSounds) / sizeof(struct N64ModSound)];
            if (of->sides == 2 && playing < 2) { notes[playing++] = note; }
        }
        check(playing == 2 && notes[0]->samplePosInt == notes[1]->samplePosInt && notes[0]->samplePosInt > (t == 90 ? 0 : 3 * 32000), "each a note, both as far",
              playing == 2 ? notes[0]->samplePosInt - notes[1]->samplePosInt : playing);
    }
    for (u32 i = 0; i < ARRAY_COUNT(sHeard); i++) {
        if (t != sHeard[i].at) { continue; }
        u32 loud[ARRAY_COUNT(sPeriods)][2], playing = 0;
        listen(loud);
        for (u32 k = 0; k < ARRAY_COUNT(sPeriods); k++) { printf("%s%u", k == 0 ? "autoplay: songs: " : ", ", loud[k][0]); }
        printf(": %s\n", sHeard[i].what);
        check(loud[sHeard[i].tone][0] > 6553 * 9 / 10 && loud[sHeard[i].tone][0] < 6553 * 11 / 10, sHeard[i].what, loud[sHeard[i].tone][0]);
        for (s32 k = 0; k < gMaxSimultaneousNotes; k++) {
            const struct Note *note = &gNotes[k];
            if (!note->enabled || !n64_mod_sound_memory(note->sound)) { continue; }
            playing++;
            check(absf(note->frequency / sHeard[i].pitch - 1.0f) < 0.002f, "its note as fast as it's to be", (u32) (note->frequency * 1000));
            /* the 16 samples it last went on from are the tone's: each the one before it turned as far as its frequency has it */
            const struct N64ModLoop *loop = (const struct N64ModLoop *) note->sound->sample->loop;
            s32 most = 0, wrong = 0;
            for (u32 n = 1; n < 15 && loop->count != 0; n++) {
                f32 a = loop->state[n - 1], b = loop->state[n], c = loop->state[n + 1];
                f32 turn = 2.0f * coss(0x10000 / (loop->start == 0 ? 32 : 16)); /* (at 32000 Hz) */
                wrong = MAX(wrong, (s32) absf(a + c - turn * b));
                most = MAX(most, (s32) absf(b));
            }
            check(loop->count == 0 || (most > 6000 && most < 7000 && wrong < 400), "the samples it goes round to", wrong);
        }
        check(playing == 1, "one note of it", playing);
    }
}

/* The music test's notes (n64/tools/lua_tests/music) as they play: each one's sample, by its place in vanilla's, and how
 * fast it's read, which its bank's and its semitone make it (worked out from vanilla's banks and coopdx's JSON of its own). */
#include "audio/load.h"
struct MusicNote { u32 sample; f32 pitch; };
static bool notes_are(u32 player, const struct MusicNote *notes, u32 count) {
    extern u8 gSoundDataRaw[];
    u32 playing = 0, right = 0;
    for (s32 i = 0; i < gMaxSimultaneousNotes; i++) {
        const struct Note *note = &gNotes[i];
        if (!note->enabled || note->bankId != MOD_MUSIC_BANK(player)) { continue; }
        u32 sample = note->sound != NULL ? (u32) note->sound->sample->sampleAddr - (u32) gSoundDataRaw : 0;
        playing++;
        for (u32 k = 0; k < count; k++) {
            if (notes[k].sample == sample && absf(note->frequency / notes[k].pitch - 1.0f) < 0.002f) { right |= 1 << k; }
        }
        if (count != 0) { printf("autoplay: music: player %u's note of sample %u at %d thousandths\n", player, sample, (s32) (note->frequency * 1000)); }
    }
    return playing == count && right == (1u << count) - 1;
}

static void music_steps(u32 t) {
    static const struct MusicNote sSong[] = { { 1926368, 0.7937f }, { 1949520, 0.8409f }, { 1534720, 0.21704f }, { 1690288, 1.0f }, { 1267936, 0.210224f } },
                                  sOther[] = { { 1546256, 0.561865f }, { 1534720, 0.21704f }, { 1267936, 0.210224f } },
                                  sLarge[] = { { 1851856, 0.2973f }, { 1797120, 0.56123f } };
    const struct SequencePlayer *level = &gSequencePlayers[SEQ_PLAYER_LEVEL];
    const struct N64ModMusic *own = gN64ModMusic;
    if (t == 5) {
        u32 n64_mod_music_bank_test(u32 bankId, u32 *size) __attribute__((long_call)); /* n64/src/mod_audio.c */
        u32 wrong = 0, most = 0, size;
        for (u32 i = 0; i < gAlCtlHeader->seqCount; i++) {
            wrong += n64_mod_music_bank_test(i, &size) == 0;
            most = MAX(most, size);
        }
        check(wrong == 0, "each of the game's banks put together as it is", most);
        check(n64_mod_music_bank_test(42, &size) == 193 + 64 * 1000, "and coopdx's own", size);
    }
    if (t == 24) { check(notes_are(SEQ_PLAYER_LEVEL, sSong, ARRAY_COUNT(sSong)), "a sequence's notes, by coopdx's own bank", own[0].bankSize); }
    if (t == 34) { check(own[0].sequence != NULL && notes_are(SEQ_PLAYER_ENV, sLarge, ARRAY_COUNT(sLarge)), "with it one of 27000 bytes, which a hook put for another", own[1].bankSize); }
    if (t == 46) { check(own[0].sequence == NULL && !level->enabled && notes_are(SEQ_PLAYER_LEVEL, NULL, 0), "another put in its place, it stops", 0); }
    if (t == 54) { check(notes_are(SEQ_PLAYER_LEVEL, sOther, ARRAY_COUNT(sOther)), "that one's notes, by one of the game's banks", own[0].bankSize); }
    if (t == 67) { check(own[0].sequence == NULL && level->enabled && level->seqId == SEQ_LEVEL_WATER, "the game's own after it, its memory given back", level->seqId); }
    if (t == 74) { check(notes_are(SEQ_PLAYER_LEVEL, sOther, ARRAY_COUNT(sOther)), "and the mod's again", own[0].bankSize); }
    if (t == LUAMOD_OFF + 5) {
        check(own[0].sequence == NULL && own[1].sequence == NULL && !gN64ModMusicOn, "off, none of its music is kept", 0);
        check(level->enabled && level->seqId == SEQ_LEVEL_GRASS && sBackgroundMusicDefaultVolume[100] == 75, "and the level has its own", level->seqId);
    }
}

/* The File Test mod's files there the next time it's on; and the save's entries for mods' files (n64/src/mod_files.c), saved
 * at random for five mods, longer and shorter: each as it was last saved after every one, in no more of the save than
 * they'd take with a place of the biggest free between each two. */
static void files_steps(u32 t) {
    s32 n64_save_read(u16 block, void *buffer, u32 bytes); /* n64/src/save.c */
    enum { MODS = 5, MOST = 900 };
    static s32 sRuns;
    s32 runs = t % LUAMOD_AGAIN == 10 ? smlua_get_any_integer_mod_variable("testRuns") : 0;
    if (t == 10) { sRuns = runs; }
    if (t == LUAMOD_AGAIN + 10) { check(runs == sRuns + 1, "its files as it left them, on again", runs); }
    if (t != 20) { return; }
    u32 sizes[MODS] = { 0 }, seeds[MODS] = { 0 }, random = 1, wrong = 0, size;
    u8 *entry = malloc(8 + MOST + 8);
    char name[] = "random 0";
    for (u32 i = 0; i < 400; i++) {
        random = random * 1103515245 + 12345;
        u32 mod = (random >> 16) % MODS;
        sizes[mod] = (random >> 8) % (random >> 30 == 0 ? MOST : 100);
        seeds[mod] = random;
        for (u32 k = 0; k < sizes[mod]; k++) { entry[8 + k] = seeds[mod] + k * k; }
        name[7] = '0' + mod;
        wrong += !n64_files_save(name, entry, sizes[mod]);
        for (u32 of = 0; of < MODS; of++) {
            name[7] = '0' + of;
            u8 *data = n64_files_saved(name, &size);
            wrong += seeds[of] != 0 && (data == NULL || size != sizes[of]);
            for (u32 k = 0; data != NULL && k < size; k++) { wrong += data[k] != (u8) (seeds[of] + k * k); }
            free(data);
        }
    }
    check(wrong == 0, "mods' files saved at random, each as it was last", wrong);
    struct StorageHeader h;
    u32 at = n64_storage_list();
    for (; n64_save_read(at, &h, sizeof(h)) == 0 && h.magic == STORAGE_MAGIC; at += 1 + (h.size + 7) / 8) {}
    check(at - n64_storage_list() <= 2 * (MODS + 1) * (1 + (MOST + 7) / 8), "the save's room taken again", at - n64_storage_list());
    memset(entry, 0, 8);
    check(!n64_files_save(name, entry, 0x8000), "no room, nothing saved", 0);
    check((entry = n64_files_saved(name, &size)) != NULL && size == sizes[MODS - 1], "what was there kept", size);
    free(entry);
}

static void luamod_steps(OSContPad *pad, u32 t) {
    static u32 sHeap, sBefore, sOff, sLoads;
    bool n64_lua_more_goes(void); /* n64/src/lua_calls.c */
    if (n64_lua_more_goes()) { /* a mod's loaded as the game goes on: the test's time stands meanwhile */
        sLoads++;
        return;
    }
    t -= sLoads;
    if (t >= LUAMOD_FRAMES) { return; }
    static u8 sIndex;
    static struct SaveBuffer sSave ALIGNED8, sMemory, sNow ALIGNED8;
    extern struct SaveBuffer gSaveBuffer; /* src/game/save_file.c */
    s32 n64_save_read(u16 block, void *buffer, u32 bytes); /* n64/src/save.c */
    const struct laot_Mod *mod = n64_lua_mod(0);
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 0) {
        check(mod != NULL, "a Lua mod in the ROM's packs", mod ? mod->count : 0);
    }
    if (mod == NULL) { return; }
    if (strcmp(mod->name, "Function Test") == 0) { /* loaded at once: between what it does and its checks of that no frame may pass */
        gN64ApartTurn = N64_APART_NONE;
    }
    if (t == 0) {
        sHeap = gHeapUsed;
        sBefore = gBuiltinModsEnabled;
        save_file_set_star_flags(gCurrSaveFileNum - 1, COURSE_BOB - 1, 1); /* a file with something in it */
        save_file_do_save(gCurrSaveFileNum - 1, TRUE);
        n64_save_read(0, &sSave, sizeof(sSave));
        sMemory = gSaveBuffer;
        while (strcmp(gBuiltinMods[sIndex]->name, mod->name) != 0) { sIndex++; }
    }
    if (t == 0 || t == LUAMOD_AGAIN) { gBuiltinModsEnabled |= 1u << sIndex; }
    if (t == 5) {
        extern u32 gN64LuaLoadErrors; /* n64/src/lua_calls.c */
        check(gLuaState != NULL && gActiveMods.entryCount == 1, "Lua started with it", gN64LuaHeap);
        check(gN64LuaLoadErrors == 0, "its scripts ran, no errors", gN64LuaLoadErrors);
        printf("autoplay: luamod: %u bytes of the heap, %u used in all\n", gHeapUsed - sHeap, gHeapUsed);
        u32 n64_lua_code_test(u32 *count); /* n64/src/lua_code.c */
        u32 functions, wrong = n64_lua_code_test(&functions);
        check(wrong == 0 && functions != 0, "each of its functions the same read by itself as by its pages", wrong);
        printf("autoplay: luamod: %u functions compared\n", functions);
    }
    bool hooks = strcmp(mod->name, "Hook Test") == 0; /* (its levels' loads leave some 32 bytes more, a mod's with no hooks too) */
    if (hooks) { hook_steps(pad, t % LUAMOD_AGAIN); }
    bool mode = strcmp(mod->name, "Mode Test") == 0;
    if (mode || strcmp(mod->name, "Leaves Test") == 0) { leaves_steps(t, mode); }
    bool warps = strcmp(mod->name, "Warp Test") == 0;
    bool sounds = strcmp(mod->name, "Sound Test") == 0; /* (whose tones last as many frames as they do only if none is long) */
    if (sounds) { sound_steps(t % LUAMOD_AGAIN); }
    bool songs = strcmp(mod->name, "Song Test") == 0;
    if (songs) { song_steps(t); }
    if (strcmp(mod->name, "Music Test") == 0) { music_steps(t % LUAMOD_AGAIN); }
    if (strcmp(mod->name, "File Test") == 0) { files_steps(t); }
    bool draws = strcmp(mod->name, "Draws Test") == 0; /* (it's how long they take that decides) */
    if (!hooks && !sounds && !songs && !warps && !draws && t >= 60 && t < LUAMOD_OFF) { /* the objects' fields, this console's way and coopdx's (n64/src/lua_fields.c) */
        bool n64_lua_fields_test(u32 step, u32 *wrong, u32 *direct);
        static u32 sWrong, sDirect;
        static bool sDone;
        if (!sDone && !n64_lua_fields_test(t - 60, &sWrong, &sDirect)) {
            sDone = true;
            check(sWrong == 0 && sDirect > 0, "its objects' fields read and written as coopdx does", sWrong);
            printf("autoplay: luamod: %u reads and writes compared\n", sDirect);
        }
    }
    if (t == 5 && strcmp(mod->name, "Object Test") == 0) { anims_check(); }
    if (t == LUAMOD_OFF || t == LUAMOD_AGAIN + LUAMOD_OFF) { gBuiltinModsEnabled = sBefore; }
    if (t == 0 || t == 1 || t == LUAMOD_OFF || t == LUAMOD_OFF + 1) { /* (Lua starts, and stops, between two frames) */
        static u32 sLevel;
        u32 sum = 0;
        for (const u32 *w = (const u32 *) REGION_07; w < (const u32 *) REGION_08; w++) { sum = sum * 31 + *w; }
        if (t == 1 || t == LUAMOD_OFF + 1) { check(sum == sLevel, "the level's own data as it was", sum - sLevel); }
        sLevel = sum;
    }
    if (t == LUAMOD_OFF - 1) {
        extern u32 gN64LuaErrors; /* n64/src/lua_host.c */
        printf("autoplay: luamod: %u errors in all\n", gN64LuaErrors);
        if (strstr(mod->name, " Test") != NULL) { /* (but those it says it made) */
            check(gN64LuaErrors == smlua_get_any_integer_mod_variable("testErrors"), "its hooks ran, no errors", gN64LuaErrors);
        }
        check(lua_gettop(gLuaState) == 0, "nothing left on Lua's stack, a hook that failed's either", lua_gettop(gLuaState));
    }
    if (t == LUAMOD_OFF + 2) { /* its behaviors' scripts are the heap's, given back; the game's aren't */
        extern u8 _heapStart[], _heapEnd[];
        u32 heap = _heapEnd - _heapStart, left = 0;
        for (u32 i = 0; i < OBJECT_POOL_CAPACITY; i++) {
            const struct Object *o = &gObjectPool[i];
            if (o->activeFlags == ACTIVE_FLAG_DEACTIVATED) { continue; }
            left += (u32) o->behavior - (u32) _heapStart < heap || (u32) o->curBhvCommand - (u32) _heapStart < heap;
        }
        check(left == 0, "no object with a behavior of its, which is gone", left);
    }
    if (t == LUAMOD_OFF + 2) { /* (as he's drawn next; his are paged) */
        struct Animation *anim = gMarioStates[0].marioObj->header.gfx.animInfo.curAnim;
        check((u32) anim >> 24 == 0x7F, "Mario's animation his own, whatever the mod gave him", (u32) anim);
    }
    if (t == LUAMOD_LOOK) {
        sOff = heap_used();
        check(gLuaState == NULL && gN64LuaHeap == 0, "off, Lua's memory given back", sOff - sHeap);
    }
    if (t == LUAMOD_AGAIN + LUAMOD_LOOK) {
        sLuamodDone = true;
        check(gLuaState == NULL && gN64LuaHeap == 0 && heap_used() <= sOff + (hooks || warps ? 64 : mode ? 3072 : 16) + n64_mod_gfx_waiting(), "on and off again, no more kept", heap_used() - sOff); /* (16: a free block's end too small to be one, which the one before it has; a mode's: the first time from BOB, then from the castle's grounds; the same each time after that) */
        extern u8 gSaveFileUsingBackupSlot;
        n64_save_read(0, &sNow, sizeof(sNow));
        u32 changed = 0;
        for (u32 file = 0; file < NUM_SAVE_FILES; file++) {
            changed += memcmp(&sNow.files[file][0], &sSave.files[file][0], sizeof(struct SaveFile)) != 0;
            changed += memcmp(&gSaveBuffer.files[file][0], &sMemory.files[file][0], sizeof(struct SaveFile)) != 0;
        }
        check(changed == 0 && !gSaveFileUsingBackupSlot, "the player's own save as it was", changed);
        printf("autoplay: checks done\n");
    }
}
#endif

/* N64_AUTOPLAY_DO=paging (one console, in BOB, its music playing): code paged in from the cartridge as it's run
 * (n64/src/paging.c, n64/src/paging_test.c): four functions, each in a page pair of its own reading a table in another,
 * into four frames of 4 KB, so that a call copies its pages in again into frames that had other code.
 * Each gives what it should (the cartridge's code, not a frame's from before), what's mapped isn't copied again, and
 * with a call a frame for 300 frames, each copying, the game and its music go on; and what a copy costs. Last, a read
 * past the code paged, which is a fault as any other (the log's FAULT, its address that read's). */
/* N64_AUTOPLAY_DO=cart (a real console with a SummerCart64, alone): 24 MB of the cartridge read again and again as the link has the PI read it
 * (n64/src/link_sc64.c's read_faster), each 16 KB's sum the one it has as the ROM's header has it read. What the cartridge itself has seen,
 * `sc64deployer info` says after: its PI FIFO flags, none if it always had the next bytes ready. */
#ifdef N64_AUTOPLAY_DO_cart
static u32 cart_sum(u32 at, u32 pulse, u32 release) { /* the PI's registers, with nothing else to be read meanwhile */
#define PI(at) (*(volatile u32 *) (0xA4600000 + (at)))
    enum { BLOCK = 0x4000 };
    static u8 sBlock[BLOCK] ALIGNED16;
    OSIntMask __osDisableInt(void);
    void __osRestoreInt(OSIntMask mask);
    osInvalDCache(sBlock, BLOCK);
    OSIntMask mask;
    /* (nor may another's interrupt be waiting, that it's done, which this one's end below would take away) */
    while (mask = __osDisableInt(), PI(0x10) & 3 || *(volatile u32 *) 0xA4300008 & 0x10) { __osRestoreInt(mask); }
    u32 was[2] = { PI(0x18), PI(0x20) };
    PI(0x18) = pulse;
    PI(0x20) = release;
    PI(0) = (u32) sBlock & 0x1FFFFFFF;
    PI(4) = 0x10000000 + at;
    PI(0xC) = BLOCK - 1;
    while (PI(0x10) & 3) {}
    PI(0x10) = 2; /* (its interrupt's) */
    PI(0x18) = was[0];
    PI(0x20) = was[1];
    __osRestoreInt(mask);
    u32 sum = 0;
    for (const u32 *w = (const u32 *) sBlock; w < (const u32 *) (sBlock + BLOCK); w++) { sum = sum * 31 + *w; }
    return sum;
}
static void cart_steps(u32 t) {
    enum { BLOCKS = 0x1800000 / 0x4000, PASSES = 12 };
    static u32 *sSums, sAt, sPass, sWrong;
    if (t == 0) { sSums = malloc(BLOCKS * sizeof(u32)); }
    if (sPass > PASSES) { return; }
    for (u32 began = osGetCount(); osGetCount() - began < 46875 * 500;) { /* (half a second of each frame) */
        if (sPass == 0) {
            sSums[sAt] = cart_sum(sAt * 0x4000, 0x12, 3);
        } else {
            sWrong += cart_sum(sAt * 0x4000, PI(0x18), PI(0x20)) != sSums[sAt];
        }
        if (++sAt < BLOCKS) { continue; }
        printf("autoplay: cart: pass %u, pulse %x, release %x: %u wrong of %u\n", sPass, sPass == 0 ? 0x12 : PI(0x18), sPass == 0 ? 3 : PI(0x20), sWrong, sPass * BLOCKS);
        sAt = 0;
        if (++sPass <= PASSES) { break; }
        check(PI(0x18) < 0x12 && sWrong == 0, "288 MB of the cartridge read, faster, as it is", sWrong);
        printf("autoplay: checks done\n");
        break;
    }
}
#endif
#ifdef N64_AUTOPLAY_DO_paging
static void paging_steps(OSContPad *pad, u32 t) {
    extern u32 (*const gN64PagedTest[4])(u32);
    u32 n64_paged_test_expected(u32 n, u32 x);
    extern u8 _pagedSegmentRomStart[], _pagedSegmentRomEnd[];
    extern volatile s32 gAudioFrameCount; /* src/audio/data.c */
    static u32 sAudio, sWrong, sFaults;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 0) {
        n64_paging_init((u32) _pagedSegmentRomStart, _pagedSegmentRomEnd - _pagedSegmentRomStart, 4);
        printf("autoplay: paging: %u bytes at %08x of the cartridge, four frames of 4 KB, frame %u\n",
               (u32) (_pagedSegmentRomEnd - _pagedSegmentRomStart), (u32) _pagedSegmentRomStart, gGlobalTimer);
    }
    if (t == 10) {
        u32 got = gN64PagedTest[0](7);
        sFaults = gN64PagingFaults;
        check(got == n64_paged_test_expected(0, 7) && sFaults != 0, "paged code runs, its pages and its table's copied in",
              sFaults);
        /* again: a page of its own may have been put out for another (any of the four frames is taken), which had one of
         * Mario's animations; but not for long, and then nothing's copied, however often */
        u32 calls = 0, still = 0;
        bool right = TRUE;
        while (still < 20 && calls < 200) {
            sFaults = gN64PagingFaults;
            right &= gN64PagedTest[0](++calls) == n64_paged_test_expected(0, calls);
            still = gN64PagingFaults == sFaults ? still + 1 : 0;
        }
        check(right && still == 20, "called again, each right, soon nothing copied (its calls)", calls);
    }
    if (t == 20) {
        bool right = TRUE;
        for (u32 n = 1; n < 4; n++) { right &= gN64PagedTest[n](n) == n64_paged_test_expected(n, n); }
        sFaults = gN64PagingFaults;
        right &= gN64PagedTest[0](9) == n64_paged_test_expected(0, 9);
        check(right && gN64PagingFaults > sFaults, "each right, the first again in frames that had others' code",
              gN64PagingFaults - sFaults);
        sAudio = gAudioFrameCount;
        sFaults = gN64PagingFaults;
    }
    if (t > 20 && t <= 320 && gN64PagedTest[t % 4](t) != n64_paged_test_expected(t % 4, t)) { sWrong++; }
    if (t == 330) {
        check(sWrong == 0 && gN64PagingFaults - sFaults >= 300, "300 frames of calls, each copying, all right",
              gN64PagingFaults - sFaults);
        check(gAudioFrameCount - sAudio >= 200, "the music went on meanwhile (its frames)", gAudioFrameCount - sAudio);
        printf("autoplay: paging: %u copies, %u us each on average, %u us at most\n", gN64PagingFaults,
               gN64PagingCycles / gN64PagingFaults * 64 / 3000, gN64PagingMostCycles * 64 / 3000);
        printf("autoplay: checks done\n");
    }
    if (t == 340) {
        u32 past = N64_PAGED_BASE + ((_pagedSegmentRomEnd - _pagedSegmentRomStart + 0x1FFF) & ~0x1FFF) + 0x10;
        printf("autoplay: paging: a read past the code paged next, a FAULT at %08x\n", past);
        (void) *(volatile u32 *) past;
    }
}
#endif

/* The host's star is in its save, read from the SRAM itself (n64/src/save.c): the file's first copy whole, by its
 * signature's sum as a start checks it, with the star. */
static void check_star_in_eeprom(u8 star) {
    struct SaveFile chip;
    u16 sum = 0;
    s32 status = n64_save_read((gCurrSaveFileNum - 1) * 14, &chip, sizeof(chip));
    for (u32 i = 0; i < sizeof(chip) - 2; i++) { sum += ((u8 *) &chip)[i]; }
    check(status == 0 && chip.signature.magic == 0x4441 && chip.signature.chksum == sum
          && (chip.courseStars[COURSE_BOB - 1] & star), "the star is in the save, its file whole",
          chip.courseStars[COURSE_BOB - 1]);
}

/* and a mod's storage, as the mod has it, under its header (n64/src/mods.c: from block 72, the first mod's
 * that has any) */
static void check_storage_in_eeprom(const struct BuiltinMod *mod) {
    u32 bytes = 8 + (mod->storageSize + 7) / 8 * 8;
    u8 *chip = malloc(bytes);
    s32 status = n64_save_read(72, chip, bytes);
    check(status == 0 && chip[0] == 'M' && chip[1] == 'S' && memcmp(chip + 8, mod->storage, mod->storageSize) == 0,
          "the mod's storage is in the save", status);
    free(chip);
}

/* The room code the player list shows (its header's text, src/pc/djui/djui_panel_playerlist.c), as last drawn. */
static const char *player_list_room_code(void) {
    struct DjuiText *code = (struct DjuiText *) djui_three_panel_get_header(gDjuiPlayerList)->child->base;
    return code->message != NULL ? code->message : "";
}

/* that the player list shows the game's room code, the same on every console (checks.py) */
static void check_room_code(void) {
    const char *code = player_list_room_code();
    check(code[0] != '\0', "the player list shows a room code", strlen(code));
    printf("autoplay: same room code in the player list: %s\n", code);
}

/* Deep water ahead: from a point on a grid around the course, 3000 units in one of four directions where the
 * water is at least 900 deep over a floor (none, out of bounds, is the lowest height); the point, 500 under
 * the surface, and the direction. */
static bool deep_water_run(Vec3f start, s16 *yaw) {
    for (s32 x = -7000; x <= 7000; x += 500) {
        for (s32 z = -7000; z <= 7000; z += 500) {
            for (s32 d = 0; d < 4; d++) {
                bool deep = TRUE;
                for (s32 s = 0; s <= 3000 && deep; s += 250) {
                    f32 px = x + s * sins(d * 0x4000), pz = z + s * coss(d * 0x4000);
                    f32 water = find_water_level(px, pz);
                    f32 floor = find_floor_height(px, water, pz);
                    deep = water > FLOOR_LOWER_LIMIT_MISC && floor > FLOOR_LOWER_LIMIT_MISC && water - floor > 900.0f;
                }
                if (deep) {
                    vec3f_set(start, x, find_water_level(x, z) - 500.0f, z);
                    *yaw = d * 0x4000;
                    return TRUE;
                }
            }
        }
    }
    return FALSE;
}

/* N64_AUTOPLAY_DO=swim (one console, in JRB: N64_AUTOPLAY_LEVELS=12): the Faster Swimming mod
 * (n64/src/mods/faster_swimming.c). Mario swims the same 60 frames (A held; in water the stick only steers)
 * from the same deep water twice, the mod off and then on, and the second time goes twice as far in the
 * last 30. */
static void swim_steps(OSContPad *pad, u32 t) {
    static Vec3f sStart, sFrom;
    static s16 sYaw;
    static f32 sDistance[2];
    static bool sFound;
    struct MarioState *m = &gMarioStates[0];
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 240) {
        const struct BuiltinMod *fs = n64_mod_named("Faster Swimming");
        printf("autoplay: swim: Faster Swimming at %08x, %s\n", (u32) fs,
               fs == NULL ? "none" : fs == &gModFasterSwimming ? "the game's" : "a pack's");
        check(fs != NULL, "has Faster Swimming", (u32) fs);
        sFound = fs != NULL && deep_water_run(sStart, &sYaw);
        printf("autoplay: swim: deep water %d at %d %d %d, yaw %04x\n", sFound, (s32) sStart[0], (s32) sStart[1],
               (s32) sStart[2], (u16) sYaw);
    }
    for (s32 run = 0; run < 2 && sFound; run++) {
        u32 start = 250 + run * 100;
        if (t == start) {
            u8 mod = 0;
            /* by its name: the game's, or a pack's (N64_PACK_MODS) */
            while (gBuiltinMods[mod] != n64_mod_named("Faster Swimming")) { mod++; }
            gBuiltinModsEnabled = run == 1 ? 1u << mod : 0;
            vec3f_copy(m->pos, sStart);
            vec3f_set(m->vel, 0, 0, 0);
            m->forwardVel = 0;
            vec3s_set(m->faceAngle, 0, sYaw, 0);
            set_mario_action(m, ACT_WATER_IDLE, 0);
        }
        if (t > start && t <= start + 60) { pad->button = A_BUTTON; }
        if (t == start + 30) { vec3f_copy(sFrom, m->pos); }
        if (t == start + 60) {
            sDistance[run] = sqrtf(sqr(m->pos[0] - sFrom[0]) + sqr(m->pos[2] - sFrom[2]));
            printf("autoplay: swim: mod %s: %d units, action %08x, at %d %d %d\n", run ? "on" : "off",
                   (s32) sDistance[run], m->action, (s32) m->pos[0], (s32) m->pos[1], (s32) m->pos[2]);
        }
    }
    if (t == 460) {
        check(sFound, "found deep water", sFound);
        f32 ratio = sDistance[0] > 0 ? sDistance[1] / sDistance[0] : 0;
        check(ratio > 1.8f && ratio < 2.2f, "Faster Swimming swims twice as far", (s32) (ratio * 100));
        printf("autoplay: checks done\n");
    }
}

/* Whether the sound player's sequence is in its persistent memory (as vanilla's is, a pack's voices' channel added
 * or not, n64/tools/characters.py), and how many sequences that memory holds (the sound player and, but in the
 * credits, three jingles: sound_reset, src/audio/external.c). */
static bool sound_player_persistent(u32 *count) {
    struct SoundAllocPool *pool = &gSeqLoadedPool.persistent.pool;
    u8 *data = gSequencePlayers[SEQ_PLAYER_SFX].seqData;
    *count = gSeqLoadedPool.persistent.numEntries;
    return data >= pool->start && data < pool->start + pool->size;
}

/* N64_AUTOPLAY_DO=characters (one console, N64_AUTOPLAY_LEVELS=9, built with a pack or without): every
 * character in turn, loaded into the character pool as a player picking it would have it (n64/src/characters.c):
 * each one's CHARACTER_FRAMES, Mario standing, turned to the camera (a pack's in its own palette); then running a
 * circle; then in his metal cap; then his vanish cap, standing; then up close, the palette editor's camera on him.
 * Each character with voices of its own (all but Mario) says "yahoo" standing, which must sound from them
 * (n64/src/characters.c).
 * A switch must show the character picked in the frame it's picked or the next (not Mario's model while the
 * one before is let go). Each checks it's the one drawn (not Mario's model for a character that didn't load), and logs a line where
 * a screenshot shows it (run_ares.sh's SHOT_ON='autoplay: characters: shot'): standing, running, metal, vanish and
 * up close. Then the player panel's character box, right pressed every MENU_PRESS frames, three times through every
 * character, as a player cycling through them would (the switch made while DJUI draws, at the frame's end): each
 * must be the one drawn before the next press, and the game must not fault. */
#define CHARACTER_FRAMES 300
#define MENU_PRESS 8
#define MENU_FRAMES (140 + 3 * CT_MAX * MENU_PRESS + 20)
static void characters_menu_steps(OSContPad *pad, u32 t) {
    static u32 sShown, sPresses;
    struct MarioState *m = &gMarioStates[0];
    static const struct { u16 from, to, button; const char *what; } sSteps[] = {
        { 20, 23, START_BUTTON, "paused" },
        { 60, 63, R_TRIG, "pause panel" },
        { 100, 103, A_BUTTON, "player panel" },
    };
    if (t == 0) { /* Mario, the menu's pick too (the override follows the menu's while they're the same) */
        gNetworkPlayers[0].overrideModelIndex = gNetworkPlayers[0].modelIndex = configPlayerModel = CT_MARIO;
        network_player_update_model(0);
    }
    for (u32 i = 0; i < ARRAY_COUNT(sSteps); i++) {
        if (t < sSteps[i].from || t >= sSteps[i].to) { continue; }
        pad->button = sSteps[i].button;
        if (t == sSteps[i].from) { printf("autoplay: characters: %s, frame %u\n", sSteps[i].what, gGlobalTimer); }
    }
    if (t >= 140 && t < 140 + 3 * CT_MAX * MENU_PRESS) {
        u32 at = (t - 140) % MENU_PRESS;
        if (at < 3) { pad->button = R_JPAD; }
        if (at == 0) { sPresses++; }
        if (at == MENU_PRESS - 1) { /* the one picked, drawn by now */
            u8 k = configPlayerModel;
            bool shown = k < CT_MAX && m->character == &gCharacters[k] && m->marioObj != NULL
                         && m->marioObj->header.gfx.sharedChild == dynos_model_get_geo(gCharacters[k].modelId);
            sShown += shown;
            if (!shown) { printf("autoplay: characters: menu's %u not drawn, frame %u\n", k, gGlobalTimer); }
        }
    }
    if (t == MENU_FRAMES - 1) {
        check(sPresses == 3 * CT_MAX && sShown == sPresses, "the menu's every pick drawn before the next", sShown);
        printf("autoplay: checks done\n");
    }
}

static void characters_steps(OSContPad *pad, u32 t) {
    static u32 sLoaded, sSwitchFrames, sShownAt, sVoiced, sVoices, sVoiceFrames;
    static Vec3f sStart;
    struct MarioState *m = &gMarioStates[0];
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 240) { vec3f_copy(sStart, m->pos); }
    u32 k = (t - 240) / CHARACTER_FRAMES, at = (t - 240) % CHARACTER_FRAMES;
    if (k >= CT_MAX) {
        if (k == CT_MAX && at == 0) {
            check(sLoaded == CT_MAX, "every character loaded", sLoaded);
            check(sSwitchFrames <= 1, "a switch shows the character picked at once", sSwitchFrames);
            check(sVoiced == sVoices && sVoices > 0, "each character's voice sounds from its own", sVoiced);
            u32 sequences;
            bool persistent = sound_player_persistent(&sequences);
            check(persistent && sequences == 4, "the sound player and its jingles in their memory", sequences);
        }
        if (t - 240 - CT_MAX * CHARACTER_FRAMES < MENU_FRAMES) {
            characters_menu_steps(pad, t - 240 - CT_MAX * CHARACTER_FRAMES);
        }
        return;
    }
    gNetworkPlayers[0].overrideModelIndex = k;
    if (at == 0) { network_player_reset_override_palette(&gNetworkPlayers[0]); }
    const struct N64CharacterAsset *asset = n64_character_asset(k);
    if (asset != NULL && asset->hasPalette && at == 0) { /* a pack's in its own palette, to see it as made */
        for (s32 part = 0; part < PLAYER_PART_MAX; part++) {
            u32 rgb = asset->palette[part];
            Color c = { rgb >> 16, (rgb >> 8) & 255, rgb & 255 };
            network_player_set_override_palette_color(&gNetworkPlayers[0], part, c);
        }
    }
    bool shown = m->character == &gCharacters[k] && m->marioObj != NULL
                 && m->marioObj->header.gfx.sharedChild == dynos_model_get_geo(gCharacters[k].modelId);
    if (at == 0) { sShownAt = shown ? 0 : (u32) -1; }
    if (shown && sShownAt == (u32) -1) {
        sShownAt = at;
        if (at > sSwitchFrames) { sSwitchFrames = at; }
    }
    extern bool gDjuiInPlayerMenu;
    if (at == 240) { /* the palette editor's camera, up close (src/game/camera.c), without its panel */
        gDjuiInPlayerMenu = TRUE;
        gCamera->cutscene = CUTSCENE_PALETTE_EDITOR;
    }
    if (at == CHARACTER_FRAMES - 1) { gDjuiInPlayerMenu = FALSE; }
    if (at < 60 || at >= 180) { /* standing where the test began, turned to the camera */
        vec3f_copy(m->pos, sStart);
        vec3f_set(m->vel, 0, 0, 0);
        m->forwardVel = 0;
        if (m->action != ACT_IDLE) { set_mario_action(m, ACT_IDLE, 0); }
        m->faceAngle[1] = atan2s(gLakituState.curPos[2] - m->pos[2], gLakituState.curPos[0] - m->pos[0]);
        m->flags &= ~(MARIO_METAL_CAP | MARIO_VANISH_CAP);
        if (at >= 180 && at < 240) {
            m->flags |= MARIO_VANISH_CAP | MARIO_CAP_ON_HEAD;
            m->capTimer = 60;
        }
    } else if (at < 120) { /* a small circle, the stick turning a full turn in 30 frames */
        s16 toward = (s16) (at * 0x888) - m->area->camera->yaw;
        pad->stick_x = 40 * sins(toward);
        pad->stick_y = -40 * coss(toward);
    } else if (at == 120) {
        m->flags |= MARIO_METAL_CAP | MARIO_CAP_ON_HEAD;
        m->capTimer = 90;
    }
    if (at == 30) {
        sLoaded += shown;
        check(shown, gCharacters[k].name, sShownAt);
    }
    bool voiced = asset != NULL && asset->voices != 0;
    if (voiced && at == 32) {
        sVoices++;
        sVoiceFrames = 0;
        play_character_sound(m, CHAR_SOUND_YAHOO);
    }
    if (voiced && at > 32 && at < 60) { sVoiceFrames += n64_character_voice_sounding(k); }
    if (voiced && at == 60) {
        sVoiced += sVoiceFrames > 0;
        printf("autoplay: characters: %s's yahoo sounded %u frames\n", gCharacters[k].name, sVoiceFrames);
    }
    /* the game held 2.5 seconds after each line, the frame on the screen, for the screenshot the line asks for (Ares
     * runs unthrottled, some three times a console's speed, and a window's screenshot takes a while; under the
     * watchdog's 3 seconds) */
    if (at == 20 || at == 75 || at == 130 || at == 200 || at == 280) {
        printf("autoplay: characters: shot %u %s %s, frame %u\n", k, gCharacters[k].name,
               at == 20 ? "standing" : at == 75 ? "running" : at == 130 ? "metal" : at == 200 ? "vanish" : "close",
               gGlobalTimer);
        for (u32 start = osGetCount(); osGetCount() - start < 46875000 / 2 * 5;) {}
    }
}

/* N64_AUTOPLAY_DO=packs (one console, N64_AUTOPLAY_LEVELS=9, its ROM with a pack where the player's computer puts
 * them, n64/tools/characters.py deliver): the delivered packs had and no longer, as the computer's asking has them
 * (n64_characters_deliver, n64/src/characters.c). Luigi picked, and the packs had: the list longer, Luigi still the
 * one drawn. The first delivered character picked: drawn, its yahoo from its own voices, and a line where a
 * screenshot shows it (run_ares.sh's SHOT_ON='autoplay: packs: shot'). Luigi again, the second player's Mario left
 * with the delivered character's model (as one who picked it and went), and the packs no longer had: the list and
 * the heap as they were, Luigi still drawn, the second player's Mario's. Then had again, the delivered character
 * picked again, and no longer while its yahoo sounds: only once that's ended, and the pick is Mario's, drawn. */
#define PACKS_FRAMES 700
static bool drawn_as(const struct MarioState *m, u8 k) {
    return m->character == &gCharacters[k] && m->marioObj != NULL
           && m->marioObj->header.gfx.sharedChild == dynos_model_get_geo(gCharacters[k].modelId);
}

static void packs_steps(OSContPad *pad, u32 t) {
    static u32 sFirst, sHeap, sAsked, sVoiceFrames, sModsHeap, sMods;
    /* the game without Faster Swimming (N64_PACK_MODS): a delivered pack has it (characters.py deliver ROM PACK
     * faster_swimming.pack OUT), added as the pack is and kept, its code, after the pack's gone */
    bool packMod = &gModFasterSwimming == NULL;
    static bool sDone, sVoiced;
    static Vec3f sStart;
    struct MarioState *m = &gMarioStates[0], *left = &gMarioStates[1];
    struct NetworkPlayer *np = &gNetworkPlayers[0];
    const u32 *sums;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 0) {
        vec3f_copy(sStart, m->pos);
        sFirst = CT_MAX;
    }
    vec3f_copy(m->pos, sStart); /* standing where the test began, turned to the camera */
    vec3f_set(m->vel, 0, 0, 0);
    m->forwardVel = 0;
    if (m->action != ACT_IDLE) { set_mario_action(m, ACT_IDLE, 0); }
    m->faceAngle[1] = atan2s(gLakituState.curPos[2] - m->pos[2], gLakituState.curPos[0] - m->pos[0]);

    /* the pick, as the menu's sets it: Luigi, the delivered character, Luigi, the delivered character */
    if (t == 0 || t == 120 || t == 300 || t == 440) {
        np->overrideModelIndex = np->modelIndex = configPlayerModel = (t == 0 || t == 300) ? CT_LUIGI : sFirst;
    }
    /* had from 60, no longer from 340, had from 420, no longer from 486: asked each frame until it's so */
    if (t == 60 || t == 340 || t == 420 || t == 486) {
        sDone = FALSE;
        sAsked = sVoiceFrames = 0;
    }
    bool have = (t >= 60 && t < 340) || (t >= 420 && t < 486);
    if (t >= 60 && !sDone) {
        sVoiceFrames += !have && n64_character_voice_sounding(sFirst);
        sDone = n64_characters_deliver(have);
        sAsked++;
    }
    const struct N64CharacterAsset *asset = have && sDone ? n64_character_asset(sFirst) : NULL;
    bool voiced = asset != NULL && asset->voices != 0;

    if (t == 50) {
        sHeap = heap_used();
        sModsHeap = n64_mods_heap();
        check(drawn_as(m, CT_LUIGI), "Luigi drawn, before any pack is delivered", sFirst);
        if (packMod) { check(n64_mod_named("Faster Swimming") == NULL, "no Faster Swimming, before", gBuiltinModCount); }
    }
    if (t == 119) {
        u32 packs = n64_characters_delivered(&sums);
        check(sDone && CT_MAX > sFirst && packs > 0, "the delivered packs' characters in the list", CT_MAX - sFirst);
        check(drawn_as(m, CT_LUIGI), "Luigi still drawn, the packs had", sAsked);
        printf("autoplay: packs: %u delivered, the first's checksum %08x\n", packs, packs > 0 ? sums[0] : 0);
        if (packMod) {
            check(n64_mod_named("Faster Swimming") != NULL, "Faster Swimming from the delivered pack", gBuiltinModCount);
            sMods = gBuiltinModCount;
        }
    }
    if (t == 150) { check(drawn_as(m, sFirst), "the delivered character drawn", sFirst); }
    if (voiced && (t == 152 || t == 480)) { play_character_sound(m, CHAR_SOUND_YAHOO); }
    if (voiced && t > 152 && t < 180) { sVoiceFrames += n64_character_voice_sounding(sFirst); }
    if (voiced && t == 180) { check(sVoiceFrames > 0, "its yahoo from its own voices", sVoiceFrames); }
    if (t == 200) { /* the game held 2.5 seconds, the frame on the screen for the screenshot (characters_steps) */
        printf("autoplay: packs: shot %s, frame %u\n", gCharacters[sFirst].name, gGlobalTimer);
        for (u32 start = osGetCount(); osGetCount() - start < 46875000 / 2 * 5;) {}
    }
    if (t == 299 && left->marioObj != NULL) {
        left->character = &gCharacters[sFirst];
        obj_set_model(left->marioObj, gCharacters[sFirst].modelId);
    }
    if (t == 419) {
        check(sDone && CT_MAX == sFirst && n64_characters_delivered(&sums) == 0, "the list as it was, the packs gone",
              sAsked);
        check(drawn_as(m, CT_LUIGI), "Luigi still drawn, the packs gone", CT_MAX);
        check(drawn_as(left, CT_MARIO), "one who left as the delivered character is Mario", left->marioObj != NULL);
        check(heap_used() - sHeap == n64_mods_heap() - sModsHeap, "the heap as it was, but the mods' code kept",
              heap_used() - sHeap);
        if (packMod) { check(n64_mod_named("Faster Swimming") != NULL, "Faster Swimming kept", gBuiltinModCount); }
    }
    if (t == 439) {
        check(sDone && CT_MAX > sFirst, "the packs had again", sAsked);
        if (packMod) { check(gBuiltinModCount == sMods, "Faster Swimming not added again", gBuiltinModCount); }
    }
    if (t == 470) { check(drawn_as(m, sFirst), "the delivered character drawn again", sFirst); }
    if (t == 485) { sVoiced = voiced; }
    if (t == PACKS_FRAMES - 1) {
        check(sDone && CT_MAX == sFirst, "the packs gone, their character the pick", sAsked);
        check(sVoiceFrames > 0 || !sVoiced, "only once its voice has ended", sVoiceFrames);
        check(np->overrideModelIndex == CT_MARIO && np->modelIndex == CT_MARIO && configPlayerModel == CT_MARIO,
              "the pick that's gone is Mario", np->overrideModelIndex);
        check(drawn_as(m, CT_MARIO), "Mario drawn", CT_MAX);
        check(heap_used() - sHeap == n64_mods_heap() - sModsHeap, "the heap as it was, again", heap_used() - sHeap);
        printf("autoplay: checks done\n");
    }
}
/* N64_AUTOPLAY_DO=luapacks (one console, in BOB): Lua mods in packs that the player's computer puts in the cartridge's
 * memory while the game runs, its ROM made by n64/tools/characters.py deliver ROM textures.pack -- sounds.pack OUT (the app's
 * convert-lua's of n64/tools/lua_tests). The first had and on, its objects, their model and collision and its textures there;
 * then no longer had, as its computer is about to put others in its place: once nothing has anything of it, the game started
 * over. Then another where it was, a sound of it playing as it goes; then both again, which keep no more than they did. */
#ifdef N64_AUTOPLAY_DO_luapacks
#include "laotmod.h"
#include "lua_host.h"
#include "mod_sounds.h"
enum { LUAPACKS_ON = 10, LUAPACKS_OFF = 125, LUAPACKS_LOOK = 290, LUAPACKS_EACH = 300, LUAPACKS_FRAMES = 4 * LUAPACKS_EACH };
static void luapacks_steps(OSContPad *pad, u32 t) {
    extern u32 gN64LuaErrors; /* n64/src/lua_host.c: those since the console started */
    static const struct { u32 at; const char *name; } sMods[] = { { 0x02000000, "Texture Test" }, { 0x02800000, "Sound Test" } };
    static const struct laot_Mod *sWas[ARRAY_COUNT(sMods)];
    static u32 sAsked, sHeap, sCount, sErrors;
    static bool sDone;
    u32 go = t / LUAPACKS_EACH, u = t % LUAPACKS_EACH, which = go % ARRAY_COUNT(sMods);
    if (t >= LUAPACKS_FRAMES) { return; }
    const char *name = sMods[which].name;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 0) { /* a file with something in it: no intro as the game starts over */
        save_file_set_star_flags(gCurrSaveFileNum - 1, COURSE_BOB - 1, 1);
        save_file_do_save(gCurrSaveFileNum - 1, TRUE);
        sCount = gBuiltinModCount;
    }
    /* had from the start, no longer from LUAPACKS_OFF: asked each frame until it's so, as the computer's asking is */
    if (u == 0 || u == LUAPACKS_OFF) { sDone = false, sAsked = 0; }
    if (u == 0) {
        gN64PacksAt = sMods[which].at;
        sErrors = gN64LuaErrors;
    }
    if (!sDone) {
        sDone = n64_characters_deliver(u < LUAPACKS_OFF);
        sAsked++;
    }
    const struct laot_Mod *mod = n64_lua_mod(0);
    if (u == LUAPACKS_ON) {
        const u32 *sums;
        check(sDone && n64_characters_delivered(&sums) == 1, "its pack had", sAsked);
        check(mod != NULL && strcmp(mod->name, name) == 0 && n64_mod_named(name) != NULL, "a delivered pack's Lua mod, one of the game's", gBuiltinModCount);
        if (mod == NULL) { return; }
        check(go < ARRAY_COUNT(sMods) || mod == sWas[which], "where it was before, the other gone", (u32) mod);
        sWas[which] = mod;
        gBuiltinModsEnabled |= 1u << (gBuiltinModCount - 1);
    }
    if (u == LUAPACKS_OFF - 1) {
        check(gLuaState != NULL && mod != NULL, "it runs", gN64LuaHeap);
        if (gLuaState != NULL) { check(gN64LuaErrors - sErrors == smlua_get_any_integer_mod_variable("testErrors"), "with no errors", gN64LuaErrors - sErrors); }
        if (which == 1) { check(gN64ModSoundsOn, "a sound of it playing", 0); }
    }
    if (u == LUAPACKS_LOOK) {
        check(sDone, "its pack no longer had", sAsked);
        check(gLuaState == NULL && mod == NULL && n64_mod_named(name) == NULL && gBuiltinModCount == sCount
              && gBuiltinModsEnabled >> sCount == 0, "and it's none of the game's", gBuiltinModCount);
        check(gCurrLevelNum == LEVEL_CASTLE_GROUNDS && gMarioStates[0].marioObj != NULL, "the game started over", gCurrLevelNum);
        if (go == 1) { sHeap = heap_used(); } /* (from the castle's grounds to them, as those after: the first was from BOB) */
        if (go > 1) { check(heap_used() <= sHeap + 64, "none of it kept", heap_used() - sHeap); }
    }
    if (t == LUAPACKS_FRAMES - 1) { printf("autoplay: checks done\n"); }
}
#endif
/* N64_AUTOPLAY_DO=world (one console, in the castle's grounds: N64_AUTOPLAY_LEVELS=16; its ROM with coopdx's Super Mario 74 after it,
 * mods/sm74 made a pack by the app's convert): a ROM hack, whose levels stand in for the game's, as it's played. Switched on in a game, it starts
 * over in its hub; from there into a course and back with a star, back dead, and out by the pause menu, to the course's place and to
 * where the hack has the castle's; its other edition by its chat command, there and in the middle of a course; and off, in the game's
 * own grounds with the player's own stars. Then on and off twice more, which keeps no more of the heap. */
#if defined(N64_AUTOPLAY_DO_world) || defined(N64_AUTOPLAY_DO_worldlink)
#include "laotmod.h"
#include "hack_save.h"
#include "pc/mods/mods.h"
#include "pc/chat_commands.h"
#ifdef N64_AUTOPLAY_FRAMES
#define WORLD_HOLD N64_AUTOPLAY_FRAMES /* the frames the host waits before it switches the hack off, for one that joins meanwhile */
#else
#define WORLD_HOLD 120
#endif
#include "pc/lua/utils/smlua_misc_utils.h"
#include "pc/lua/utils/smlua_level_utils.h"
#include "pc/lua/utils/smlua_obj_utils.h"
#include "data/dynos.c.h"
static bool world_at(s32 level, s32 area) { /* the hack's, there and playing */
    return gCurrLevelNum == level && gCurrAreaIndex == area && gN64PackLevel != NULL && gN64PackLevel->instead == level && gMarioStates[0].marioObj != NULL
           && sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive && sDelayedWarpOp == WARP_OP_NONE;
}
static bool world_near(s32 x, s32 y, s32 z) { /* (thrown out of a course, he lands 1,800 from its place) */
    f32 *pos = gMarioStates[0].pos;
    Vec3f from = { x, y, z };
    printf("autoplay: Mario at %d %d %d, for %d %d %d\n", (s32) pos[0], (s32) pos[1], (s32) pos[2], x, y, z);
    return vec3f_dist(pos, from) < 2000.0f;
}
/* The player's own save, two stars in it and a door opened since it was last saved, and another file; as the cartridge has it once the hack's is in use, and whether it's that still */
extern struct SaveBuffer gSaveBuffer; /* src/buffers/buffers.c */
static struct SaveBuffer sOwnSave ALIGNED8;
static void own_stars(void) {
    save_file_set_star_flags(gCurrSaveFileNum % 4, COURSE_WF - 1, 1);
    save_file_do_save(gCurrSaveFileNum % 4, TRUE);
    save_file_set_star_flags(gCurrSaveFileNum - 1, COURSE_WF - 1, 3);
    save_file_do_save(gCurrSaveFileNum - 1, TRUE);
    save_file_set_flags(SAVE_FLAG_UNLOCKED_WF_DOOR);
}
static bool own_save_there(void) {
    n64_save_read(0, &sOwnSave, sizeof(sOwnSave));
    const struct SaveFile *f = sOwnSave.files[gCurrSaveFileNum - 1];
    return f->courseStars[COURSE_WF - 1] == 3 && (f->flags & SAVE_FLAG_UNLOCKED_WF_DOOR);
}
static bool own_save_kept(void) {
    static struct SaveBuffer sNow ALIGNED8;
    n64_save_read(0, &sNow, sizeof(sNow));
    return memcmp(&sNow, &sOwnSave, sizeof(sNow)) == 0;
}
/* Who got each star, Personal Star Count's: as it is now, kept (0: the player's own, 1: the hack's), or whether it's that */
static bool owners(u32 whose, bool keep) {
    static u8 sOwners[2][1024];
    const struct BuiltinMod *mod = &gModPersonalStarCount;
    if (keep) { memcpy(sOwners[whose], mod->storage, mod->storageSize); }
    return memcmp(sOwners[whose], mod->storage, mod->storageSize) == 0;
}
#ifdef N64_AUTOPLAY_DO_world
/* the save with no room for a hack's (its own, there at `block`, given up): one mod's files in all that's left at its end, another's in that place */
static u8 *sFull;
static u32 sFullSize;
static void fill_save(u32 block) {
    struct StorageHeader h;
    u32 at = n64_storage_list();
    n64_save_read(block, &h, sizeof(h));
    h.mod = h.name = 0;
    n64_save_write(block, &h, sizeof(h));
    while (at < STORAGE_END && n64_save_read(at, &h, sizeof(h)) == 0 && h.magic == STORAGE_MAGIC) { at += 1 + (h.size + 7) / 8; }
    sFullSize = (STORAGE_END - at - 1) * 8;
    sFull = malloc(8 + sFullSize);
    for (u32 i = 0; i < sFullSize; i++) { sFull[8 + i] = i * 7; }
    check(n64_files_save("full", sFull, sFullSize) && n64_files_save("fuller", sFull, sizeof(struct SaveBuffer)), "the save filled", sFullSize);
}
static bool clashes(const struct BuiltinMod *mod) {
    u8 i = 0;
    while (gBuiltinMods[i] != mod) { i++; }
    return n64_mod_clashes(i);
}
static bool save_full(void) { /* what filled it is there still, whole */
    u32 size = 0;
    u8 *saved = n64_files_saved("full", &size);
    bool same = saved != NULL && size == sFullSize && memcmp(saved, sFull + 8, size) == 0;
    free(saved);
    return same;
}

/* the file select's buttons with Mario's face, those of the files there are */
static u32 faces(void) {
    u32 count = 0;
    for (u32 i = 0; i < OBJECT_POOL_CAPACITY; i++) {
        const struct Object *o = &gObjectPool[i];
        count += o->activeFlags != ACTIVE_FLAG_DEACTIVATED && o->behavior == bhvMenuButton
                 && o->header.gfx.sharedChild == dynos_model_get_geo(MODEL_MAIN_MENU_MARIO_SAVE_BUTTON_FADE);
    }
    return count;
}

static void world_steps(OSContPad *pad, u32 t) {
    extern u32 gN64LuaErrors; /* n64/src/lua_host.c */
    extern __typeof__(exec_chat_command) exec_chat_command __attribute__((long_call)); /* (paged) */
    static u32 sStep, sSince, sHeap, sIn, sErrors;
    static u16 sPlace; /* its save's */
    static s32 sLives, sBefore; /* sBefore: the hack's stars from the last time, with the save kept (its own test: the ROM started twice) */
    struct MarioState *m = &gMarioStates[0];
    const struct BuiltinMod *mod = n64_mod_named(n64_lua_mod(0)->name), *beside = n64_lua_mod(1) != NULL ? n64_mod_named(n64_lua_mod(1)->name) : NULL;
    u32 u = t - sSince; /* frames in this step */
    s32 file = gCurrSaveFileNum - 1;
    bool next = false;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (sStep == 99) { return; }
    if (u > 900) {
        check(FALSE, "a step came", sStep);
        printf("autoplay: in level %d area %d, action %08x, play mode %d; checks done\n", gCurrLevelNum, gCurrAreaIndex, m->action, sCurrPlayMode);
        sStep = 99;
        return;
    }
    switch (sStep) {
        case 0:
            sErrors = gN64LuaErrors;
            sBefore = m->numStars == 2;
            own_stars();
            owners(0, true);
            n64_mod_enable(mod, true);
            next = true;
            break;
        case 1: /* its hub */
            if (!world_at(LEVEL_CASTLE_COURTYARD, 1) || u < 60) { break; }
            check(m->floor != NULL && m->pos[1] >= m->floorHeight && world_near(-3446, -696, 5347), "in its hub, where a warp goes", u);
            check(own_save_there(), "the player's own saved first", 0);
            check(m->numStars == sBefore && !save_file_get_using_backup_slot(), sBefore ? "with its star of the last time" : "in a save of its own, empty", m->numStars);
            /* its scripts give the star doors a shape of its own, for the game's: they know that by its name */
            struct Object *door = obj_get_first_with_behavior_id(id_bhvStarDoor);
            check(door != NULL && door->collisionData != NULL && door->collisionData == dynos_collision_get("collision_star_door"), "a star door's shape its own", (s32) door);
            check(dynos_collision_get("inside_castle_seg7_collision_star_door") != NULL && dynos_collision_get("inside_castle_seg7_collision_ddd_warp") != NULL,
                  "the game's shapes by their names", 0);
            check(dynos_collision_get("bob_seg7_collision_level") == NULL && dynos_collision_get("bhvStarDoor") == NULL, "but no level's ground, nor what isn't one", 0);
            door_warp(0x0C);
            next = true;
            break;
        case 2: /* a course, its star in front of him */
        case 4:
        case 6:
        case 8:
            pad->button = gGlobalTimer % 20 < 3 ? A_BUTTON : 0; /* (the act select) */
            sIn = world_at(LEVEL_BOB, 1) ? sIn + 1 : 0;
            if (sIn < 60) { break; }
            sIn = 0;
            check(gCurrCourseNum == COURSE_BOB && strcmp(gN64PackLevel->name, "level_bob_entry") == 0, "in its first course", u);
            sLives = m->numLives;
            if (sStep == 2) { vec3f_set(m->pos, 3215, 1979, 2246); }
            if (sStep == 4) { m->health = 0; }
            next = true;
            break;
        case 3:
            pad->button = gGlobalTimer % 20 < 3 ? A_BUTTON : 0; /* (the star's dialog, and saved) */
            if (!world_at(LEVEL_CASTLE_COURTYARD, 1) || u < 120) { break; }
            check(world_near(5371, 260, 2295), "back in the hub with a star, at that course's place", u);
            check(m->numStars == 1 && (save_file_get_star_flags(file, COURSE_BOB - 1) & 1), "the star counted and saved", m->numStars);
            check(!owners(0, false), "and whose it is", 0);
            owners(1, true);
            door_warp(0x0C);
            next = true;
            break;
        case 5:
            if (!world_at(LEVEL_CASTLE_COURTYARD, 1) || u < 210) { break; }
            check(world_near(5371, 260, 2295) && m->numLives == sLives - 1, "dead, back in the hub at that course's place", m->numLives);
            door_warp(0x0C);
            next = true;
            break;
        case 7: /* the pause menu's line for the course's place, then the one for the castle */
        case 9:
            if (gCurrLevelNum == LEVEL_BOB) {
                pause_course(pad, u, true);
                if (sStep == 9 && u >= 50 && u < 56) { pad->stick_y = -80; }
                break;
            }
            if (!world_at(LEVEL_CASTLE_COURTYARD, 1) || u < 210) { break; }
            if (sStep == 7) {
                check(world_near(5371, 260, 2295) && m->numLives == sLives, "out of a course by the pause menu, at that course's place", m->numLives);
                door_warp(0x0C);
            } else {
                check(world_near(-3446, -696, 5347), "to the castle by the pause menu, where the hack has it", u);
                check(exec_chat_command((char[]) { "/swap" }), "its chat command", 0);
            }
            next = true;
            break;
        case 10: /* its other edition */
            if (!world_at(LEVEL_CASTLE_COURTYARD, 2) || u < 60) { break; }
            check(save_file_get_using_backup_slot() && m->numStars == 0, "in the hub's other area, with stars of its own", m->numStars);
            check(m->floor != NULL && m->pos[1] >= m->floorHeight && world_near(5481, -523, 6290), "where a warp goes there", m->pos[1]);
            door_warp(0x01);
            next = true;
            break;
        case 11:
            pad->button = gGlobalTimer % 20 < 3 ? A_BUTTON : 0;
            sIn = world_at(LEVEL_BOB, 2) ? sIn + 1 : 0;
            if (sIn < 60) { break; }
            sIn = 0;
            check(TRUE, "in that one's first course", u);
            check(exec_chat_command((char[]) { "/swap" }), "its chat command, in a course", 0);
            next = true;
            break;
        case 12:
        case 14:
        case 16:
            pad->button = sStep == 12 && gGlobalTimer % 20 < 3 ? A_BUTTON : 0;
            if (!world_at(sStep == 12 ? LEVEL_BOB : LEVEL_CASTLE_COURTYARD, 1) || u < 60) { break; }
            check(!save_file_get_using_backup_slot() && m->floor != NULL && m->numStars == 1, sStep == 12 ? "in the same course of the first edition" : "on again, in its hub with its star", m->numStars);
            check(owners(1, false), "whose, too", 0);
            check(gN64LuaErrors == sErrors, "no errors of its scripts", gN64LuaErrors - sErrors);
            n64_mod_enable(mod, false);
            next = true;
            break;
        case 13: /* the game's own again */
        case 15:
        case 17:
            if (gCurrLevelNum != LEVEL_CASTLE_GROUNDS || gN64PackLevel != NULL || gWarpTransition.isActive || m->marioObj == NULL || u < 120) { break; }
            check(!save_file_get_using_backup_slot() && m->numStars == 2, "off, in the castle's grounds with the player's own stars", m->numStars);
            check(own_save_kept() && (save_file_get_flags() & SAVE_FLAG_UNLOCKED_WF_DOOR), "the player's own save as it was", save_file_get_flags());
            check(owners(0, false), "and whose its stars are", 0);
            check(level_is_vanilla_level(LEVEL_BOB) && n64_level_asset(LEVEL_BOB) == NULL, "the courses the game's own", 0);
            check(sStep == 13 || heap_used() <= sHeap + 2048, "none of it kept", heap_used() - sHeap); /* (a block of a level's pool, more or less) */
            printf("autoplay: world: off, %u of the heap\n", gHeapUsed);
            sHeap = heap_used();
            n64_mod_enable(mod, true);
            next = true;
            break;
        case 18: /* to the menus with it on, from its other edition, which leaves the game on the files' other copies */
            if (!world_at(LEVEL_CASTLE_COURTYARD, 1) || u < 60) { break; }
            sPlace = gN64SaveAt;
            save_file_set_using_backup_slot(true);
            n64_lobby_return_to_menus();
            next = true;
            break;
        case 19: /* the title, its files; the player's own with it switched off there, and its again; and a game with one */
            sIn = n64_lobby_in_file_select() ? sIn + 1 : 0;
            if (sIn == 0) { pad->button = gGlobalTimer % 40 < 3 ? START_BUTTON : 0; }
            if (sIn == 60 || sIn == 240) {
                check(gN64SaveOf != 0 && (gSaveBuffer.files[file][0].courseStars[COURSE_BOB - 1] & 1) && !save_file_exists((file + 1) % 4) && faces() == 1,
                      "the file select has its files", faces());
            }
            if (sIn == 60) {
                check(gCamera == NULL, "no camera of the last level's, which is gone", (s32) gCamera);
                n64_mod_enable(mod, false);
            }
            if (sIn == 120) {
                check(gN64SaveOf == 0 && gSaveBuffer.files[file][0].courseStars[COURSE_WF - 1] == 3 && save_file_exists((file + 1) % 4) && faces() == 2,
                      "the player's own, off", faces());
                n64_mod_enable(mod, true);
            }
            if (sIn < 240) { break; }
            next = true;
            break;
        case 20:
            if (n64_lobby_in_menus()) { pad->button = gGlobalTimer % 40 < 3 ? START_BUTTON : 0; }
            if (!world_at(LEVEL_CASTLE_COURTYARD, 1) || u < 60) { break; }
            check(m->numStars == 1 && !save_file_get_using_backup_slot() && gN64SaveAt == sPlace, "a game from the menus in its hub, with its star", m->numStars);
            n64_mod_enable(mod, false);
            next = true;
            break;
        case 21:
        case 23:
        case 25:
        case 27:
            if (gCurrLevelNum != LEVEL_CASTLE_GROUNDS || gN64PackLevel != NULL || gWarpTransition.isActive || m->marioObj == NULL || u < 120) { break; }
            check(m->numStars == 2 && own_save_kept() && owners(0, false), "off, the player's own save as it was", m->numStars);
            check(sStep != 27 || save_full(), "and what else is saved", 0);
            if (sStep == 27 || (sStep == 25 && !sBefore)) {
                printf("autoplay: checks done\n");
                sStep = 98;
            } else if (sStep == 23) {
                n64_mod_enable(&gModHideAndSeek, true);
            } else {
                if (sStep == 25) { fill_save(sPlace - 1); }
                n64_mod_enable(mod, true);
            }
            next = true;
            break;
        case 24: /* Hide & Seek's save, in place of the player's while that's on */
            if (u < 60) { break; }
            check(m->numStars == 120 && clashes(mod), "in Hide & Seek's save, with which the hack can't be on", m->numStars);
            n64_mod_enable(&gModHideAndSeek, false);
            next = true;
            break;
        case 22: /* another mod switched on before the hack has come, if the ROM has one */
            if (u == 10 && beside != NULL) { n64_mod_enable(beside, true); }
            if (!world_at(LEVEL_CASTLE_COURTYARD, 1) || u < 60) { break; }
            check(m->numStars == 1 && gActiveMods.entryCount == 1 + (beside != NULL), "with another mod beside it, in its hub with its star", gActiveMods.entryCount);
            check(clashes(&gModHideAndSeek) && clashes(&gModHorse) && !clashes(&gModPersonalStarCount), "but not with Hide & Seek nor HORSE, which are played in the game's own levels", 0);
            if (beside != NULL) { n64_mod_enable(beside, false); }
            n64_mod_enable(mod, false);
            next = true;
            break;
        case 26: /* no room in the save for its own */
            if (!world_at(LEVEL_CASTLE_COURTYARD, 1) || u < 60) { break; }
            check(m->numStars == 0 && gN64SaveAt == STORAGE_END, "without room for its save, empty", m->numStars);
            save_file_set_star_flags(file, COURSE_BOB - 1, 1);
            save_file_do_save(file, TRUE);
            check(save_file_get_total_star_count(file, COURSE_MIN - 1, COURSE_MAX - 1) == 1, "a star in memory", 0);
            n64_mod_enable(mod, false);
            next = true;
            break;
    }
    if (next) {
        printf("autoplay: world: step %u after %u frames, frame %u\n", sStep, u, gGlobalTimer);
        sStep++, sSince = t;
    }
}
#endif

/* N64_AUTOPLAY_DO=worldlink (three consoles linked, from the castle's grounds; checks.py): the same hack with others. The host switches it
 * on: all come to its hub, and see one another. A guest gets a star, which is everyone's; the host goes to the other edition and gets one
 * there, which is in everyone's save for that one, not among the stars of those in the first. Another guest leaves, and is in a game of
 * its own, by no other level. Then it's off for all. */
#ifdef N64_AUTOPLAY_DO_worldlink
/* every other player's there, as this console has them */
static bool others_at(s32 level, s32 area) {
    for (u32 i = 1; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (np->connected && (np->currLevelNum != level || np->currAreaIndex != area || !np->currLevelSyncValid || !np->currAreaSyncValid)) { return false; }
    }
    return true;
}
/* a course's first star, told the others as one in another save than the one in use here */
static void tell_star(u32 of, s32 file, s32 course) {
    u32 was = gN64SaveOf;
    gN64SaveOf = of;
    network_send_save_set_flag(file, course - 1, 1, SAVE_FLAG_FILE_EXISTS);
    gN64SaveOf = was;
}
static u32 other_edition_s_stars(s32 file) {
    bool was = save_file_get_using_backup_slot();
    save_file_set_using_backup_slot(true);
    u32 flags = save_file_get_star_flags(file, COURSE_BOB - 1);
    save_file_set_using_backup_slot(was);
    return flags;
}
/* the host's own file, before anyone joins: two stars, and a door opened since it was last saved */
static void worldlink_before_joins(void) {
    static bool sDone;
    extern char gN64RoomCode[]; /* n64/src/net.c: set once the computer gave this console its role */
    if (sDone || gN64RoomCode[0] == '\0' || gNetworkType != NT_SERVER) { return; }
    own_stars();
    sDone = true;
}
static void worldlink_steps(OSContPad *pad, u32 t) {
    extern u32 gN64LuaErrors; /* n64/src/lua_host.c */
    extern __typeof__(exec_chat_command) exec_chat_command __attribute__((long_call)); /* (paged) */
    enum { ON, HUB, STAR, EDITION, ITS_STAR, OFF, AGAIN, BACK, DONE, LEFT /* (one that leaves) */ };
    static u32 sHack; /* whose its save is */
    static u32 sStep, sSince, sIn, sSaid, sElsewhere;
    static bool sThere;
    struct MarioState *m = &gMarioStates[0];
    const struct BuiltinMod *mod = n64_mod_named(n64_lua_mod(0)->name);
    u32 u = t - sSince, who = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    s32 file = gCurrSaveFileNum - 1;
    bool next = false, ready = false;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (sStep == DONE) { return; }
    if (u > 1500) {
        check(FALSE, "a step came", sStep);
        for (u32 i = 0; i < MAX_PLAYERS; i++) {
            struct NetworkPlayer *np = &gNetworkPlayers[i];
            if (np->connected) { printf("autoplay: player %u in level %d area %d, valid %d %d\n", np->globalIndex, np->currLevelNum, np->currAreaIndex, np->currLevelSyncValid, np->currAreaSyncValid); }
        }
        printf("autoplay: in level %d area %d, action %08x, stars %d, play mode %d; checks done\n", gCurrLevelNum, gCurrAreaIndex, m->action, m->numStars, sCurrPlayMode);
        sStep = DONE;
        return;
    }
    switch (sStep) {
        case ON:
            if (gN64SaveOf != 0) { /* one that joins with it on (LATE: n64/tools/icache/step.sh) */
                check(gN64PackLevel != NULL && m->numStars == 1 && (save_file_get_star_flags(file, COURSE_BOB - 1) & 1), "joined in its world, with its star", m->numStars);
                printf("autoplay: checks done\n");
                sStep = DONE;
                break;
            }
            check(m->numStars == 2 && (save_file_get_flags() & SAVE_FLAG_UNLOCKED_WF_DOOR), "the host's own stars and door, everyone's", m->numStars);
            if (who == 0) {
                n64_mod_enable(mod, true);
                n64_host_settings_keep();
            }
            next = true;
            break;
        case HUB:
            ready = world_at(LEVEL_CASTLE_COURTYARD, 1) && others_at(LEVEL_CASTLE_COURTYARD, 1);
            sIn = ready ? sIn + 1 : 0;
            if (sIn < (who == 1 ? 180 : 60)) { break; } /* (that one leaves then) */
            sSaid = 0;
            for (u32 i = 1; i < MAX_PLAYERS; i++) { sSaid += gNetworkPlayers[i].connected && is_player_active(&gMarioStates[i]) && gMarioStates[i].marioObj != NULL; }
            check(sSaid == N64_AUTOPLAY_PLAYERS - 1, "all in its hub, and seen there", sSaid);
            check(m->numStars == 0 && !(save_file_get_flags() & SAVE_FLAG_UNLOCKED_WF_DOOR), "in a save of the hack's, empty", m->numStars);
            check(who != 0 || own_save_there(), "the host's own saved first", 0);
            sHack = gN64SaveOf;
            if (who == 1) { door_warp(0x0C); }
            next = true;
            break;
        case STAR: /* a guest's, everyone's */
            if (who == 1) { pad->button = gGlobalTimer % 20 < 3 ? A_BUTTON : 0; }
            if (who == 1 && !sThere && world_at(LEVEL_BOB, 1)) {
                if (++sIn == 60) { vec3f_set(m->pos, 3215, 1979, 2246), sThere = true; }
                break;
            }
            if (u < 120 || !(save_file_get_star_flags(file, COURSE_BOB - 1) & 1) || !world_at(LEVEL_CASTLE_COURTYARD, 1)) { break; }
            if (who == 0 && !others_at(LEVEL_CASTLE_COURTYARD, 1)) { break; } /* (which then goes on, away from them) */
            check(m->numStars == 1 && !(other_edition_s_stars(file) & 1), "a guest's star is everyone's, of the first edition", m->numStars);
            if (who == 0) { exec_chat_command((char[]) { "/swap" }); }
            next = true;
            break;
        case EDITION: /* the host in the other */
            if (u < 90 || !(who == 0 ? world_at(LEVEL_CASTLE_COURTYARD, 2) : network_player_from_global_index(0)->currAreaIndex == 2)) { break; }
            check(save_file_get_using_backup_slot() == (who == 0) && m->numStars == (who != 0), "the host's in the other edition, with stars of its own", m->numStars);
            if (who == 0) { door_warp(0x01); }
            sThere = false;
            next = true;
            break;
        case ITS_STAR:
            if (who == 0) { pad->button = gGlobalTimer % 20 < 3 ? A_BUTTON : 0; }
            if (who == 0 && !sThere && world_at(LEVEL_BOB, 2)) {
                if (++sIn == 60) { vec3f_set(m->pos, -4417, 2631, 2478), sThere = true; }
                break;
            }
            if (!(other_edition_s_stars(file) & 1) || (who == 0 && !world_at(LEVEL_CASTLE_COURTYARD, 2))) { break; }
            check(m->numStars == 1 && save_file_get_using_backup_slot() == (who == 0), "its star is that edition's, for all", m->numStars);
            check(who == 0 || world_at(LEVEL_CASTLE_COURTYARD, 1), "the others where they were", gCurrLevelNum);
            if (who == 2) {
                network_shutdown(true, false, false, false);
                sStep = LEFT, sSince = t;
                break;
            }
            next = true;
            break;
        case LEFT:
            if (gN64PackLevel == NULL && gCurrLevelNum != LEVEL_CASTLE_GROUNDS) { sElsewhere = gCurrLevelNum; }
            if (u < 150 || gCurrLevelNum != LEVEL_CASTLE_GROUNDS || gN64PackLevel != NULL || gWarpTransition.isActive || m->marioObj == NULL) { break; }
            check(gLuaState == NULL && gNetworkType == NT_SERVER && m->numStars == 0, "one that leaves is in a game of its own, with its own stars", m->numStars);
            check(sElsewhere == 0, "by no other level", sElsewhere);
            printf("autoplay: checks done\n");
            sStep = DONE;
            break;
        case OFF:
            if (who == 0 && u == WORLD_HOLD) {
                check(N64_AUTOPLAY_PLAYERS == 2 || network_player_connected_count() == N64_AUTOPLAY_PLAYERS - 1, "one has left", network_player_connected_count());
                check(gN64LuaErrors == 0, "no errors of its scripts", gN64LuaErrors);
                n64_mod_enable(mod, false);
                n64_host_settings_keep();
            }
            if (u < 180 || gCurrLevelNum != LEVEL_CASTLE_GROUNDS || gN64PackLevel != NULL || gWarpTransition.isActive || m->marioObj == NULL || !others_at(LEVEL_CASTLE_GROUNDS, 1)) { break; }
            check(gLuaState == NULL && !save_file_get_using_backup_slot() && m->numStars == 2 && (save_file_get_flags() & SAVE_FLAG_UNLOCKED_WF_DOOR),
                  "off for all, in the castle's grounds with the host's own stars", m->numStars);
            check(who != 0 || own_save_kept(), "the host's own save as it was", 0);
            check(gN64LuaErrors == 0, "and no errors", gN64LuaErrors);
            if (who == 1) { tell_star(sHack, file, COURSE_JRB); } /* got in the hack's world as the host left it */
            next = true;
            break;
        case AGAIN: /* on again, and one got there before the host has come */
            if (who == 0 && u == 60) {
                n64_mod_enable(mod, true);
                n64_host_settings_keep();
            }
            if (who == 1 && gLuaState != NULL && !sThere) { tell_star(sHack, file, COURSE_CCM), sThere = true; }
            ready = world_at(LEVEL_CASTLE_COURTYARD, 1) && others_at(LEVEL_CASTLE_COURTYARD, 1);
            sIn = ready ? sIn + 1 : 0;
            if (who == 1 && sIn == 20) { tell_star(0, file, COURSE_SSL); } /* and one of the host's own world, from there still */
            if (sIn < 60) { break; }
            check(m->numStars >= 2 + (who == 0), "its stars, with one that came late, and one before the host had", m->numStars);
            if (who == 0) {
                n64_mod_enable(mod, false);
                n64_host_settings_keep();
            }
            next = true;
            break;
        case BACK:
            if (u < 60 || gCurrLevelNum != LEVEL_CASTLE_GROUNDS || gN64PackLevel != NULL || gWarpTransition.isActive || m->marioObj == NULL || !others_at(LEVEL_CASTLE_GROUNDS, 1)) { break; }
            check(m->numStars == 3 && (save_file_get_star_flags(file, COURSE_SSL - 1) & 1) && save_file_get_star_flags(file, COURSE_JRB - 1) == 0,
                  "the host's own, with the one that was its", m->numStars);
            printf("autoplay: checks done\n");
            next = true;
            break;
    }
    if (next) {
        printf("autoplay: worldlink: step %u after %u frames, frame %u\n", sStep, u, gGlobalTimer);
        sStep++, sSince = t, sIn = 0;
    }
}
#endif
#endif
#ifdef N64_AUTOPLAY_DO_level
/* N64_AUTOPLAY_DO=level (N64_AUTOPLAY_LEVELS=50 and on: a pack's levels, n64/src/levels.c): in each, the warp has taken
 * Mario to where the level puts him (its spawn object, or its MARIO_POS); he's dropped from 300 above there and lands
 * on its floor or in its water, and stays (its collision the level's); then pictures from where the camera is and
 * turned (SHOT_ON='autoplay: level: shot'), the game held 2.5 seconds each, with him whole in them. */
#define LEVEL_FRAMES 360
/* the red pixels in the middle of the picture shown, under the HUD: some 200 and more of Mario's cap and arms in Flood's
 * levels, 7 and 18 where Competition's ground was drawn over him */
static u32 level_red(void) {
    const u16 *fb = (const u16 *) (gPhysicalFrameBuffers[(frameBufferIndex + 2) % 3] | 0xA0000000);
    u32 red = 0;
    for (u32 y = 40; y < 170; y++) {
        for (u32 x = 40; x < 280; x++) {
            u16 c = fb[y * SCREEN_WIDTH + x];
            red += (c >> 11) >= 19 && (c >> 6 & 0x1F) <= 4 && (c >> 1 & 0x1F) <= 4;
        }
    }
    return red;
}
static bool level_landed(const struct MarioState *m) {
    return m->floor != NULL && (m->action & ACT_FLAG_SWIMMING || (m->pos[1] == m->floorHeight && !(m->action & ACT_FLAG_AIR)));
}

static void level_steps(OSContPad *pad, u32 t) {
    struct MarioState *m = &gMarioStates[0];
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 0) {
        check(gCurrLevelNum >= CUSTOM_LEVEL_NUM_START, "in a pack's level", gCurrLevelNum);
        check(m->marioObj != NULL, "Mario there", gCurrLevelNum);
        printf("autoplay: level %d: Mario at %d %d %d, floor %s at %d, action %08x, %d static surfaces, heap peak %u\n",
               gCurrLevelNum, (s32) m->pos[0], (s32) m->pos[1], (s32) m->pos[2], m->floor != NULL ? "found" : "none",
               (s32) m->floorHeight, m->action, gNumStaticSurfaces, gHeapPeak);
        m->pos[1] += 300;
        vec3f_set(m->vel, 0, 0, 0);
        set_mario_action(m, ACT_FREEFALL, 0);
    }
    if (t == 30) { /* another vanilla level's objects, their collision there (n64/tools/anywhere.py) */
        u32 placed = 0, there = 0;
        for (s32 i = 0; i < OBJECT_POOL_CAPACITY; i++) {
            struct Object *o = &gObjectPool[i];
            if (o->activeFlags == ACTIVE_FLAG_DEACTIVATED || !(obj_has_behavior(o, bhvSeesawPlatform)
                || obj_has_behavior(o, bhvRotatingPlatform) || obj_has_behavior(o, bhvSwingPlatform))) {
                continue;
            }
            placed++;
            there += o->collisionData != NULL && o->collisionData[0] == COL_INIT();
        }
        check(there == placed, "another level's objects have their collision", placed);
    }
    if (t == 90) {
        check(level_landed(m), "landed on its floor or in its water", gCurrLevelNum);
        printf("autoplay: level %d: Mario at %d %d %d, floor at %d, action %08x\n", gCurrLevelNum, (s32) m->pos[0],
               (s32) m->pos[1], (s32) m->pos[2], (s32) m->floorHeight, m->action);
    }
    if (t == 100 || t == 220) {
        printf("autoplay: level: shot %d %u, frame %u\n", gCurrLevelNum, t, gGlobalTimer);
        for (u32 start = osGetCount(); osGetCount() - start < 46875000 / 2 * 5;) {}
        u32 red = level_red(); /* (drawn whole by now) */
        check(red >= 100, "Mario whole in the picture", red);
    }
    if (t >= 120 && t < 200 && t % 20 < 2) { pad->button |= R_CBUTTONS; } /* the camera turned around him */
    if (t == LEVEL_FRAMES - 1) {
        check(level_landed(m), "still on its floor or in its water", gCurrLevelNum);
        printf("autoplay: level %d: done, heap peak %u, frame %u\n", gCurrLevelNum, gHeapPeak, gGlobalTimer);
    }
}
#endif

/* N64_AUTOPLAY_DO=hostmods (in BOB, consoles linked; checks.py): the game's settings and mods, the host's
 * (n64/src/host_settings.c). Before anyone joins, the host has Faster Swimming on and nametags off as its
 * own (host_before_joins); the players check they have them, from the join. Each player opens its Mods
 * panel and presses A on Faster Swimming, which must change nothing. The host then switches Faster Swimming
 * off in its Mods panel and nametags on in its Settings panel, through the pause menu; everyone checks the
 * mods are off and nametags on. A guest can have mods the host hasn't, before the host's (a pack's Faster
 * Swimming as well as the host's pack's, n64/tools/link_test.sh's JOIN_ROM): the mod on is the host's, its last. */
/* the place of the last of the mods named so in the list */
static u8 last_mod_named(const char *name) {
    u8 last = 0;
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        if (strcmp(gBuiltinMods[i]->name, name) == 0) { last = i; }
    }
    return last;
}

/* the host's own choices, once the computer has made it the host, before anyone joins */
static void host_before_joins(const struct BuiltinMod *on, bool nametags) {
    static bool sDone;
    extern char gN64RoomCode[]; /* n64/src/net.c: set once the computer gave this console its role */
    if (sDone || gN64RoomCode[0] == '\0' || gNetworkType != NT_SERVER) { return; }
    check(gBuiltinModsEnabled == 0, "hosting, no mod on that its player didn't switch on", gBuiltinModsEnabled);
    gBuiltinModsEnabled = 0; /* none, with no mod given */
    for (u8 i = 0; i < gBuiltinModCount; i++) { gBuiltinModsEnabled |= (u32) (gBuiltinMods[i] == on) << i; }
    gServerSettings.nametags = nametags;
    n64_host_settings_keep();
    printf("autoplay: the host's own: mods %x, nametags %d, with %u players, frame %u\n",
           gBuiltinModsEnabled, gServerSettings.nametags, network_player_connected_count(), gGlobalTimer);
    sDone = TRUE;
}

/* N64_AUTOPLAY_DO=tint (one console, in an emulator that draws; BOB, and JRB, which has fog and water: N64_AUTOPLAY_LEVELS=9,12): the world's colors
 * as mods set them (n64/src/tint.c), one after another, each for some frames; what's drawn with each, by the picture's own pixels: the
 * ground before Mario, all of it lit, and what's far, JRB's water (vertices with colors of their own) and its walls in the fog. */
#ifdef N64_AUTOPLAY_DO_tint
#include "tint.h"
#define TINT_EACH 40
#define TINT_FRAMES (12 * TINT_EACH)
extern Vec3f gLightingDir;
extern Color gLightingColor[2], gVertexColor, gFogColor;
extern f32 gFogIntensity;
/* the mean of the picture shown between two of its lines, each color 0 to 310 */
static void tint_mean(s32 mean[3], s32 from, s32 to) {
    const u16 *fb = (const u16 *) (gPhysicalFrameBuffers[(frameBufferIndex + 2) % 3] | 0xA0000000);
    u32 sum[3] = { 0 }, count = 0;
    for (s32 i = from * SCREEN_WIDTH; i < to * SCREEN_WIDTH; i++, count++) {
        sum[0] += fb[i] >> 11, sum[1] += fb[i] >> 6 & 0x1F, sum[2] += fb[i] >> 1 & 0x1F;
    }
    for (u32 i = 0; i < 3; i++) { mean[i] = sum[i] * 10 / count; }
}
/* how many of the pixels between two lines are other than red */
static u32 tint_not_red(s32 from, s32 to) {
    const u16 *fb = (const u16 *) (gPhysicalFrameBuffers[(frameBufferIndex + 2) % 3] | 0xA0000000);
    u32 count = 0;
    for (s32 i = from * SCREEN_WIDTH; i < to * SCREEN_WIDTH; i++) { count += (fb[i] >> 6 & 0x1F) > 2 || (fb[i] >> 1 & 0x1F) > 2; }
    return count;
}
static void tint_steps(OSContPad *pad, u32 t) {
    enum { NONE, HALF, RED, DARK, AMBIENT, TURNED, WHITE, VERTICES, FOG, FOG_DENSE, AGAIN, ALL };
    static s32 sNear, sFar[3], sGreen, sBlue;
    static u32 sEye;
    u32 phase = t / TINT_EACH, at = t % TINT_EACH;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (at == 0) {
        n64_tint_forget();
        switch (phase) {
            case HALF: memset(gLightingColor, 128, sizeof(gLightingColor)); break;
            case RED: gLightingColor[0][1] = gLightingColor[0][2] = gLightingColor[1][1] = gLightingColor[1][2] = 0; break;
            case DARK: memset(gLightingColor[1], 0, 3); break; /* no ambient light */
            case AMBIENT: memset(gLightingColor[0], 0, 3); break; /* that alone */
            case TURNED: vec3f_set(gLightingDir, 0, -1, 0); break; /* light from below */
            case WHITE: memset(gVertexColor, 254, 3); memset(gLightingColor, 254, sizeof(gLightingColor)); break;
            case VERTICES: gVertexColor[1] = gVertexColor[2] = 0; break;
            case FOG: memset(gFogColor, 0, 3); break;
            case FOG_DENSE: gFogIntensity = 1.05f; break;
            case ALL: /* red, as a mod sets them: each thing in the world, whatever colors it */
                gLightingColor[0][1] = gLightingColor[0][2] = gLightingColor[1][1] = gLightingColor[1][2] = 0;
                gVertexColor[1] = gVertexColor[2] = gFogColor[1] = gFogColor[2] = 0;
                break;
        }
    }
    if (at == 12) { printf("autoplay: eye %u\n", ++sEye); }
    if (at != 30) { return; }
    s32 near[3], far[3];
    bool jrb = gCurrLevelNum == LEVEL_JRB;
    tint_mean(near, 150, 200);
    tint_mean(far, 40, 110);
    s32 lit = near[0] + near[1] + near[2], away = far[0] + far[1] + far[2], awayNone = sFar[0] + sFar[1] + sFar[2];
    printf("autoplay: tint: level %d, %d: near %d %d %d, far %d %d %d\n", gCurrLevelNum, phase, near[0], near[1], near[2], far[0], far[1], far[2]);
    switch (phase) {
        case NONE: sNear = lit; sGreen = near[1]; sBlue = near[2]; memcpy(sFar, far, sizeof(far)); break;
        /* (what's as bright as it gets with its lights whole isn't at half of that with them at half) */
        case HALF: check(lit * 100 > sNear * 45 && lit * 100 < sNear * 80, "lights at half", lit * 100 / sNear); break;
        case RED: check(near[1] <= sGreen / 10 + 4 && near[2] <= sBlue / 10 + 6, "red ones, all of the ground", near[1]); break;
        case DARK: check(lit < sNear * 95 / 100 && lit > sNear / 5, "without the ambient light", lit * 100 / sNear); break;
        case AMBIENT: check(lit * 100 < sNear * 60 && lit > sNear / 5, "with it alone", lit * 100 / sNear); break;
        case TURNED: check(lit < sNear * 90 / 100, "light from below", lit * 100 / sNear); break;
        case WHITE: check(absi(lit - sNear) <= sNear / 25 + 4, "nearly white, as with none", lit - sNear); break;
        case VERTICES:
            check(absi(lit - sNear) <= sNear / 25 + 4, "vertices' colors, none of what's lit", lit - sNear);
            if (jrb) { check(far[1] < sFar[1] * 95 / 100, "but the water", far[1] * 100 / sFar[1]); }
            break;
        case FOG: if (jrb) { check(away < awayNone * 80 / 100, "black fog", away * 100 / awayNone); } break;
        case FOG_DENSE: if (jrb) { check(memcmp(far, sFar, sizeof(far)) != 0, "a thicker one", away * 100 / awayNone); } break;
        case ALL: check(tint_not_red(60, 200) < 140 * SCREEN_WIDTH / 200, "all red, nothing left out", tint_not_red(60, 200)); break; /* (BOB's sky is above) */
        case AGAIN: check(absi(lit - sNear) <= sNear / 50 + 2 && absi(away - awayNone) <= awayNone / 25 + 4, "none again", lit - sNear); break;
    }
}
#endif

/* N64_AUTOPLAY_DO=modspanel (one console, in BOB, the ROM's packs' first Lua mod n64/tools/lua_tests/mode, a gamemode):
 * the pause menu's Mods panel, by its presses, where a mod that can't be on beside one that is is greyed, as coopdx's; and
 * open yet as the gamemode, off, leaves the player where a game starts. */
#ifdef N64_AUTOPLAY_DO_modspanel
#include "laotmod.h"
#include "lua_host.h"
static void modspanel_steps(OSContPad *pad, u32 t) {
    static const struct { const char *name; bool on; const char *what; } sPresses[] = { /* (no name: the Lua mod) */
        { NULL, TRUE, "a Lua gamemode switched on" },
        { "Hide & Seek", FALSE, "Hide & Seek can't be, beside it" },
        { "HORSE", FALSE, "nor HORSE" },
        { "Personal Star Count", TRUE, "Personal Star Count can" },
        { NULL, FALSE, "the Lua gamemode switched off" },
        { "Hide & Seek", TRUE, "Hide & Seek switched on" },
        { NULL, FALSE, "the Lua gamemode can't be, beside it" },
        { "HORSE", TRUE, "HORSE can, one of the game's own as it is" },
    };
    static const struct { u16 at, button; } sOpen[] = { { 20, START_BUTTON }, { 60, R_TRIG }, { 90, D_JPAD }, { 110, D_JPAD }, { 130, A_BUTTON } };
    static u32 sPress, sRow, sNext = 160; /* the panel opens on its first */
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    for (u32 i = 0; i < ARRAY_COUNT(sOpen); i++) {
        if (t >= sOpen[i].at && t < sOpen[i].at + 3) { pad->button = sOpen[i].button; }
    }
    if (t < 160 || sPress == ARRAY_COUNT(sPresses)) { return; }
    const char *name = sPresses[sPress].name != NULL ? sPresses[sPress].name : n64_lua_mod(0)->name;
    u32 row = last_mod_named(name);
    if (t < sNext + 3) {
        pad->button = sRow < row ? D_JPAD : sRow > row ? U_JPAD : A_BUTTON;
    } else if (t == sNext + 14) {
        if (sRow != row) {
            sRow += sRow < row ? 1 : -1;
        } else {
            check(((gBuiltinModsEnabled >> row) & 1) == sPresses[sPress].on, sPresses[sPress].what, gBuiltinModsEnabled);
            if (++sPress == ARRAY_COUNT(sPresses)) {
                check(gCurrLevelNum == LEVEL_CASTLE_GROUNDS && sCurrPlayMode == PLAY_MODE_NORMAL, "the level behind it where a game starts", gCurrLevelNum);
                printf("autoplay: checks done\n");
            }
        }
        sNext = t + 1;
    }
}
#endif

/* N64_AUTOPLAY_DO=modmenu (one console or some linked, in BOB, the ROM's packs' first Lua mod n64/tools/lua_tests/menu): a mod's own
 * menu by its presses, from its row in the pause menu's Mods and from the Mod Menu: each of a mod's entries does what it should
 * there, text typed among them, and its commands with the menu closed and the game going on, with none of the words they
 * take, one of those in their list, those their mod answers with, or some typed. */
#ifdef N64_AUTOPLAY_DO_modmenu
#include "laotmod.h"
#include "lua_host.h"
static void modmenu_steps(OSContPad *pad, u32 t) {
    enum { FROM = 60, EACH = 16 }; /* a press's frames, down for 3 of them */
    static const struct { u16 button; u8 times; const char *name; s32 value; const char *what; } sPresses[] = {
#define MOD_MENU { START_BUTTON }, { R_TRIG }, { D_JPAD, 3 }, { A_BUTTON }
        { START_BUTTON }, { R_TRIG }, { D_JPAD, 2 }, { A_BUTTON }, { D_JPAD, 4 }, { L_CBUTTONS }, /* its row in Mods */
        { A_BUTTON, 1, "menuPresses", 1, "a mod's button pressed" },
        { D_JPAD }, { A_BUTTON, 1, "menuOn", 1, "its box ticked" },
        { D_JPAD }, { A_BUTTON }, { R_JPAD, 1, "menuLevel", 6, "its slider moved" }, { B_BUTTON },
        { D_JPAD }, { A_BUTTON }, { L_JPAD }, { D_JPAD, 5 }, { A_BUTTON, 1, "menuNamed", 1, "its text typed" }, /* ab: a2 */
        { R_TRIG }, { A_BUTTON, 1, "menuSaid", 1, "its command run, with nothing after it" },
        MOD_MENU, { R_TRIG }, { D_JPAD }, { A_BUTTON }, { D_JPAD }, { A_BUTTON, 1, "menuPicked", 2, "another, with a word of its list" },
        MOD_MENU, { R_TRIG }, { D_JPAD, 2 }, { A_BUTTON }, { D_JPAD }, { A_BUTTON, 1, "menuUsages", 2, "one's next words asked of its mod" },
        { A_BUTTON }, { D_JPAD, 3 }, { R_JPAD }, { D_JPAD, 6 }, { A_BUTTON, 1, "menuSet", 1250, "and those typed" }, /* 25 */
        MOD_MENU, { R_TRIG, 2 }, { A_BUTTON }, { A_BUTTON }, { U_JPAD }, { B_BUTTON }, { D_JPAD },
        { A_BUTTON, 1, "menuLast", 3, "one on the third page, typing for it given up" },
    };
    extern s16 gMenuMode; /* src/game/ingame_menu.c */
    extern bool gDjuiPanelPauseCreated; /* n64/src/djui_panels.c */
    static u32 sPress, sTime; /* how many times it's been */
    u32 popups = 0; /* on the screen, by their width */
    for (struct DjuiBaseChild *c = gDjuiRoot->base.child; c != NULL; c = c->next) { popups += c->base->width.value == 400; }
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 0 && gNetworkType == NT_SERVER) {
        gBuiltinModsEnabled |= 1u << last_mod_named(n64_lua_mod(0)->name);
        n64_host_settings_keep();
    }
    if (t < FROM) { return; }
    u32 at = (t - FROM) % EACH;
    if (sPress == ARRAY_COUNT(sPresses)) {
        static u32 sDone;
        if (++sDone == 90) {
            check(popups == 3, "what it says every frame in three popups at most", popups);
            printf("autoplay: checks done\n");
        }
        return;
    }
    if (at < 3) { pad->button = sPresses[sPress].button; }
    if (sPresses[sPress].button == L_CBUTTONS && at >= 8 && at < 11) { djui_chat_message_create("Over its first rows, as they're pressed"); }
    if (at != EACH - 1 || ++sTime < sPresses[sPress].times) { return; }
    const char *name = sPresses[sPress].name, *what = sPresses[sPress].what;
    sTime = 0;
    sPress++;
    if (name == NULL) { return; }
    s32 value = smlua_get_any_integer_mod_variable(name);
    check(value == sPresses[sPress - 1].value, what, value);
    if (strcmp(name, "menuSaid") == 0) { check(popups == 1, "what it says seen", popups); }
    if (sPresses[sPress].button == START_BUTTON || sPress == ARRAY_COUNT(sPresses)) {
        check(!gDjuiPanelPauseCreated && gMenuMode == -1, "the menu closed, the game going on", gMenuMode);
    }
}
#endif

/* whether a popup on the screen has that in it */
static bool popup_says(const char *text) {
    for (struct DjuiBaseChild *c = gDjuiRoot->base.child; c != NULL; c = c->next) {
        if (c->base->width.value == 400 && strstr(((struct DjuiPopup *) c->base)->text->message, text) != NULL) { return true; } /* (by its width) */
    }
    return false;
}

/* N64_AUTOPLAY_DO=luasync (consoles linked, in BOB; checks.py): the ROM's packs' first Lua mod (n64/tools/lua_tests/sync)
 * on the host before anyone joins: what it shares, which it checks itself on each console (its syncDone, then); then the
 * host switches it off, and on again a second later: each console's Lua starts again, and all of it a second time. One
 * that joins once it's over (RELAY_LATE=join2=130, N64_AUTOPLAY_PLAYERS=2) has the tables too. */
#ifdef N64_AUTOPLAY_DO_luasync
#include "laotmod.h"
#include "lua_calls.h"
#include "lua_host.h"
static u32 sFramesInMenus; /* its syncFrames, as the menus last had it */
static void luasync_steps(OSContPad *pad, u32 t) {
    extern u32 gN64LuaErrors; /* n64/src/lua_host.c: those since the console started */
    static u32 sGoes, sDoneAt;
    static u16 sIn, sLoaded; /* the game of Lua's whose go is done, and the one looked at */
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    u8 mod = last_mod_named(n64_lua_mod(0)->name);
    extern u32 gN64LuaStarts; /* n64/src/lua_calls.c */
    static u16 sTold; /* the number a join has, sent in the frame the mod's switched on */
    static u32 sToldAt;
    if (sToldAt != 0 && t == sToldAt + 1) { check(sTold == gN64LuaGame, "one that joins as the mod's switched on has its game's number", sTold); }
    static u32 sToAll; /* whose message to all has been on the screen, by their global indices */
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        char text[] = "To all, from 0";
        text[sizeof(text) - 2] += i;
        if (popup_says(text)) { sToAll |= 1 << i; }
    }
    if (t == 240) {
        check(sFramesInMenus == 0, "the mod had no frames in the menus", sFramesInMenus);
        check(gN64LuaStarts == 1, "Lua started once, joining too", gN64LuaStarts); /* (twice is 3 seconds of Flood's) */
    }
    if (gN64LuaGame != sIn && gLuaState != NULL && smlua_get_any_integer_mod_variable("syncDone") == 1) {
        sIn = gN64LuaGame;
        sGoes++;
        sDoneAt = t;
        printf("autoplay: luasync: go %u done, %u bytes of the heap, frame %u\n", sGoes, gHeapUsed, gGlobalTimer);
        check(lua_gettop(gLuaState) == 0, "nothing left on Lua's stack", lua_gettop(gLuaState));
    }
    if (gN64LuaGame != sLoaded && gLuaState != NULL) {
        sLoaded = gN64LuaGame;
        printf("autoplay: luasync: Lua's game %u, frame %u\n", sLoaded, gGlobalTimer);
    }
    static struct ServerSettings sWith; /* as they last were with the mod on */
    static bool sWas;
    if (sGoes == 1 && gNetworkType == NT_SERVER && t == sDoneAt + 60) { /* its Server Settings, as they're changed in the pause menu */
        struct ServerSettings was = gServerSettings;
        gServerSettings.nametags = FALSE;
        n64_host_settings_changed(&was);
    }
    if (sGoes == 1 && gLuaState != NULL) {
        sWith = gServerSettings;
        sWas = true;
    } else if (sWas && gLuaState == NULL) {
        sWas = false;
        check(!sWith.bubbleDeath && !sWith.nametags, "a setting as the mod had it, with what the host changed meanwhile", sWith.bubbleDeath);
        check(gServerSettings.bubbleDeath && !gServerSettings.nametags, "and all the host's own with the mod off", gServerSettings.bubbleDeath);
    }
    bool last = sGoes == 2 || (sGoes == 1 && t >= sDoneAt + 1200); /* (one that joins in the second) */
    if (sGoes == 1 && gNetworkType == NT_SERVER && (t == sDoneAt + 90 || t == sDoneAt + 120)) {
        gBuiltinModsEnabled ^= 1u << mod;
        n64_host_settings_keep();
        if ((gBuiltinModsEnabled >> mod) & 1) {
            void n64_mods_write_enabled(struct Packet *p); /* n64/src/mods.c: as a join has it (packet_join.c) */
            static struct Packet sJoin;
            packet_init(&sJoin, PACKET_JOIN, true, PLMT_NONE);
            u16 at = sJoin.cursor;
            n64_mods_write_enabled(&sJoin);
            sJoin.cursor = at;
            packet_read(&sJoin, &sTold, sizeof(sTold));
            sToldAt = t;
        }
        printf("autoplay: luasync: the host's mod %s, frame %u\n", (gBuiltinModsEnabled >> mod) & 1 ? "on" : "off", gGlobalTimer);
    }
    static bool sSaid;
    if ((last && t >= sDoneAt + 60 && !sSaid) || (t == COURSE_FRAMES - 60 && !sSaid)) {
        sSaid = TRUE;
        check(last, "the mod's checks came", sGoes);
        u32 all = 0;
        for (u32 i = 0; i < MAX_PLAYERS; i++) { all |= gNetworkPlayers[i].connected << gNetworkPlayers[i].globalIndex; }
        if (sGoes == 2) { check(sToAll == all, "everyone's message to all on the screen", sToAll); } /* (else it joined with them said) */
        check(gN64LuaErrors == 0, "no errors", gN64LuaErrors);
        printf("autoplay: checks done\n");
    }
}
#endif

static void hostmods_steps(OSContPad *pad, u32 t) {
    static const struct { u16 from, to, button; bool host; const char *what; } sSteps[] = {
        { 260, 263, START_BUTTON, FALSE, "paused" },
        { 300, 303, R_TRIG, FALSE, "pause panel" },
        { 330, 333, D_JPAD, FALSE, "to Settings" },
        { 350, 353, D_JPAD, FALSE, "to Mods" },
        { 370, 373, A_BUTTON, FALSE, "mods panel" },
        { 400, 403, A_BUTTON, FALSE, "A on Faster Swimming" },
        { 430, 433, B_BUTTON, FALSE, "back to the pause panel" },
        { 460, 463, START_BUTTON, FALSE, "panels closed and unpaused" },
        { 550, 553, START_BUTTON, TRUE, "paused" },
        { 590, 593, R_TRIG, TRUE, "pause panel" },
        { 620, 623, D_JPAD, TRUE, "to Settings" },
        { 640, 643, D_JPAD, TRUE, "to Mods" },
        { 660, 663, A_BUTTON, TRUE, "mods panel" },
        { 690, 693, A_BUTTON, TRUE, "Faster Swimming switched off" },
        { 720, 723, B_BUTTON, TRUE, "back to the pause panel" },
        { 750, 753, U_JPAD, TRUE, "to Settings" },
        { 770, 773, A_BUTTON, TRUE, "settings panel" },
        { 800, 803, D_JPAD, TRUE, "to knockback" },
        { 815, 818, D_JPAD, TRUE, "to PvP" },
        { 830, 833, D_JPAD, TRUE, "to star collection" },
        { 845, 848, D_JPAD, TRUE, "to level bounds" },
        { 860, 863, D_JPAD, TRUE, "to skip intro" },
        { 875, 878, D_JPAD, TRUE, "to pause anywhere" },
        { 890, 893, D_JPAD, TRUE, "to bubble on death" },
        { 905, 908, D_JPAD, TRUE, "to nametags" },
        { 930, 933, A_BUTTON, TRUE, "nametags switched on" },
        { 960, 963, B_BUTTON, TRUE, "back to the pause panel" },
        { 990, 993, START_BUTTON, TRUE, "panels closed and unpaused" },
    };
    u8 mod = last_mod_named("Faster Swimming");
    bool host = gNetworkType == NT_SERVER;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    u32 down = 15 * mod; /* the host's steps from its Mods panel's on, after it's gone down to the mod's row */
    for (u32 i = 0; i < ARRAY_COUNT(sSteps); i++) {
        u32 from = sSteps[i].from + (sSteps[i].host && sSteps[i].from >= 690 ? down : 0);
        if (t < from || t >= from + sSteps[i].to - sSteps[i].from || sSteps[i].host != host) { continue; }
        pad->button = sSteps[i].button;
        if (t == from) { printf("autoplay: hostmods: %s, frame %u (t %u)\n", sSteps[i].what, gGlobalTimer, t); }
    }
    if (host && t >= 690 && t < 690 + down && (t - 690) % 15 < 3) { pad->button = D_JPAD; }
    if (t == 250 && !host) {
        check(gBuiltinModsEnabled == 1u << mod && !gServerSettings.nametags, "joined with the host's mods and settings",
              gBuiltinModsEnabled);
    }
    if (t == 500 && !host) {
        check(gBuiltinModsEnabled == 1u << mod, "its own Mods panel changed nothing", gBuiltinModsEnabled);
    }
    if (t == 1100) {
        check(gBuiltinModsEnabled == 0 && gServerSettings.nametags,
              host ? "its panels switched the mod off and nametags on" : "got the host's change", gBuiltinModsEnabled);
        printf("autoplay: checks done\n");
    }
}

static void coop_steps(OSContPad *pad, u32 t) {
    static Vec3f sStart, sCoin, sRedCoin;
    static struct Object *sKing;
    static bool sOnStar;
    static u8 sPlayer; /* its place in the game, which leaving it changes */
    struct MarioState *m = &gMarioStates[0];
    if (t == 250) { sPlayer = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0; }
    u8 player = sPlayer;
    pad->button = t >= 420 && gGlobalTimer % 20 < 3 ? A_BUTTON : 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 250) {
        /* the coins nearest BOB's entry, the same on every console (the players land some 100 apart, and two red
         * coins are nearly as near) */
        vec3f_set(sStart, -6558, 1000, 6464);
        struct Object *coin = nearest_object(bhvYellowCoin, sStart), *red = nearest_object(bhvRedCoin, sStart);
        if (coin != NULL) { vec3f_set(sCoin, coin->oPosX, coin->oPosY, coin->oPosZ); }
        if (red != NULL) { vec3f_set(sRedCoin, red->oPosX, red->oPosY, red->oPosZ); }
        printf("autoplay: coop: player %u; yellow coin at %d %d %d, red coin at %d %d %d\n", player, (s32) sCoin[0],
               (s32) sCoin[1], (s32) sCoin[2], (s32) sRedCoin[0], (s32) sRedCoin[1], (s32) sRedCoin[2]);
    }
    if ((t == 300 && player == 1) || (t == 320 && player == 2)) {
        vec3f_copy(m->pos, player == 1 ? sCoin : sRedCoin);
        set_mario_action(m, ACT_FREEFALL, 0);
        printf("autoplay: coop: onto the %s coin, frame %u\n", player == 1 ? "yellow" : "red", gGlobalTimer);
    }
    if (player == 0 && t == 380) {
        sKing = find_object(bhvKingBobomb);
        if (sKing == NULL) { printf("autoplay: coop: no King Bob-omb\n"); }
        if (sKing != NULL) {
            vec3f_set(m->pos, sKing->oPosX + 200.0f, sKing->oPosY, sKing->oPosZ);
            set_mario_action(m, ACT_IDLE, 0);
        }
    }
    if (player == 0 && t == 420 && sKing != NULL) {
        printf("autoplay: coop: King Bob-omb beaten, owned here %d, frame %u\n",
               sync_object_is_owned_locally(sKing->oSyncID), gGlobalTimer);
        sKing->oAction = 7;
    }
    struct Object *star = player == 0 && t > 420 && !sOnStar ? find_object(bhvStarSpawnCoordinates) : NULL;
    if (star != NULL && star->oAction == 3 && star->oTimer > 20) {
        vec3f_set(m->pos, star->oPosX, star->oPosY - 50.0f, star->oPosZ);
        sOnStar = TRUE;
        printf("autoplay: coop: onto the star, frame %u\n", gGlobalTimer);
    }
    if (t >= 380 && t % 60 == 0) {
        printf("autoplay: coop: frame %u: level %d, play mode %d, action %08x, coins %d, stars %d\n", gGlobalTimer,
               gCurrLevelNum, sCurrPlayMode, m->action, m->numCoins, m->numStars);
    }
    check_star_stall(save_file_get_star_flags(gCurrSaveFileNum - 1, COURSE_BOB - 1) & 1);
    if (t == 1300) {
        if (gCurrLevelNum == LEVEL_BOB) {
            check(!object_at(bhvYellowCoin, sCoin), "yellow coin gone", 0);
            check(!object_at(bhvRedCoin, sRedCoin), "red coin gone", 0);
        }
        check_same("coins", m->numCoins);
        u32 flags = save_file_get_star_flags(gCurrSaveFileNum - 1, COURSE_BOB - 1);
        check(flags & 1, "star saved", flags);
        check(m->numStars >= 1, "stars counted", m->numStars);
        if (player == 0) {
            check(gCurrLevelNum != LEVEL_BOB, "collector left the course", gCurrLevelNum);
        } else {
            check(gCurrLevelNum == LEVEL_BOB, "others stayed in it", gCurrLevelNum);
        }
    }
    if (t == 1340 && player != 0) {
        printf("autoplay: coop: player %u leaves, frame %u\n", player, gGlobalTimer);
        network_shutdown(true, false, false, false);
    }
    if (t == 1420) {
        u32 flags = save_file_get_star_flags(gCurrSaveFileNum - 1, COURSE_BOB - 1);
        if (player == 0) {
            check(flags & 1, "the host's own save has the star", flags);
            check_star_in_eeprom(1);
        } else {
            check(!(flags & 1), "its own save hasn't the host's star", flags);
        }
        printf("autoplay: checks done\n");
    }
}

/* N64_AUTOPLAY_DO=leave (in BOB, three consoles linked, n64/tools/link_test.sh; n64/tools/checks.py checks
 * the logs): players leaving a game, as coopdx has them (src/pc/network/network.c's network_shutdown, the
 * console's: n64/src/net.c). Steps that wait for what the others did, the consoles' frames being apart: the
 * third player leaves once it sees all three; the host leaves 120 frames after it sees the third gone, which
 * ends the second's game too. Each console, back in a game of its own, checks it's alone in it, on its own
 * save, and that the first two saw the third leave. A console's part is its player's place when it first
 * sees all three (in a game of its own, after, it's the first). N64_AUTOPLAY_DO=vanish: the same, but they
 * go offline instead (the link's test message, n64/tools/relay.py: each side's told its peers are gone). */
static void leave_steps(OSContPad *pad, u32 t) {
    extern u8 *gOverrideEeprom; /* n64/src/net.c */
    static bool sThreeSeen, sThirdGone, sLeft, sSaid;
    static u32 sThirdGoneAt;
    static u8 sPlayer;
    u8 count = network_player_connected_count();
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (!sLeft && !sThreeSeen && count == 3) {
        sThreeSeen = TRUE;
        sPlayer = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    }
    if (!sLeft && sThreeSeen && count == 2 && !sThirdGone) {
        sThirdGone = TRUE;
        sThirdGoneAt = t;
        printf("autoplay: leave: the third player gone, frame %u\n", gGlobalTimer);
    }
    sSaid |= popup_says(" disconnected");
    if (!sLeft && sThreeSeen && ((sPlayer == 2 && t >= 300) || (sPlayer == 0 && sThirdGone && t >= sThirdGoneAt + 120))) {
        printf("autoplay: leave: player %u leaves, frame %u\n", sPlayer, gGlobalTimer);
#ifdef N64_AUTOPLAY_DO_vanish
        u8 vanish = LINK_TEST_VANISH;
        link_send(LINK_PEER_COMPUTER, &vanish, 1);
#else
        network_shutdown(true, false, false, false);
#endif
        sLeft = TRUE;
    }
    if (t % 120 == 0) {
        printf("autoplay: leave: frame %u: players %u, network type %d, level %d, joined save %d\n", gGlobalTimer, count,
               gNetworkType, gCurrLevelNum, gOverrideEeprom != NULL);
    }
    if (t == 1400) {
        check(sThreeSeen, "saw all three", 0);
        check(gNetworkType == NT_SERVER && count == 1, "alone in a game of its own", count);
        check(gOverrideEeprom == NULL, "on its own save", 0);
        if (sPlayer != 2) {
            check(sThirdGone, "saw the third leave", 0);
            check(sSaid, "and its popup", 0);
        }
        printf("autoplay: checks done\n");
    }
}

/* N64_AUTOPLAY_DO=passon (in BOB, three consoles linked; checks.py): what the guests tell each other their host passes on as its console loads a level too
 * (n64/src/net.c's n64_net_meanwhile): it goes to another and back all the time, and a guest that runs about looks how long it has nothing from the other. */
u32 gN64PlayersCame[MAX_PLAYERS]; /* src/pc/network/packets/packet_player.c: each player's own packets */
#ifdef N64_AUTOPLAY_DO_passon
static void passon_steps(OSContPad *pad, u32 t) {
    static u32 sLast, sNothing, sMost, sTimes[8], sWarps;
    static s16 sLevel;
    bool host = gNetworkType == NT_SERVER;
    pad->button = t % 20 < 3 && (host || t < 250) ? A_BUTTON : 0; /* through the act selects */
    pad->stick_x = 70 * sins(t * 0x300);
    pad->stick_y = 70 * coss(t * 0x300);
    if (host) {
        pad->stick_x = pad->stick_y = 0;
        sWarps += sLevel != gCurrLevelNum;
        sLevel = gCurrLevelNum;
        if (t >= 300 && t < 1300 && t % 100 == 0) { warp_to(t % 200 == 0 ? LEVEL_CASTLE_GROUNDS : LEVEL_BOB, 1, 0x0A); }
    }
    if (!host && t >= 280 && t < 1300) {
        u32 other = 0;
        for (u32 i = 1; i < MAX_PLAYERS; i++) {
            if (gNetworkPlayers[i].connected && gNetworkPlayers[i].type != NPT_SERVER) { other = i; }
        }
        sNothing = gN64PlayersCame[other] == sLast ? sNothing + 1 : 0;
        sLast = gN64PlayersCame[other];
        sMost = MAX(sMost, sNothing);
        for (u32 i = 0; i < ARRAY_COUNT(sTimes); i++) { sTimes[i] += sNothing == 4 * (i + 1); }
    }
    if (t == 1400) {
        if (host) {
            check(sWarps >= 9, "the host to other levels and back", sWarps);
        } else {
            check(sLast > 300, "the other guest's packets", sLast);
            check(sMost <= 12, "no longer than 12 frames without one", sMost);
            printf("autoplay: passon: without one for 4, 8, 12... frames: %u %u %u %u %u %u %u %u times\n", sTimes[0], sTimes[1], sTimes[2], sTimes[3],
                   sTimes[4], sTimes[5], sTimes[6], sTimes[7]);
        }
        printf("autoplay: checks done\n");
    }
}
#endif

/* N64_AUTOPLAY_DO=kick (in BOB, three consoles linked; checks.py): the host kicks the third player once it
 * sees all three, as coopdx's kick command does (src/pc/chat_commands.c: the kick, then the player
 * disconnected). The third checks it's back alone in a game of its own, on its own save; the first two
 * that they're still in theirs together, having seen the third go. */
static void kick_steps(OSContPad *pad, u32 t) {
    extern u8 *gOverrideEeprom; /* n64/src/net.c */
    static bool sThreeSeen, sThirdGone, sKicked;
    static u8 sPlayer;
    u8 count = network_player_connected_count();
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (!sThreeSeen && count == 3) {
        sThreeSeen = TRUE;
        sPlayer = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    }
    if (sThreeSeen && sPlayer != 2 && count == 2 && !sThirdGone) {
        sThirdGone = TRUE;
        printf("autoplay: kick: the third player gone, frame %u\n", gGlobalTimer);
    }
    if (sThreeSeen && sPlayer == 0 && !sKicked && t >= 300) {
        for (s32 i = 1; i < MAX_PLAYERS; i++) {
            struct NetworkPlayer *np = &gNetworkPlayers[i];
            if (!np->connected || np->globalIndex != 2) { continue; }
            printf("autoplay: kick: the host kicks player 2, frame %u\n", gGlobalTimer);
            network_send_kick(np->localIndex, EKT_KICKED);
            network_player_disconnected(np->globalIndex);
        }
        sKicked = TRUE;
    }
    if (t % 120 == 0) {
        printf("autoplay: kick: frame %u: players %u, network type %d, level %d, joined save %d\n", gGlobalTimer,
               count, gNetworkType, gCurrLevelNum, gOverrideEeprom != NULL);
    }
    if (t >= 1380) { pad->button = L_TRIG; } /* the player list */
    if (t == 1400) {
        u32 code = strlen(player_list_room_code());
        check(sThreeSeen, "saw all three", 0);
        if (sPlayer == 2) {
            check(gNetworkType == NT_SERVER && count == 1, "kicked: alone in a game of its own", count);
            check(gOverrideEeprom == NULL, "kicked: on its own save", 0);
            check(code == 0, "kicked: no room code in the player list", code);
        } else {
            check(count == 2, "the other two still together", count);
            check(gNetworkType == (sPlayer == 0 ? NT_SERVER : NT_CLIENT), "still host or guest", gNetworkType);
            check(sThirdGone, "saw the third go", 0);
            check(code != 0, "the player list still shows the room code", code);
        }
        printf("autoplay: checks done\n");
    }
}

/* N64_AUTOPLAY_DO=menus (consoles linked, in BOB): a player's own Return to Menu does nothing; the host's,
 * from its pause panel, takes the room back to the menus (n64/src/lobby.c), where R opens everyone's pause
 * panel (n64/src/djui_n64.c), which Resume closes; then the host starts its file again, and everyone is back
 * in a game, on it. */
static void menus_steps(OSContPad *pad, u32 t) {
    extern bool gDjuiPanelPauseCreated;
    static const struct { u16 from, to, button; bool hostOnly; const char *what; } sSteps[] = {
        { 260, 263, START_BUTTON, TRUE, "paused" },
        { 300, 303, R_TRIG, TRUE, "pause panel" },
        { 330, 333, D_JPAD, TRUE, "to Settings" },
        { 350, 353, D_JPAD, TRUE, "to Mods" },
        { 370, 373, D_JPAD, TRUE, "to Return to Menu" },
        { 400, 403, A_BUTTON, TRUE, "Return to Menu" },
        { 650, 653, R_TRIG, FALSE, "pause panel in the menus" },
        { 700, 703, D_JPAD, FALSE, "to Settings" },
        { 720, 723, D_JPAD, FALSE, "to Mods" },
        { 740, 743, D_JPAD, FALSE, "to Resume" },
        { 760, 763, A_BUTTON, FALSE, "Resume" },
        { 850, 853, START_BUTTON, TRUE, "past the title" },
        { 1000, 1003, START_BUTTON, TRUE, "the file" },
    };
    bool host = gNetworkType == NT_SERVER;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    for (u32 i = 0; i < ARRAY_COUNT(sSteps); i++) {
        if (t < sSteps[i].from || t >= sSteps[i].to || (sSteps[i].hostOnly && !host)) { continue; }
        pad->button = sSteps[i].button;
        if (t == sSteps[i].from) { printf("autoplay: menus: %s, frame %u (t %u)\n", sSteps[i].what, gGlobalTimer, t); }
    }
    if (t == 300 && !host) { n64_lobby_return_to_menus(); }
    if (t == 380 && !host) { check(!n64_lobby_in_menus(), "its own Return to Menu did nothing", 0); }
    if (t == 600) { check(n64_lobby_in_menus(), "back in the menus with the host", gCurrLevelNum); }
    if (t == 680) { check(gDjuiPanelPauseCreated, "R in the menus opened the pause panel", 0); }
    if (t == 800) { check(!gDjuiPanelPauseCreated, "Resume closed it", 0); }
    if (t >= 1060 && t < 1300 && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; } /* the castle's intro */
    if (t == 1400) {
        check(!n64_lobby_in_menus(), "back in a game", gCurrLevelNum);
        check_same("save file when back in a game", gCurrSaveFileNum);
        check_same("level when back in a game", gCurrLevelNum);
        printf("autoplay: checks done\n");
    }
}

/* the HORSE word's first four letters, and its last four, as numbers */
static s32 horse_word_part(u8 part) {
    const char *word = n64_horse_word();
    return (s32) ((u32) (u8) word[part * 4] << 24 | (u32) (u8) word[part * 4 + 1] << 16
                  | (u32) (u8) word[part * 4 + 2] << 8 | (u8) word[part * 4 + 3]);
}

/* N64_AUTOPLAY_DO=horse (consoles linked, the host with HORSE on before anyone joins, in BOB): the host's
 * Return to Menu, then its title and the file select's HORSE button, whose setup everyone sees; the host's
 * makes its timer stop Grab and MARIO's first letter an N, which everyone gets, and its Start puts everyone in
 * a game on HORSE's save, file A's (every cap switch pressed, 120 stars); then Return to Menu again, and
 * everyone back on the save from before (the host's own: a new one, no cap switch pressed), which
 * none of it reached. */
static void horse_steps(OSContPad *pad, u32 t) {
    extern f32 sCursorPos[2]; /* src/menu/file_select.c */
    bool djui_panel_is_active(void);
    /* the setup's presses a frame each: DJUI repeats a direction held past a quarter second, which three
     * frames can be across a long one */
    static const struct { u16 from, to, button; const char *what; } sSteps[] = {
        { 260, 263, START_BUTTON, "paused" },
        { 300, 303, R_TRIG, "pause panel" },
        { 330, 333, D_JPAD, "to Settings" },
        { 350, 353, D_JPAD, "to Mods" },
        { 370, 373, D_JPAD, "to Return to Menu" },
        { 400, 403, A_BUTTON, "Return to Menu" },
        { 600, 603, START_BUTTON, "past the title" },
        { 750, 753, A_BUTTON, "HORSE: its setup" },
        { 800, 801, U_JPAD, "to Timer stop" }, { 815, 816, R_JPAD, "timer stop Grab" },
        { 830, 831, U_JPAD, "to letter 8" }, { 845, 846, U_JPAD, "to letter 7" },
        { 860, 861, U_JPAD, "to letter 6" }, { 875, 876, U_JPAD, "to letter 5" },
        { 890, 891, U_JPAD, "to letter 4" }, { 905, 906, U_JPAD, "to letter 3" },
        { 920, 921, U_JPAD, "to letter 2" }, { 935, 936, U_JPAD, "to letter 1" },
        { 955, 956, R_JPAD, "first letter N" },
        { 975, 976, D_JPAD, "to letter 2" }, { 990, 991, D_JPAD, "to letter 3" },
        { 1005, 1006, D_JPAD, "to letter 4" }, { 1020, 1021, D_JPAD, "to letter 5" },
        { 1035, 1036, D_JPAD, "to letter 6" }, { 1050, 1051, D_JPAD, "to letter 7" },
        { 1065, 1066, D_JPAD, "to letter 8" }, { 1080, 1081, D_JPAD, "to Timer stop" },
        { 1095, 1096, D_JPAD, "to Start" },
        { 1170, 1173, A_BUTTON, "Start" },
        { 1500, 1503, START_BUTTON, "paused, the vote panel closed" },
        { 1540, 1543, R_TRIG, "pause panel" },
        { 1570, 1573, D_JPAD, "to Settings" },
        { 1590, 1593, D_JPAD, "to Mods" },
        { 1610, 1613, D_JPAD, "to Return to Menu" },
        { 1640, 1643, A_BUTTON, "Return to Menu" },
    };
    u32 caps = SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP | SAVE_FLAG_HAVE_VANISH_CAP;
    bool host = gNetworkType == NT_SERVER;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    for (u32 i = 0; host && i < ARRAY_COUNT(sSteps); i++) {
        if (t < sSteps[i].from || t >= sSteps[i].to) { continue; }
        pad->button = sSteps[i].button;
        if (t == sSteps[i].from) { printf("autoplay: horse: %s, frame %u (t %u)\n", sSteps[i].what, gGlobalTimer, t); }
    }
    if (host && t >= 730 && t < 753) { /* on the HORSE button (check_clicked_button's place for it) */
        sCursorPos[0] = 97;
        sCursorPos[1] = -53;
    }
    /* Each check as its console gets there, or at a deadline: the consoles' frames don't keep together (each
     * as fast as it draws), so a player's are well ahead of the host's, or behind, a while in. */
    static u8 sStage;
    static u32 sSince;
    bool menus = n64_lobby_in_menus();
    if (sStage == 0 && t > 400 && (menus || t == 700)) {
        check(menus, "back in the menus", gCurrLevelNum);
        sStage = 1;
    }
    if (sStage == 1 && ((n64_horse_shared()->setup && djui_panel_is_active()) || t == 1000)) {
        check(n64_horse_shared()->setup && djui_panel_is_active(), "the host's HORSE setup open", 0);
        sStage = 2;
    }
    if (sStage == 2 && (n64_horse_word()[0] == 'N' || t == 1400)) {
        check_same("HORSE word's first letters", horse_word_part(0));
        check_same("HORSE word's last letters", horse_word_part(1));
        check_same("HORSE's timer stop", n64_horse_shared()->timerStop);
        if (host) {
            check(strncmp(n64_horse_word(), "NARIO", 8) == 0, "its word NARIO", horse_word_part(0));
            check(n64_horse_shared()->timerStop == TIMER_GRAB, "its timer stop Grab", n64_horse_shared()->timerStop);
        }
        sStage = 3;
    }
    sSince = sStage == 3 && !menus ? sSince + 1 : 0; /* in HORSE's game a second */
    if (sStage == 3 && (sSince == 30 || t == 1800)) {
        check(!menus, "in HORSE's game", gCurrLevelNum);
        check((save_file_get_flags() & caps) == caps, "on HORSE's save: every cap switch pressed", save_file_get_flags());
        check(save_file_get_total_star_count(0, COURSE_MIN - 1, COURSE_MAX - 1) == 120, "on HORSE's save: 120 stars",
              save_file_get_total_star_count(0, COURSE_MIN - 1, COURSE_MAX - 1));
        check_same("file in HORSE's game", gCurrSaveFileNum);
        sStage = 4;
    }
    if (sStage == 4 && (menus || t == 2300)) {
        check(menus, "back in the menus after HORSE", gCurrLevelNum);
        check((save_file_get_flags() & caps) == 0, "back on the save from before HORSE: no cap switch pressed",
              save_file_get_flags());
        check_same("file A's flags after HORSE", save_file_get_flags());
        printf("autoplay: checks done\n");
        sStage = 5;
    }
}

/* A run's ready panel, everyone's while its runner gets ready: the runner's Start a second after it opens,
 * which none of the consoles has gone into the course before; true once a console has seen another's. */
static bool horse_ready(OSContPad *pad, const char *test) {
    bool djui_panel_is_active(void);
    static u16 sOpenFrames;
    static bool sSeenOthers;
    const struct HorseShared *h = n64_horse_shared();
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    bool open = h->phase == PHASE_RUN && h->stage == STAGE_READY && djui_panel_is_active();
    sOpenFrames = open ? sOpenFrames + 1 : 0;
    if (open && h->runner != player) { sSeenOthers = TRUE; }
    if (sOpenFrames == 10) { printf("autoplay: %s: ready panel, runner %u, frame %u\n", test, h->runner, gGlobalTimer); }
    if (sOpenFrames == 30 && h->runner == player) {
        s16 level = get_level_num_from_course_num(h->course);
        u8 in = 0;
        for (s32 i = 0; i < MAX_PLAYERS; i++) { in += gNetworkPlayers[i].connected && gNetworkPlayers[i].currLevelNum == level; }
        check(in == 0, "no one in a run's course before its runner's Start", in);
        pad->button = A_BUTTON;
        printf("autoplay: %s: ready: player %u's Start, frame %u\n", test, player, gGlobalTimer);
    }
    return sSeenOthers;
}

/* The warm-up's votes: on each star proposed (its turn), a second after its panel opens, a player in votes
 * Accept (the panel's first button, focused) or Veto (down, then A), as its bit in that proposal's mask has
 * it. The proposals so far, each's course and star kept for the tests' checks. */
#define VOTES_MAX 4
static u8 sVoteCourse[VOTES_MAX], sVoteStar[VOTES_MAX];
static u8 horse_vote(OSContPad *pad, const char *test, const u8 *accepts, u8 count) {
    bool djui_panel_is_active(void);
    static u8 sProposals, sTurn;
    static u16 sOpenFrames;
    static bool sVoted;
    const struct HorseShared *h = n64_horse_shared();
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    if (h->phase != PHASE_VOTE) {
        sOpenFrames = 0;
        return sProposals;
    }
    if (h->turn != sTurn || sProposals == 0) {
        sTurn = h->turn;
        if (sProposals < VOTES_MAX) {
            sVoteCourse[sProposals] = h->course;
            sVoteStar[sProposals] = h->star;
        }
        sProposals++;
        sVoted = FALSE;
        sOpenFrames = 0; /* the same panel, open, shows the next star: its vote a second on */
        printf("autoplay: %s: vote: star %u up, course %u star %u, frame %u\n", test, sProposals, h->course,
               h->star + 1, gGlobalTimer);
    }
    sOpenFrames = djui_panel_is_active() ? sOpenFrames + 1 : 0;
    u8 i = sProposals - 1;
    bool accept = i < count && ((accepts[i] >> player) & 1);
    if (sVoted || !((h->in >> player) & 1)) { return sProposals; }
    if (sOpenFrames == 30 && !accept) { pad->button = D_JPAD; } /* to Veto */
    if (sOpenFrames == 45) {
        pad->button = A_BUTTON;
        sVoted = TRUE;
        printf("autoplay: %s: vote: player %u %s star %u, frame %u\n", test, player, accept ? "accepts" : "vetoes",
               sProposals, gGlobalTimer);
    }
    return sProposals;
}

/* N64_AUTOPLAY_DO=horsegame (three consoles linked, the host with HORSE on and the word A before anyone
 * joins): a game of HORSE from its file select button and its setup's Start, where one letter puts a player
 * out. The setters pick in their panels: the host BOB's third star, player 1 TTC's as star 1 with its clock
 * random and, on its Data button's panel, its DATA's Cap On; each run's star is put on the runner (that star,
 * at a time of the run: the setter's at 300 frames, player 1's at 200, player 2's at 400). BOB's are grabbed
 * in the air, off a jump: the timer stop's GrabX, as it's made, so everyone's shown time stops at the grab's
 * and holds there until the landing, whose time the run's is. Everyone sees the setter's panel, its choice as
 * it goes; everyone's in a run's course from its start, and still for its star's dance; each console,
 * watching a run, is in its course, hidden from its objects, its camera on the runner; a run's course is as
 * its setter set it. Round one: the host sets, player 1 beats it (no letter, the next setter), player 2 is
 * slower (A: out). Round two: player 1 sets, the host gets another star (A: out). Player 1 wins, and the room
 * goes back to the menus, on its saves from before. Each run starts from its runner's Start on its ready
 * panel (horse_ready), everyone's. First the warm-up (horse_vote): player 2 alone accepts its first star
 * (vetoed, two to one), the host and player 1 its second (accepted, two to one); everyone runs it, no
 * letters, the host fastest (its star at 100 frames, player 1's at 150, player 2's at 200), so the host sets
 * first. At round one's end each holds L: its player list has everyone's letters. Steps from the end of the
 * lobby phase (lobby_phase, which takes the host's cursor to HORSE). */
static void horsegame_steps(OSContPad *pad) {
    bool djui_panel_is_active(void);
    /* a frame a press: DJUI repeats a direction held past a quarter second */
    static const struct { u16 at; u16 button; const char *what; } sPickHost[] = { /* BOB's third star */
        { 20, D_JPAD, "to Star" }, { 40, R_JPAD, "star 2" }, { 55, R_JPAD, "star 3" },
        { 70, D_JPAD, "to Stage as" }, { 85, D_JPAD, "to Retries" }, { 100, D_JPAD, "to Data" },
        { 115, D_JPAD, "to Go" }, { 130, A_BUTTON, "Go" },
    }, sPickPlayer1[] = { /* TTC (from BOB, back through the secret and Bowser courses and RR), as star 1, its
                             * clock random; its DATA: Cap On (the Data button's panel slides in, and out) */
        { 20, L_JPAD, "course SA" }, { 35, L_JPAD, "course WMOTR" }, { 50, L_JPAD, "course VCUTM" },
        { 65, L_JPAD, "course TOTWC" }, { 80, L_JPAD, "course COTMC" }, { 95, L_JPAD, "course PSS" },
        { 110, L_JPAD, "course BITS" }, { 125, L_JPAD, "course BITFS" }, { 140, L_JPAD, "course BITDW" },
        { 155, L_JPAD, "course RR" }, { 170, L_JPAD, "course TTC" }, { 190, D_JPAD, "to Star" },
        { 205, D_JPAD, "to Stage as" }, { 220, L_JPAD, "as star 2" }, { 235, L_JPAD, "as star 1" },
        { 250, D_JPAD, "to Clock" }, { 265, L_JPAD, "clock random" }, { 280, D_JPAD, "to Retries" },
        { 295, D_JPAD, "to Data" }, { 310, A_BUTTON, "Data" }, { 340, D_JPAD, "to Cap" },
        { 355, R_JPAD, "cap On" }, { 370, D_JPAD, "to Back" }, { 385, A_BUTTON, "Back" },
        { 415, D_JPAD, "to Go" }, { 435, A_BUTTON, "Go" },
    };
    static const u8 sAccepts[] = { 0x4, 0x3 }; /* the warm-up's stars' accepts: player 2's; the host's and player 1's */
    static u32 sT, sPanelAt, sOverAt;
    static s16 sGrabTurn = -1;
    static u8 sResults;
    static u16 sWatchFrames, sCourseFrames, sListFrames;
    static bool sRoundChecked, sOverChecked, sWatchChecked, sPanelChecked, sDanceChecked, sBobChecked, sTtcChecked;
    static bool sWarmChecked, sListChecked, sSawSave;
    static u16 sStopTime, sStopFrames; /* GrabX: a run's time stopped at its grab's, and the frames it's shown so */
    static bool sStopMoved;
    static u8 sStops;
    static u32 sStopSum;
    const struct HorseShared *h = n64_horse_shared();
    struct MarioState *m = &gMarioStates[0];
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    sT++;

    bool picking = h->phase == PHASE_PICK && h->setter == player && djui_panel_is_active();
    if (!picking) {
        sPanelAt = 0;
    } else {
        if (sPanelAt == 0) { sPanelAt = sT; }
        bool host = player == 0;
        u32 count = host ? ARRAY_COUNT(sPickHost) : ARRAY_COUNT(sPickPlayer1);
        for (u32 i = 0; i < count; i++) {
            u16 at = host ? sPickHost[i].at : sPickPlayer1[i].at;
            if (sT - sPanelAt != at) { continue; }
            pad->button = host ? sPickHost[i].button : sPickPlayer1[i].button;
            printf("autoplay: horsegame: pick: %s, frame %u\n", host ? sPickHost[i].what : sPickPlayer1[i].what,
                   gGlobalTimer);
        }
    }
    bool sawReady = horse_ready(pad, "horsegame");
    u8 proposals = horse_vote(pad, "horsegame", sAccepts, ARRAY_COUNT(sAccepts));
    if (!sWarmChecked && h->phase == PHASE_PICK) { /* the warm-up over: its star the second, the host fastest */
        check_same("the warm-up's star's course", h->course);
        check_same("the warm-up's star", h->star);
        check_same("the first setter, the warm-up's fastest", h->setter);
        if (player == 0) {
            check(proposals == 2 && (sVoteCourse[0] != sVoteCourse[1] || sVoteStar[0] != sVoteStar[1])
                  && h->course == sVoteCourse[1] && h->star == sVoteStar[1],
                  "the warm-up: its first star vetoed (two to one), another accepted (two to one)", proposals);
            check(h->setter == 0 && h->warmTimes[0] < h->warmTimes[1] && h->warmTimes[1] < h->warmTimes[2]
                  && h->letters[0] + h->letters[1] + h->letters[2] == 0,
                  "the warm-up: everyone ran it, no letters, the fastest (the host) sets first", h->setter);
        }
        sWarmChecked = TRUE;
    }
    /* in a run's course a second: as the setter set it */
    sCourseFrames = h->phase == PHASE_RUN && gCurrLevelNum == get_level_num_from_course_num(h->course)
                    && sCurrPlayMode == PLAY_MODE_NORMAL ? sCourseFrames + 1 : 0;
    if (sCourseFrames == 30 && h->course == COURSE_BOB && !h->warmup && !sBobChecked) {
        check(gCurrActNum == 3, "BOB's run: as star 3", gCurrActNum);
        sBobChecked = TRUE;
    }
    if (sCourseFrames == 30 && h->course == COURSE_TTC && !h->warmup && !sTtcChecked) {
        check(gCurrActNum == 1 && gTTCSpeedSetting == 2 && h->cap == CAP_ON,
              "TTC's run: as star 1, its clock random, its DATA's Cap On", gCurrActNum * 10 + gTTCSpeedSetting);
        sTtcChecked = TRUE;
    }
    s32 time = n64_horse_run_time();
    if (h->phase == PHASE_RUN && h->runner == player && time >= 0 && sGrabTurn != h->turn) {
        bool setting = h->runner == h->setter;
        if (time == 90) { /* everyone came in with it */
            u8 others = 0, connected = 0;
            for (s32 i = 1; i < MAX_PLAYERS; i++) {
                connected += gNetworkPlayers[i].connected;
                others += gNetworkPlayers[i].connected && gNetworkPlayers[i].currLevelNum == gCurrLevelNum;
            }
            check(others == connected, "everyone in its run's course from its start", others);
        }
        s32 at = h->warmup ? 100 + 50 * player : setting ? 300 : player == 1 ? 200 : 400;
        /* BOB's, grabbed in the air: a jump, A held from four frames before */
        if (h->course == COURSE_BOB && !h->warmup && time >= at - 4 && time <= at) { pad->button = A_BUTTON; }
        if (time == at) {
            /* the host, matching: another */
            u8 star = !h->warmup && !setting && player == 0 ? (h->star + 1) % 6 : h->star;
            struct Object *obj = spawn_object(m->marioObj, MODEL_STAR, bhvStar);
            obj->oBehParams = star << 24;
            vec3f_set(&obj->oPosX, m->pos[0], m->pos[1] + 50.0f, m->pos[2]);
            sGrabTurn = h->turn;
            printf("autoplay: horsegame: player %u on star %u of course %u at %d, action %08x, frame %u\n", player,
                   star + 1, h->course, time, m->action, gGlobalTimer);
        }
    }
    if (h->phase == PHASE_RUN && h->stage == STAGE_GO && h->runStopped) { /* the grab's time, held */
        if (sStopFrames == 0) { sStopTime = h->runTime; }
        sStopMoved |= n64_horse_shown_time() != sStopTime;
        sStopFrames++;
    }
    if (!sPanelChecked && h->phase == PHASE_PICK && h->setter != player && djui_panel_is_active() && h->pickStar == 2) {
        check(TRUE, "its pick panel open, the setter choosing star 3", h->pickStar);
        sPanelChecked = TRUE;
    }
    if (!sDanceChecked && h->phase == PHASE_RUN && h->runner == player && h->stage == STAGE_END
        && m->action == ACT_STAR_DANCE_NO_EXIT) { /* the others still in the course, for the dance */
        u8 others = 0, connected = 0;
        for (s32 i = 1; i < MAX_PLAYERS; i++) {
            connected += gNetworkPlayers[i].connected;
            others += gNetworkPlayers[i].connected && gNetworkPlayers[i].currLevelNum == gCurrLevelNum;
        }
        check(others == connected, "everyone in the course for its star's dance", others);
        sDanceChecked = TRUE;
    }
    bool watching = h->phase == PHASE_RUN && h->runner != player && gCurrLevelNum == LEVEL_BOB
                    && m->action == ACT_DISAPPEARED;
    sWatchFrames = watching ? sWatchFrames + 1 : 0;
    if (sWatchFrames == 60 && !sWatchChecked) { /* watching a run two seconds */
        struct MarioState *runner = NULL;
        for (s32 i = 1; i < MAX_PLAYERS; i++) {
            if (gNetworkPlayers[i].connected && gNetworkPlayers[i].globalIndex == h->runner) { runner = &gMarioStates[i]; }
        }
        f32 off = runner == NULL ? -1 : sqrtf(sqr(gPlayerCameraState[0].pos[0] - runner->pos[0])
                                            + sqr(gPlayerCameraState[0].pos[1] - runner->pos[1])
                                            + sqr(gPlayerCameraState[0].pos[2] - runner->pos[2]));
        check(runner != NULL && off >= 0 && off < 1 && !m->visibleToObjects,
              "watching a run: in its course, hidden, the camera on its runner", (s32) off);
        sWatchChecked = TRUE;
    }
    if (get_dialog_id() == gBehaviorValues.dialogs.CollectedStarDialog) { sSawSave = TRUE; }
    if (!picking && get_dialog_id() >= 0 && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; }
    if (sT % 60 == 0) {
        printf("autoplay: horsegame: frame %u: phase %u, turn %u, setter %u, runner %u, panel %d, level %d, "
               "play mode %d, action %08x, run time %d\n", gGlobalTimer, h->phase, h->turn, h->setter, h->runner,
               djui_panel_is_active(), gCurrLevelNum, sCurrPlayMode, m->action, time);
    }
    if (h->results != sResults) {
        sResults = h->results;
        printf("autoplay: horsegame: run %u: player %u %s in %u, letters %u %u %u, in %x, frame %u\n", h->results,
               h->lastRunner, h->lastOk ? "got it" : "missed", h->lastTime, h->letters[0], h->letters[1],
               h->letters[2], h->in, gGlobalTimer);
        if (h->course == COURSE_BOB && !h->warmup) {
            check(sStopFrames >= 5 && !sStopMoved, "GrabX: the shown time held at the grab's until the landing",
                  sStopFrames);
            check(h->lastOk && h->lastTime >= sStopTime + 5 && h->lastTime <= sStopTime + 60,
                  "GrabX: the run's time its landing's, past the grab's", h->lastTime - sStopTime);
            sStopSum += sStopTime;
            sStops++;
        }
        sStopFrames = 0;
        sStopMoved = FALSE;
    }
    /* round one over (the warm-up's three runs and its three): the player list, L held, has everyone's letters */
    sListFrames = h->results >= 6 && !sListChecked ? sListFrames + 1 : 0;
    if (sListFrames != 0 && !sListChecked) { pad->button |= L_TRIG; }
    if (sListFrames == 30) {
        bool shown = gDjuiPlayerList != NULL && gDjuiPlayerList->base.visible, right = TRUE;
        for (s32 i = 0; i < MAX_PLAYERS; i++) {
            struct NetworkPlayer *np = &gNetworkPlayers[i];
            if (!np->connected) { continue; }
            const char *want = h->letters[np->globalIndex] != 0 ? "A" : "-"; /* the word A: player 2's */
            printf("autoplay: horsegame: player list: player %u's \"%s\", frame %u\n", np->globalIndex,
                   np->description, gGlobalTimer);
            right &= strcmp(np->description, want) == 0;
        }
        check(shown && right, "the player list (L) has everyone's letters", shown);
        sListChecked = TRUE;
    }
    if (!sRoundChecked && h->phase == PHASE_PICK && h->results == 6) {
        check_same("letters after round one: the host's", h->letters[0]);
        check_same("letters after round one: player 1's", h->letters[1]);
        check_same("letters after round one: player 2's", h->letters[2]);
        check_same("players in after round one", h->in);
        check_same("setter after round one", h->setter);
        check_same("GrabX: round one's grabs' times, summed", sStopSum);
        check(sStops == 3, "GrabX: each of round one's runs stopped at its grab", sStops);
        if (player == 0) {
            check(h->letters[0] == 0 && h->letters[1] == 0 && h->letters[2] == 1 && h->in == 3 && h->setter == 1,
                  "round one: player 2 out, player 1 sets next", h->in);
        }
        sRoundChecked = TRUE;
    }
    if (!sOverChecked && h->phase == PHASE_OVER) {
        check_same("HORSE's winner", h->winner);
        check_same("players in at the end", h->in);
        if (player == 0) { check(h->winner == 1 && h->in == 2, "player 1 won", h->winner); }
        sOverChecked = TRUE;
        sOverAt = sT;
    }
    if (sOverChecked && sT == sOverAt + 400) {
        u32 caps = SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP | SAVE_FLAG_HAVE_VANISH_CAP;
        check(n64_lobby_in_menus(), "back in the menus after HORSE", gCurrLevelNum);
        check((save_file_get_flags() & caps) == 0, "back on the save from before HORSE", save_file_get_flags());
        check(sWatchChecked, "watched a run", 0);
        check(sPanelChecked, "saw a setter's pick panel", 0); /* players 1 and 2 the host's, the host player 1's */
        check(sBobChecked, "in BOB's run", 0);
        check(sTtcChecked, "in TTC's run", 0); /* player 2 out by then, but watching */
        check(sawReady, "saw a runner's ready panel", 0);
        check(sWarmChecked, "played the warm-up", 0);
        check(sListChecked, "held L for the player list", 0);
        check(!sSawSave, "no save dialog after a run's star", sSawSave); /* everyone ran one */
        printf("autoplay: checks done\n");
    }
}

/* N64_AUTOPLAY_DO=horseroutes (two consoles linked, the host with HORSE on, the word AB and the timer stop
 * Grab before anyone joins): a game of HORSE through a Bowser course's route and a 100 coins' star with a
 * second, each with its DATA, the second with a retry. Round one: the host picks BITDW's route (left nine
 * courses, down, right) with its DATA's Cannon Open and Cap Off (its Data button's panel), which each
 * console's save has in its runs; each runner walks a circle from its start (six seconds, from a second in),
 * is put down by the pipe, and three seconds later on the pipe, which ends the run and keeps it in the
 * course: the host at 300 frames, player 1 at 400 (slower: A). The watcher logs (and the launcher's SHOT_ON
 * screenshots) the runner's place and its own camera's, the camera's focus to be on the runner as it walks
 * and soon after it's put by the pipe. Round two: the host picks THI's 100 coins then star 1 (left three
 * courses from BITDW) with one retry and its DATA's Cannon Close (the caps' switches pressed again); each
 * runner's put on one of the huge island's pipes at 60 frames, to the tiny island (area 2), where the watcher
 * follows it, its camera on the runner a second after; the host gets the 100 coins' star at 150 frames and
 * star 1 at 400, off a jump: grabbed in the air, where its run ends (Grab). Player 1 pauses its run at 100
 * frames and, three seconds on, takes its pause menu's second line, Retry (a miss, but no letter: its retry),
 * then in its retry gets star 1 first, at 250 (a miss: B, out). The host wins. Each run from its runner's
 * Start (horse_ready); first the warm-up, its first star accepted by both (horse_vote: two is a majority of
 * two), the host fastest (100 frames, player 1 150), so it sets first. */
#define ROUTE_FOCUS_NEAR 600.0f /* the camera's focus, on its runner: Mario's height above him, and some lag */
static void horseroutes_steps(OSContPad *pad) {
    extern s8 gDialogLineNum; /* src/game/ingame_menu.c */
    bool djui_panel_is_active(void);
    /* a frame a press: DJUI repeats a direction held past a quarter second; the Data button's panel slides in,
     * and out */
    static const struct { u16 at; u16 button; const char *what; } sPickRoute[] = { /* its DATA: Cannon Open, Cap Off */
        { 20, L_JPAD, "course SA" }, { 35, L_JPAD, "course WMOTR" }, { 50, L_JPAD, "course VCUTM" },
        { 65, L_JPAD, "course TOTWC" }, { 80, L_JPAD, "course COTMC" }, { 95, L_JPAD, "course PSS" },
        { 110, L_JPAD, "course BITS" }, { 125, L_JPAD, "course BITFS" }, { 140, L_JPAD, "course BITDW" },
        { 160, D_JPAD, "to Star" }, { 175, R_JPAD, "the route" }, { 190, D_JPAD, "to Retries" },
        { 205, D_JPAD, "to Data" }, { 220, A_BUTTON, "Data" }, { 250, L_JPAD, "cannon Open" },
        { 265, D_JPAD, "to Cap" }, { 280, L_JPAD, "cap Off" }, { 295, D_JPAD, "to Back" },
        { 310, A_BUTTON, "Back" }, { 340, D_JPAD, "to Go" }, { 360, A_BUTTON, "Go" },
    }, sPick100[] = { /* one retry; its DATA: Cannon Close */
        { 20, L_JPAD, "course RR" }, { 35, L_JPAD, "course TTC" }, { 50, L_JPAD, "course THI" },
        { 70, D_JPAD, "to Star" }, { 85, L_JPAD, "100 coins" }, { 100, D_JPAD, "to Then star" },
        { 115, R_JPAD, "then star 1" }, { 130, D_JPAD, "to Stage as" }, { 145, D_JPAD, "to Island" },
        { 160, D_JPAD, "to Retries" }, { 175, R_JPAD, "retries 1" }, { 190, D_JPAD, "to Data" },
        { 205, A_BUTTON, "Data" }, { 235, R_JPAD, "cannon Close" }, { 250, D_JPAD, "to Cap" },
        { 265, D_JPAD, "to Back" }, { 280, A_BUTTON, "Back" }, { 310, D_JPAD, "to Go" }, { 330, A_BUTTON, "Go" },
    };
    static const u8 sAccepts[] = { 0x3 }; /* the warm-up's first star: both accept */
    static u32 sT, sPanelAt, sOverAt, sWatchFrames, sJumpAt, sAreaFrames, sRetryAt, sStarAt;
    static u16 sCourseFrames;
    static u8 sRetryStage; /* player 1's: its run paused for its Retry (1), its retry's run seen (2) */
    static bool sRouteDataChecked, sThiDataChecked, sGrabChecked;
    static s16 sGrabTurn = -1, sSecondTurn = -1, sNearTurn = -1, sPipeTurn = -1;
    static u8 sResults;
    static Vec3f sRunnerWas;
    static bool sKeptChecked, sOverChecked, sWalkChecked, sJumpChecked, sAreaChecked, sWarmChecked;
    static bool sSawSave, sSaw100;
    const struct HorseShared *h = n64_horse_shared();
    struct MarioState *m = &gMarioStates[0];
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    sT++;

    bool picking = h->phase == PHASE_PICK && h->setter == player && djui_panel_is_active();
    if (!picking) {
        sPanelAt = 0;
    } else {
        if (sPanelAt == 0) { sPanelAt = sT; }
        bool route = h->results == 2; /* the host's first pick (after the warm-up's two runs); its second after round one */
        u32 count = route ? ARRAY_COUNT(sPickRoute) : ARRAY_COUNT(sPick100);
        for (u32 i = 0; i < count; i++) {
            u16 at = route ? sPickRoute[i].at : sPick100[i].at;
            if (sT - sPanelAt != at) { continue; }
            pad->button = route ? sPickRoute[i].button : sPick100[i].button;
            printf("autoplay: horseroutes: pick: %s, frame %u\n", route ? sPickRoute[i].what : sPick100[i].what,
                   gGlobalTimer);
        }
    }
    bool sawReady = horse_ready(pad, "horseroutes");
    horse_vote(pad, "horseroutes", sAccepts, ARRAY_COUNT(sAccepts));
    if (!sWarmChecked && h->phase == PHASE_PICK) {
        check_same("the first setter, the warm-up's fastest", h->setter);
        if (player == 0) { check(h->setter == 0, "the warm-up: the fastest (the host) sets first", h->setter); }
        sWarmChecked = TRUE;
    }
    /* in a run's course a second: its save as the star's DATA has it */
    sCourseFrames = h->phase == PHASE_RUN && gCurrLevelNum == get_level_num_from_course_num(h->course)
                    && sCurrPlayMode == PLAY_MODE_NORMAL ? sCourseFrames + 1 : 0;
    if (sCourseFrames == 30 && !h->warmup) {
        u32 caps = SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP | SAVE_FLAG_HAVE_VANISH_CAP;
        u32 pressed = save_file_get_flags() & caps;
        bool cannon = save_file_is_cannon_unlocked(gCurrSaveFileNum - 1, gCurrCourseNum);
        if (h->star == STAR_ROUTE && !sRouteDataChecked) { /* a Bowser course's cannon is closed, as the save's made */
            check(h->cannon == CANNON_OPEN && h->cap == CAP_OFF && cannon && pressed == 0,
                  "BITDW's run: its DATA's Cannon Open, Cap Off", cannon * 10 + (pressed != 0));
            sRouteDataChecked = TRUE;
        }
        if (h->star == STAR_100_COINS && !sThiDataChecked) { /* THI's is open, as the save's made */
            check(h->cannon == CANNON_CLOSE && h->cap == CAP_NORMAL && !cannon && pressed == caps,
                  "THI's run: its DATA's Cannon Close, the caps' switches pressed again", cannon * 10 + (pressed != 0));
            sThiDataChecked = TRUE;
        }
    }
    s32 time = n64_horse_run_time();
    if (h->phase == PHASE_RUN && h->runner == player && time >= 0 && h->warmup) { /* the warm-up's star */
        if (time == 100 + 50 * player && sGrabTurn != h->turn) {
            struct Object *obj = spawn_object(m->marioObj, MODEL_STAR, bhvStar);
            obj->oBehParams = h->star << 24;
            vec3f_set(&obj->oPosX, m->pos[0], m->pos[1] + 50.0f, m->pos[2]);
            sGrabTurn = h->turn;
            printf("autoplay: horseroutes: player %u on the warm-up's star at %d, frame %u\n", player, time, gGlobalTimer);
        }
    } else if (h->phase == PHASE_RUN && h->runner == player && time >= 0) {
        if (h->star == STAR_ROUTE) {
            s32 near = player == 0 ? 210 : 310; /* put by the pipe; on it 90 frames on */
            if (time >= 30 && time < 210) { /* a circle from the start, the stick turning a full turn in 170 frames */
                s16 toward = (s16) (time * 0x180) - m->area->camera->yaw;
                pad->stick_x = 45 * sins(toward);
                pad->stick_y = -45 * coss(toward);
            }
            struct Object *pipe = obj_get_first_with_behavior_id(id_bhvWarpPipe);
            if (time == near && sNearTurn != h->turn && pipe != NULL) { /* on the floor, the first side with one */
                static const s8 sSides[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
                for (s32 i = 0; i < 4; i++) {
                    f32 x = pipe->oPosX + 400.0f * sSides[i][0], z = pipe->oPosZ + 400.0f * sSides[i][1];
                    f32 y = find_floor_height(x, pipe->oPosY + 300.0f, z);
                    if (y < pipe->oPosY - 300.0f) { continue; }
                    vec3f_set(m->pos, x, y, z);
                    vec3f_set(m->vel, 0, 0, 0);
                    m->forwardVel = 0;
                    break;
                }
                sNearTurn = h->turn;
                printf("autoplay: horseroutes: player %u by the pipe at %.0f %.0f %.0f, time %d, frame %u\n", player,
                       m->pos[0], m->pos[1], m->pos[2], time, gGlobalTimer);
            }
            if (time == near + 90 && sGrabTurn != h->turn) {
                if (pipe != NULL) { vec3f_set(m->pos, pipe->oPosX, pipe->oPosY + 10.0f, pipe->oPosZ); }
                sGrabTurn = h->turn;
                printf("autoplay: horseroutes: player %u onto the pipe (%d) at %d, frame %u\n", player, pipe != NULL,
                       time, gGlobalTimer);
            }
            if (time % 30 == 0) {
                printf("autoplay: horseroutes: running at %.0f %.0f %.0f, action %08x, time %d\n", m->pos[0],
                       m->pos[1], m->pos[2], m->action, time);
            }
        }
        if (h->star == STAR_100_COINS) {
            /* a pipe to the tiny island (but player 1's run with its retry left: paused where it starts, below) */
            if (time == 60 && sPipeTurn != h->turn && (player == 0 || h->retriesLeft == 0)) {
                struct Object *pipe = obj_get_first_with_behavior_id(id_bhvWarpPipe);
                if (pipe != NULL) { vec3f_set(m->pos, pipe->oPosX, pipe->oPosY + 10.0f, pipe->oPosZ); }
                sPipeTurn = h->turn;
                printf("autoplay: horseroutes: player %u into a pipe (%d) from area %d at %d, frame %u\n", player,
                       pipe != NULL, gCurrAreaIndex, time, gGlobalTimer);
            }
            /* the host: the 100 coins' star at 150, then star 1 at 400, off a jump (A held from four frames
             * before); player 1, in its retry: star 1 at 250, first */
            u8 star = 0xFF;
            if (player == 0 && time >= 396 && time <= 400) { pad->button = A_BUTTON; }
            if (player == 0 && time == 150 && sGrabTurn != h->turn) { star = STAR_100_COINS; sGrabTurn = h->turn; }
            if (player == 0 && time == 400 && sSecondTurn != h->turn) {
                star = h->then - 1;
                sSecondTurn = h->turn;
                sStarAt = sT;
            }
            if (player != 0 && time == 250 && sGrabTurn != h->turn) { star = h->then - 1; sGrabTurn = h->turn; }
            if (star != 0xFF) {
                struct Object *obj = spawn_object(m->marioObj, MODEL_STAR, bhvStar);
                obj->oBehParams = star << 24;
                vec3f_set(&obj->oPosX, m->pos[0], m->pos[1] + 50.0f, m->pos[2]);
                printf("autoplay: horseroutes: player %u on star %u in area %d at %d, action %08x, frame %u\n", player,
                       star + 1, gCurrAreaIndex, time, m->action, gGlobalTimer);
            }
        }
    }
    if (sStarAt != 0 && sT == sStarAt + 3) { /* the host's star 1, grabbed off its jump: its run over there */
        check(m->action == ACT_FALL_AFTER_STAR_GRAB && time < 0,
              "Grab: its star grabbed in the air, the run over at the grab (still falling)", m->action);
        sGrabChecked = TRUE;
    }
    /* Player 1's run of THI's with its retry left: paused at 100 frames, three seconds on its pause menu, whose
     * second line (the stick down once) reads Retry; A on it leaves the course: a miss, and the run's again.
     * The run's clock stops with the pause, so these go by this test's frames. */
    if (h->phase == PHASE_RUN && h->runner == player && player != 0 && h->star == STAR_100_COINS && time == 100) {
        if (sRetryStage == 0 && h->retriesLeft != 0) {
            check(n64_horse_can_retry(), "a run with a retry left: its pause menu has Retry", h->retriesLeft);
            pad->button = START_BUTTON;
            sRetryAt = sT;
            sRetryStage = 1;
            printf("autoplay: horseroutes: player %u pauses its run at %d, frame %u\n", player, time, gGlobalTimer);
        }
        if (sRetryStage == 1 && h->retriesLeft == 0) {
            check(!n64_horse_can_retry(), "its retry's run: no retry left", h->retriesLeft);
            sRetryStage = 2;
        }
    }
    if (sRetryAt != 0 && sT - sRetryAt >= 10 && sT - sRetryAt < 12) { pad->stick_y = -80; }
    if (sRetryAt != 0 && sT == sRetryAt + 20) {
        check(sCurrPlayMode == PLAY_MODE_PAUSED && gDialogLineNum == 2,
              "paused, on its pause menu's second line (Retry)", gDialogLineNum);
    }
    if (sRetryAt != 0 && sT == sRetryAt + 100) {
        pad->button = A_BUTTON;
        printf("autoplay: horseroutes: player %u takes its pause menu's Retry, frame %u\n", player, gGlobalTimer);
    }
    /* watching a run, in its runner's area: the runner's place, and this console's camera's focus, a second
     * apart; the focus on the runner as it walks, a second after it's put by the pipe, and a second after
     * following it into another area */
    struct MarioState *runner = NULL;
    for (s32 i = 1; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected && gNetworkPlayers[i].globalIndex == h->runner
            && gNetworkPlayers[i].currAreaIndex == gCurrAreaIndex) {
            runner = &gMarioStates[i];
        }
    }
    bool watching = h->phase == PHASE_RUN && h->stage == STAGE_GO && runner != NULL
                    && gCurrLevelNum == get_level_num_from_course_num(h->course) && m->action == ACT_DISAPPEARED
                    && sCurrPlayMode == PLAY_MODE_NORMAL;
    sAreaFrames = watching && h->runArea != 0 && gCurrAreaIndex == h->runArea ? sAreaFrames + 1 : 0;
    /* the area chain, on its changes: the runner's last warp (as the host has it), this console's area and play
     * mode, the runner's area as this console sees it, and this console's Mario's action */
    static u32 sAreaKey = 0xFFFFFFFF;
    s32 runnerArea = -1;
    for (s32 i = 1; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected && gNetworkPlayers[i].globalIndex == h->runner) {
            runnerArea = gNetworkPlayers[i].currAreaIndex;
        }
    }
    u32 key = (u32) h->runArea | (u32) h->runNode << 8 | (u32) (gCurrAreaIndex & 0xF) << 16
              | (u32) (runnerArea & 0xF) << 20 | (u32) (sCurrPlayMode & 0xF) << 24;
    if (h->phase == PHASE_RUN && h->star == STAR_100_COINS && key != sAreaKey) {
        sAreaKey = key;
        printf("autoplay: horseroutes: areas: the runner's warp %u node %02x, this console's area %d (play mode %d, "
               "action %08x), the runner's %d, stage %u, frame %u\n", h->runArea, h->runNode, gCurrAreaIndex,
               sCurrPlayMode, m->action, runnerArea, h->stage, gGlobalTimer);
    }
    sWatchFrames = watching ? sWatchFrames + 1 : 0;
    if (watching) {
        f32 off = sqrtf(sqr(gLakituState.curFocus[0] - runner->pos[0]) + sqr(gLakituState.curFocus[1] - runner->pos[1])
                        + sqr(gLakituState.curFocus[2] - runner->pos[2]));
        f32 moved = sqrtf(sqr(sRunnerWas[0] - runner->pos[0]) + sqr(sRunnerWas[2] - runner->pos[2]));
        if (sWatchFrames > 1 && moved > 2000.0f) {
            sJumpAt = sT;
            printf("autoplay: horseroutes: watching: the runner jumped %.0f, the focus %.0f away, frame %u\n", moved,
                   off, gGlobalTimer);
        }
        vec3f_copy(sRunnerWas, runner->pos);
        if (sWatchFrames % 30 == 0) {
            printf("autoplay: horseroutes: watching at %.0f %.0f %.0f (area %d), the focus %.0f away (%.0f %.0f %.0f), "
                   "the camera at %.0f %.0f %.0f, frame %u\n", runner->pos[0], runner->pos[1], runner->pos[2],
                   gCurrAreaIndex, off, gLakituState.curFocus[0], gLakituState.curFocus[1], gLakituState.curFocus[2],
                   gLakituState.curPos[0], gLakituState.curPos[1], gLakituState.curPos[2], gGlobalTimer);
        }
        if (sAreaFrames == 30 && !sAreaChecked) {
            check(off < ROUTE_FOCUS_NEAR, "a watcher's camera on its runner, a second after following it to its area",
                  (s32) off);
            sAreaChecked = TRUE;
        }
        if (sWatchFrames == 150 && h->star == STAR_ROUTE && !sWalkChecked) {
            check(off < ROUTE_FOCUS_NEAR, "a watcher's camera on its runner, walking", (s32) off);
            sWalkChecked = TRUE;
        }
        if (sJumpAt != 0 && sT == sJumpAt + 30 && !sJumpChecked) {
            check(off < ROUTE_FOCUS_NEAR, "a watcher's camera on its runner, a second after it's put by the pipe",
                  (s32) off);
            sJumpChecked = TRUE;
        }
    }
    if (get_dialog_id() == gBehaviorValues.dialogs.CollectedStarDialog) { sSawSave = TRUE; }
    if (get_dialog_id() == gBehaviorValues.dialogs.HundredCoinsDialog) { sSaw100 = TRUE; }
    if (!picking && get_dialog_id() >= 0 && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; }
    if (h->results != sResults) {
        sResults = h->results;
        printf("autoplay: horseroutes: run %u: player %u %s in %u, letters %u %u, in %x, frame %u\n", h->results,
               h->lastRunner, h->lastOk ? "got it" : "missed", h->lastTime, h->letters[0], h->letters[1], h->in,
               gGlobalTimer);
        if (h->star == STAR_ROUTE && h->lastRunner == player) { /* the pipe took it nowhere */
            check(gCurrLevelNum == LEVEL_BITDW && m->action != ACT_DISAPPEARED,
                  "the route's runner kept in BITDW after its pipe", m->action);
            sKeptChecked = TRUE;
        }
        if (sResults == 3) { check(h->lastOk && h->lastRunner == 0, "the host's route: done at its pipe", h->lastTime); }
        if (sResults == 4) {
            check(h->lastOk && h->letters[1] == 1, "player 1's route: done at its pipe, slower: a letter", h->letters[1]);
        }
        if (sResults == 5) {
            check(h->lastOk && h->lastTime >= 400 && h->lastTime <= 402,
                  "the host's 100 coins, then star 1: got it, its time the grab's (Grab)", h->lastTime);
        }
        if (sResults == 6) {
            check(!h->lastOk && h->lastRunner == 1 && h->lastRetry == 1 && h->letters[1] == 1 && h->retriesLeft == 0,
                  "player 1's run left by its pause menu's Retry: a miss, its retry's, no letter", h->letters[1]);
        }
        if (sResults == 7) {
            check(!h->lastOk && h->lastRetry == 0 && h->letters[1] == 2,
                  "player 1's retry, star 1 before the 100 coins': missed, a letter", h->letters[1]);
        }
    }
    if (!sOverChecked && h->phase == PHASE_OVER) {
        check_same("HORSE's winner", h->winner);
        check_same("player 1's letters at the end", h->letters[1]);
        if (player == 0) { check(h->winner == 0 && h->letters[1] == 2, "the host won", h->winner); }
        sOverChecked = TRUE;
        sOverAt = sT;
    }
    if (sOverChecked && sT == sOverAt + 400) {
        check(n64_lobby_in_menus(), "back in the menus after HORSE", gCurrLevelNum);
        check(sKeptChecked, "ran the route", 0);
        check(sWalkChecked && sJumpChecked, "watched a route", sWalkChecked + sJumpChecked);
        check(sAreaChecked, "followed a runner to another area", 0);
        check(sWarmChecked, "played the warm-up", 0);
        check(sawReady, "saw a runner's ready panel", 0);
        check(!sSawSave, "no save dialog after a run's star", sSawSave); /* both ran the warm-up's; the host star 1 */
        if (player == 0) { check(sSaw100, "the save dialog after the 100 coins' star", sSaw100); }
        check(sRouteDataChecked && sThiDataChecked, "in each star's run, for its DATA",
              sRouteDataChecked + sThiDataChecked);
        if (player == 0) { check(sGrabChecked, "grabbed its star 1 in the air", 0); }
        if (player == 1) { check(sRetryStage == 2, "took its pause menu's Retry, and ran its retry", sRetryStage); }
        printf("autoplay: checks done\n");
    }
}

/* N64_AUTOPLAY_DO=horselate (three consoles linked, RELAY_LATE=join2=70: player 2 joins 70 seconds in; the
 * host with HORSE on, the word A and the timer stop XCam before anyone joins): a player joining a game of
 * HORSE under way only watches it. The host and player 1 play: the warm-up's star accepted by both, each
 * grabbing it in the air, off a jump (the host at 100 frames, player 1 at 150; XCam: a run's time its
 * landing's, no one's shown time stopped at the grab), the host fastest, so the host picks: BOB's first star
 * (down to Go, A). On its pick panel first, B, which leaves it open, then Start, which pauses the game, the
 * panel closed, and back once it's unpaused. In its run the host is put by King Bob-omb, a 1-up and the chain
 * chomp's gate, two seconds each, then walks toward the gate, its star spawning on it at 300 frames as a
 * boss's does: its own console and player 1's, watching it, each draw what it's by and play the spawning's
 * cutscene, the runner still, and neither asks to save after the star. Player 1 gives up at 300, as the
 * pause menu's Exit Course does (a miss: A, out), and the host wins. The host pauses its run three seconds at
 * 100 frames (START, then START): its clock stops, the others' shown time never runs more than 15 frames (the
 * runner's sends' interval) past the runner's last sent, and player 1 sees that it's paused. Player 2,
 * joining while it's played, is playing HORSE but out of it, never picks or runs, is "watching" in every
 * console's player list, and watches a run, hidden in its course. Back in the menus, the host starts another
 * game (HORSE's button, its setup's Start), which all three are in, and the test's over: no more input nor
 * checks (the steps again would play that game as the first, player 2 no longer late, till the run's end). */
static void horselate_steps(OSContPad *pad) {
    extern f32 sCursorPos[2]; /* src/menu/file_select.c */
    bool djui_panel_is_active(void);
    static const u8 sAccepts[] = { 0x3, 0x3, 0x3 }; /* the host's and player 1's: player 2 isn't in */
    static const struct { u16 at; u16 button; const char *what; } sPick[] = { /* BOB's first star, as it is */
        { 20, D_JPAD, "to Star" }, { 35, D_JPAD, "to Stage as" }, { 50, D_JPAD, "to Retries" },
        { 65, D_JPAD, "to Data" }, { 80, D_JPAD, "to Go" }, { 100, A_BUTTON, "Go" },
    };
    static u32 sT, sPanelAt, sMenusAt, sNextAt;
    static s16 sGrabTurn = -1;
    static u8 sResults;
    static u16 sWatchFrames, sLateFrames;
    static bool sLateChecked, sWatchChecked, sListChecked, sNeverRan = TRUE, sOverChecked, sNextGame, sFileSelect;
    static bool sPauseChecked, sSawPaused, sRoomChecked;
    static u32 sPausedAt;
    static s32 sPausedTime = -1, sMostAhead;
    static Vec3f sOrigin;
    static bool sDone;
    if (sDone) { return; }
    /* what the host's run is put beside, each drawn only from near it; the gate's the one it walks to */
    static struct { const BehaviorScript *behavior; Vec3f pos; f32 away; const char *what, *drawn; } sPlaces[] = {
        { bhvKingBobomb, { 1636, 4242, -5567 }, 800, "King Bob-omb", "King Bob-omb drawn, the run's runner by him" },
        { bhv1Up, { -2531, 0, -4201 }, 500, "a 1-up", "a 1-up drawn, the run's runner by it" },
        { bhvChainChompGate, { 1456, 768, 446 }, 900, "the chain chomp's gate",
          "the chain chomp's gate drawn, the run's runner by it" },
    };
    static u32 sBackAt;
    static u16 sByFrames[ARRAY_COUNT(sPlaces)], sStarFrames;
    static u8 sDrawn;
    static f32 sStarMoved;
    static Vec3f sStarWas;
    static bool sStarChecked, sSawSave, sSawStopped;
    const struct HorseShared *h = n64_horse_shared();
    struct MarioState *m = &gMarioStates[0];
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    bool menus = n64_lobby_in_menus();
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    sT++;

    if (!sNextGame) {
        horse_ready(pad, "horselate");
        horse_vote(pad, "horselate", sAccepts, ARRAY_COUNT(sAccepts));
        bool picking = h->phase == PHASE_PICK && h->setter == player && djui_panel_is_active();
        if (!picking) {
            sPanelAt = 0;
        } else {
            if (sPanelAt == 0) { sPanelAt = sT; }
            if (sBackAt == 0 && sT - sPanelAt == 5) { /* B, once: the panel stays */
                pad->button = B_BUTTON;
                sBackAt = sT;
                printf("autoplay: horselate: pick: B, frame %u\n", gGlobalTimer);
            }
            for (u32 i = 0; i < ARRAY_COUNT(sPick); i++) {
                if (sT - sPanelAt != sPick[i].at) { continue; }
                pad->button = sPick[i].button;
                printf("autoplay: horselate: pick: %s, frame %u\n", sPick[i].what, gGlobalTimer);
            }
        }
        if (sBackAt != 0 && sT == sBackAt + 10) {
            check(h->phase == PHASE_PICK && djui_panel_is_active(), "the setter's pick panel still open after B",
                  djui_panel_is_active());
        }
        /* Start on it: the game paused, the panel closed; Start again (the pause menu's): the panel back, and
         * the pick on it */
        if (sBackAt != 0 && ((sT >= sBackAt + 11 && sT < sBackAt + 14) || (sT >= sBackAt + 40 && sT < sBackAt + 43))) {
            pad->button = START_BUTTON;
        }
        if (sBackAt != 0 && sT == sBackAt + 25) {
            check(sCurrPlayMode == PLAY_MODE_PAUSED && !djui_panel_is_active(),
                  "Start on the setter's pick panel: paused, the panel closed", sCurrPlayMode);
        }
        if (sBackAt != 0 && sT == sBackAt + 55) {
            check(sCurrPlayMode == PLAY_MODE_NORMAL && h->phase == PHASE_PICK && djui_panel_is_active(),
                  "unpaused: the setter's pick panel back", sCurrPlayMode);
        }
        s32 time = n64_horse_run_time();
        bool givingUp = !h->warmup && h->runner != h->setter; /* player 1's: Exit Course */
        if (h->phase == PHASE_RUN && h->runner == player && givingUp && time == 300 && sGrabTurn != h->turn) {
            level_trigger_warp(m, WARP_OP_EXIT); /* the pause menu's Exit Course (src/game/level_update.c) */
            sGrabTurn = h->turn;
            printf("autoplay: horselate: player %u gives up (Exit Course) at %d, frame %u\n", player, time, gGlobalTimer);
        }
        /* the host's own run: beside each place two seconds, then walking to the gate, where its star spawns */
        if (h->phase == PHASE_RUN && h->runner == 0 && player == 0 && !h->warmup && time >= 0) {
            for (u32 i = 0; i < ARRAY_COUNT(sPlaces); i++) {
                static const s8 sSides[4][2] = { { 0, 1 }, { -1, 0 }, { 1, 0 }, { 0, -1 } };
                if (time != 130 + 60 * (s32) i) { continue; }
                for (s32 side = 0; side < 4; side++) { /* on the floor, the first side with one */
                    f32 x = sPlaces[i].pos[0] + sPlaces[i].away * sSides[side][0];
                    f32 z = sPlaces[i].pos[2] + sPlaces[i].away * sSides[side][1];
                    f32 y = find_floor_height(x, sPlaces[i].pos[1] + 300.0f, z);
                    if (y < sPlaces[i].pos[1] - 300.0f) { continue; }
                    vec3f_set(m->pos, x, y, z);
                    vec3f_set(m->vel, 0, 0, 0);
                    m->forwardVel = 0;
                    break;
                }
                printf("autoplay: horselate: the host by %s at %.0f %.0f %.0f, time %d, frame %u\n", sPlaces[i].what,
                       m->pos[0], m->pos[1], m->pos[2], time, gGlobalTimer);
            }
            if (time >= 285) {
                s16 toward = atan2s(sPlaces[2].pos[2] - m->pos[2], sPlaces[2].pos[0] - m->pos[0]) - m->area->camera->yaw;
                pad->stick_x = 45 * sins(toward);
                pad->stick_y = -45 * coss(toward);
            }
        }
        /* the warm-up's, grabbed in the air: a jump, A held from four frames before */
        if (h->phase == PHASE_RUN && h->runner == player && h->warmup && time >= 100 + 50 * player - 4
            && time <= 100 + 50 * player) {
            pad->button = A_BUTTON;
        }
        sSawStopped |= h->runStopped;
        if (h->phase == PHASE_RUN && h->runner == player && !givingUp && time >= 0 && sGrabTurn != h->turn
            && time == (h->warmup ? 100 + 50 * player : 300)) {
            if (h->warmup) {
                struct Object *obj = spawn_object(m->marioObj, MODEL_STAR, bhvStar);
                obj->oBehParams = h->star << 24;
                vec3f_set(&obj->oPosX, m->pos[0], m->pos[1] + 50.0f, m->pos[2]);
            } else { /* as a boss's: spawning, in its cutscene, to where Mario is (as network_receive_spawn_star) */
                struct Object *current = gCurrentObject;
                u32 behParams = m->marioObj->oBehParams;
                gCurrentObject = m->marioObj;
                m->marioObj->oBehParams = h->star << 24;
                spawn_default_star(m->pos[0], m->pos[1] + 30.0f, m->pos[2]);
                m->marioObj->oBehParams = behParams;
                gCurrentObject = current;
            }
            sGrabTurn = h->turn;
            printf("autoplay: horselate: player %u on star %u of course %u at %d, action %08x, frame %u\n", player,
                   h->star + 1, h->course, time, m->action, gGlobalTimer);
        }
        /* The host's run as this console has it, its own Mario or player 1's copy of it, watching: a second by
         * each place, the place's thing is drawn, and nothing else by the 1-up is too far away to draw
         * (cur_obj_update's distance); half a second into its star's spawning, the spawning's cutscene plays,
         * the game stopped for it, and the runner's still for the second after. */
        struct MarioState *viewed = NULL;
        if (h->phase == PHASE_RUN && h->runner == 0 && !h->warmup && gCurrLevelNum == LEVEL_BOB
            && sCurrPlayMode == PLAY_MODE_NORMAL) {
            if (player == 0) { viewed = m; }
            for (s32 i = 1; player == 1 && m->action == ACT_DISAPPEARED && i < MAX_PLAYERS; i++) {
                if (gNetworkPlayers[i].connected && gNetworkPlayers[i].globalIndex == 0
                    && gNetworkPlayers[i].currAreaIndex == gCurrAreaIndex && gMarioStates[i].marioObj != NULL) {
                    viewed = &gMarioStates[i];
                }
            }
        }
        for (u32 i = 0; i < ARRAY_COUNT(sPlaces); i++) {
            bool by = viewed != NULL && vec3f_dist(viewed->pos, sPlaces[i].pos) < 1500.0f;
            sByFrames[i] = by ? sByFrames[i] + 1 : 0;
            if (sByFrames[i] != 30 || ((sDrawn >> i) & 1)) { continue; }
            struct Object *obj = nearest_object(sPlaces[i].behavior, sPlaces[i].pos);
            s16 flags = obj != NULL ? obj->header.gfx.node.flags : 0;
            check((flags & (GRAPH_RENDER_ACTIVE | GRAPH_RENDER_INVISIBLE)) == GRAPH_RENDER_ACTIVE, sPlaces[i].drawn, flags);
            sDrawn |= 1 << i;
            if (i != 1) { continue; }
            s32 nearby = 0, away = 0;
            for (s32 list = 0; list < NUM_OBJ_LISTS; list++) {
                struct ObjectNode *head = &gObjectLists[list];
                for (struct ObjectNode *n = head->next; n != head; n = n->next) {
                    struct Object *o = (struct Object *) n;
                    if (o->activeFlags == ACTIVE_FLAG_DEACTIVATED || !(o->oFlags & OBJ_FLAG_COMPUTE_DIST_TO_MARIO)
                        || (o->oFlags & OBJ_FLAG_ACTIVE_FROM_AFAR) || o->collisionData != NULL || o->oRoom != -1
                        || o->oHeldState != HELD_FREE
                        || dist_between_objects(o, viewed->marioObj) > o->oDrawingDistance - 200.0f) {
                        continue; /* the 200: one crossing the distance's edge */
                    }
                    nearby++;
                    away += (o->activeFlags & ACTIVE_FLAG_FAR_AWAY) != 0;
                }
            }
            check(nearby != 0 && away == 0, "nothing by the run's runner too far away to draw", away);
        }
        bool spawning = viewed != NULL && obj_get_first_with_behavior_id(id_bhvStarSpawnCoordinates) != NULL;
        sStarFrames = spawning ? sStarFrames + 1 : 0;
        if (sStarFrames == 15 && !sStarChecked) {
            check(gCamera->cutscene == CUTSCENE_STAR_SPAWN && (gTimeStopState & TIME_STOP_ENABLED),
                  "a run's star's spawning: its cutscene plays, the game stopped for it", gCamera->cutscene);
        }
        if (sStarFrames <= 15) { sStarMoved = 0; }
        if (sStarFrames > 15 && sStarFrames <= 45 && !sStarChecked) { sStarMoved += vec3f_dist(viewed->pos, sStarWas); }
        if (spawning) { vec3f_copy(sStarWas, viewed->pos); }
        if (sStarFrames == 45 && !sStarChecked) {
            check(sStarMoved < 1, "a run's star's spawning: its runner still", (s32) sStarMoved);
            sStarChecked = TRUE;
        }
        if (get_dialog_id() == gBehaviorValues.dialogs.CollectedStarDialog) { sSawSave = TRUE; }
        if (!picking && get_dialog_id() >= 0 && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; }
        /* the host's run paused three seconds: its clock stopped; the others' shown time held near its last sent */
        if (player == 0 && h->phase == PHASE_RUN && h->runner == 0 && !h->warmup && time == 100 && sPausedTime < 0) {
            pad->button = START_BUTTON;
            sPausedAt = sT;
            sPausedTime = time;
            printf("autoplay: horselate: the host pauses its run at %d, frame %u\n", time, gGlobalTimer);
        }
        if (sPausedTime >= 0 && sT == sPausedAt + 90) {
            s32 now = n64_horse_run_time();
            check(sCurrPlayMode == PLAY_MODE_PAUSED && now >= sPausedTime && now <= sPausedTime + 1,
                  "the run's clock stopped while paused", now);
            pad->button = START_BUTTON; /* the pause menu's Continue */
            sPauseChecked = TRUE;
        }
        if (player != 0 && h->phase == PHASE_RUN && h->runner == 0 && h->runPaused && !sSawPaused) {
            printf("autoplay: horselate: player %u sees the runner paused, frame %u\n", player, gGlobalTimer);
            sSawPaused = TRUE;
        }
        if (player != 0 && h->phase == PHASE_RUN && h->runner == 0 && !h->warmup && h->runTiming) {
            s32 ahead = n64_horse_shown_time() - h->runTime;
            if (ahead > sMostAhead) { sMostAhead = ahead; }
        }
        /* the late one: never a setter or a runner */
        if ((h->phase == PHASE_PICK && h->setter == 2) || (h->phase == PHASE_RUN && h->runner == 2)) { sNeverRan = FALSE; }
        struct NetworkPlayer *late = NULL;
        for (s32 i = 0; i < MAX_PLAYERS; i++) {
            if (gNetworkPlayers[i].connected && gNetworkPlayers[i].globalIndex == 2) { late = &gNetworkPlayers[i]; }
        }
        sLateFrames = late != NULL && !menus && h->phase != PHASE_NONE && h->phase != PHASE_OVER ? sLateFrames + 1 : 0;
        if (sLateFrames == 60 && !sListChecked) { /* a second after it's in the game: watching, in the player list */
            printf("autoplay: horselate: player list: player 2's \"%s\", frame %u\n", late->description, gGlobalTimer);
            check(strcmp(late->description, "watching") == 0, "the late joiner \"watching\" in the player list", 0);
            sListChecked = TRUE;
        }
        if (player == 2 && sLateFrames == 80 && !sRoomChecked) { /* the lobby's checks the others did in their menus */
            /* its room code, which its player list shows (held L, while a panel has the controller, doesn't) */
            extern char gN64RoomCode[]; /* n64/src/net.c */
            check(gN64RoomCode[0] != '\0', "the player list shows a room code", strlen(gN64RoomCode));
            printf("autoplay: same room code in the player list: %s\n", gN64RoomCode);
            check_same("save file", gCurrSaveFileNum);
            sRoomChecked = TRUE;
        }
        if (player == 2 && sLateFrames == 60 && !sLateChecked) {
            check(n64_horse_playing() && !((h->in >> 2) & 1), "the late joiner: playing HORSE, out of its turns", h->in);
            sLateChecked = TRUE;
        }
        bool watching = player == 2 && h->phase == PHASE_RUN && h->runner != 2
                        && gCurrLevelNum == get_level_num_from_course_num(h->course) && m->action == ACT_DISAPPEARED;
        sWatchFrames = watching ? sWatchFrames + 1 : 0;
        if (sWatchFrames == 60 && !sWatchChecked) {
            check(!m->visibleToObjects, "the late joiner watching a run: in its course, hidden", gCurrLevelNum);
            sWatchChecked = TRUE;
        }
        if (h->results != sResults) {
            sResults = h->results;
            printf("autoplay: horselate: run %u: player %u %s in %u, letters %u %u %u, in %x, frame %u\n", h->results,
                   h->lastRunner, h->lastOk ? "got it" : "missed", h->lastTime, h->letters[0], h->letters[1],
                   h->letters[2], h->in, gGlobalTimer);
            if (h->results == 1 || h->results == 2) { /* the warm-up's: its star grabbed off a jump, at 100 or 150 */
                s32 grab = 100 + 50 * h->lastRunner;
                check(h->lastOk && h->lastTime >= grab + 10 && h->lastTime <= grab + 40,
                      "XCam: the run's time its landing's, past its star's grab in the air", h->lastTime - grab);
            }
            if (h->results == 4) { check(!h->lastOk && h->lastRunner == 1, "player 1 gave up (Exit Course): missed", h->lastOk); }
        }
        if (!sOverChecked && h->phase == PHASE_OVER) {
            check_same("HORSE's winner", h->winner);
            check_same("player 1's letters at the end", h->letters[1]);
            if (player == 0) { check(h->winner == 0 && h->letters[1] == 1, "the host won", h->winner); }
            check(sNeverRan, "the late joiner never picked nor ran", 0);
            sOverChecked = TRUE;
        }
        if (sOverChecked && menus) { /* back in the menus: the next game */
            sNextGame = TRUE;
            sMenusAt = sT;
            printf("autoplay: horselate: back in the menus, frame %u\n", gGlobalTimer);
        }
        return;
    }
    /* the next game, from the host's menus as lobby_phase starts one: past the title, HORSE's button, its
     * setup's Start */
    if (menus && player == 0 && sT - sMenusAt > 90) {
        sFileSelect |= gCurrentArea != NULL && nearest_object(bhvMenuButtonManager, sOrigin) != NULL;
        if (sT % 40 < 3) { pad->button = START_BUTTON; }
        if (sFileSelect) {
            sCursorPos[0] = 97;
            sCursorPos[1] = -53;
        }
        if (h->setup && sT % 40 < 3) { pad->button = A_BUTTON; }
    }
    if (!menus && h->phase != PHASE_NONE && sNextAt == 0) { sNextAt = sT; }
    if (sNextAt != 0 && sT == sNextAt + 30) {
        check_same("players in the next game", h->in);
        if (player == 0) { check(h->in == 7, "the next game: all three in", h->in); }
        if (player == 2) {
            check(sLateChecked && sWatchChecked && sRoomChecked, "the late joiner watched the game it joined", 0);
        }
        if (player == 0) { check(sPauseChecked, "paused a run", 0); }
        if (player == 0) { check(sBackAt != 0, "pressed B on its pick panel", 0); }
        if (player <= 1) { /* the host's run: the host's own, and player 1's watching it */
            check(sDrawn == 7, "was by each of the run's places", sDrawn);
            check(sStarChecked, "saw the run's star's spawning", 0);
        }
        check(!sSawSave, "no save dialog after a run's star", sSawSave); /* the host and player 1 ran the warm-up's */
        check(!sSawStopped, "XCam: no run's time shown stopped at its grab", sSawStopped);
        if (player == 1) { check(sSawPaused, "saw the runner's run paused", 0); }
        if (player != 0) {
            check(sMostAhead <= 15, "a watcher's shown time no more than 15 frames past the runner's sent", sMostAhead);
        }
        check(sListChecked, "saw the late joiner in the player list", 0);
        printf("autoplay: checks done\n");
        sDone = TRUE;
    }
}

/* N64_AUTOPLAY_DO=hideseek (three consoles linked, the host with Hide & Seek on before anyone joins, Touch tags,
 * one starting seeker, ten seconds to split up): a round of it. Once everyone's in the waiting room (the castle
 * grounds) three seconds, the host opens the mod's panel (Start), Start Game, steps its stage box to BOB (its
 * help shown on the way, C-Left, for the screenshots), and its Start starts the round. As the hiders split up, every console has the same stage and roles (one seeker,
 * at random, and two hiders); each hider, a second in BOB, is put 600 units to a side of the start (the first
 * by global index to one, the second to the other); the seeker, held in the air, pushes its stick a second and
 * doesn't move; as the round begins it's let go, and its stick takes it away. Then it's put on the first
 * hider (its console's copy of it) until that one seeks: a touch, judged on the hider's console; then on the
 * second, the last: "Seekers Win!", and ten seconds later everyone's back in the waiting room, hiding again.
 * Every console checks the tags in the host's events (the seeker's of the first hider, then of the second) and
 * the mod's save and settings (120 stars, no nametags or bubbles; the host's own nametags kept, and its own
 * save untouched in its SRAM). */
static void hideseek_steps(OSContPad *pad) {
    bool djui_panel_is_active(void);
    /* a frame a press: DJUI repeats a direction held past a quarter second */
    static const struct { u16 at; u16 button; const char *what; } sMenu[] = {
        { 0, START_BUTTON, "the mod's panel" }, { 30, D_JPAD, "to Start Game" }, { 50, A_BUTTON, "Start Game" },
        { 70, L_CBUTTONS, "the stage box's help" },
        { 80, R_JPAD, "stage First Floor" }, { 95, R_JPAD, "stage Basement" }, { 110, R_JPAD, "stage Upper Floor" },
        { 125, R_JPAD, "stage Castle Grounds" }, { 140, R_JPAD, "stage BOB" }, { 150, L_CBUTTONS, "the help off" },
        { 160, D_JPAD, "to Start" }, { 180, A_BUTTON, "Start" },
    };
    enum { DONE_STAGE, DONE_HELD, DONE_RELEASED, DONE_FIRST_TAG, DONE_LAST_TAG, DONE_SEEKERS_WIN, DONE_WAITING_ROOM,
           DONES };
    static const char *sDoneWhat[DONES] = {
        "every console in the round's stage, BOB", "the starting seeker held while the hiders split up",
        "the starting seeker let go as the round begins", "a touch tag: the first hider seeks",
        "the last tag: the second hider seeks", "the round ends: Seekers Win!",
        "back in the waiting room, everyone hiding",
    };
    static bool sDone[DONES], sChecked;
    static u32 sT, sMenuAt, sHereFrames, sInBob, sHeld, sActiveFrames, sInactiveFrames;
    static u8 sEvents, sTags, sSeeker = MAX_PLAYERS, sHiders[2];
    static bool sEventsKnown, sRolesChecked, sMoved, sSawResults;
    static Vec3f sHeldAt;
    const struct HideSeekShared *h = n64_hide_and_seek_shared();
    struct MarioState *m = &gMarioStates[0];
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    bool host = gNetworkType == NT_SERVER;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    sT++;
    if (sChecked || !h->valid) { return; }

    /* the host: the waiting room, everyone in it three seconds; then the mod's panel, its stage, and its Start */
    u8 connected = 0, here = 0;
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        connected += gNetworkPlayers[i].connected;
        here += gNetworkPlayers[i].connected && gNetworkPlayers[i].currLevelNum == LEVEL_CASTLE_GROUNDS;
    }
    sHereFrames = host && connected >= 3 && here == connected && sCurrPlayMode == PLAY_MODE_NORMAL ? sHereFrames + 1 : 0;
    if (host && sMenuAt == 0 && sHereFrames == 90) { sMenuAt = sT; }
    for (u32 i = 0; host && sMenuAt != 0 && i < ARRAY_COUNT(sMenu); i++) {
        if (sT - sMenuAt != sMenu[i].at) { continue; }
        pad->button = sMenu[i].button;
        printf("autoplay: hideseek: menu: %s, panel %d, frame %u\n", sMenu[i].what, djui_panel_is_active(), gGlobalTimer);
    }

    /* the host's events: the tags, in order */
    if (!sEventsKnown) {
        sEvents = h->events;
        sEventsKnown = TRUE;
    }
    for (; sEvents != h->events; sEvents++) {
        const struct HideSeekEvent *e = &h->ring[sEvents % HIDE_SEEK_EVENTS];
        printf("autoplay: hideseek: event %u: kind %u, %u %u, state %u, frame %u\n", sEvents, e->kind, e->a, e->b,
               h->state, gGlobalTimer);
        if (e->kind != EVENT_TAGGED) { continue; }
        sTags++;
        if (sTags <= 2) {
            check_same(sTags == 1 ? "the first tag's tagger" : "the last tag's tagger", e->a);
            check_same(sTags == 1 ? "the first tag's tagged" : "the last tag's tagged", e->b);
            sDone[sTags == 1 ? DONE_FIRST_TAG : DONE_LAST_TAG] = e->a == sSeeker && e->b == sHiders[sTags - 1];
        }
    }

    /* the round's start: the same stage and roles everywhere; one seeker, two hiders */
    if (!sRolesChecked && h->state == STATE_DISPERSE) {
        u8 seekers = 0, hiders = 0;
        for (u8 g = 0; g < MAX_PLAYERS; g++) {
            if (network_player_from_global_index(g) == NULL) { continue; } /* no one's: a seeker's, in a round */
            if (h->roles[g] == ROLE_SEEKER) {
                seekers++;
                sSeeker = g;
            } else if (h->roles[g] == ROLE_HIDER && hiders < 2) {
                sHiders[hiders++] = g;
            }
        }
        check_same("the round's stage", h->stage);
        check_same("the roles at the round's start", h->roles[0] | h->roles[1] << 4 | h->roles[2] << 8 | h->roles[3] << 12);
        check(seekers == 1 && hiders == 2, "one starting seeker, two hiders", seekers * 10 + hiders);
        check(!gServerSettings.nametags && !gServerSettings.bubbleDeath, "the mod's settings: no nametags, no bubbles",
              gServerSettings.nametags);
        check(save_file_get_total_star_count(gCurrSaveFileNum - 1, COURSE_MIN - 1, COURSE_MAX - 1) == 120,
              "on the mod's save: 120 stars", save_file_get_total_star_count(gCurrSaveFileNum - 1, COURSE_MIN - 1, COURSE_MAX - 1));
        if (host) {
            struct HostSettings own;
            n64_host_settings_own(&own);
            check(own.nametags, "the host's own settings keep its nametags", own.nametags);
        }
        printf("autoplay: hideseek: round %u: seeker %u, hiders %u %u, player %u, frame %u\n", h->round, sSeeker,
               sHiders[0], sHiders[1], player, gGlobalTimer);
        sRolesChecked = TRUE;
    }
    bool seeker = sRolesChecked && player == sSeeker, inBob = gCurrLevelNum == LEVEL_BOB && sCurrPlayMode == PLAY_MODE_NORMAL
                                                                && !gWarpTransition.isActive;
    sInBob = inBob ? sInBob + 1 : 0;
    if (h->state == STATE_ACTIVE && sInBob >= 30) { sDone[DONE_STAGE] = TRUE; }

    /* a hider, a second in BOB as the hiders split up: put to a side of the start */
    if (sRolesChecked && !seeker && h->state == STATE_DISPERSE && sInBob == 30 && !sMoved) {
        struct Surface *floor;
        f32 x = m->pos[0] + (player == sHiders[0] ? 600.0f : -600.0f), z = m->pos[2];
        f32 y = find_floor(x, m->pos[1] + 300.0f, z, &floor);
        if (floor != NULL) {
            vec3f_set(m->pos, x, y, z);
            vec3f_set(m->vel, 0, 0, 0);
            m->forwardVel = 0;
        }
        sMoved = TRUE;
        printf("autoplay: hideseek: hider %u put at %d %d %d (floor %d), frame %u\n", player, (s32) m->pos[0],
               (s32) m->pos[1], (s32) m->pos[2], floor != NULL, gGlobalTimer);
    }

    /* the seeker, held: its stick a second (from half a second held), and it doesn't move */
    bool held = seeker && inBob && h->state == STATE_DISPERSE && m->action == ACT_SPAWN_NO_SPIN_AIRBORNE;
    sHeld = held ? sHeld + 1 : 0;
    if (sHeld == 15) { vec3f_copy(sHeldAt, m->pos); }
    if (sHeld > 15 && sHeld <= 45) { pad->stick_y = 80; }
    if (sHeld == 45) {
        f32 off = sqrtf(sqr(m->pos[0] - sHeldAt[0]) + sqr(m->pos[1] - sHeldAt[1]) + sqr(m->pos[2] - sHeldAt[2]));
        sDone[DONE_HELD] = off < 1.0f;
        printf("autoplay: hideseek: held a second, the stick pushed: moved %d, action %08x, frame %u\n", (s32) off,
               m->action, gGlobalTimer);
    }

    /* the round: the seeker let go (its stick two seconds), then on the first hider until it seeks, then the last */
    sActiveFrames = h->state == STATE_ACTIVE ? sActiveFrames + 1 : 0;
    if (seeker && sActiveFrames > 0 && sActiveFrames <= 60) { pad->stick_y = 80; }
    if (seeker && sActiveFrames == 60) {
        f32 off = sqrtf(sqr(m->pos[0] - sHeldAt[0]) + sqr(m->pos[2] - sHeldAt[2]));
        sDone[DONE_RELEASED] = off > 100.0f && m->action != ACT_SPAWN_NO_SPIN_AIRBORNE;
        printf("autoplay: hideseek: let go: moved %d, action %08x, frame %u\n", (s32) off, m->action, gGlobalTimer);
    }
    if (seeker && sActiveFrames > 90) {
        u8 target = h->roles[sHiders[0]] == ROLE_HIDER ? sHiders[0] : sHiders[1];
        for (s32 i = 1; i < MAX_PLAYERS; i++) {
            struct MarioState *t = &gMarioStates[i];
            if (!gNetworkPlayers[i].connected || gNetworkPlayers[i].globalIndex != target
                || h->roles[target] != ROLE_HIDER || gNetworkPlayers[i].currLevelNum != gCurrLevelNum) {
                continue;
            }
            if (sActiveFrames % 30 == 0) {
                printf("autoplay: hideseek: on hider %u at %d %d %d, frame %u\n", target, (s32) t->pos[0],
                       (s32) t->pos[1], (s32) t->pos[2], gGlobalTimer);
            }
            vec3f_copy(m->pos, t->pos);
            vec3f_set(m->vel, 0, 0, 0);
            m->forwardVel = 0;
        }
    }

    /* the round's end, and the waiting room after */
    const char *splash = n64_hide_and_seek_splash();
    if (splash != NULL && strcmp(splash, "Seekers Win!") == 0 && !sDone[DONE_SEEKERS_WIN]) {
        sDone[DONE_SEEKERS_WIN] = TRUE;
        printf("autoplay: hideseek: splash \"%s\", frame %u\n", splash, gGlobalTimer);
    }
    sSawResults |= h->state == STATE_RESULTS;
    sInactiveFrames = sSawResults && h->state == STATE_INACTIVE ? sInactiveFrames + 1 : 0;
    bool waiting = gCurrLevelNum == LEVEL_CASTLE_GROUNDS && sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive;
    if (sT % 60 == 0) {
        printf("autoplay: hideseek: frame %u: state %u, timer %u, stage %u, roles %u %u %u, level %d, action %08x, "
               "panel %d\n", gGlobalTimer, h->state, h->timer, h->stage, h->roles[0], h->roles[1], h->roles[2],
               gCurrLevelNum, m->action, djui_panel_is_active());
    }
    if ((sInactiveFrames >= 30 && waiting) || sInactiveFrames == 600 || sT == 9000) {
        sDone[DONE_WAITING_ROOM] = waiting && sInactiveFrames != 0 && h->roles[0] == ROLE_HIDER
                                   && h->roles[1] == ROLE_HIDER && h->roles[2] == ROLE_HIDER;
        check_same("the level after the round", gCurrLevelNum);
        for (u8 i = 0; i < DONES; i++) {
            if (!seeker && (i == DONE_HELD || i == DONE_RELEASED)) { continue; } /* the seeker's own */
            check(sDone[i], sDoneWhat[i], i);
        }
        if (host) { /* its own save, as it was: file A never saved (the lobby's new file) */
            struct SaveFile chip;
            s32 status = n64_save_read(0, &chip, sizeof(chip));
            check(status == 0 && chip.signature.magic != 0x4441, "the host's own save untouched: file A not saved",
                  chip.signature.magic);
        }
        printf("autoplay: checks done\n");
        sChecked = TRUE;
    }
}

/* N64_AUTOPLAY_DO=fps (consoles linked, n64/tools/link_test.sh, N64_AUTOPLAY_LEVELS the heavy courses): the
 * frame rate in each course's heaviest views, its first, the whole course in sight, the camera turned all
 * around and the players running in circles in sight of the first's (place_in_view), without the tour's
 * pause: each frame's time, from the console's clock, for FPS_FRAMES frames from when every player is in
 * the course and running (each from 240 frames in: the course's dialogs and the camera's settling done),
 * logged ("measuring") for n64/tools/bench.py --measured. The host stays in a course until it has them (or
 * FPS_TIMEOUT), and the others follow it to the next (fps_course_over): a slower console, Ares beside a real
 * one, gets to each course later. Each course logs (fps_log) the average, the slowest 30 frames (a second at
 * 30 fps) and the frames late (three vblanks or more), which n64/tools/fps_check.py checks. */
#define LATE_CYCLES (46875 * 40) /* 40 ms, at the CPU counter's 46.875 MHz: a 30 fps frame is 33.4 */
#ifdef N64_AUTOPLAY_MOD_hideseek
#define FPS_FRAMES 900 /* of a round, or as many as it has */
#elif defined(N64_AUTOPLAY_FRAMES)
#define FPS_FRAMES N64_AUTOPLAY_FRAMES
#else
#define FPS_FRAMES 360
#endif
#define FPS_TIMEOUT 5400 /* 3 minutes in a course: the others never all ran in it */
static u32 sFpsFrames, sFpsCycles, sFpsLate, sFpsWindow[30], sFpsWindowCycles, sFpsSlowest;
static bool sFpsMeasuring;

/* Whether every player is in this course and running (neither standing nor in a cutscene: moving, in the
 * air or swimming, as DDD's start; their speeds are low or backwards with the others bumping into them):
 * from then on its frames are measured. Every 150 frames until then (t), what each player is doing. */
static bool fps_all_running(u32 t) {
#ifdef N64_AUTOPLAY_MOD_hideseek
    return TRUE; /* (its round's under way: tour_courses) */
#endif
    bool all = TRUE;
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (!np->connected) { continue; }
        struct MarioState *m = &gMarioStates[i];
        bool in = np->currLevelNum == gCurrLevelNum && np->currAreaIndex == gCurrAreaIndex && np->currLevelSyncValid;
        u32 group = m->action & ACT_GROUP_MASK;
#ifdef N64_AUTOPLAY_MOD_horse
        bool watching = np->globalIndex != n64_horse_shared()->runner; /* hidden in the course, its camera the runner's */
#else
        bool watching = FALSE;
#endif
        all &= in && (watching || (group != ACT_GROUP_STATIONARY && group != ACT_GROUP_CUTSCENE));
        if (t % 150 == 0) {
            printf("autoplay: fps waiting, t %u: player %u in level %d area %d (sync %d), action %08x, speed %d\n", t,
                   np->globalIndex, np->currLevelNum, np->currAreaIndex, np->currLevelSyncValid, m->action,
                   (s32) m->forwardVel);
        }
    }
    return all;
}

/* The host's course is over once it has measured its frames (or waited FPS_TIMEOUT for the others); a
 * player's once the host is in the next (not as soon as it isn't in this one: a fall takes it to the castle a
 * while, and HORSE's runs go by the castle grounds), but the last once the host has gone from it. */
static bool fps_course_over(s32 level, u32 t, s32 course) {
    if (gNetworkPlayerLocal == NULL || gNetworkPlayerLocal->globalIndex == 0) {
#ifdef N64_AUTOPLAY_MOD_hideseek
        if (n64_hide_and_seek_shared()->state == STATE_RESULTS) { return TRUE; } /* its round's over */
#endif
        return sFpsFrames == FPS_FRAMES || t == FPS_TIMEOUT;
    }
    if (course + 1 < (s32) ARRAY_COUNT(sCourses)) {
        return gNetworkPlayerServer != NULL && gNetworkPlayerServer->currLevelNum == sCourses[course + 1];
    }
    return t >= 240 && gNetworkPlayerServer != NULL && gNetworkPlayerServer->currLevelNum != level;
}

#ifdef N64_AUTOPLAY_MOD_hideseek
/* A round of Hide & Seek as it's played: as they split up the hiders run off, each its own way, and stop where they are when
 * it begins, but for one a seeker comes near, who runs from it; a seeker runs at the nearest hider and, close to it, dives
 * and punches. One that a wall stops goes along it a while. */
static void hide_and_seek_play(OSContPad *pad, u32 t) {
    static Vec3f sWas;
    static s16 sOff;               /* the way off: ahead at the stage's start, or some to a side */
    static u32 sIn, sSlow, sAside; /* frames in the stage, gone nowhere, and left to go along a wall */
    const struct HideSeekShared *h = n64_hide_and_seek_shared();
    struct MarioState *m = &gMarioStates[0], *other = NULL;
    u8 me = gNetworkPlayerLocal->globalIndex;
    bool seeks = h->roles[me] != ROLE_HIDER, go = TRUE;
    f32 nearest = 100000.0f;
    pad->button = t % 120 < 3 ? R_CBUTTONS : 0;
    pad->stick_x = pad->stick_y = 0;
    for (s32 i = 1; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (!np->connected || np->currLevelNum != gCurrLevelNum || np->currAreaIndex != gCurrAreaIndex
            || (h->roles[np->globalIndex] != ROLE_HIDER) == seeks) { continue; }
        f32 x = gMarioStates[i].pos[0] - m->pos[0], z = gMarioStates[i].pos[2] - m->pos[2], away = sqrtf(x * x + z * z);
        if (away < nearest) { nearest = away, other = &gMarioStates[i]; }
    }
    sIn = h->state == STATE_DISPERSE || h->state == STATE_ACTIVE ? sIn + (sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive) : 0;
    if (sIn < 10) { return; }
    if (sIn == 10) { sOff = m->faceAngle[1] + (me + 1) / 2 * (me % 2 != 0 ? 0x1800 : -0x1800); }
    s16 yaw = sOff;
    if (other != NULL && (seeks || nearest < 1500.0f)) {
        yaw = atan2s(other->pos[2] - m->pos[2], other->pos[0] - m->pos[0]) + (seeks ? 0 : 0x8000);
    } else {
        go = h->state == STATE_DISPERSE;
    }
    f32 x = m->pos[0] - sWas[0], z = m->pos[2] - sWas[2];
    sSlow = go && x * x + z * z < 16.0f ? sSlow + 1 : 0;
    vec3f_copy(sWas, m->pos);
    if (sSlow == 15) { sAside = 45; }
    if (sAside != 0) { sAside--, yaw += 0x4000; }
    m->health = 0x880;
    if (!go) { return; }
    yaw -= m->area != NULL && m->area->camera != NULL ? m->area->camera->yaw : 0;
    pad->stick_x = 80 * sins(yaw);
    pad->stick_y = -80 * coss(yaw);
    if (seeks && nearest < 400.0f) {
        if (t % 20 < 3) { pad->button |= B_BUTTON; }
    } else if (t % 45 < 8) {
        pad->button |= A_BUTTON;
    }
}
#endif

static void fps_measure(void) {
    extern u32 gN64FramePeriod; /* n64/src/frame.c */
    u32 period = gN64FramePeriod;
    if (period > 46875 * 500) { return; } /* half a second: a level's load (back from a death), not a frame */
    sFpsWindowCycles += period - sFpsWindow[sFpsFrames % 30];
    sFpsWindow[sFpsFrames % 30] = period;
    sFpsFrames++;
    sFpsCycles += period;
    if (period > LATE_CYCLES) { sFpsLate++; }
    if (sFpsFrames >= 30 && sFpsWindowCycles > sFpsSlowest) { sFpsSlowest = sFpsWindowCycles; }
}

static void fps_log(s32 level) {
    if (sFpsFrames < 30) {
        printf("autoplay: fps level %d: %u frames, too few\n", level, sFpsFrames);
    } else {
        u32 average = (u64) sFpsFrames * 468750000 / sFpsCycles; /* tenths of a frame a second */
        u32 slowest = (u64) 30 * 468750000 / sFpsSlowest;
        printf("autoplay: fps level %d: %u frames, average %u.%u fps, slowest second %u.%u fps, %u%% late\n", level,
               sFpsFrames, average / 10, average % 10, slowest / 10, slowest % 10, sFpsLate * 100 / sFpsFrames);
    }
    sFpsFrames = sFpsCycles = sFpsLate = sFpsWindowCycles = sFpsSlowest = 0;
    bzero(sFpsWindow, sizeof(sFpsWindow));
    sFpsMeasuring = FALSE;
}

/* N64_AUTOPLAY_DO=flood (consoles linked, n64/tools/link_test.sh, or one alone, N64_AUTOPLAY_PLAYERS=1; a ROM with Flood
 * Expanded's packs, its levels' and its scripts', made of a player's own copy, or a pack of both that the host's app puts
 * there, n64/tools/online_test.sh): Flood's rounds, the host's mod on before anyone joins. Once everyone is in its lobby the
 * host starts one in each of the levels N64_AUTOPLAY_LEVELS names (their places in Flood's own list, from 1), its flood
 * slowed: each console checks its player came to that level, area and act, where its round has him, with its flag and its
 * flood there, then measures FLOOD_FRAMES frames as the fps test does, all running in circles (n64/tools/fps_check.py: levels
 * from 101 on). Then its pause menu's pages, and rounds as they go by themselves: everyone reaches the flag, a host last, the
 * others flying about as they watch it, and is in the lobby again; its countdown starts another, whose flood drowns everyone;
 * and, the host's map mode Voting, everyone stands on the voting stage's second ring, whose level is the next. */
#ifdef N64_AUTOPLAY_DO_flood
#include "lprefix.h"
#include "lstate.h"
#include "lauxlib.h"
#include "laotmod.h"
#include "lua_host.h"
#include "pc/mods/mods.h"
#ifdef N64_RDP_TRY
#define FLOOD_FRAMES (30 + 8 * 75 + 1) /* n64/src/rdp_try.c's */
#else
#define FLOOD_FRAMES 300
#endif
#define FLOOD_WAIT 900 /* frames anything may take to come */
enum { FLOOD_INACTIVE, FLOOD_ACTIVE, FLOOD_VOTING }; /* its round_state */

/* a global of its scripts', on Lua's stack */
static void flood_push(const char *name) {
    lua_getfield(gLuaState, LUA_REGISTRYINDEX, gActiveMods.entries[0]->relativePath);
    lua_getfield(gLuaState, -1, name);
    lua_remove(gLuaState, -2);
}
/* `table`[i].`field`, or .field, if it has one (i 0: `table`.`field`) */
static f32 flood_number(const char *table, s32 i, const char *field, const char *sub) {
    s32 top = lua_gettop(gLuaState);
    f32 value = -1;
    flood_push(table);
    if (i != 0) { lua_geti(gLuaState, -1, i); }
    if (!lua_isnil(gLuaState, -1)) { lua_getfield(gLuaState, -1, field); }
    if (sub != NULL && !lua_isnil(gLuaState, -1)) { lua_getfield(gLuaState, -1, sub); }
    if (lua_isboolean(gLuaState, -1)) {
        value = lua_toboolean(gLuaState, -1);
    } else if (lua_isnumber(gLuaState, -1)) {
        value = lua_tonumber(gLuaState, -1);
    }
    lua_settop(gLuaState, top);
    return value;
}
static s32 flood_shared(const char *field) { return flood_number("gGlobalSyncTable", 0, field, NULL); }
static void flood_share(const char *field, f32 value) {
    flood_push("gGlobalSyncTable");
    if (value == (s32) value) { lua_pushinteger(gLuaState, (s32) value); } else { lua_pushnumber(gLuaState, value); }
    lua_setfield(gLuaState, -2, field);
    lua_pop(gLuaState, 1);
}
static void flood_call(const char *name) {
    flood_push(name);
    smlua_call_hook(gLuaState, 0, 0, 0, gActiveMods.entries[0], NULL);
}
static bool flood_is(const char *name) {
    flood_push(name);
    bool value = lua_toboolean(gLuaState, -1);
    lua_pop(gLuaState, 1);
    return value;
}
static bool flood_me(const char *field) { /* gPlayerSyncTable[0]'s */
    s32 top = lua_gettop(gLuaState);
    flood_push("gPlayerSyncTable");
    lua_geti(gLuaState, -1, 0);
    lua_getfield(gLuaState, -1, field);
    bool value = lua_toboolean(gLuaState, -1);
    lua_settop(gLuaState, top);
    return value;
}
static struct Object *flood_object(const char *id) {
    flood_push(id);
    s32 behavior = lua_tointeger(gLuaState, -1);
    lua_pop(gLuaState, 1);
    return obj_get_first_with_behavior_id(behavior);
}
/* every player in the game where this one is, its area synced */
static bool flood_all_here(void) {
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (np->connected && (np->currLevelNum != gCurrLevelNum || np->currAreaIndex != gCurrAreaIndex || !np->currAreaSyncValid)) { return FALSE; }
    }
    return TRUE;
}
static bool flood_in(const char *list, s32 i) { /* gLevels', or gLobbies' */
    bool n64_warping(void); /* n64/src/warps.c: to where it's going, that's gCurrLevelNum already */
    return !n64_warping() && gCurrLevelNum == (s32) flood_number(list, i, "level", NULL)
           && gCurrAreaIndex == (s32) flood_number(list, i, "area", NULL) && gNetworkPlayerLocal->currAreaSyncValid;
}

static void flood_steps(OSContPad *pad) {
    enum { LOBBY, ROUND, MEASURE, MENU, FINISH, LOBBY_AGAIN, DROWN, LOBBY_THIRD, VOTE, VOTED, DONE };
    static u8 sStep, sRound; /* sCourses' */
    static u32 sT, sHere;    /* the step's frames, and those with everyone here */
    static s32 sVoted;
    extern u32 gN64LuaErrors, gN64LuaCodeHeap, gN64GfxPeak; /* n64/src/lua_host.c, lua_code.c, frame.c */
    extern u8 _heapStart[], _heapEnd[];
    struct MarioState *m = &gMarioStates[0];
    bool host = gNetworkType != NT_CLIENT;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (gLuaState == NULL || gNetworkPlayerLocal == NULL || sStep == DONE) { return; }
    u32 watching = smlua_get_any_integer_mod_variable("ACT_SPECTATOR");
    u8 was = sStep;
    s32 level = flood_shared("level"), state = flood_shared("round_state"), lobby = flood_shared("last_lobby");
    static s32 sWas;
    s32 is = state * 10000 + level * 100 + gCurrLevelNum; /* (where it has gone, and what the round was then) */
    if (is != sWas) { printf("autoplay: flood: round state %d, course level %d, lobby %d; in level %d area %d, frame %u\n", state, level, lobby, gCurrLevelNum, gCurrAreaIndex, gGlobalTimer); }
    sWas = is;
    sT++;
    switch (sStep) {
        case LOBBY: /* its countdown waits meanwhile */
            if (host && state == FLOOD_INACTIVE) { flood_share("timer", 900); }
            sHere = state == FLOOD_INACTIVE && flood_in("gLobbies", lobby) && flood_all_here() ? sHere + 1 : 0;
            if (host && sHere < 60 && sT < FLOOD_WAIT) { break; }
            if (!host && state != FLOOD_ACTIVE && sT < FLOOD_WAIT) { break; }
            check(sT < FLOOD_WAIT, "everyone in Flood's lobby", gCurrLevelNum);
            sStep = ROUND;
            break;
        case ROUND: /* begun; there; settled */
            if (sT == 1) { sHere = 0; }
            if (host && sT == 2) {
                flood_share("speed_multiplier", 0.02f);
                flood_share("level", sCourses[sRound]);
                flood_call("round_start");
                printf("autoplay: to course level %d, frame %u\n", 100 + sCourses[sRound], gGlobalTimer);
            }
            if (sT < 3) { break; }
            sHere = state == FLOOD_ACTIVE && level == sCourses[sRound] && flood_in("gLevels", level) ? sHere + 1 : 0;
            if (sHere == 10) { /* (its lobby may be in the same level, left a frame or two on) */
                struct Object *flag = flood_object("id_bhvFloodFlag"), *water = flood_object("id_bhvWater");
                f32 goal = flood_number("gLevels", level, "goal_pos", "y"), start = flood_number("gLevels", level, "start_pos", "x");
                u32 left = _heapEnd - _heapStart - gHeapPeak;
                printf("autoplay: flood: level %d (%d area %d act %d), %u frames in, frame %u: Mario at %d %d %d, action %08x, the flood at %d; "
                       "%u objects; the heap's fullest left %u, %u of it copies of code\n", level, gCurrLevelNum, gCurrAreaIndex, gCurrActNum, sT, gGlobalTimer,
                       (s32) m->pos[0], (s32) m->pos[1], (s32) m->pos[2], m->action, flood_shared("water_level"), count_objects(), left, gN64LuaCodeHeap);
                check(gCurrActStarNum == (s32) flood_number("gLevels", level, "act", NULL), "its act", gCurrActStarNum);
                check(flag != NULL && absf(flag->oPosY - goal) <= 300.0f, "its flag at its goal", flag != NULL ? flag->oPosY : 0);
                check(water != NULL && absf(water->oPosY - flood_shared("water_level")) < 10.0f, "its flood", water != NULL ? water->oPosY : 0);
                check(start == -1 || absf(m->pos[0] - start) < 600.0f, "Mario where its round starts", m->pos[0]);
                check(m->health > 0xFF && !flood_me("spectator") && !flood_me("finished"), "alive, in the round", m->health);
            }
            if (sHere > 45 || sT > FLOOD_WAIT) {
                check(sHere > 45, "a round in its level", level);
                sStep = MEASURE;
            }
            break;
        case MEASURE: {
            s16 angle = sT * 0x400 - (m->area != NULL && m->area->camera != NULL ? m->area->camera->yaw : 0);
            pad->stick_x = 60 * sins(angle);
            pad->stick_y = -60 * coss(angle);
            pad->button = (sT % 40 < 3 ? R_CBUTTONS : 0) | (sT % 20 < 3 ? A_BUTTON : 0);
            m->health = 0x880;
#if N64_RDP_TRY == 1
            pad->stick_x = pad->stick_y = pad->button = 0;
#endif
            if (sT == 15) { place_in_view(m, gNetworkPlayerLocal->globalIndex); }
            if (sT == 30) { printf("autoplay: fps level %d: measuring, frame %u (t %u)\n", 100 + level, gGlobalTimer, sT); }
            if (sT > 30 && sT <= 30 + FLOOD_FRAMES) { fps_measure(); }
#ifdef N64_RDP_TRY
            void n64_rdp_try(u32 t, s32 level);
            if (sT >= 60) { n64_rdp_try(sT - 60, 100 + level); }
#if N64_RDP_TRY > 1 /* a frame to compare the pictures of: it stays on the screen */
#ifndef N64_AUTOPLAY_STILL
#define N64_AUTOPLAY_STILL 150
#endif
            if (sT == N64_AUTOPLAY_STILL) {
                extern u32 gN64HiddenOut, gN64HiddenLooks; /* n64/src/hidden.c */
                printf("rdp try: still; %u pieces left out of %u looked at lately\n", gN64HiddenOut, gN64HiddenLooks);
                for (;;) {
                    extern u32 gN64Scripts; /* n64/src/n64_main.c's watchdog's */
                    gN64Scripts++;
                    osRecvMesg(&gGameVblankQueue, NULL, OS_MESG_BLOCK);
                }
            }
#endif
#endif
            if (sT == 30 + FLOOD_FRAMES) {
                fps_log(100 + sCourses[sRound]);
                s32 left = _heapEnd - _heapStart - gHeapPeak;
                printf("autoplay: flood: level %d: gfx peak %u, the heap's fullest left %d\n", sCourses[sRound], gN64GfxPeak, left);
                if (left < 250000) { n64_heap_log(), n64_lua_heap_log(); }
                gN64GfxPeak = gHeapPeak = 0;
            }
            if (sT < 30 + FLOOD_FRAMES || (host && sT < 90 + FLOOD_FRAMES)) { break; } /* (the others a little behind) */
            if (sRound + 1 == ARRAY_COUNT(sCourses)) {
                sStep = MENU;
            } else if (host || level == sCourses[sRound + 1] || sT > FLOOD_WAIT) {
                sRound++;
                sStep = ROUND;
            }
            break;
        }
        case MENU: { /* its pause menu, to its settings and the HUD's, and back; a line for a picture of each page */
            static const u16 sButtons[] = { START_BUTTON, D_JPAD, D_JPAD, A_BUTTON, D_JPAD, A_BUTTON, B_BUTTON, B_BUTTON, START_BUTTON, 0 };
            u32 k = sT / 30;
            if (sT % 30 < 3) { pad->button = sButtons[k]; }
            if (sT % 30 == 20) { printf("autoplay: flood: menu, %u\n", k); }
            if (sT == 20) { check(flood_is("isPaused"), "its pause menu opened", 0); }
            if (k + 1 < ARRAY_COUNT(sButtons)) { break; }
            check(!flood_is("isPaused"), "and closed", 0);
            sStep = FINISH;
            break;
        }
        case FINISH: { /* to the flag, a host after the others, who fly about as they watch it */
            static Vec3f sFrom;
            u32 go = gNetworkType == NT_SERVER ? 150 : 1;
            if (sT == go || (sT > go && sT % 30 == 0 && !flood_me("finished"))) {
                struct Object *flag = flood_object("id_bhvFloodFlag");
                if (flag != NULL) { vec3f_set(m->pos, flag->oPosX, flag->oPosY + 50.0f, flag->oPosZ); }
            }
            if (sT == go + 59) { check(flood_me("finished") && m->action == watching, "at the flag, finished, and watching", m->action); }
            if (gNetworkType == NT_CLIENT) {
                if (sT == 60) { vec3f_copy(sFrom, m->pos); }
                if (sT >= 60 && sT < 90) { pad->stick_y = 80; }
                if (sT == 90) { check(absf(m->pos[0] - sFrom[0]) + absf(m->pos[2] - sFrom[2]) > 1000.0f, "watching, flown where it's steered", m->pos[0] - sFrom[0]); }
            }
            sHere = state == FLOOD_INACTIVE && flood_in("gLobbies", lobby) ? sHere + 1 : 0;
            if (sHere > 60 || sT > FLOOD_WAIT) {
                check(sHere > 60 && m->action != watching, "the round over, in the lobby again", gCurrLevelNum);
                sStep = LOBBY_AGAIN;
            }
            break;
        }
        case LOBBY_AGAIN:
            if (host && sT == 1) {
                flood_share("speed_multiplier", 1);
                flood_share("round_cooldown", 40); /* the countdown's, after a first one of its own */
                flood_share("timer", 10);
            }
            if ((state == FLOOD_ACTIVE && flood_in("gLevels", level)) || sT > FLOOD_WAIT) {
                check(sT <= FLOOD_WAIT, "its countdown over, another round", level);
                sStep = DROWN;
            }
            break;
        case DROWN: /* under its flood */
            if (host && sT == 30) { flood_share("water_level", m->pos[1] + 5000.0f); }
            if (sT == 200) { check(!flood_me("finished") && m->action == watching, "drowned, and watching", m->action); }
            sHere = sT > 200 && state == FLOOD_INACTIVE && flood_in("gLobbies", lobby) ? sHere + 1 : 0;
            if (sHere > 30 || sT > FLOOD_WAIT) {
                check(sHere > 30 && m->health == 0x880, "that round over, well again in the lobby", gCurrLevelNum);
                sStep = LOBBY_THIRD;
            }
            break;
        case LOBBY_THIRD: /* voting */
            if (host && sT == 1) {
                flood_share("mapmode", 3);
                flood_share("timer", 10);
            }
            sHere = state == FLOOD_VOTING && gCurrLevelNum == smlua_get_any_integer_mod_variable("LEVEL_VOTING_MENU")
                    && gNetworkPlayerLocal->currAreaSyncValid ? sHere + 1 : 0;
            if (sHere > 60 || sT > FLOOD_WAIT) {
                check(sHere > 60, "its voting stage", gCurrLevelNum);
                sStep = VOTE;
            }
            break;
        case VOTE: /* on the second ring */
            if (sT % 10 == 1 && sT < 100) {
                for (struct Object *ring = flood_object("id_bhvVotingRing"); ring != NULL; ring = obj_get_next_with_same_behavior_id(ring)) {
                    if (ring->oBehParams2ndByte == 2) { vec3f_set(m->pos, ring->oPosX, ring->oPosY + 100.0f, ring->oPosZ); }
                }
            }
            if (sT == 2) { sVoted = flood_shared("random_level_2"); }
            if (host && sT == 60) { flood_share("timer", 10); }
            if ((state == FLOOD_ACTIVE && flood_in("gLevels", level)) || sT > FLOOD_WAIT) {
                check(state == FLOOD_ACTIVE && level == sVoted, "the level voted for, its round", level);
                sStep = VOTED;
            }
            break;
        case VOTED:
            if (sT < 60) { break; }
            printf("autoplay: flood: %u errors\n", gN64LuaErrors);
            check(gN64LuaErrors == 0, "no errors in its scripts", gN64LuaErrors);
            printf("autoplay: checks done\n");
            sStep = DONE;
            break;
    }
    if (sStep != was) { sT = sHere = 0; }
}
#endif

/* N64_AUTOPLAY_DO (n64/Makefile): 300 frames into each course, Mario put in his metal cap, or a star's exit
 * as collecting one makes it (back to the castle, through the transitions), or the credits' scenes started
 * (their smaller picture). */
static void do_in_course(void) {
#ifdef N64_AUTOPLAY_DO_metal
    gMarioStates[0].flags |= MARIO_METAL_CAP | MARIO_CAP_ON_HEAD;
    gMarioStates[0].capTimer = 1800;
    printf("autoplay: metal cap, frame %u\n", gGlobalTimer);
#endif
#ifdef N64_AUTOPLAY_DO_star_exit
    level_trigger_warp(&gMarioStates[0], WARP_OP_STAR_EXIT);
    printf("autoplay: star exit, frame %u\n", gGlobalTimer);
#endif
#ifdef N64_AUTOPLAY_DO_credits
    level_trigger_warp(&gMarioStates[0], WARP_OP_CREDITS_NEXT);
    printf("autoplay: credits, frame %u\n", gGlobalTimer);
#endif
}

/* N64_AUTOPLAY_DO=actselect (one console, in BOB: N64_AUTOPLAY_LEVELS=9): coopdx's head of a player in an act,
 * over its number in the act selector (src/menu/star_select.c). Back into BOB from the castle, the act selector
 * shows this player in act 1 (set so: alone, it's in none); in the picture, the head's two triangles each have the head's pixels, counted
 * as those unlike the background's (a corner's), the upper left half against the lower right. */
static void actselect_steps(OSContPad *pad, u32 t) {
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 300) { warp_to(LEVEL_CASTLE, 1, 0); }
    if (t > 340 && t < 440 && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; } /* the castle's welcome */
    if (t == 450) { warp_to(LEVEL_BOB, 1, 0x0A); }
    if (t >= 500 && gNetworkPlayerLocal != NULL) { /* alone, the head's own: as if in act 1 */
        gNetworkPlayerLocal->currCourseNum = COURSE_BOB;
        gNetworkPlayerLocal->currActNum = 1;
    }
    if (t == 600) {
        struct NetworkPlayer *np = gNetworkPlayerLocal;
        bool selecting = obj_get_first_with_behavior_id(id_bhvActSelector) != NULL;
        check(selecting && np != NULL && np->currCourseNum == COURSE_BOB && np->currActNum == 1,
              "in BOB's act selector, this player in act 1", np != NULL ? np->currActNum : -1);
        /* the frame before's picture (display_and_vsync's), the head at act 1's number: its only act */
        u16 *fb = (u16 *) (gPhysicalFrameBuffers[(frameBufferIndex + 2) % 3] | 0xA0000000);
        s32 x0 = 139 - 17 + 34 - 4, y0 = 240 - 223;
        u16 background = fb[2 * SCREEN_WIDTH + 2];
        u32 upperLeft = 0, lowerRight = 0;
        for (s32 r = 0; r < 16; r++) {
            for (s32 c = 0; c < 16; c++) {
                if (fb[(y0 + r) * SCREEN_WIDTH + x0 + c] == background || c + r == 15) { continue; }
                *(c + r < 15 ? &upperLeft : &lowerRight) += 1;
            }
        }
        printf("autoplay: actselect: the head's pixels: upper left %u, lower right %u\n", upperLeft, lowerRight);
        check(lowerRight >= 20 && upperLeft * 2 >= lowerRight, "the act selector's head is whole", upperLeft);
        printf("autoplay: checks done\n");
    }
}

/* N64_AUTOPLAY_DO=stars (in BOB, consoles linked; checks.py): the Personal Star Count mod
 * (n64/src/mods/personal_star_count.c), which the host has off when everyone joins: who gets a star is kept
 * all the same, and the mod only shows it. Player 1 gets BOB's third star (one put on Mario: the same each
 * run); after its dance no player list has a count, and the host switches the mod on: every console's player
 * list counts the star as player 1's, and no one else's (the list held up a while). Then everyone goes to the
 * castle and back into BOB, where the act selector shows player 1's head over star 3 (to see: run with
 * SHOT_ON='stars: the player list|act selector', which run_ares.sh shoots on). */
static void stars_steps(OSContPad *pad, u32 t) {
    struct MarioState *m = &gMarioStates[0];
    u8 player = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (t == 300 && player == 1) {
        struct Object *star = spawn_object(m->marioObj, MODEL_STAR, bhvStar);
        star->oBehParams = 2 << 24;
        vec3f_set(&star->oPosX, m->pos[0], m->pos[1] + 50.0f, m->pos[2]);
        printf("autoplay: stars: BOB's star 3 on player 1, frame %u\n", gGlobalTimer);
    }
    if (player == 1 && t > 300 && t < 900 && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; } /* its dialogs */
    check_star_stall(save_file_get_star_flags(gCurrSaveFileNum - 1, COURSE_BOB - 1) & 4);
    if (t == 600) { /* well before the host's 700: the consoles come into the course some tens of frames apart */
        u32 shown = 0;
        for (s32 i = 0; i < MAX_PLAYERS; i++) { shown += gNetworkPlayers[i].connected && gNetworkPlayers[i].description[0] != '\0'; }
        check(gBuiltinModsEnabled == 0 && shown == 0, "with the mod off, no player list has a count", shown);
    }
    if (t == 700 && gNetworkType == NT_SERVER) {
        u8 mod = 0;
        while (gBuiltinMods[mod] != &gModPersonalStarCount) { mod++; }
        gBuiltinModsEnabled = 1u << mod;
        n64_host_settings_keep();
        printf("autoplay: stars: the host switched the mod on, frame %u\n", gGlobalTimer);
    }
    if (t >= 870 && t < 960) { pad->button = L_TRIG; } /* the player list, for a screenshot */
    if (t == 930) { printf("autoplay: stars: the player list held\n"); }
    if (t == 900) {
        bool right = TRUE;
        for (s32 i = 0; i < MAX_PLAYERS; i++) {
            struct NetworkPlayer *np = &gNetworkPlayers[i];
            if (!np->connected) { continue; }
            const char *expected = np->globalIndex == 1 ? "Stars: 1" : "Stars: 0";
            printf("autoplay: stars: player %u's description: %s\n", np->globalIndex, np->description);
            right &= strcmp(np->description, expected) == 0;
        }
        check(right, "the player list counts player 1's star, and no one else's", network_player_connected_count());
    }
    if (t == 1000) { warp_to(LEVEL_CASTLE, 1, 0); }
    if (t > 1040 && t < 1140 && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; } /* the castle's welcome */
    if (t == 1150) { warp_to(LEVEL_BOB, 1, 0x0A); }
    if (t == 1300) {
        bool selecting = obj_get_first_with_behavior_id(id_bhvActSelector) != NULL;
        u32 flags = save_file_get_star_flags(gCurrSaveFileNum - 1, COURSE_BOB - 1);
        check(selecting && (flags & 4), "in BOB's act selector, star 3 collected", flags);
        if (gNetworkType == NT_CLIENT) { /* as a mod may have it read again */
            save_file_reload(TRUE);
            flags = save_file_get_star_flags(gCurrSaveFileNum - 1, COURSE_BOB - 1);
            check((flags & 4) && m->numStars == 1, "a guest's save read again has it still", flags);
        }
    }
    if (t >= 1340 && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; } /* on into the course */
    if (t == 1400) {
        if (player == 0) {
            check_star_in_eeprom(4);
            check_storage_in_eeprom(&gModPersonalStarCount);
        }
        printf("autoplay: checks done\n");
    }
}

static void tour_courses(OSContPad *pad) {
    extern u32 gN64GfxPeak; /* n64/src/frame.c */
    extern u32 gN64ObjectsUnloadedForRoom, gN64ObjectsNotSpawned; /* src/game/spawn_object.c */
    extern u8 _heapStart[], _heapEnd[];
    static s32 sCourse = -1;
    static u32 sWarped, sObjectsPeak, sHeapFullest, sDoneFor;
    static u32 sFrames; /* the tour's own: gGlobalTimer starts again at the Mario head (src/engine/level_script.c) */
    if ((s32) (gHeapPeak - sTestHeap) > (s32) sHeapFullest) { sHeapFullest = gHeapPeak - sTestHeap; }
    /* Back in the castle: a level's arrival is the heap's fullest, the level before's sync objects not freed
     * yet (src/pc/network/sync_object.c), and the castle is the biggest. A game needs room past the tests'. */
    if (sCoursesDone && ++sDoneFor == 150) {
        s32 left = (s32) (_heapEnd - _heapStart) - (s32) sHeapFullest;
#ifdef N64_AUTOPLAY_DO_luamod
        if (n64_lua_mod(0) != NULL && strcmp(n64_lua_mod(0)->name, "Memory Test") == 0) { left += 0x10000; } /* (it leaves none but the game's) */
#endif
        check(left >= 0x10000, "the heap's fullest left 64 KB", left);
        printf("autoplay: checks done\n");
    }
    if (!sTourDone || sCoursesDone) { return; }
    sFrames++;
#ifdef N64_AUTOPLAY_MOD_horse
    /* the runner's moves as a watcher's console shows them, while both are in one area: a frame whose move is far
     * from the frame before's (its console's next datagram correcting it: one late or lost) is a snap, the stutter
     * a watcher sees; counted for each course */
    static u32 sRunnerFrames, sRunnerSnaps, sRunnerSeen;
    static Vec3f sRunnerPos, sRunnerMove;
    /* HORSE's run as a player's console has it never goes back (the host's values, as n64/src/mods.c sends them):
     * a watcher that had its run's stage go back went back to the castle */
    if (gNetworkType == NT_CLIENT) {
        static u8 sTurn, sStage;
        const struct HorseShared *h = n64_horse_shared();
        if ((s8) (h->turn - sTurn) < 0 || (h->turn == sTurn && h->stage < sStage)) {
            printf("autoplay: HORSE's run went back: turn %u stage %u after turn %u stage %u, frame %u\n", h->turn,
                   h->stage, sTurn, sStage, gGlobalTimer);
        }
        sTurn = h->turn;
        sStage = h->stage;
    }
    { /* on the runner's own console too, its Mario's own moves: the snaps the game's moves alone make */
        const struct HorseShared *h = n64_horse_shared();
        struct NetworkPlayer *runner = network_player_from_global_index(h->runner);
        if (h->phase == PHASE_RUN && runner != NULL && runner->connected
            && runner->currLevelNum == gCurrLevelNum && runner->currAreaIndex == gCurrAreaIndex
            && sCurrPlayMode == PLAY_MODE_NORMAL) {
            f32 *pos = gMarioStates[runner->localIndex].pos;
            Vec3f move = { pos[0] - sRunnerPos[0], pos[1] - sRunnerPos[1], pos[2] - sRunnerPos[2] };
            if (sRunnerSeen >= 2) {
                f32 x = move[0] - sRunnerMove[0], y = move[1] - sRunnerMove[1], z = move[2] - sRunnerMove[2];
                sRunnerFrames++;
                if (x * x + y * y + z * z > 40.0f * 40.0f) { sRunnerSnaps++; }
            }
            sRunnerSeen++;
            vec3f_copy(sRunnerPos, pos);
            vec3f_copy(sRunnerMove, move);
        } else {
            sRunnerSeen = 0;
        }
    }
#ifdef N64_AUTOPLAY_HORSE_STALE /* the first course's run back at its ready on the second player's console, once */
    if (sCourse == 0 && sFrames - sWarped == 450 && gNetworkPlayerLocal != NULL && gNetworkPlayerLocal->globalIndex == 1) {
        n64_horse_test_stale();
        printf("autoplay: HORSE's run set back to its ready, frame %u\n", gGlobalTimer);
    }
#endif
#endif
    u32 objects = count_objects();
    if (objects > sObjectsPeak) { sObjectsPeak = objects; }
#ifdef N64_AUTOPLAY_DO_fps
    bool over = sCourse >= 0 && fps_course_over(sCourses[sCourse], sFrames - sWarped, sCourse);
#else
    bool over = sCourse >= 0 && sFrames - sWarped == COURSE_FRAMES;
#endif
    if (sCourse < 0 || over) {
        if (sCourse >= 0) {
            printf("autoplay: course level %d: gfx peak %u, heap peak %u, lives %d, objects peak %u of %u, "
                   "unimportant ones unloaded for room %u, objects not spawned %u\n", sCourses[sCourse], gN64GfxPeak,
                   gHeapPeak, gMarioStates[0].numLives, sObjectsPeak, OBJECT_POOL_CAPACITY, gN64ObjectsUnloadedForRoom,
                   gN64ObjectsNotSpawned);
            log_marios("leaving");
            check_shapes();
#ifdef N64_AUTOPLAY_DO_luamod
            check(sLuamodDone, "every step of the test came", sLuamodDone);
#endif
#ifdef N64_AUTOPLAY_DO_fps
            fps_log(sCourses[sCourse]);
#endif
#ifdef N64_AUTOPLAY_MOD_horse
            printf("autoplay: HORSE's runner in level %d here: %u snaps in %u frames\n", sCourses[sCourse],
                   sRunnerSnaps, sRunnerFrames);
            sRunnerSnaps = sRunnerFrames = 0;
#endif
        }
        if (++sCourse == ARRAY_COUNT(sCourses)) {
            if (!n64_lobby_in_menus()) { warp_to(LEVEL_CASTLE, 1, 0); } /* from the menus it would never end */
            sCoursesDone = TRUE;
            printf("autoplay: courses done, frame %u\n", gGlobalTimer);
            return;
        }
#if defined(N64_AUTOPLAY_MOD_hideseek) /* a round on its stage, which takes everyone there */
        if (gNetworkType == NT_SERVER) { n64_hide_and_seek_start_level(sCourses[sCourse]); }
#elif defined(N64_AUTOPLAY_MOD_horse) /* a run of its first star, the host's: everyone in it once it starts */
        if (gNetworkType == NT_SERVER) { n64_horse_test_run(get_level_course_num(sCourses[sCourse])); }
#else
#ifdef N64_AUTOPLAY_DO_level
        /* the game as Flood (Flood Expanded's b-assets.luac) sets it up, whose levels are made for it: a lower floor
         * limit (CTT's floors are under vanilla's -11000), coopdx's collision fixes, but rounded corners */
        gLevelValues.floorLowerLimit = -20000;
        gLevelValues.floorLowerLimitMisc = -19000;
        gLevelValues.floorLowerLimitShadow = -19000;
        gLevelValues.fixCollisionBugs = TRUE;
        gLevelValues.fixCollisionBugsRoundedCorners = FALSE;
#endif
        warp_to(sCourses[sCourse], N64_AUTOPLAY_AREA, 0x0A);
#endif
        sWarped = sFrames;
        gN64GfxPeak = gHeapPeak = sObjectsPeak = gN64ObjectsUnloadedForRoom = gN64ObjectsNotSpawned = 0;
        printf("autoplay: to course level %d, frame %u\n", sCourses[sCourse], gGlobalTimer);
    }
    u32 t = sFrames - sWarped;
    if (t == 240) { log_marios("arrived"); }
    if (t == 300) { do_in_course(); }
#ifdef N64_AUTOPLAY_DO_star
    if (t >= 240) { get_king_bobomb_star(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_klepto
    hit_klepto(t);
#endif
#ifdef N64_AUTOPLAY_DO_coins
    if (t >= 240) { test_coin_formation(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_goomba
    if (t >= 240) { squish_goomba(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_modstorage
    if (t >= 240) { modstorage_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_paging
    if (t >= 240) { paging_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_cart
    if (t >= 240) { cart_steps(t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_lua
    if (t >= 240) { lua_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_costs
    void n64_costs(void); /* n64/src/costs.c */
    if (t == 240) { n64_costs(); }
    if (t >= 240) { return; }
#endif
#ifdef N64_AUTOPLAY_DO_luarun
#include "lprefix.h"
#include "lstate.h"
    if (t >= 240) { luarun_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_luamod
    if (t >= 240) { luamod_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_moves
    if (t >= 240) { moves_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_movestest
    if (t >= 240) { movestest_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_movesapart
    if (t >= 240) { movesapart_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_moveslink
    if (t >= 240) { moveslink_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_swim
    if (t >= 240) { swim_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_hostmods
    if (t >= 240) { hostmods_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_luasync
    if (t >= 240) { luasync_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_characters
    if (t >= 240) { characters_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_packs
    if (t >= 240 && t < 240 + PACKS_FRAMES) { packs_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_luapacks
    if (t >= 240) { luapacks_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_modspanel
    if (t >= 240) { modspanel_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_tint
    if (t >= 240 && t < 240 + TINT_FRAMES) { tint_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_modmenu
    if (t >= 240) { modmenu_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_level
    if (t >= 240 && t < 240 + LEVEL_FRAMES) { level_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_world
    if (t >= 240 && t < 240 + WORLD_FRAMES) { world_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_worldlink
    if (t >= 240 && t < 240 + WORLD_FRAMES) { worldlink_steps(pad, t - 240); return; }
#endif
#ifdef N64_AUTOPLAY_DO_stars
    if (t >= 240) { stars_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_actselect
    if (t >= 240) { actselect_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_djui
    if (t >= 240) { djui_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_coop
    if (t >= 240) { coop_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_passon
    passon_steps(pad, t);
    return;
#endif
#if defined(N64_AUTOPLAY_DO_leave) || defined(N64_AUTOPLAY_DO_vanish)
    if (t >= 240) { leave_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_kick
    if (t >= 240) { kick_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_menus
    if (t >= 240) { menus_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_credits
    if (t == 1000) { /* their sound preset's memory holds the sound player (a pack's voices make it bigger) */
        u32 sequences;
        bool persistent = sound_player_persistent(&sequences);
        bool playing = gCurrCreditsEntry != NULL && IS_SEQUENCE_CHANNEL_VALID(gSequencePlayers[SEQ_PLAYER_SFX].channels[0]);
        check(playing && persistent, "the sound player plays in the credits, in its memory", sequences);
        printf("autoplay: checks done\n");
    }
    if (t >= 300) { pad->button = 0; pad->stick_x = pad->stick_y = 0; return; } /* Start would skip them */
#endif
#ifdef N64_AUTOPLAY_DO_horse
    if (t >= 240) { horse_steps(pad, t); return; }
#endif
#ifdef N64_AUTOPLAY_DO_bubble
    /* (consoles linked, in a level without the water bomb's group 3, whose model coopdx's bubble is: RR) the
     * others in coopdx's bubble 300 frames in, the host still standing: 20 frames later each of them checks
     * it's in it, the bubble there (it floats to the host and pops, so not much later) */
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    static bool sInBubble;
    if (t >= 300 && t <= 320 && gNetworkPlayerLocal != NULL && gNetworkPlayerLocal->globalIndex != 0) {
        if (t == 300) {
            printf("autoplay: bubble: player %u bubbled, frame %u\n", gNetworkPlayerLocal->globalIndex, gGlobalTimer);
            mario_set_bubbled(&gMarioStates[0]);
        }
        sInBubble |= gMarioStates[0].action == ACT_BUBBLED && gMarioStates[0].bubbleObj != NULL;
        if (t == 320) { check(sInBubble, "in its bubble", 0); }
    }
    if (t == 500) { printf("autoplay: checks done\n"); }
    if (t >= 240) { return; }
#endif
#ifdef N64_AUTOPLAY_DO_fps
#ifndef N64_AUTOPLAY_MOD_GAME /* a mod's game takes its players where they go */
    /* a death (a fall) takes Mario to the castle: back into the course after 3 seconds there */
    static u32 sFpsOut;
    sFpsOut = t >= 240 && gCurrLevelNum != sCourses[sCourse] ? sFpsOut + 1 : 0;
    if (sFpsOut == 90) {
        printf("autoplay: fps level %d: back from level %d, frame %u\n", sCourses[sCourse], gCurrLevelNum, gGlobalTimer);
        warp_to(sCourses[sCourse], N64_AUTOPLAY_AREA, 0x0A);
        sFpsOut = 0;
    }
#endif
    /* frames in the course since arriving: back from a fall, its load (TOTWC's 450 ms, under fps_measure's half
     * second) and the fade in after it aren't the course's frames */
    static u32 sFpsIn;
    sFpsIn = gCurrLevelNum == sCourses[sCourse] ? sFpsIn + 1 : 0;
#ifdef N64_AUTOPLAY_MOD_hideseek
    if (n64_hide_and_seek_shared()->state != STATE_ACTIVE) { sFpsIn = 0; } /* its round's only */
#endif
    if (t >= 240 && sFpsIn > 30 && sFpsFrames < FPS_FRAMES && (sFpsMeasuring || fps_all_running(t))) {
        if (!sFpsMeasuring) {
            printf("autoplay: fps level %d: measuring, frame %u (t %u)\n", gCurrLevelNum, gGlobalTimer, t);
            sFpsMeasuring = TRUE;
        }
        fps_measure();
    }
#ifndef N64_AUTOPLAY_MOD_GAME /* Hide & Seek's start everyone at the stage's start; HORSE's watchers are hidden */
    if (t == 250 && gNetworkPlayerLocal != NULL && gNetworkPlayerLocal->globalIndex != 0) {
        place_in_view(&gMarioStates[0], gNetworkPlayerLocal->globalIndex);
    }
#endif
#define PAUSE_IN_COURSES 0 /* its frames are the course's */
#else
#define PAUSE_IN_COURSES 1
#endif
#ifdef N64_AUTOPLAY_LEVELS
    pad->button = t % 20 < 3 ? A_BUTTON : 0; /* from the course's start, as all of it: the same path each build */
#endif
#ifdef N64_AUTOPLAY_MOD_hideseek
    hide_and_seek_play(pad, t);
    return;
#endif
    if (t < 240) {
        if (t % 20 < 3) { pad->button |= A_BUTTON; }
    } else if (PAUSE_IN_COURSES && t >= 400 && t < 520) {
        pause_course(pad, t - 400, sCourse == ARRAY_COUNT(sCourses) - 1);
    } else {
#ifdef N64_AUTOPLAY_DO_fps
        /* tight circles (some 330 units from their middle: WF's start is by an edge) that stay where they are as the
         * camera turns (the stick is the camera's: mario.c's intendedYaw is atan2s(-stickY, stickX) and its
         * yaw), at full health: lava and water don't send Mario to the castle mid-measure */
        struct MarioState *m = &gMarioStates[0];
        s16 angle = t * 0x400 - (m->area != NULL && m->area->camera != NULL ? m->area->camera->yaw : 0);
        pad->stick_x = 60 * sins(angle);
        pad->stick_y = -60 * coss(angle);
        m->health = 0x880;
#else
        s16 angle = t * 0x180;
        pad->stick_x = 60 * sins(angle);
        pad->stick_y = 60 * coss(angle);
#endif
        if (t % 40 < 3) { pad->button |= R_CBUTTONS; }
    }
}

/* libultra's timers (n64/lib/src/osTimer.c), tried as the game starts, before the link sets its own (n64/src/
 * n64_main.c): pairs of them, the second due 0 to 2047 counts after the first, each of which must come. One
 * due a few counts after another's interrupt had the CPU's compare register set behind its count, and every
 * timer then stood still until the count came round to it, 91 seconds later: the SummerCart64 link's thread
 * in a nap (n64/src/link_sc64.c), and the EEPROM's writes (before the save was the SRAM's) with it. The check is logged later (timers_check):
 * a console's computer isn't reading yet. */
#define TIMER_PAIRS 2048
static u32 sTimersMissed, sTimersFirstMissed;

void n64_autoplay_timers(void) {
    void __osSetTimerIntr(OSTime time); /* n64/lib/src/osTimer.c */
    static OSTimer sFirst, sSecond; /* not the stack's: one that didn't come stays in libultra's list */
    static OSMesgQueue sQueue;
    static OSMesg sMesgs[2];
    osCreateMesgQueue(&sQueue, sMesgs, ARRAY_COUNT(sMesgs));
    for (u32 gap = 0; gap < TIMER_PAIRS; gap++) {
        osSetTimer(&sFirst, 2000, 0, &sQueue, NULL);
        osSetTimer(&sSecond, 2000 + gap, 0, &sQueue, NULL);
        u32 came = 0;
        for (s32 again = 0; came < 2 && again < 2; again++) {
            /* 5 ms for them, and a last look after it: the threads above this one may have had the CPU */
            u32 start = osGetCount();
            bool late = FALSE;
            for (;;) {
                while (osRecvMesg(&sQueue, NULL, OS_MESG_NOBLOCK) == 0) { came++; }
                if (came == 2 || late) { break; }
                late = osGetCount() - start > 46875 * 5;
            }
            if (came < 2 && again == 0) {
                if (sTimersMissed++ == 0) { sTimersFirstMissed = gap; }
                __osSetTimerIntr(468); /* the interrupt that isn't coming, for the timers left */
            }
        }
        if (came < 2) { return; } /* still not: no more of them */
    }
}

static void timers_check(void) {
    static bool sLogged;
    if (sLogged || gGlobalTimer < 900) { return; }
    sLogged = TRUE;
    if (sTimersMissed != 0) {
        printf("autoplay: timers: %u of %u pairs' second didn't come, the first of them due %u counts after its first\n",
               sTimersMissed, TIMER_PAIRS, sTimersFirstMissed);
    }
    check(sTimersMissed == 0, "timers come", sTimersMissed);
}

/* Saving: the save's stars when the game starts, and after the intro, BOB's first star marked and the
 * file saved to the SRAM, so the next start (of the same ROM, whose SRAM the emulator keeps) has it. */
static void test_save(void) {
    s32 file = gCurrSaveFileNum - 1;
    if (gGlobalTimer == 10) {
        printf("autoplay: started with %d stars saved (the save's probe %d)\n",
               save_file_get_total_star_count(file, COURSE_MIN - 1, COURSE_MAX - 1), gEepromProbe);
    }
    if (gGlobalTimer == 3200) {
        save_file_set_star_flags(file, COURSE_BOB - 1, 1);
        save_file_do_save(file, TRUE);
        printf("autoplay: saved %d stars\n", save_file_get_total_star_count(file, COURSE_MIN - 1, COURSE_MAX - 1));
    }
}

/* The title screen, each frame: the Mario head up a while (its code and data paged, n64/src/paging.c; the timer starts
 * again with it), what draws it stays in memory, not copied again each frame: 840 copies a second once were 37 ms of each
 * frame, and Ares, which translates each page's code again, went at 1-2 frames a second. */
static void check_title_pages(void) {
    bool n64_lua_more_goes(void); /* n64/src/lua_calls.c */
    static u32 sCopies, sFrom;
    static bool sDone;
    if (gGlobalTimer < 80 || n64_lua_more_goes()) { sFrom = 0; return; } /* (the boot's, before the head's; and a mod's that's being loaded) */
    if (sFrom == 0) {
        sFrom = gGlobalTimer;
        sCopies = gN64PagingFaults;
    }
    if (!sDone && gGlobalTimer >= sFrom + 40) {
        sDone = TRUE;
        check(gN64PagingFaults - sCopies < 40, "the title's pages stay in memory (copied in 40 frames)",
              gN64PagingFaults - sCopies);
    }
}

/* N64_AUTOPLAY_DO=lobby: the console's title screen and file select (levels/entry.c), alone (checks.py):
 * Start once the Mario head has been up a while, Start again in the file select, on the file its cursor
 * starts on (A), then the castle, on that file. */
static void lobby_steps(OSContPad *pad) {
    extern s16 gCutsceneTimer, gCutsceneMsgTimer, sCurrPlayMode;
    static bool sFileSelect, sInGame, sLetter, sDone;
    static u32 sGameFrames, sStood;
    static Vec3f sOrigin;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (sDone) { return; }
    if (gCurrLevelNum == LEVEL_CASTLE_GROUNDS && !sInGame) {
        check(sFileSelect, "went through the file select", sFileSelect);
        check(gCurrSaveFileNum == 1, "on the file the cursor started on", gCurrSaveFileNum);
        sInGame = TRUE;
    }
    /* then the castle's intro as a player would see it: nothing pressed through Peach's letter, which ends on
     * its own, then A at any other dialog, until Mario has stood a second */
    if (sInGame) {
        struct MarioState *m = &gMarioStates[0];
        sGameFrames++;
        sLetter |= get_dialog_id() == DIALOG_020;
        bool letterOver = sLetter && get_dialog_id() != DIALOG_020;
        if (sGameFrames % 30 == 0) {
            printf("autoplay: intro: frame %u: dialog %d, letter timer %d, cutscene %d timer %d, action %x, play mode %d\n",
                   sGameFrames, get_dialog_id(), gCutsceneMsgTimer, gCamera ? gCamera->cutscene : -1, gCutsceneTimer,
                   m->action, sCurrPlayMode);
        }
        if (letterOver && get_dialog_id() != DIALOG_NONE && gGlobalTimer % 20 < 3) { pad->button = A_BUTTON; }
        bool stands = m->marioObj != NULL && sCurrPlayMode == PLAY_MODE_NORMAL && m->action == ACT_IDLE
                      && get_dialog_id() == DIALOG_NONE;
        sStood = stands ? sStood + 1 : 0;
        if (sStood == 30 || sGameFrames == 2400) {
            check(sLetter, "Peach's letter showed", sLetter);
            check(sStood == 30, "through the castle's intro, nothing pressed during the letter", sGameFrames);
            printf("autoplay: checks done\n");
            sDone = TRUE;
        }
        return;
    }
    sFileSelect |= gCurrentArea != NULL && nearest_object(bhvMenuButtonManager, sOrigin) != NULL; /* the object lists are set up with a level's area */
    if (!sFileSelect) { check_title_pages(); }
    /* the timer starts again with the head (level_script.c's LOAD_MARIO_HEAD) */
    if (gGlobalTimer > 150 && gGlobalTimer % 40 < 3) { pad->button = START_BUTTON; }
}

#ifdef N64_AUTOPLAY_LINKED
#ifndef N64_AUTOPLAY_PLAYERS
#define N64_AUTOPLAY_PLAYERS 2
#endif

/* Every player listed at the menus' location (src/game/level_info.c); how many are. */
static u8 players_at_main_menu(u8 *listed) {
    u8 at = 0;
    *listed = 0;
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (!np->connected) { continue; }
        (*listed)++;
        at += strcmp(get_level_name(np->currCourseNum, np->currLevelNum, np->currAreaIndex), "Main Menu") == 0;
    }
    return at;
}

/* The linked consoles' start, as a room's (n64/src/lobby.c; checks.py): each boots into its menus; the host
 * waits on the title for the others (N64_AUTOPLAY_PLAYERS of them in, by default 2, and none joining for 5
 * seconds; 1 starts alone), then Start, and Start in the file
 * select, on file A, where its cursor starts; while it waits, it moves the Mario head's hand up and left,
 * grabbing a while. A guest presses Start and A and pushes the stick all along, which must do nothing: its
 * hand when the title ends, its file, and its cursor when the file select ends, are the host's. Two seconds
 * after joining, a guest holds L for two: the player list, every player in it at the "Main Menu", and the
 * room's code (n64/tools/relay.py's), which the host's shows too, held while it waits. Then the
 * castle grounds' intro, Peach's letter and Lakitu: A through its dialogs, until Mario has stood a second.
 * Whether it's done. */
static bool lobby_phase(OSContPad *pad) {
    extern f32 sCursorPos[2]; /* src/menu/file_select.c */
    static u32 sFrames, sLastChange, sJoinedAt, sStood;
    static u8 sPlayers;
    static bool sSawMenus, sFileSelect, sHostChecked, sCodeChecked, sHandChecked, sMenusChecked, sDone;
    static bool sLate; /* joined a game under way (RELAY_LATE): its menus aren't the others' */
    static Vec3f sOrigin;
    pad->button = 0;
    pad->stick_x = pad->stick_y = 0;
    if (sDone) { return TRUE; }
    sFrames++;
    sSawMenus |= n64_lobby_in_menus();
    if (!sSawMenus) { return FALSE; } /* the boot, before its level script chose the menus */
    if (n64_lobby_in_menus()) {
        u8 players = network_player_connected_count(), listed;
        if (players != sPlayers) {
            printf("autoplay: lobby: %u players, frame %u\n", players, sFrames);
            if (players == 0) { /* joining: the title's Mario head may be made now, with this player's colors, or was all black */
                check(memcmp(&gNetworkPlayers[0].overridePalette, &configPlayerPalette, sizeof(configPlayerPalette)) == 0,
                      "its own colors as it joins", gNetworkPlayers[0].overridePalette.parts[SKIN][0]);
            }
            sPlayers = players;
            sLastChange = sFrames;
        }
        sFileSelect |= gCurrentArea != NULL && nearest_object(bhvMenuButtonManager, sOrigin) != NULL;
        if (!sFileSelect) { check_title_pages(); }
        if (sFileSelect && !sHandChecked) { /* the title's done: its hand where it was left */
            check_same("Mario head's hand x when the title ended", gGdCtrl.csrX);
            check_same("Mario head's hand y when the title ended", gGdCtrl.csrY);
            sHandChecked = TRUE;
        }
        if (!n64_lobby_watching()) {
            /* the Mario head's hand, up and left, grabbing a while: the players' hands are the host's */
            if (players >= N64_AUTOPLAY_PLAYERS && sFrames - sLastChange >= 20 && sFrames - sLastChange < 80) {
                pad->stick_x = -80;
                pad->stick_y = 80;
            }
            if (players >= N64_AUTOPLAY_PLAYERS && sFrames - sLastChange >= 30 && sFrames - sLastChange < 70) { pad->button |= A_BUTTON; }
            if (players >= N64_AUTOPLAY_PLAYERS && sFrames - sLastChange >= 60 && sFrames - sLastChange < 120) { pad->button = L_TRIG; }
            if (players >= N64_AUTOPLAY_PLAYERS && sFrames - sLastChange == 110 && !sCodeChecked) {
                check_room_code();
                sCodeChecked = TRUE;
            }
            if (players >= N64_AUTOPLAY_PLAYERS && sFrames - sLastChange > 150) {
                if (!sHostChecked) {
                    u8 at = players_at_main_menu(&listed);
                    check(at == listed, "every player at the Main Menu", at);
                    sHostChecked = TRUE;
                }
                if (sFrames % 40 < 3) { pad->button = START_BUTTON; }
#ifdef N64_AUTOPLAY_HORSE_GAME
                if (sFileSelect) { /* on HORSE's button, not file A (check_clicked_button's place for it) */
                    sCursorPos[0] = 97;
                    sCursorPos[1] = -53;
                }
                if (n64_horse_shared()->setup && sFrames % 40 < 3) { pad->button = A_BUTTON; } /* its Start */
#endif
            }
            return FALSE;
        }
        if (gNetworkPlayerLocal == NULL) { return FALSE; } /* joining */
        if (sJoinedAt == 0) { sJoinedAt = sFrames; }
        pad->button = sFrames % 30 < 3 ? (sFrames % 60 < 30 ? START_BUTTON : A_BUTTON) : 0;
        pad->stick_x = 80;
        pad->stick_y = -80;
        u32 t = sFrames - sJoinedAt;
        if (t < 30 && n64_lobby_host_in_game()) { sLate = TRUE; } /* the host's screen, sent at a join */
        if (t >= 60 && t < 120) { pad->button |= L_TRIG; }
        if (t == 110 && !sLate) {
            bool shown = gDjuiPlayerList != NULL && gDjuiPlayerList->base.visible;
            check(shown, "the player list shows while L is held in the menus", shown);
            u8 at = players_at_main_menu(&listed);
            check(at == listed, "every player listed at the Main Menu", at);
            check_room_code();
        }
        return FALSE;
    }
    if (!sMenusChecked && sLate) {
        printf("autoplay: lobby: joined a game under way, frame %u\n", sFrames); /* its room code: the test's */
        sMenusChecked = TRUE;
    }
    if (!sMenusChecked) {
        check(sFileSelect, "went through the file select", sFileSelect);
        check_same("save file", gCurrSaveFileNum);
#ifndef N64_AUTOPLAY_DO_horselate /* a late joiner's cursor isn't the host's: it went through its menus alone */
        check_same("cursor x when the file select ended", (s32) sCursorPos[0]);
        check_same("cursor y when the file select ended", (s32) sCursorPos[1]);
#endif
        sMenusChecked = TRUE;
    }
#if defined(N64_AUTOPLAY_HORSE_GAME) || defined(N64_AUTOPLAY_DO_hideseek) || defined(N64_AUTOPLAY_MOD_hideseek) || defined(N64_AUTOPLAY_DO_flood)
    sDone = TRUE; /* HORSE's save and Hide & Seek's have no intro, nor Flood: the test's steps from here, as the game may soon
                     want this player (its round taking it away before it stood a second) */
    return TRUE;
#endif
    struct MarioState *m = &gMarioStates[0];
    bool stands = m->marioObj != NULL && gCurrLevelNum == (s16) gLevelValues.entryLevel && sCurrPlayMode == PLAY_MODE_NORMAL
                  && (m->action == ACT_IDLE || m->action == ACT_WATER_IDLE) && get_dialog_id() == DIALOG_NONE;
    sStood = stands ? sStood + 1 : 0;
    if (sFrames % 300 == 0) {
        printf("autoplay: lobby: in level %d area %d, Mario %08x at %d %d %d, dialog %d, frame %u\n", gCurrLevelNum, gCurrAreaIndex, m->action,
               (s32) m->pos[0], (s32) m->pos[1], (s32) m->pos[2], get_dialog_id(), sFrames);
    }
    /* A for the intro and its dialogs, not to a Mario that can move: he'd jump, and land as the next came, for ever */
    bool moves = m->marioObj != NULL && (m->action & ACT_GROUP_MASK) != ACT_GROUP_CUTSCENE && get_dialog_id() == DIALOG_NONE;
    if (!moves && sFrames % 20 < 3) { pad->button = A_BUTTON; }
    if (sStood == 30) {
        printf("autoplay: lobby: through the castle's intro, frame %u\n", sFrames);
        log_marios("through the intro");
        sDone = TRUE;
    }
    return sDone;
}
#endif

#ifdef N64_AUTOPLAY_STALL
/* N64_AUTOPLAY_STALL=1: every 180 frames from frame 1000 the game's thread does nothing for 2.5 seconds, like a long
 * level load: the console reads nothing from the link meanwhile (a SummerCart64 drops what the console doesn't take
 * within a second, n64/src/link_sc64.c), and coopdx's resends have to bring the game back. Under the 3 seconds
 * after which n64/src/report.c's watchdog calls it a hang. */
static void stall(void) {
    if (gGlobalTimer < 1000 || gGlobalTimer % 180 != 0) { return; }
    printf("autoplay: stall: 2.5 s from frame %u\n", gGlobalTimer);
    u32 start = osGetCount();
    while (osGetCount() - start < 46875000 / 2 * 5) {}
    printf("autoplay: stall: done\n");
}
#endif

#ifndef N64_AUTOPLAY_LINKED
/* p's words summed. One that reads as an address in the console's memory counts as 1: addresses move from one
 * build to the next. */
static u32 sum_words(u32 sum, const void *p, u32 size) {
    const u32 *words = p;
    for (u32 i = 0; i < size / 4; i++) { sum = sum * 31 + (words[i] - 0x80000000 < 0x800000 ? 1 : words[i]); }
    return sum;
}

/* Whether an object's word reads as an address: the console's memory's, or what's paged's (n64/src/paging.h: its
 * segment's, as Mario's object's animation's; the Marios' states, bodies and Lakitu's have none of those, and a word
 * of two s16s may read as one) */
static bool is_address(u32 word) {
    extern u8 _pagedSegmentRomStart[], _pagedSegmentRomEnd[];
    return word - 0x80000000 < 0x800000 || word - N64_PAGED_BASE < (u32) (_pagedSegmentRomEnd - _pagedSegmentRomStart);
}

/* p's words summed whatever their order: an object's, whose members a build may order its own way
 * (include/types.h). */
static u32 sum_words_any_order(const void *p, u32 size) {
    const u32 *words = p;
    u32 sum = 0;
    for (u32 i = 0; i < size / 4; i++) {
        u32 word = is_address(words[i]) ? 1 : words[i];
        word ^= word >> 15;
        word *= 0x2C1B3C6D;
        sum += word ^ word >> 12;
    }
    return sum;
}

/* The game's state as a sum, logged every 300 frames beside the picture's (display_and_vsync,
 * src/game/game_init.c): a change to the drawing alone may change the picture's, not this one. The random
 * seed, the Marios (their bodies as drawn too, which the game reads back), the camera and each object, whole:
 * its fields, and its graph node's, where the place its sounds are heard from is. Then every frame's since the
 * start, without the objects: a frame that differed shows in each of those after it. An empty slot's Mario (its
 * state, body and object, hidden and no one's: network_player_slot_empty) isn't the game's, whatever MAX_PLAYERS. */
static void state_sum(void) {
    extern u16 gRandomSeed16; /* src/engine/behavior_script.c */
    static u32 sFrames;
    u32 sum = gRandomSeed16;
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        if (network_player_slot_empty(i)) { continue; }
        sum = sum_words(sum, &gMarioStates[i], sizeof(struct MarioState));
        static struct MarioBodyState sBody; /* but for its parts' places, which only Lua's functions read */
        sBody = gBodyStates[i];
        bzero(sBody.animPartsPos, sizeof(sBody.animPartsPos));
        bzero(sBody.animPartsRot, sizeof(sBody.animPartsRot));
        sum = sum_words(sum, &sBody, sizeof(sBody));
    }
    sum = sum_words(sum, &gLakituState, sizeof(gLakituState));
    sFrames = sFrames * 31 + sum;
    if (gGlobalTimer % 300 != 1) { return; }
    for (s32 list = 0; list < NUM_OBJ_LISTS; list++) {
        struct ObjectNode *h = &gObjectLists[list];
        for (struct ObjectNode *n = h->next; n != h; n = n->next) {
            bool emptySlots = FALSE;
            for (s32 i = 1; i < MAX_PLAYERS; i++) {
                emptySlots |= network_player_slot_empty(i) && (struct ObjectNode *) gMarioStates[i].marioObj == n;
            }
            if (emptySlots) { continue; }
            sum = sum * 31 + sum_words_any_order(n, sizeof(struct Object));
        }
    }
    printf("autoplay: frame %u: state sum %08x, every frame's %08x\n", gGlobalTimer - 1, sum, sFrames);
}
#endif

void n64_autoplay(OSContPad *pad) {
    timers_check();
#ifndef N64_AUTOPLAY_LINKED
    state_sum();
#endif
#ifdef N64_AUTOPLAY_STALL
    stall();
#endif
#if defined(N64_AUTOPLAY_DO_movestest) || defined(N64_AUTOPLAY_DO_moveslink) || defined(N64_AUTOPLAY_DO_movesapart)
#ifdef N64_AUTOPLAY_DO_moveslink
    if (gNetworkType == NT_CLIENT && sPlaysAs != DROPPER) {
        play_as(DROPPER);
        n64_moves_switch(DROPPER, true);
    }
#endif
    if (gDjuiInPlayerMenu) { play_as(configPlayerModel); } /* (as it picks there) */
    if (configPlayerModel != sPlaysAs || gNetworkPlayers[0].modelIndex != sPlaysAs) {
        configPlayerModel = gNetworkPlayers[0].modelIndex = gNetworkPlayers[0].overrideModelIndex = sPlaysAs;
        if (gNetworkType != NT_NONE && gNetworkPlayerLocal != NULL) { network_send_player_settings(); }
    }
#elif defined(N64_AUTOPLAY_CHARACTER)
    /* the character, as coopdx's player panel picks it (djui_panel_player_value_changed), from the start: the
     * other consoles have it as the player joins (its network update would apply it each frame) */
    configPlayerModel = gNetworkPlayers[0].modelIndex = gNetworkPlayers[0].overrideModelIndex = N64_AUTOPLAY_CHARACTER;
    network_player_update_model(0);
#endif
#ifdef N64_AUTOPLAY_DO_lobby
    lobby_steps(pad);
    return;
#endif
#ifdef N64_AUTOPLAY_LEVELS
#ifdef N64_AUTOPLAY_DO_hostmods
    host_before_joins(gBuiltinMods[last_mod_named("Faster Swimming")], FALSE);
#endif
#ifdef N64_AUTOPLAY_DO_luasync
    host_before_joins(gBuiltinMods[last_mod_named(n64_lua_mod(0)->name)], FALSE);
    if (n64_lobby_in_menus() && gLuaState != NULL) { sFramesInMenus = smlua_get_any_integer_mod_variable("syncFrames"); }
#endif
#ifdef N64_AUTOPLAY_DO_worldlink
    worldlink_before_joins();
#endif
#if defined(N64_AUTOPLAY_MODON) && defined(N64_AUTOPLAY_LINKED)
    host_before_joins(gBuiltinMods[last_mod_named(n64_lua_mod(0)->name)], FALSE); /* a game with it on from the start */
#endif
#ifdef N64_AUTOPLAY_DO_flood
#ifdef N64_AUTOPLAY_LINKED
    if (n64_lua_mod(0) != NULL) { host_before_joins(gBuiltinMods[last_mod_named(n64_lua_mod(0)->name)], FALSE); } /* (NULL: to be delivered yet) */
#else
    if (gGlobalTimer == 100) {
        gN64ApartTurn = N64_APART_NONE; /* (compared frame by frame with runs from before, in which it's loaded at once) */
        gBuiltinModsEnabled = 1u << last_mod_named(n64_lua_mod(0)->name);
    }
#endif
#endif
#ifdef N64_AUTOPLAY_DO_stars
    host_before_joins(NULL, TRUE); /* its mod, switched on later (stars_steps) */
#endif
#ifdef N64_AUTOPLAY_DO_horse
    host_before_joins(&gModHorse, FALSE);
#endif
#ifdef N64_AUTOPLAY_DO_horsegame
    if (gNetworkType == NT_SERVER) { memcpy(gModHorse.storage, "A\0\0\0\0\0\0", WORD_MAX); } /* one letter out */
    host_before_joins(&gModHorse, FALSE);
#endif
#ifdef N64_AUTOPLAY_DO_horseroutes
    if (gNetworkType == NT_SERVER) { /* two letters out; the timer stop Grab */
        memcpy(gModHorse.storage, "AB\0\0\0\0\0", WORD_MAX);
        ((u8 *) gModHorse.storage)[WORD_MAX] = TIMER_GRAB;
    }
    host_before_joins(&gModHorse, FALSE);
#endif
#ifdef N64_AUTOPLAY_DO_horselate
    if (gNetworkType == NT_SERVER) { /* one letter out; the timer stop XCam */
        memcpy(gModHorse.storage, "A\0\0\0\0\0\0", WORD_MAX);
        ((u8 *) gModHorse.storage)[WORD_MAX] = TIMER_XCAM;
    }
    host_before_joins(&gModHorse, FALSE);
#endif
#ifdef N64_AUTOPLAY_MOD_hideseek
    if (gNetworkType == NT_SERVER) { /* its settings as they come, but for less time to split up */
        ((struct HideSeekSettings *) gModHideAndSeek.storage)->splitUpTime = 10 / 5;
    }
    host_before_joins(&gModHideAndSeek, TRUE);
#endif
#ifdef N64_AUTOPLAY_MOD_horse
    host_before_joins(&gModHorse, TRUE);
#endif
#ifdef N64_AUTOPLAY_DO_hideseek
    if (gNetworkType == NT_SERVER) { /* Touch tags, ten seconds to split up, one starting seeker, no inactivity's */
        struct HideSeekSettings *s = gModHideAndSeek.storage;
        s->tagType = TAG_TOUCH;
        s->splitUpTime = 10 / 5;
        s->startingSeekers = 1;
        s->afkDetection = FALSE;
    }
    host_before_joins(&gModHideAndSeek, TRUE); /* the host's own nametags on: the mod's off */
#endif
#ifdef N64_AUTOPLAY_LINKED
    if (!lobby_phase(pad)) { return; }
    sTourDone = TRUE;
#endif
#ifdef N64_AUTOPLAY_DO_flood
    flood_steps(pad);
    return;
#endif
#ifdef N64_AUTOPLAY_DO_hideseek
    hideseek_steps(pad);
    return;
#endif
#ifdef N64_AUTOPLAY_DO_horsegame
    horsegame_steps(pad);
    return;
#endif
#ifdef N64_AUTOPLAY_DO_horseroutes
    horseroutes_steps(pad);
    return;
#endif
#ifdef N64_AUTOPLAY_DO_horselate
    horselate_steps(pad);
    return;
#endif
    pad->button = gGlobalTimer % 20 < 3 ? A_BUTTON : 0; /* the intro's first dialog, then the levels */
    pad->stick_x = pad->stick_y = 0;
#ifndef N64_AUTOPLAY_LINKED
#ifdef N64_AUTOPLAY_MODON /* the ROM's packs' first Lua mod on, a while before, as a player switches it on: a ROM hack, whose levels are the courses then */
    if (gGlobalTimer == LEVELS_START) { n64_mod_enable(n64_mod_named(n64_lua_mod(0)->name), true); }
    if (gGlobalTimer == LEVELS_START + N64_AUTOPLAY_MODON) { sTourDone = TRUE; }
#else
    if (gGlobalTimer == LEVELS_START) { sTourDone = TRUE; }
#endif
#endif
    tour_courses(pad);
    return;
#endif
    switch_levels();
    u32 i = 0;
    while (gGlobalTimer >= sScript[i].until) { i++; }
    pad->button = sScript[i].button | (i == 0 && gGlobalTimer % 20 < 3 ? A_BUTTON : 0);
    pad->stick_x = sScript[i].x;
    pad->stick_y = sScript[i].y;
    tour_doors(pad);
    tour_courses(pad);
    test_save();
}
#endif
