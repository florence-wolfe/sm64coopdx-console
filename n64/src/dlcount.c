/* What each frame's display list gives the RSP, for the benchmark against vanilla (PORT.md; vanilla's build
 * has this file too, through n64/bench/vanilla.patch): every 4th frame, its commands by kind and the bytes
 * it loads into TMEM, in the log every 60 frames ("dl:" lines); and the lists the master list calls (each
 * object's and the level's), with what they change of the RSP's and RDP's state, the most at each level's
 * end ("dl top:" lines, the list's address as the display list has it). N64_DLCOUNT=1 (n64/Makefile).
 * Plain C89, for vanilla's IDO. */
#ifdef N64_DLCOUNT
#include <ultra64.h>
#include "types.h"
#include "game/area.h"
#include "game/game_init.h"
#include "object_constants.h"
#include "engine/graph_node.h"
#include "game/object_list_processor.h"
#include "game/memory.h"
#ifdef DLCOUNT_VANILLA
void bench_printf(const char *fmt, ...);
#define dl_printf bench_printf
#else
#include <stdio.h>
#define dl_printf printf
#endif

enum DlCount {
    C_COMMANDS, C_VERTICES, C_VTX, C_TRIS, C_MTX, C_POPMTX, C_MOVEMEM, C_CALLS,
    C_TEXTURE, C_OTHERMODE, C_GEOMETRY, C_COMBINE, C_LOADS, C_TMEM_BYTES, C_SETTILE, C_PIPESYNC, C_COLORS,
    C_MOVEWORD, C_COUNT
};
static u32 sWindow[C_COUNT];
static u32 sWindowFrames;

/* The master list's calls: each list's state changes (texture, render and geometry mode, combiner),
 * triangles, texture loads and calls, over a level. The root's own commands are list 1. */
#define TOP_SIZE 512
struct TopList {
    u32 dl, state, tris, loads, calls;
};
static struct TopList sTop[TOP_SIZE];
static u32 sTopFrames;
static s16 sTopLevel = -1;

static u32 sSegments[16];
static u32 sTexelHalves; /* the texture image's bytes a texel, times 2 */
static u32 sBudget;      /* commands left this frame: a garbage list stops */

static struct TopList *top_entry(u32 dl) {
    u32 i = (dl >> 3) % TOP_SIZE;
    u32 n;
    for (n = 0; n < TOP_SIZE; n++) {
        if (sTop[i].dl == dl || sTop[i].dl == 0) {
            sTop[i].dl = dl;
            return &sTop[i];
        }
        i = (i + 1) % TOP_SIZE;
    }
    return &sTop[0];
}

static u32 segment_phys(u32 addr) {
    return (sSegments[(addr >> 24) & 0xF] + (addr & 0x00FFFFFF)) & 0x1FFFFFFF;
}

