/* A test build's controller (N64_AUTOPLAY=1, n64/Makefile): controller 1's input from a script, for
 * checking in an emulator that the game plays. */
#ifdef N64_AUTOPLAY
#include <ultra64.h>
#include <stdio.h>
#include "types.h"
#include "level_table.h"
#include "object_fields.h"
#include "game/level_update.h"
#include "game/area.h"

extern u32 gGlobalTimer;

static const struct { u32 until; u16 button; s8 x, y; } sScript[] = {
    { 3000, 0, 0, 0 },          /* the intro and its dialogs: A every 20 frames (below) */
    { 3090, 0, 0, 80 },         /* run forward */
    { 3096, A_BUTTON, 0, 80 },  /* jump */
    { 3150, 0, 0, 80 },
    { 3156, A_BUTTON, 40, 80 },
    { 3250, 0, 60, 60 },
    { 0xFFFFFFFF, 0, 0, 0 },
};

/* After the script: through the castle's front door and back every 300 frames, as a door does it
 * (level_trigger_warp with the door's warp node, 0, both ways), fades and all. */
static void switch_levels(void) {
    static struct Object sDoor; /* a stand-in for the door Mario used: its parameters name the node */
    static u32 sSwitches;
    if (gGlobalTimer >= 3300 && gGlobalTimer % 300 == 0) {
        extern u32 gHeapUsed;
        sDoor.oBehParams = 0;
        gMarioStates[0].usedObj = &sDoor;
        level_trigger_warp(&gMarioStates[0], WARP_OP_WARP_DOOR);
        printf("autoplay: door %u from level %d, frame %u, heap %u\n", ++sSwitches, gCurrLevelNum, gGlobalTimer,
               gHeapUsed);
    }
}

void n64_autoplay(OSContPad *pad) {
    switch_levels();
    u32 i = 0;
    while (gGlobalTimer >= sScript[i].until) { i++; }
    pad->button = sScript[i].button | (i == 0 && gGlobalTimer % 20 < 3 ? A_BUTTON : 0);
    pad->stick_x = sScript[i].x;
    pad->stick_y = sScript[i].y;
}
#endif
