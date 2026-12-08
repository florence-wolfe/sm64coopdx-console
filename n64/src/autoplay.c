/* A test build's controller (N64_AUTOPLAY=1, n64/Makefile): controller 1's input from a script, for
 * checking in an emulator that the game plays. */
#ifdef N64_AUTOPLAY
#include <ultra64.h>
#include <stdio.h>
#include "types.h"
#include "level_table.h"
#include "object_fields.h"
#include "sm64.h"
#include "behavior_data.h"
#include "engine/math_util.h"
#include "game/level_update.h"
#include "game/area.h"
#include "game/camera.h"
#include "game/ingame_menu.h"
#include "game/mario.h"
#include "game/object_helpers.h"
#include "game/object_list_processor.h"

extern u32 gGlobalTimer;
extern u32 gHeapUsed;

static const struct { u32 until; u16 button; s8 x, y; } sScript[] = {
    { 3000, 0, 0, 0 },          /* the intro and its dialogs: A every 20 frames (below) */
    { 3030, 0, 0, -80 },        /* run toward the camera, then stand facing it */
    { 3290, 0, 0, 0 },
    { 0xFFFFFFFF, 0, 0, 0 },
};

/* After the script: into the castle, a walk through each of its doors (below), then through the castle's
 * front door and back every 300 frames, as a door does it (level_trigger_warp with the door's warp node,
 * 0, both ways), fades and all. */
#define TOUR_START 3450
#define DOOR_FRAMES 240
#define MAX_DOORS 40
#define AWAY 0xFFFFFFFF
static bool sTourDone;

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
    if (gGlobalTimer == 3300 || (sTourDone && gGlobalTimer % 300 == 0)) { door_warp(0); }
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

void n64_autoplay(OSContPad *pad) {
    switch_levels();
    u32 i = 0;
    while (gGlobalTimer >= sScript[i].until) { i++; }
    pad->button = sScript[i].button | (i == 0 && gGlobalTimer % 20 < 3 ? A_BUTTON : 0);
    pad->stick_x = sScript[i].x;
    pad->stick_y = sScript[i].y;
    tour_doors(pad);
}
#endif