static void walk(u32 phys, s32 depth, struct TopList *top) {
    u32 *cmd = (u32 *) (phys | 0x80000000);
    u32 w0, w1, op, n, target;
    struct TopList *called;
    if (phys >= 0x800000 || depth > 16) {
        return;
    }
    while (sBudget != 0) {
        sBudget--;
        w0 = cmd[0];
        w1 = cmd[1];
        cmd += 2;
        op = w0 >> 24;
        sWindow[C_COMMANDS]++;
        switch (op) {
            case 0x01: sWindow[C_MTX]++; break;
            case 0x03: sWindow[C_MOVEMEM]++; break;
            case 0x04:
                n = ((w0 >> 20) & 0xF) + 1;
                sWindow[C_VTX]++;
                sWindow[C_VERTICES] += n;
                break;
            case 0x06:
                sWindow[C_CALLS]++;
                target = segment_phys(w1);
                called = top;
                if (depth == 0) {
                    called = top_entry(w1);
                    called->calls++;
                }
                if ((w0 >> 16) & 0xFF) { /* a branch: this list goes on there */
                    if (target >= 0x800000) {
                        return;
                    }
                    cmd = (u32 *) (target | 0x80000000);
                    top = called;
                } else {
                    walk(target, depth + 1, called);
                }
                break;
            case 0xB8: return;
            case 0xBF: sWindow[C_TRIS]++; top->tris++; break;
            case 0xBD: sWindow[C_POPMTX]++; break;
            case 0xBC:
                sWindow[C_MOVEWORD]++;
                if ((w0 & 0xFF) == 6) {
                    sSegments[(((w0 >> 8) & 0xFFFF) / 4) & 0xF] = w1 & 0x1FFFFFFF;
                }
                break;
            case 0xBB: sWindow[C_TEXTURE]++; top->state++; break;
            case 0xBA: case 0xB9: sWindow[C_OTHERMODE]++; top->state++; break;
            case 0xB7: case 0xB6: sWindow[C_GEOMETRY]++; top->state++; break;
            case 0xFC: sWindow[C_COMBINE]++; top->state++; break;
            case 0xFD: sTexelHalves = 1 << ((w0 >> 19) & 3); break;
            case 0xF3: /* load block: its texels */
                sWindow[C_LOADS]++;
                top->loads++;
                sWindow[C_TMEM_BYTES] += (((w1 >> 12) & 0xFFF) + 1) * sTexelHalves / 2;
                break;
            case 0xF4: /* load tile: its rectangle, in 10.2 */
                sWindow[C_LOADS]++;
                top->loads++;
                sWindow[C_TMEM_BYTES] += ((((w1 >> 12) & 0xFFF) - ((w0 >> 12) & 0xFFF)) / 4 + 1)
                                         * (((w1 & 0xFFF) - (w0 & 0xFFF)) / 4 + 1) * sTexelHalves / 2;
                break;
            case 0xF0: /* load TLUT: its colors */
                sWindow[C_LOADS]++;
                top->loads++;
                sWindow[C_TMEM_BYTES] += (((w1 >> 14) & 0x3FF) + 1) * 2;
                break;
            case 0xF5: sWindow[C_SETTILE]++; break;
            case 0xE7: sWindow[C_PIPESYNC]++; break;
            case 0xF7: case 0xF8: case 0xF9: case 0xFA: case 0xFB: sWindow[C_COLORS]++; break;
        }
    }
}

/* the level's lists with the most triangles, 30 of them */
static void report_tris(void) {
    u32 shown, best, i;
    static u8 sShown[TOP_SIZE];
    bzero(sShown, sizeof(sShown));
    for (shown = 0; shown < 30; shown++) {
        best = TOP_SIZE;
        for (i = 0; i < TOP_SIZE; i++) {
            if (sTop[i].dl != 0 && !sShown[i] && (best == TOP_SIZE || sTop[i].tris > sTop[best].tris)) {
                best = i;
            }
        }
        if (best == TOP_SIZE || sTop[best].tris == 0) {
            break;
        }
        dl_printf("dl tris: list %u: tris %u, calls %u, state %u, loads %u\n", sTop[best].dl, sTop[best].tris,
                  sTop[best].calls, sTop[best].state, sTop[best].loads);
        sShown[best] = TRUE;
    }
}

/* the level's lists that changed the most state: 20 of them, the rest summed */
static void report_top(void) {
    u32 shown, best, i, restState = 0, restCalls = 0;
    if (sTopFrames == 0) {
        return;
    }
    dl_printf("dl top: level %d, %u frames counted\n", sTopLevel, sTopFrames);
    report_tris();
    for (shown = 0; shown < 20; shown++) {
        best = TOP_SIZE;
        for (i = 0; i < TOP_SIZE; i++) {
            if (sTop[i].dl != 0 && (best == TOP_SIZE || sTop[i].state > sTop[best].state)) {
                best = i;
            }
        }
        if (best == TOP_SIZE) {
            break;
        }
        dl_printf("dl top: list %u: state %u, tris %u, loads %u, calls %u\n", sTop[best].dl, sTop[best].state,
                  sTop[best].tris, sTop[best].loads, sTop[best].calls);
        sTop[best].dl = 0;
    }
    for (i = 0; i < TOP_SIZE; i++) {
        if (sTop[i].dl != 0) {
            restState += sTop[i].state;
            restCalls += sTop[i].calls;
        }
        sTop[i].dl = sTop[i].state = sTop[i].tris = sTop[i].loads = sTop[i].calls = 0;
    }
    dl_printf("dl top: the rest: state %u, calls %u\n", restState, restCalls);
}

