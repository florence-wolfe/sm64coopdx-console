/* A test build's controller (N64_AUTOPLAY=1, n64/Makefile): controller 1's input from a script, for
 * checking in an emulator that the game plays. */
#ifdef N64_AUTOPLAY
#include <ultra64.h>
#include "types.h"

extern u32 gGlobalTimer;

static const struct { u32 until; u16 button; s8 x, y; } sScript[] = {
    { 1200, 0, 0, 0 },          /* the intro: A every 20 frames (below) */
    { 1290, 0, 0, 80 },         /* run forward */
    { 1296, A_BUTTON, 0, 80 },  /* jump */
    { 1350, 0, 0, 80 },
    { 1356, A_BUTTON, 40, 80 },
    { 1450, 0, 60, 60 },
    { 0xFFFFFFFF, 0, 0, 0 },
};

void n64_autoplay(OSContPad *pad) {
    u32 i = 0;
    while (gGlobalTimer >= sScript[i].until) { i++; }
    pad->button = sScript[i].button | (i == 0 && gGlobalTimer % 20 < 3 ? A_BUTTON : 0);
    pad->stick_x = sScript[i].x;
    pad->stick_y = sScript[i].y;
}
#endif
