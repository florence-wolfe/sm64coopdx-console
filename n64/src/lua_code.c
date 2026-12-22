/* A mod's compiled functions that run often, kept in RAM side by side. Its code is paged in from the cartridge by 4 KB
 * (n64/src/paging.c), and those a frame runs are few of each page's: Flood's 51, 90 KB, lay on 53 pages, more than are
 * kept, so each was copied again each frame. A function's code can be run anywhere (its jumps are relative, what it
 * calls and reads by address: n64/lua/laot.h), and is run by its prototype's pointer (luaV_execute). So one that's run
 * in a few frames is copied to a block of the heap's, and its prototype's pointer is to there; as they fill, those not
 * run for a while go back to the cartridge's. Only between frames: none is running then. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "lprefix.h"
#include "lua.h"
#include "lobject.h"
#include "lstate.h"
#include "game/main.h"
#include "pc/lua/smlua.h"
#include "lua_host.h"

#define BLOCK 0x4000  /* bytes: what the heap's asked for at a time */
#define BLOCKS 12     /* at most */
#define MOST 0x3000   /* a function's bytes: a script's main one can be 90 KB, and runs once */
#define FUNCTIONS 256
#define OFTEN 3       /* frames it has run in */
#define COLD 90       /* frames it hasn't */
#define LEFT 0x8000   /* the heap's bytes left to the game and Lua: with fewer, a block is given back */

u16 gN64LuaFrame = 1; /* (a prototype's 0: never) */
u32 gN64LuaCodeHeap; /* the bytes of the heap the blocks take, which it can have back (n64/src/libc.c) */
static u8 *sBlocks[BLOCKS];
static u32 sUsed[BLOCKS];
static struct Kept { Proto *p; lua_AotFunction home; u32 at; u16 size; u8 block; } sKept[FUNCTIONS];
static u32 sKeptCount;
static Proto *sRan[128]; /* this frame, from the cartridge */
static u32 sRanCount;
static bool sTaking; /* a block's being asked for: none is given back for it */
static u16 sTryAgain; /* frames until one is again, the heap having had the bytes but not side by side */

#ifdef N64_AUTOPLAY
u32 gN64LuaCodeAsk; /* a test's (n64/src/autoplay.c): the bytes the next one kept here asks the heap for, as it runs; 1: it had */
#endif

/* From luaV_execute, a function's first run in a frame */
void n64_lua_code_ran(Proto *p) {
#ifdef N64_AUTOPLAY
    if (gN64LuaCodeAsk > 1 && p->aotkept != 0) {
        void *asked = malloc(gN64LuaCodeAsk);
        gN64LuaCodeAsk = asked != NULL && p->aotkept != 0;
        free(asked);
    }
#endif
    p->aotframe = gN64LuaFrame;
    if (p->aotkept == 0 && p->aotsize != 0 && p->aotsize <= MOST && sRanCount < ARRAY_COUNT(sRan)) { sRan[sRanCount++] = p; }
}

/* From luaF_freeproto */
void n64_lua_code_forget(Proto *p) {
    if (p->aotkept != 0) { sKept[p->aotkept - 1].p = NULL; }
    for (u32 i = 0; i < sRanCount; i++) {
        if (sRan[i] == p) { sRan[i] = NULL; }
    }
}

static bool cold(const struct Kept *k) {
    return k->p == NULL || (u16) (gN64LuaFrame - k->p->aotframe) > COLD;
}

/* Block `b` with its cold ones gone, the others moved together */
static void clean(u32 b) {
    u32 to = 0;
    for (u32 from = 0; from < sUsed[b];) {
        u32 i = 0; /* the one at `from` */
        while (sKept[i].block != b || sKept[i].at != from || sKept[i].size == 0) { i++; }
        struct Kept *k = &sKept[i];
        from += k->size;
        if (cold(k)) {
            if (k->p != NULL) {
                k->p->aot = k->home;
                k->p->aotkept = 0;
                k->p->aotheat = 0;
            }
            k->p = NULL;
            k->size = 0; /* its place free */
            continue;
        }
        if (k->at != to) {
            memmove(sBlocks[b] + to, sBlocks[b] + k->at, k->size);
            k->at = to;
            k->p->aot = (lua_AotFunction) (sBlocks[b] + to);
        }
        to += k->size;
    }
    sUsed[b] = to;
    osWritebackDCache(sBlocks[b], BLOCK);
    osInvalICache(sBlocks[b], BLOCK);
}

static u32 heap_left(void) {
    extern u8 _heapStart[], _heapEnd[];
    extern u32 gHeapUsed; /* n64/src/libc.c */
    return _heapEnd - _heapStart - gHeapUsed;
}

