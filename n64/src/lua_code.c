/* A mod's compiled functions that run often, kept in RAM side by side. Its code is paged in from the cartridge by 4 KB
 * (n64/src/paging.c), and those a frame runs are few of each page's: Flood's 51, 90 KB, lay on 53 pages, more than are
 * kept, so each was copied again each frame. A function's code can be run anywhere (its jumps are relative, what it
 * calls and reads by address: n64/lua/laot.h), and is run by its prototype's pointer (luaV_execute). So one that's run
 * in a few frames is copied to the heap, and its prototype's pointer is to there; one not run for a while, and those the
 * heap has no room for, go back to the cartridge's. Only between frames, when none is running, but for a lack of room.
 * (Each in a piece of the heap of its own size: in blocks of 16 KB, side by side, the heap of a round's host, in pieces of
 * 4 KB by then, had no room for them, and it copied 50 pages a frame from the cartridge.) */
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
#include "lfunc.h"
#include "game/main.h"
#include "pc/lua/smlua.h"
#include "lua_host.h"
#include "apart.h"

#define MOST 0x3000   /* a function's bytes: a script's main one can be 90 KB, and runs once */
#define MOST_KEPT 0x30000 /* bytes, all of them */
#define FUNCTIONS 256
#define OFTEN 3       /* frames it has run in */
#define AGAIN 64      /* and with no room for it then, until it's tried again */
#define COLD 90       /* frames it hasn't */
#define LEFT 0x8000   /* the heap's bytes left to the game and Lua: with fewer, some are given back */
#define ROOM 0x3000   /* and past those, with fewer than which no more are made: or one would come as another goes */
#define LINE 32       /* the instruction cache's: each copy starts on one */

u16 gN64LuaFrame = 1; /* (a prototype's 0: never) */
u32 gN64LuaCodeHeap; /* the bytes of the heap they take, which it can have back (n64/src/libc.c) */
static struct Kept { Proto *p; lua_AotFunction home; u8 *block; u32 size; } sKept[FUNCTIONS]; /* (block NULL: none) */
static u32 sKeptCount;
static Proto *sRan[128]; /* this frame, from the cartridge */
static u32 sRanCount;
static Proto *sWarm[192]; /* to be kept before they've run (n64_lua_code_warm) */
static u32 sWarmCount;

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

/* Copy `i` back to the heap, its function's code the cartridge's again */
static void give_back(u32 i) {
    struct Kept *k = &sKept[i];
    k->p->aot = k->home;
    k->p->aotkept = 0;
    k->p->aotheat = 0;
    free(k->block);
    gN64LuaCodeHeap -= k->size;
    *k = (struct Kept) { 0 };
}

/* A function's code in the cartridge, by which it's known (whichever of its forms is run) */
lua_AotFunction n64_lua_code_home(Proto *p) {
    const lua_AotTyped *typed = aotstringsof(p->k)->typed;
    if (typed != NULL) { return typed->functions[p->aotnumber]; }
    return p->aotkept != 0 ? sKept[p->aotkept - 1].home : p->aot;
}

/* A function's typed code took for granted too often what isn't so (n64/lua/lvm.c's luaV_aotbail): its `other` code, `size`
 * bytes, is its own from the next frame on (it's running) */
static struct { Proto *p; lua_AotFunction other; u32 size; } sOthers[16];
static u32 sOtherCount;
void luaV_aotgiveup(Proto *p, lua_AotFunction other, unsigned int size) {
    if (sOtherCount == ARRAY_COUNT(sOthers)) {
        p->aotbails /= 2; /* (some other time) */
        return;
    }
    sOthers[sOtherCount].p = p;
    sOthers[sOtherCount].other = other;
    sOthers[sOtherCount++].size = size;
}
static void give_others(void) {
    for (u32 i = 0; i < sOtherCount; i++) {
        Proto *p = sOthers[i].p;
        if (p == NULL) { continue; }
        if (p->aotkept != 0) { give_back(p->aotkept - 1); }
        p->aot = sOthers[i].other;
        p->aotsize = sOthers[i].size;
    }
    sOtherCount = 0;
}

/* From luaF_freeproto */
void n64_lua_code_forget(Proto *p) {
    if (p->aotkept != 0) { give_back(p->aotkept - 1); }
    for (u32 i = 0; i < sOtherCount; i++) {
        if (sOthers[i].p == p) { sOthers[i].p = NULL; }
    }
    for (u32 i = 0; i < sRanCount; i++) {
        if (sRan[i] == p) { sRan[i] = NULL; }
    }
    for (u32 i = 0; i < sWarmCount; i++) {
        if (sWarm[i] == p) { sWarm[i] = NULL; }
    }
}

static u32 heap_left(void) {
    extern u8 _heapStart[], _heapEnd[];
    extern u32 gHeapUsed; /* n64/src/libc.c */
    return _heapEnd - _heapStart - gHeapUsed;
}

