/* A mod's HUD drawn from the lists its elements made before. A mod draws its HUD anew each frame, and most of it is as it
 * was: the same words in the same place, the same box behind them. Each text, box and picture took some 100 microseconds
 * to be made commands again, a round of Flood's 36 of them. So one that's been drawn the same a few frames running
 * (whatever its commands come from is its key: djui_hud_utils.c's djui_hud_again) has them kept, with the matrices and
 * vertices of the frame's pool they point to, and is a call of that list from then on. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "game/game_init.h"
#include "PR/R4300.h"
#include "hud_kept.h"

#define ELEMENTS 64
#define PLACES 4    /* any of which an element may be in */
#define SAME 2      /* frames drawn the same before it's kept: what moves never is */
#define LETTERS 3   /* it was too big with its lines' textures (n64/src/djui_gfx.c's): it's kept a letter at a time, if it can be */
#define NEVER 0xFF  /* it can't be */
#define MOST 0xC00  /* bytes */
#define LEFT 0x9000 /* the heap's bytes left to the game and Lua: with fewer, no more are kept (n64/src/lua_code.c's, whose copies
                     * else have all that's over it) */
#define READ 10     /* frames the RSP may still be reading one */
#define UNUSED_FOR 30 /* frames, then it goes */

static struct Element {
    u32 key[N64_HUD_KEY];
    Gfx *list;
    u32 frame; /* the last it was drawn in */
    u8 times, cellCount, cells[N64_CELLS_DRAWN];
    struct N64TextEnd end; /* after it */
} sElements[ELEMENTS];
static struct { void *list; u32 frame; } sGone[2 * ELEMENTS]; /* lists the RSP may still be reading */
static u32 sLists, sGoneCount; /* those kept, and those: together no more than there's room for in sGone */
static u32 sFrame;
static struct Element *sNow; /* being drawn, its commands from sFrom, what they point to down from sPool */
static Gfx *sFrom;
static u8 *sPool;
struct N64CellsDrawn gN64CellsDrawn;
bool gN64HudWhole, gN64HudStays;

void n64_hud_let_go(Gfx *list) {
    if (list == NULL) { return; }
    u32 i = 0;
    while (sGone[i].list != NULL) { i++; }
    sGone[i].list = list;
    sGone[i].frame = sFrame;
    sLists--;
    sGoneCount++;
}

static void let_go(struct Element *e) {
    e->times = 0;
    n64_hud_let_go(e->list);
    e->list = NULL;
}

void n64_hud_kept_update(void) {
    sFrame++;
    struct Element *e = &sElements[sFrame % ELEMENTS];
    if (e->list != NULL && sFrame - e->frame > UNUSED_FOR) { let_go(e); }
    for (u32 i = 0; sGoneCount != 0 && i < ARRAY_COUNT(sGone); i++) {
        if (sGone[i].list == NULL || sFrame - sGone[i].frame <= READ) { continue; }
        free(sGone[i].list);
        sGone[i].list = NULL;
        sGoneCount--;
    }
}