/* The level's objects about 300 frames in, by behavior: how many, how many drawn (GRAPH_RENDER_ACTIVE), and
 * how many far away (ACTIVE_FLAG_FAR_AWAY), so the builds' objects compare ("objs:" lines; vanilla's behaviors
 * are segment 0x13's, whose base the first line gives). */
#define CENSUS_SIZE 128
static void census(void) {
    static u32 sBehavior[CENSUS_SIZE], sCount[CENSUS_SIZE], sDrawn[CENSUS_SIZE], sFar[CENSUS_SIZE];
    s32 list, i;
    u32 kinds = 0;
    struct ObjectNode *head, *node;
    struct Object *obj;
    for (list = 0; list < NUM_OBJ_LISTS; list++) {
        head = &gObjectLists[list];
        for (node = head->next; node != head; node = node->next) {
            obj = (struct Object *) node;
            for (i = 0; i < (s32) kinds && sBehavior[i] != (u32) obj->behavior; i++) {
            }
            if (i == (s32) kinds) {
                if (kinds == CENSUS_SIZE) {
                    continue;
                }
                sBehavior[kinds] = (u32) obj->behavior;
                sCount[kinds] = sDrawn[kinds] = sFar[kinds] = 0;
                kinds++;
            }
            sCount[i]++;
            sDrawn[i] += (obj->header.gfx.node.flags & GRAPH_RENDER_ACTIVE) != 0;
            sFar[i] += (obj->activeFlags & ACTIVE_FLAG_FAR_AWAY) != 0;
        }
    }
    dl_printf("objs: level %d, frame %u, behaviors' segment base %u\n", gCurrLevelNum, gGlobalTimer,
              (u32) segmented_to_virtual((const void *) 0x13000000));
    for (i = 0; i < (s32) kinds; i++) {
        dl_printf("objs: bhv %u: %u, drawn %u, far %u\n", sBehavior[i], sCount[i], sDrawn[i], sFar[i]);
    }
}

/* Each frame, its display list done (gGfxPool's, from its start). */
void dlcount_frame(void *root) {
    if (gCurrLevelNum != sTopLevel) {
        report_top();
        sTopFrames = 0;
        sTopLevel = gCurrLevelNum;
    }
    if (gGlobalTimer % 4 != 0) {
        return;
    }
    bzero(sSegments, sizeof(sSegments));
    sTexelHalves = 4;
    sBudget = 200000;
    /* (commands and matrices are written past the data cache: nothing of it older than they are) */
    for (u32 line = 0x80000000; line < 0x80002000; line += 16) { __asm__ volatile("cache 0x01, 0(%0)" : : "r"(line)); }
    walk((u32) root & 0x1FFFFFFF, 0, top_entry(1));
    sWindowFrames++;
    sTopFrames++;
    if (sTopFrames == 75) {
        census();
    }
}

/* Every 60 frames (n64/src/frame.c), the counted frames' averages. */
void dlcount_report(void) {
    u32 f = sWindowFrames, i;
    if (f == 0) {
        return;
    }
    dl_printf("dl: per frame: commands %u, vertices %u, vtx %u, tris %u, mtx %u, popmtx %u, movemem %u, calls %u; "
              "level %d\n", sWindow[C_COMMANDS] / f, sWindow[C_VERTICES] / f, sWindow[C_VTX] / f, sWindow[C_TRIS] / f,
              sWindow[C_MTX] / f, sWindow[C_POPMTX] / f, sWindow[C_MOVEMEM] / f, sWindow[C_CALLS] / f, gCurrLevelNum);
    dl_printf("dl: per frame: texture %u, othermode %u, geometry %u, combine %u, loads %u, tmem bytes %u, settile %u, "
              "pipesync %u, colors %u, moveword %u\n", sWindow[C_TEXTURE] / f, sWindow[C_OTHERMODE] / f,
              sWindow[C_GEOMETRY] / f, sWindow[C_COMBINE] / f, sWindow[C_LOADS] / f, sWindow[C_TMEM_BYTES] / f,
              sWindow[C_SETTILE] / f, sWindow[C_PIPESYNC] / f, sWindow[C_COLORS] / f, sWindow[C_MOVEWORD] / f);
    for (i = 0; i < C_COUNT; i++) {
        sWindow[i] = 0;
    }
    sWindowFrames = 0;
}
#endif