static void keep(Proto *p) {
    u32 size = p->aotsize + LINE, i = 0; /* (malloc's are on 16) */
    while (i < sKeptCount && sKept[i].block != NULL) { i++; }
    if (i == FUNCTIONS || gN64LuaCodeHeap + size > MOST_KEPT || heap_left() < LEFT + ROOM + size) { return; }
    void *n64_malloc_top(size_t size); /* n64/src/libc.c: given back, they're one piece of it */
    u8 *block = n64_malloc_top(size);
    if (block == NULL) { return; }
    gN64LuaCodeHeap += size;
    if (i == sKeptCount) { sKeptCount++; }
    sKept[i] = (struct Kept) { .p = p, .home = p->aot, .block = block, .size = size };
    u8 *to = (u8 *) (((u32) block + LINE - 1) & ~(LINE - 1));
    memcpy(to, (const void *) p->aot, p->aotsize); /* paged in, its addresses made right */
    osWritebackDCache(to, p->aotsize);
    osInvalICache(to, p->aotsize);
    p->aot = (lua_AotFunction) to;
    p->aotkept = i + 1;
}

/* Whether copy `i` is running: each function that is has its call in Lua's list of them (one that calls another last too:
 * n64/lua/lvm.c's luaV_execute) */
static bool running(u32 i) {
    for (CallInfo *ci = gLuaState->ci; ci != NULL; ci = ci->previous) {
        if (isLua(ci) && clLvalue(ci->func)->p->aotkept == i + 1) { return true; }
    }
    return false;
}

/* The one that ran longest ago of those not running given back; FALSE: there's none */
static bool give_one(void) {
    u32 oldest = FUNCTIONS, age = 0;
    for (u32 i = 0; i < sKeptCount; i++) {
        if (sKept[i].block == NULL) { continue; }
        u32 since = (u16) (gN64LuaFrame - sKept[i].p->aotframe) + 1;
        if (since > age && !running(i)) { oldest = i, age = since; }
    }
    if (oldest == FUNCTIONS) { return false; }
    give_back(oldest);
    return true;
}

static void change(void) {
    give_others();
    while (heap_left() < LEFT && give_one()) {}
    u32 i = gN64LuaFrame % FUNCTIONS; /* (one looked at a frame) */
    if (i < sKeptCount && sKept[i].block != NULL) {
        sKept[i].p->aotbails /= 2;
        if ((u16) (gN64LuaFrame - sKept[i].p->aotframe) > COLD) { give_back(i); }
    }
    for (i = 0; i < sRanCount; i++) {
        Proto *p = sRan[i];
        if (p == NULL || p->aotkept != 0) { continue; }
        if (++p->aotheat % AGAIN == OFTEN) { keep(p); }
    }
}

/* each frame, none of Lua's functions running */
void n64_lua_code_update(void) {
    if (!gN64Apart) { change(); } /* (else one of a mod that's loading may be) */
    sRanCount = 0;
    if (++gN64LuaFrame == 0) { gN64LuaFrame = 1; }
}

/* A function that will be run in each frame from now on, and those it has at hand (its script's local ones): its first frame would read them all from
 * the cartridge, a page of 4 KB a millisecond. Noted, and then all that are, kept (apart from the game's frames: n64/src/moves.c) */
void n64_lua_code_warm_too(const void *function) {
    const LClosure *cl = function;
    Proto *p = cl->p;
    if (p->aotkept != 0 || p->aotsize == 0 || p->aotsize > MOST || sWarmCount == ARRAY_COUNT(sWarm)) { return; }
    for (u32 i = 0; i < sWarmCount; i++) {
        if (sWarm[i] == p) { return; }
    }
    sWarm[sWarmCount++] = p;
    for (int i = 0; i < cl->nupvalues; i++) {
        const TValue *v = cl->upvals[i]->v;
        if (ttisLclosure(v)) { n64_lua_code_warm_too(clLvalue(v)); }
    }
}
void n64_lua_code_warm(void) {
    for (u32 i = 0; i < sWarmCount; i++) {
        Proto *p = sWarm[i];
        if (p != NULL && p->aotkept == 0) {
            keep(p);
            p->aotframe = gN64LuaFrame;
        }
        n64_apart_pause();
    }
    sWarmCount = 0;
    /* and coopdx's own that most mods' frames have, which are together in the cartridge (n64/lua_paged_functions.ld): last, as they're to stay where
     * what's been read lately is */
    extern const vu8 _pagedLuaStart[], _pagedLuaEnd[];
    for (const vu8 *page = _pagedLuaStart; page < _pagedLuaEnd; page += 0x1000) {
        (void) *page;
        n64_apart_pause();
    }
}

/* The game or Lua has no room for something (n64/src/libc.c's malloc, which asks until there is or this has none): these
 * are only copies, given back one at a time. FALSE: none but those that are running (or it's another thread's asking).
 * They're made again as they run, once there's room */
int n64_lua_code_release(void) {
    if (gLuaState == NULL || osGetThreadPri(NULL) != osGetThreadPri(&gGameLoopThread)) { return false; }
    return give_one();
}

/* Lua's closed, and its prototypes with it */
void n64_lua_code_stop(void) {
    for (u32 i = 0; i < sKeptCount; i++) {
        free(sKept[i].block);
        sKept[i] = (struct Kept) { 0 };
    }
    gN64LuaCodeHeap = 0;
    sKeptCount = sRanCount = sOtherCount = sWarmCount = 0;
}

void n64_lua_code_log(void) {
    u32 functions = 0;
    for (u32 i = 0; i < sKeptCount; i++) { functions += sKept[i].block != NULL; }
    printf("lua: %u functions in RAM, %u bytes\n", functions, gN64LuaCodeHeap);
}
