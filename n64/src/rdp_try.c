/* What the RDP takes for a picture drawn some ways (N64_RDP_TRY=1 with N64_AUTOPLAY_DO=flood, on a console: Ares's takes no time):
 * in each level, the camera and Mario still, by turns as it is (A on the screen), with the opaque surfaces reading the picture
 * they're drawn over, as they did (B), without the sky (C) and without the HUD (D); the RDP's own busy counter for each ("rdp
 * try:" lines), and the triangles by their cycles and render mode ("rdp mode:"). n64/tools/icache/rdpsim.c's costs are from it. */
#ifdef N64_RDP_TRY
#include <ultra64.h>
#include <stdio.h>
#include "types.h"
#include "game/game_init.h"
#include "game/print.h"
#include "buffers/buffers.h"

enum Way { AS_IT_IS, READS, NO_SKY, NO_HUD, WAYS };
#define TURNS (2 * WAYS)
#define FRAMES 75 /* of a turn, the first 8 not counted */
static s32 sTry = -1;
extern u32 gN64RdpPipe; /* src/game/main.c, 62.5 MHz */

#define PHYSICAL(p) ((u32) (p) & 0x1FFFFFFF) /* (include/macros.h's VIRTUAL_TO_PHYSICAL is the PC's: the address as it is) */
#define UNCACHED(p) ((u32 *) (PHYSICAL(p) | 0xA0000000))
#define SKY_MODE 0x0F0A4000 /* (G_RM_OPA_SURF, as it's drawn before what has depths) */
#define MODES 48
static struct { u32 cycles, mode, tris; } sModes[MODES];
static struct { u32 *at, was, is; } sChanged[4096]; /* the lists' modes drawn another way, to set right again */
static u32 sChangedCount, sSegments[16], sBudget, sCycles, sMode;
static bool sScene; /* the scene's drawn: what's after it is the HUD */

static void triangles(u32 count) {
    for (u32 i = 0; i < MODES; i++) {
        if (sModes[i].tris != 0 && (sModes[i].cycles != sCycles || sModes[i].mode != sMode)) { continue; }
        sModes[i].cycles = sCycles, sModes[i].mode = sMode, sModes[i].tris += count;
        return;
    }
}

static bool in_a_frame_s(u32 at) { /* another frame's by the time it would be set right */
    for (u32 i = 0; i < GFX_NUM_POOLS; i++) {
        if (PHYSICAL(at) - PHYSICAL(gGfxPools[i].buffer) < sizeof(gGfxPools[i].buffer)) { return true; }
    }
    return false;
}

#define NOTHING ((u32) G_SPNOOP << 24 | 0x5C5C5C) /* a command's first word for none, and none else's: what's set right again is known by it */
/* A list's word another, to be set right again if the list isn't the frame's own. */
static void change(u32 *word, u32 is) {
    if (!in_a_frame_s((u32) word)) {
        if (sChangedCount == ARRAY_COUNT(sChanged)) { return; }
        sChanged[sChangedCount].at = word, sChanged[sChangedCount].was = *word, sChanged[sChangedCount++].is = is;
    }
    *word = is;
}

static void walk(u32 at, s32 depth) {
    u32 *cmd = UNCACHED(at);
    while (sBudget != 0 && depth < 16 && PHYSICAL(at) < 0x800000) {
        sBudget--;
        u32 w0 = cmd[0], w1 = cmd[1];
        switch (w0 >> 24) {
            case G_TRI1: case G_TRI2: case G_QUAD:
                sScene |= sMode & Z_CMP;
                if ((sTry == NO_SKY && sMode == SKY_MODE && !sScene) || (sTry == NO_HUD && sScene && !(sMode & Z_CMP))) { change(&cmd[0], NOTHING); }
                else { triangles(w0 >> 24 == G_TRI1 ? 1 : 2); }
                break;
            case G_MOVEWORD: case G_RELSEGMENT: if ((w0 >> 16 & 0xFF) == G_MW_SEGMENT) { sSegments[(w0 & 0xFFFF) / 4 & 15] = PHYSICAL(w1); } break;
            case G_SETOTHERMODE_H: if ((w0 >> 8 & 0xFF) == 32 - 20 - 2) { sCycles = w1 >> 20; } break;
            case G_SETOTHERMODE_L: case G_RDPSETOTHERMODE:
                if (w0 >> 24 == G_RDPSETOTHERMODE) { sCycles = w0 >> 20 & 3; }
                else if ((w0 & 0xFFFF) != ((32 - 3 - 29) << 8 | 28)) { break; } /* (not a render mode) */
                if (sTry == READS && (w1 & (AA_EN | FORCE_BL | IM_RD)) == AA_EN) { change(&cmd[1], w1 | IM_RD); }
                sMode = w1;
                break;
            case G_TEXRECT: case G_TEXRECTFLIP: case G_FILLRECT:
                if (sTry == NO_HUD && sScene) { change(&cmd[0], NOTHING); }
                break;
            case G_DL: {
                u32 to = w1 >> 24 >= 0x80 ? PHYSICAL(w1) : PHYSICAL(sSegments[w1 >> 24 & 15] + (w1 & 0xFFFFFF));
                if (to < 0x100000) { break; } /* (no list's: a segment that isn't set) */
                if (w0 >> 16 & 0xFF) { at = to, cmd = UNCACHED(to); continue; }
                walk(to, depth + 1);
                break;
            }
            case G_ENDDL: return;
        }
        cmd += 2;
    }
}

/* Each frame, its display list made (game_init.c). */
void n64_rdp_try_list(void *root) {
    if (sTry < 0) { return; }
    osWritebackDCacheAll();
    sBudget = 60000, sScene = false;
    walk((u32) root, 0);
}

/* A level's t-th frame. */
void n64_rdp_try(u32 t, s32 level) {
#if N64_RDP_TRY == 1
    static u32 sPipe[WAYS], sFrames[WAYS], sLastPipe;
    static const char *sLetters[WAYS] = { "A", "B", "C", "D" };
    if (t == 0) { bzero(sPipe, sizeof(sPipe)), bzero(sFrames, sizeof(sFrames)), bzero(sModes, sizeof(sModes)); }
    if (t % FRAMES == 0) {
        for (u32 i = 0; i < sChangedCount; i++) {
            if (*sChanged[i].at == sChanged[i].is) { *sChanged[i].at = sChanged[i].was; } /* (else a list kept for a while whose memory has another by now) */
        }
        sChangedCount = 0;
        sTry = t / FRAMES < TURNS ? (s32) (t / FRAMES % WAYS) : -1;
    }
    if (sTry >= 0) {
        print_text(20, 120, sLetters[sTry]);
        if (t % FRAMES > 8) { sPipe[sTry] += gN64RdpPipe >= sLastPipe ? gN64RdpPipe - sLastPipe : gN64RdpPipe, sFrames[sTry]++; }
        sLastPipe = gN64RdpPipe;
    }
    if (t != TURNS * FRAMES) { return; }
    for (u32 i = 0; i < WAYS; i++) { printf("rdp try: level %d, %s: pipe %u us, of %u frames\n", level, sLetters[i], sPipe[i] / sFrames[i] * 2 / 125, sFrames[i]); }
    for (u32 i = 0; i < MODES && sModes[i].tris != 0; i++) {
        printf("rdp mode: level %d: cycles %u mode %08x: %u triangles a frame\n", level, sModes[i].cycles + 1, sModes[i].mode, sModes[i].tris / (TURNS * FRAMES));
    }
#endif
}
#endif