bool n64_hud_again(const u32 *key, u32 what, struct N64TextEnd *end) {
    if (gN64HudWhole) { return n64_hud_none(); }
    gN64HudStays = false;
    u32 at = (key[0] * 0x9E3779B1 ^ key[1] * 0x85EBCA77 ^ key[2] * 0xC2B2AE3D ^ what * 0x27D4EB2F) >> 26;
    struct Element *e = &sElements[at];
    for (u32 i = 0; i < PLACES; i++) {
        struct Element *x = &sElements[at ^ i];
        u32 k = 0;
        while (k < N64_HUD_KEY && x->key[k] == key[k]) { k++; }
        if (k < N64_HUD_KEY) {
            if (x->frame < e->frame) { e = x; } /* the one drawn longest ago */
            continue;
        }
        if (sFrame - x->frame > 1) { let_go(x); } /* (not since: its textures may have gone) */
        x->frame = sFrame;
        if (x->list != NULL) {
            gSPDisplayList(gDisplayListHead++, x->list);
            for (k = 0; k < x->cellCount; k++) { n64_mod_texture_drawn(x->cells[k]); }
            if (end != NULL) { *end = x->end; }
            sNow = NULL;
            return true;
        }
        if (x->times < SAME) { x->times++; }
        gN64HudStays = x->times == SAME;
        sNow = x;
        sFrom = gDisplayListHead;
        sPool = gGfxPoolEnd;
        gN64CellsDrawn.count = 0;
        return false;
    }
    if (sFrame - e->frame <= 1) { return n64_hud_none(); } /* (all are drawn in each frame: what's never the same twice doesn't put one out) */
    let_go(e);
    for (u32 k = 0; k < N64_HUD_KEY; k++) { e->key[k] = key[k]; }
    e->frame = sFrame;
    sNow = NULL;
    return false;
}

#ifdef N64_AUTOPLAY
/* the heap that the lists have: a popup's goes up to 104 frames after it */
u32 n64_hud_lists(void) {
    u32 bytes = 0;
    for (u32 i = 0; i < ELEMENTS; i++) {
        if (sElements[i].list != NULL) { bytes += ((u32 *) sElements[i].list)[-4]; } /* (its block's size: n64/src/libc.c) */
    }
    for (u32 i = 0; i < ARRAY_COUNT(sGone); i++) {
        if (sGone[i].list != NULL) { bytes += ((u32 *) sGone[i].list)[-4]; }
    }
    return bytes;
}
#endif

bool n64_hud_none(void) {
    gN64HudStays = gN64HudWhole;
    sNow = NULL;
    return false;
}

Gfx *n64_hud_keep(const Gfx *from, const u8 *poolEnd, u32 most) {
    extern u8 _heapStart[], _heapEnd[];
    extern u32 gHeapUsed; /* n64/src/libc.c */
    u8 *pool = (u8 *) ((u32) gGfxPoolEnd & ~15);
    u32 commands = (u8 *) gDisplayListHead - (u8 *) from, start = (commands + sizeof(Gfx) + 15) & ~15, pointed = poolEnd - pool;
    if (start + pointed > most || sLists + sGoneCount == ARRAY_COUNT(sGone) || _heapEnd - _heapStart - gHeapUsed < LEFT) { return NULL; }
    u8 *block = malloc(start + pointed);
    if (block == NULL) { return NULL; }
    memcpy(block, n64_read_back(from, commands), commands);
    memcpy(block + start, n64_read_back(pool, pointed), pointed); /* (matrices were written past the cache) */
    Gfx *g = (Gfx *) block;
    for (; (u8 *) g < block + commands; g++) {
        u8 command = g->words.w0 >> 24;
        if ((command == (u8) G_VTX || command == (u8) G_MTX || command == (u8) G_DL || command == (u8) G_MOVEMEM || command == (u8) G_SETTIMG)
            && K0_TO_PHYS(g->words.w1) - K0_TO_PHYS(pool) < pointed) {
            g->words.w1 += block + start - pool;
        }
    }
    gSPEndDisplayList(g);
    osWritebackDCache(block, start + pointed);
    sLists++;
    return (Gfx *) block;
}

void n64_hud_drawn(void) {
    struct Element *e = sNow;
    gN64HudStays = false;
    sNow = NULL;
    if (e == NULL || (e->times != SAME && e->times != LETTERS)) { return; }
    e->times = e->times == SAME ? LETTERS : NEVER; /* (if it isn't now) */
    if (gN64CellsDrawn.count > N64_CELLS_DRAWN) { return; }
    e->list = n64_hud_keep(sFrom, sPool, MOST);
    e->cellCount = gN64CellsDrawn.count;
    memcpy(e->cells, gN64CellsDrawn.cells, sizeof(e->cells));
    e->end = gN64TextEnd;
}