/* A block with room for `size` bytes, or BLOCKS */
static u32 room(u32 size) {
    for (u32 b = 0; b < BLOCKS; b++) {
        if (sBlocks[b] != NULL && BLOCK - sUsed[b] >= size) { return b; }
    }
    for (u32 b = 0; b < BLOCKS; b++) {
        if (sBlocks[b] != NULL || heap_left() < 2 * BLOCK + LEFT) { continue; } /* (one more than it takes) */
        if (sTryAgain != 0) { break; }
        sUsed[b] = 0;
        gN64LuaCodeHeap += BLOCK;
        sTaking = true;
        sBlocks[b] = malloc(BLOCK);
        sTaking = false;
        if (sBlocks[b] != NULL) { return b; }
        gN64LuaCodeHeap -= BLOCK;
        sTryAgain = COLD;
    }
    for (u32 b = 0; b < BLOCKS; b++) {
        if (sBlocks[b] == NULL) { continue; }
        u32 free = BLOCK - sUsed[b];
        for (u32 i = 0; i < sKeptCount; i++) {
            if (sKept[i].size != 0 && sKept[i].block == b && cold(&sKept[i])) { free += sKept[i].size; }
        }
        if (free >= size) {
            clean(b);
            return b;
        }
    }
    return BLOCKS;
}

static void keep(Proto *p) {
    u32 size = (p->aotsize + 31) & ~31, i = 0; /* (the instruction cache's lines) */
    while (i < sKeptCount && sKept[i].size != 0) { i++; }
    u32 b = i < FUNCTIONS ? room(size) : BLOCKS;
    if (b == BLOCKS) { return; }
    while (i > 0 && sKept[i - 1].size == 0) { i--; } /* (a clean may have freed places) */
    if (i == sKeptCount) { sKeptCount++; }
    u8 *to = sBlocks[b] + sUsed[b];
    sKept[i] = (struct Kept) { .p = p, .home = p->aot, .at = sUsed[b], .size = size, .block = b };
    sUsed[b] += size;
    memcpy(to, (const void *) p->aot, p->aotsize); /* paged in, its addresses made right */
    osWritebackDCache(to, size);
    osInvalICache(to, size);
    p->aot = (lua_AotFunction) to;
    p->aotkept = i + 1;
}

/* Block `b` back to the heap, its functions' code the cartridge's again */
static void give_back(u32 b) {
    for (u32 i = 0; i < sKeptCount; i++) {
        struct Kept *k = &sKept[i];
        if (k->size == 0 || k->block != b) { continue; }
        if (k->p != NULL) {
            k->p->aot = k->home;
            k->p->aotkept = 0;
            k->p->aotheat = 0;
        }
        k->p = NULL;
        k->size = 0;
    }
    free(sBlocks[b]);
    sBlocks[b] = NULL;
    sUsed[b] = 0;
    gN64LuaCodeHeap -= BLOCK;
}

/* each frame, none of Lua's functions running */
void n64_lua_code_update(void) {
    if (sTryAgain != 0) { sTryAgain--; }
    for (u32 b = BLOCKS; b-- > 0 && heap_left() < LEFT;) {
        if (sBlocks[b] != NULL) { give_back(b); }
    }
    for (u32 i = 0; i < sRanCount; i++) {
        Proto *p = sRan[i];
        if (p == NULL || p->aotkept != 0) { continue; }
        if (++p->aotheat >= OFTEN) {
            p->aotheat = 0; /* (with no room, tried again in as many) */
            keep(p);
        }
    }
    sRanCount = 0;
    if (++gN64LuaFrame == 0) { gN64LuaFrame = 1; }
}

/* Whether one of block `b`'s functions is running: each that is has its call in Lua's list of them (one that calls
 * another last too: n64/lua/lvm.c's luaV_execute) */
static bool running(u32 b) {
    for (CallInfo *ci = gLuaState->ci; ci != NULL; ci = ci->previous) {
        if (!isLua(ci)) { continue; }
        u16 kept = clLvalue(ci->func)->p->aotkept;
        if (kept != 0 && sKept[kept - 1].block == b) { return true; }
    }
    return false;
}

/* The game or Lua has no room for something (n64/src/libc.c's malloc, which asks until there is or this has none): these
 * are only copies, a block given back at a time. FALSE: none but those that are running (or it's another thread's
 * asking). They're made again as they run, once there's room */
int n64_lua_code_release(void) {
    if (sTaking || gLuaState == NULL || osGetThreadPri(NULL) != osGetThreadPri(&gGameLoopThread)) { return false; }
    for (u32 b = 0; b < BLOCKS; b++) {
        if (sBlocks[b] == NULL || running(b)) { continue; }
        give_back(b);
        printf("lua: a block of its functions' copies given up\n");
        return true;
    }
    return false;
}

/* Lua's closed, and its prototypes with it */
void n64_lua_code_stop(void) {
    for (u32 b = 0; b < BLOCKS; b++) {
        free(sBlocks[b]);
        sBlocks[b] = NULL;
        sUsed[b] = 0;
    }
    gN64LuaCodeHeap = 0;
    sKeptCount = sRanCount = 0;
}

void n64_lua_code_log(void) {
    u32 blocks = 0, bytes = 0, functions = 0;
    for (u32 b = 0; b < BLOCKS; b++) { blocks += sBlocks[b] != NULL, bytes += sUsed[b]; }
    for (u32 i = 0; i < sKeptCount; i++) { functions += sKept[i].size != 0; }
    printf("lua: %u functions in RAM, %u bytes, %u blocks\n", functions, bytes, blocks);
}
