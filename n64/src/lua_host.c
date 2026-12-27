/* The console's Lua: Lua 5.3's runtime (n64/lua), without its interpreter: mods' functions are made C by the app
 * (netplay/app/src/convert/lua_c.rs). Its memory is the heap's (n64/src/libc.c), its small blocks, most of what Lua
 * makes, taken from it by the 4 KB: the heap has 16 bytes of its own before each of its blocks, and looks through the
 * free ones for room. Lua says each block's size as it gives it back, so these have none, and those given back wait in a
 * list of their size's. */
#include <ultra64.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "macros.h"
#include "lua_host.h"
#include "lua_log.h"
#include "lauxlib.h"
#include "lualib.h"
#include "lobject.h"
#include "lrows.h"
#include "lstate.h"
#include "lgc.h"
#include "ldo.h"
#include "lstring.h"
#include "lvm.h"
#include "draws.h"
#include "lua_calls.h"
#include "lua_hooks.h"
#include "laottable.h"
#include "laotmod.h"
#include "moves.h"
#include "apart.h"
#include "pc/mods/mods.h"
#include "game/main.h"

void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */

#define SMALL 1024  /* bytes: the biggest small block's: a table's 32 nodes (with 256, those that tables outgrew left the
                       * heap 80 holes of less than 1 KB between the chunks) */
#define CHUNK 0xFF0 /* what small blocks are taken from: 4 KB with the heap's header */
#define CLASS(size) (((size) + 7) / 8) /* sizes by 8 bytes, a double's alignment */

struct Free { struct Free *next; };
static struct Free *sFree[CLASS(SMALL) + 1];
struct Chunk { struct Chunk *next; u32 pad[3]; };
static struct Chunk *sChunks;
/* The newest chunks', not yet taken: one for blocks of whole lines of the data cache, 16 bytes, which so start on one (a
 * table's entry is two lines, and most lay on three), the other for the rest; and another two for bigger ones than LITTLE:
 * small ones, a closure or a table, cut from those that a mod's matrices had left, by the time they're garbage, had the next
 * matrices take more chunks and more, each kept by one or two of the small (300 KB of the heap in a minute of Mega Man X's) */
#define LITTLE CLASS(96)
static bool sPlaying; /* the scripts have loaded: till then what growing tables have outgrown is for small ones too (18 KB in Flood) */
static u8 *sRest[2][2], *sRestEnd[2][2];
u32 gN64LuaHeap;
u32 gN64LuaMade; /* the bytes it has ever asked for, for the tests */

static void small_free(void *p, u32 class) {
    ((struct Free *) p)->next = sFree[class];
    sFree[class] = p;
}

/* what's left of a block or a chunk: that of whole lines starts on one, 8 bytes of it by themselves if it wouldn't */
static void rest_free(u8 *p, u32 class) {
    if (class % 2 == 0 && class != 0 && (uintptr_t) p & 8) {
        small_free(p, 1);
        p += 8;
        class--;
    }
    if (class != 0) { small_free(p, class); }
}

/* ---- a mod has no more memory than leaves the game its own ----
 *
 * Most of the game's code doesn't look whether the heap had room for what it asked for, and what a mod has it keeps as the level
 * changes or a menu opens. So what a mod's call asks for is refused, and the call ends with an error, "not enough memory", if that
 * left the game less than it takes in the biggest of its levels as that's loaded (590 KB, the one before not all given back) with a
 * menu open, less what it has now; or than LEFT, in a mod's own level bigger than that. And one that asks for a lot in a frame is refused
 * with WORK more left: that much a mod has in each frame, its memory full, to go on with and to let go of some. PIECES aren't refused: what
 * the game's code puts together of them for a mod (a hook, an object's) would be left without one. */
#define GAMES_MOST 0xA0000
#define LEFT 0x8000 /* (n64/src/lua_code.c's: Lua's copies of its code leave as much, and are given back for it) */
#define WORK 0x8000
#define PIECES 0x200

extern lua_State *gLuaState; /* src/pc/lua/smlua.c */
extern u16 gN64LuaFrame;     /* n64/src/lua_code.c */
u32 n64_heap_left(void);     /* n64/src/libc.c */
u32 n64_heap_games(void);

/* whether a mod's code is what's running: in a call of Lua's, which an error ends */
int n64_lua_calling(void) {
    return gLuaState != NULL && gLuaState->errorJmp != NULL && osGetThreadPri(NULL) == osGetThreadPri(&gGameLoopThread);
}

/* whether the frame's mods have asked for a lot, `size` with it */
static bool a_lot(size_t size) {
    static u16 sFrame;
    static u32 sMade;
    if (sFrame != gN64LuaFrame) {
        sFrame = gN64LuaFrame;
        sMade = gN64LuaMade;
    }
    return gN64LuaMade - sMade + size > WORK;
}

/* whether such a call may have `size` bytes of the heap; `release`: with all of the copies of Lua's code given back */
int n64_lua_may_have(size_t size, int release) {
    extern u32 gN64LuaCodeHeap; /* n64/src/lua_code.c */
    u32 games = n64_heap_games(), kept = MAX(LEFT, games < GAMES_MOST ? GAMES_MOST - games : 0);
    return size <= PIECES || n64_heap_left() + (release ? gN64LuaCodeHeap : 0) >= size + kept + (a_lot(size) ? WORK : 0);
}

static size_t in_use(void) {
    return gettotalbytes(G(gLuaState));
}

/* What Lua had in use as the heap last had no chunk for a mod (ANY: it had). It has no more in all then, WORK aside, till there's one: what's
 * made outside a mod's call still takes one, of the game's part, whose rest a mod filled each time, and had all of that part in seconds. */
#define ANY 0x80000000
static size_t sMost = ANY;
static bool too_much(size_t more) {
    if (!n64_lua_calling() || in_use() + more <= sMost + (a_lot(more) ? 0 : WORK)) { return false; }
    if (!n64_lua_may_have(WORK + CHUNK, false)) { return true; }
    sMost = ANY;
    return false;
}

/* the heap's; of the game's part of it too, if it `must` be */
static void *heap_alloc(size_t size, bool must) {
    void *n64_malloc_top(size_t size);
    void *p = malloc(size);
    return p == NULL && must ? n64_malloc_top(size) : p;
}

/* a part of the biggest free one, of `most` or less, before another chunk's taken (of whole lines, for one that is) */
static void *small_part(u32 class, u32 most) {
    for (u32 c = most; c > class; c--) {
        struct Free *p = sFree[c];
        if (p == NULL || (class % 2 == 0 && c & 1)) { continue; }
        sFree[c] = p->next;
        rest_free((u8 *) p + class * 8, c - class);
        return p;
    }
    return NULL;
}

static void *small_alloc(u32 class, bool must) {
    struct Free *p = sFree[class];
    if (p != NULL) {
        sFree[class] = p->next;
        return p;
    }
    u32 odd = class & 1, big = class > LITTLE;
    u8 **rest = &sRest[big][odd], **end = &sRestEnd[big][odd];
    if (*end - *rest < (s32) class * 8) {
        if ((p = small_part(class, big || !sPlaying ? ARRAY_COUNT(sFree) - 1 : LITTLE)) != NULL) { return p; }
        struct Chunk *chunk = heap_alloc(CHUNK, must);
        if (chunk == NULL && !big && (p = small_part(class, ARRAY_COUNT(sFree) - 1)) != NULL) { return p; }
        if (chunk == NULL) {
            if (n64_lua_calling()) { sMost = in_use() - (a_lot(CHUNK) ? 0 : WORK); }
            return NULL;
        }
        gN64LuaHeap += CHUNK;
        rest_free(*rest, (*end - *rest) / 8);
        chunk->next = sChunks;
        sChunks = chunk;
        *rest = (u8 *) (chunk + 1);
        *end = (u8 *) chunk + CHUNK;
    }
    void *block = *rest;
    *rest += class * 8;
    return block;
}

/* Lua's state and its stack, which all that it does reads and writes, where they always are, for them to have places of
 * their own in the data cache (n64/data_places.txt): the heap had them where it had room, over the C stack's now and then,
 * for a millisecond of a frame. (A stack that outgrows this goes to the heap.) */
static u64 sLuaState[0x400 / 8], sLuaStack[0x1000 / 8];
static bool sStateTaken, sMovingStack;

/* lua_Alloc: `size` bytes, as `p` had to `old` of them (p NULL: `old` isn't a size); 0: p given back */
static void *lua_alloc(UNUSED void *ud, void *p, size_t old, size_t size) {
    if (p == NULL && old == LUA_TTHREAD && !sStateTaken && size <= sizeof(sLuaState)) { /* (its first, of lua_newstate) */
        sStateTaken = true;
        return sLuaState;
    }
    if (p == sLuaState && size == 0) { sStateTaken = false; }
    if ((p == sLuaState || p == sLuaStack) && size <= sizeof(sLuaStack)) { return size != 0 ? p : NULL; }
    if (p == NULL) { old = 0; }
    if (size == 0) {
        if (old > SMALL) {
            gN64LuaHeap -= old;
            free(p);
        } else if (old != 0) {
            small_free(p, CLASS(old));
        }
        return NULL;
    }
    if (old != 0 && old <= SMALL && size <= SMALL && CLASS(old) == CLASS(size)) { return p; }
    bool less = size <= old; /* (Lua takes that as always done, and it gives some back) */
    if (sMost != ANY && !less && too_much(size - old)) { return NULL; }
    void *block = sMovingStack ? sLuaStack : size <= SMALL ? small_alloc(CLASS(size), less) : heap_alloc(size, less);
    if (block == NULL) {
        if (less && size > SMALL) { gN64LuaHeap -= old - size; }
        return less ? p : NULL;
    }
    if (size > SMALL && !sMovingStack) { gN64LuaHeap += size; }
    gN64LuaMade += size;
    if (old != 0) {
        memcpy(block, p, MIN(old, size));
        lua_alloc(NULL, p, old, 0);
    }
    return block;
}

bool gN64LuaOut;
bool gN64LuaParts;

/* All of Lua's garbage collected, as something has no room (n64/lua/lmem.c), if that's worth it: it takes 100 ms and more, and a mod with
 * its memory full asks again and again. FALSE: too little has been made since the last time, and it wasn't long ago. */
int n64_lua_collect_for_room(lua_State *L) {
    static u16 sFrame;
    static u32 sMade;
    if (gN64LuaMade - sMade < WORK && (u16) (gN64LuaFrame - sFrame) < 10) { return false; }
    luaC_fullgc(L, true);
    sFrame = gN64LuaFrame;
    sMade = gN64LuaMade;
    return true;
}

/* The game's code has no room for something (n64/override/stdlib.h): true if there may be now, some of Lua's garbage gone; in a mod's
 * call that has none, an error. (A compiled function's own call of the game's, by its address, isn't one of Lua's: what it holds
 * isn't on Lua's stack then, for its garbage to be told from it: n64/tools/lua_known.py.) */
int n64_lua_make_room(void) {
    if (gLuaState == NULL || osGetThreadPri(NULL) != osGetThreadPri(&gGameLoopThread)) { return false; }
    bool calling = n64_lua_calling();
    if ((!calling || !isLua(gLuaState->ci)) && n64_lua_collect_for_room(gLuaState)) { return true; }
    if (calling) { luaD_throw(gLuaState, LUA_ERRMEM); }
    return false;
}

static u32 sSaid[64], sSaidCount; /* what n64_lua_log has said, by its hash; none again as Lua starts */
u32 gN64LuaErrors;

bool n64_lua_log(const char *kind, const char *format, ...) {
    char text[256];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    gN64LuaErrors++;
    u32 h = 0x811C9DC5;
    for (const char *c = text; *c != '\0'; c++) { h = (h ^ (u8) *c) * 0x01000193; }
    for (u32 i = 0; i < sSaidCount; i++) {
        if (sSaid[i] == h) { return false; }
    }
    if (sSaidCount == ARRAY_COUNT(sSaid)) { return false; }
    sSaid[sSaidCount++] = h;
    printf("[LUA] %s%s\n", kind, text);
    if (sSaidCount == ARRAY_COUNT(sSaid)) { printf("[LUA] no more is said\n"); }
    return true;
}

void n64_lua_ended(int status) {
    if (status != LUA_ERRMEM) { return; } /* (Lua calls no handler for that one) */
    gN64LuaOut = true;
    n64_lua_log("", "not enough memory");
}

/* A table's field, a table that the game's own code looks into outside any call of a mod's (a sync table's, as it's sent), is never packed as
 * long lists are (n64/lua/lrows.h): with the memory full a look would be the console's end. */
void n64_lua_never_packed(lua_State *L, int index, const char *name) {
    lua_getfield(L, index, name);
    luaR_never((Table *) lua_topointer(L, -1));
    lua_pop(L, 1);
}

/* An error no pcall is there for. */
static int lua_panic(lua_State *L) {
    const char *message = lua_tostring(L, -1);
    n64_fatal(message != NULL ? message : "Lua: an error with no message", 0, 0);
    return 0;
}

/* How its collector goes, in percents: how much there is when it starts again, of what the last time left, and how fast
 * it is. While scripts load, soon: what they leave would take as much of the heap as they do, in chunks they share. */
#define PAUSE_LOADING 105
#define SPEED_LOADING 1000
#define PAUSE 110
#define SPEED 800
#define MOST_GARBAGE 0x30000 /* bytes */
#define REST 0x30000

/* The garbage its collector lets be before it starts again, if it's more than PAUSE's: half of what Lua's chunks have free,
 * and half of what the heap has beyond what's kept for the rest: what the level still loads, and the copies of Lua's
 * functions (n64/src/lua_code.c). A mod's frame leaves some KB, and all that's in use is gone through each time: with PAUSE's
 * 50 KB, every 7 frames of a round of Flood's, 2 ms of each. (With three quarters of the first, what's left while it's
 * collected had the chunks grow to 300 KB free, and the host of five in Flood's biggest level had no room for the copies.) */
u32 n64_lua_garbage(u32 used) {
    extern u8 _heapStart[], _heapEnd[];
    extern u32 gHeapUsed; /* n64/src/libc.c */
    s32 more = _heapEnd - _heapStart - gHeapUsed - REST;
    return sPlaying ? more > 0 ? MIN((gN64LuaHeap - used + more) / 2, MOST_GARBAGE) : (gN64LuaHeap - used) / 4 : 0;
}

lua_State *n64_lua_open(void) {
    sSaidCount = 0;
    gN64LuaOut = false;
    sMost = ANY;
    sPlaying = false;
    extern u8 laot_table[]; /* n64/lua/laottable.c: where the link should have it */
    if ((u32) laot_table != LAOT_TABLE) { n64_fatal("Lua's functions misplaced", (u32) laot_table, LAOT_TABLE); }
    static const luaL_Reg sLibraries[] = {
        { "_G", luaopen_base },
        { LUA_TABLIBNAME, luaopen_table },
        { LUA_STRLIBNAME, luaopen_string },
        { LUA_MATHLIBNAME, luaopen_math },
        { LUA_UTF8LIBNAME, luaopen_utf8 },
    };
    lua_State *L = lua_newstate(lua_alloc, NULL);
    if (L == NULL) { return NULL; }
    if ((u8 *) L >= (u8 *) sLuaState && (u8 *) L < (u8 *) (sLuaState + ARRAY_COUNT(sLuaState))) {
        sMovingStack = true;
        luaD_reallocstack(L, sizeof(sLuaStack) / sizeof(TValue));
        sMovingStack = false;
    }
    lua_atpanic(L, lua_panic);
    lua_gc(L, LUA_GCSETPAUSE, PAUSE_LOADING);
    lua_gc(L, LUA_GCSETSTEPMUL, SPEED_LOADING);
    for (u32 i = 0; i < ARRAY_COUNT(sLibraries); i++) {
        luaL_requiref(L, sLibraries[i].name, sLibraries[i].func, 1);
        lua_pop(L, 1);
    }
    gLuaState = L; /* (before it may be left, for what stops its loading to find it: n64/src/lua_calls.c) */
    if (gN64ApartWorks) { L->hookmask = LUA_MASKAPART; }
    return L;
}

/* The chunks none of whose blocks is Lua's any more given back to the heap */
static void trim(void) {
    u32 count = 0;
    for (struct Chunk *c = sChunks; c != NULL; c = c->next) { count++; }
    void *n64_malloc_top(size_t size); /* n64/src/libc.c: of the game's part too */
    struct Count { struct Chunk *chunk; u32 free; } *chunks = n64_malloc_top(count * sizeof(*chunks));
    if (chunks == NULL) { return; }
    u32 n = 0;
    for (struct Chunk *c = sChunks; c != NULL; c = c->next) { /* by their addresses */
        u32 i = n++;
        for (; i > 0 && chunks[i - 1].chunk > c; i--) { chunks[i] = chunks[i - 1]; }
        chunks[i].chunk = c;
        chunks[i].free = 0;
    }
#define CHUNK_OF(p) ({                                                                  \
        u32 low = 0, high = n;                                                          \
        while (high - low > 1) {                                                        \
            u32 middle = (low + high) / 2;                                              \
            if ((void *) chunks[middle].chunk <= (void *) (p)) { low = middle; } else { high = middle; } \
        }                                                                               \
        &chunks[low];                                                                   \
    })
#define EMPTY(c) ((c)->free == CHUNK - sizeof(struct Chunk))
    for (u32 class = 1; class < ARRAY_COUNT(sFree); class++) {
        for (struct Free *p = sFree[class]; p != NULL; p = p->next) { CHUNK_OF(p)->free += class * 8; }
    }
    for (u32 class = 1; class < ARRAY_COUNT(sFree); class++) {
        for (struct Free **p = &sFree[class]; *p != NULL;) {
            if (EMPTY(CHUNK_OF(*p))) { *p = (*p)->next; } else { p = &(*p)->next; }
        }
    }
    for (struct Chunk **c = &sChunks; *c != NULL;) {
        struct Chunk *chunk = *c;
        if (!EMPTY(CHUNK_OF(chunk))) {
            c = &chunk->next;
            continue;
        }
        *c = chunk->next;
        free(chunk);
        gN64LuaHeap -= CHUNK;
    }
    free(chunks);
}

/* As the heap has no room for something (n64/src/libc.c): true if some of the chunks went back to it */
static u32 sKeptFree; /* what was free in those that didn't, the last time */
int n64_lua_trim(void) {
    if (gLuaState == NULL || osGetThreadPri(NULL) != osGetThreadPri(&gGameLoopThread)) { return false; }
    u32 had = gN64LuaHeap, unused = had - gettotalbytes(G(gLuaState));
    sKeptFree = MIN(sKeptFree, unused);
    if (unused - sKeptFree < 0x4000) { return false; }
    trim();
    sKeptFree = gN64LuaHeap - gettotalbytes(G(gLuaState));
    return gN64LuaHeap != had;
}

/* Whether a script has that text: one that's loaded has all of its there */
static bool has_text(const char *text) {
    const stringtable *t = &G(gLuaState)->strt;
    u32 length = strlen(text);
    for (const TString *s = t->hash[lmod(luaS_hash(text, length, G(gLuaState)->seed), t->size)]; s != NULL; s = s->u.hnext) {
        if (s->shrlen == length && memcmp(getstr(s), text, length) == 0) { return true; }
    }
    return false;
}

void n64_lua_collect(void) {
    static const char *const sParts[] = { "get_hand_foot_pos_x", "get_hand_foot_pos_y", "get_hand_foot_pos_z", "get_mario_anim_part_pos", "get_mario_anim_part_rot",
        "animPartsPos", "animPartsRot" };
    if (gLuaState == NULL) { return; }
    gN64LuaParts = false;
    for (u32 i = 0; i < ARRAY_COUNT(sParts); i++) { gN64LuaParts |= has_text(sParts[i]); }
    sPlaying = true;
    lua_gc(gLuaState, LUA_GCSETPAUSE, PAUSE);
    lua_gc(gLuaState, LUA_GCSETSTEPMUL, SPEED);
    if (gN64ApartWorks) { /* the same, in steps that the game may go on between: the rest of the cycle that's under way, and a whole one. (Its
                            * mods' own steps don't go on with it meanwhile: it'd end in one of those, unseen here.) */
        G(gLuaState)->gcrunning = false;
        for (u32 more = 1 + (G(gLuaState)->gcstate != GCSpause); more != 0; n64_apart_pause()) { more -= lua_gc(gLuaState, LUA_GCSTEP, 0); }
        G(gLuaState)->gcrunning = true; /* (not LUA_GCRESTART: that begins another at once) */
    } else {
        lua_gc(gLuaState, LUA_GCCOLLECT, 0);
    }
    luaC_fixaot(gLuaState);
    n64_apart_pause();
    luaV_aotready(gLuaState);
    n64_lua_objects_made(gLuaState);
    n64_apart_pause();
    trim();
}

#ifdef N64_AUTOPLAY
/* For the tests' logs: what Lua's memory is, by kind */
#include "lfunc.h"
#include "ltable.h"
void n64_lua_heap_log(void) {
    extern lua_State *gLuaState;
    enum { TABLES, ARRAYS, NODES, NODES_FREE, SHORT, LONG, PROTOS, CONSTANTS, CLOSURES, C_CLOSURES, USERDATA, OTHER, KINDS };
    static const char *const sNames[KINDS] = { "tables", "their arrays", "their nodes", "of them free", "short strings", "long strings",
        "prototypes", "their constants", "closures", "C closures", "userdata", "others" };
    u32 count[KINDS] = { 0 }, bytes[KINDS] = { 0 };
    if (gLuaState == NULL) { return; }
    GCObject *lists[] = { G(gLuaState)->allgc, G(gLuaState)->finobj, G(gLuaState)->fixedgc };
#define ADD(kind, n, b) { count[kind] += (n); bytes[kind] += (b); }
    for (u32 i = 0; i < ARRAY_COUNT(lists); i++) {
        for (GCObject *o = lists[i]; o != NULL; o = o->next) {
            switch (o->tt) {
                case LUA_TTABLE: {
                    Table *t = gco2t(o);
                    u32 nodes = isdummy(t) ? 0 : sizenode(t);
                    ADD(TABLES, 1, sizeof(Table));
                    ADD(ARRAYS, t->sizearray, t->sizearray * sizeof(TValue));
                    ADD(NODES, nodes, nodes * sizeof(Node));
                    for (u32 k = 0; k < nodes; k++) {
                        if (ttisnil(gval(gnode(t, k)))) { ADD(NODES_FREE, 1, sizeof(Node)); }
                    }
                    break;
                }
                case LUA_TSHRSTR: ADD(SHORT, 1, sizelstring(gco2ts(o)->shrlen)); break;
                case LUA_TLNGSTR: ADD(LONG, 1, sizelstring(gco2ts(o)->u.lnglen)); break;
                case LUA_TPROTO: {
                    Proto *p = gco2p(o);
                    ADD(PROTOS, 1, sizeof(Proto) + p->sizep * sizeof(Proto *) + p->sizeupvalues * sizeof(Upvaldesc) + p->sizecode * sizeof(Instruction)
                        + p->sizelineinfo * sizeof(int) + p->sizelocvars * sizeof(LocVar));
                    ADD(CONSTANTS, p->sizek, p->sizek * sizeof(TValue));
                    break;
                }
                case LUA_TLCL: ADD(CLOSURES, 1, sizeLclosure(gco2lcl(o)->nupvalues)); break;
                case LUA_TCCL: ADD(C_CLOSURES, 1, sizeCclosure(gco2ccl(o)->nupvalues)); break;
                case LUA_TUSERDATA: ADD(USERDATA, 1, sizeudata(gco2u(o))); break;
                default: ADD(OTHER, 1, 0); break;
            }
        }
    }
    printf("lua: %u bytes of the heap, %u in use; its strings' table %u\n", gN64LuaHeap, (u32) gettotalbytes(G(gLuaState)),
           G(gLuaState)->strt.size * 4);
    for (u32 i = 0; i < KINDS; i++) { printf("lua: %7u bytes, %6u %s\n", bytes[i], count[i], sNames[i]); }
}
#endif

static const struct laot_Mod *const *sActive; /* gActiveMods' mods' */

/* one more of gActiveMods, the i-th of sActive; its strings are its pack's, which nothing writes. FALSE: no room */
bool n64_lua_activate_more(u32 i) {
    const struct laot_Mod *from = sActive[i];
    struct Mod **entries = realloc(gActiveMods.entries, (i + 1) * sizeof(struct Mod *));
    if (entries != NULL) { gActiveMods.entries = entries; }
    struct Mod *mod = entries != NULL ? calloc(1, sizeof(struct Mod)) : NULL;
    struct ModFile *files = mod != NULL ? calloc(from->count, sizeof(struct ModFile)) : NULL;
    if (files == NULL) {
        free(mod);
        return false;
    }
    snprintf(mod->name, sizeof(mod->name), "%s", from->name);
    mod->description = (char *) from->description;
    mod->category = (char *) from->category;
    mod->incompatible = (char *) from->incompatible;
    snprintf(mod->relativePath, sizeof(mod->relativePath), "%s", from->path);
    mod->files = files;
    mod->index = i;
    mod->fileCount = mod->fileCapacity = from->count;
    mod->isDirectory = mod->enabled = mod->selectable = true;
    mod->pausable = from->pausable;
    mod->ignoreScriptWarnings = from->ignore_warnings;
    for (u32 k = 0; k < from->count; k++) {
        snprintf(files[k].relativePath, sizeof(files[k].relativePath), "%s", from->scripts[k].file);
        files[k].cachedPath = files[k].relativePath;
    }
    gActiveMods.entries[gActiveMods.entryCount++] = mod;
    return true;
}

bool n64_lua_activate(const struct laot_Mod *const *mods, u32 count) {
    for (u32 i = 0; i < gActiveMods.entryCount; i++) {
        free(gActiveMods.entries[i]->files);
        free(gActiveMods.entries[i]);
    }
    free(gActiveMods.entries);
    gActiveMods.entryCount = 0;
    gActiveMods.entries = NULL;
    sActive = mods;
    for (u32 i = 0; i < count; i++) {
        if (!n64_lua_activate_more(i)) { return false; }
    }
    return true;
}

int n64_lua_load_file(lua_State *L, struct Mod *mod, struct ModFile *file) {
    extern u32 gN64Scripts; /* n64/src/n64_main.c's watchdog's */
    gN64Scripts++;
    const struct laot_Mod *from = sActive[mod->index];
    if (from->select != NULL) { n64_moves_select(L, from); } /* Character Select's functions, before the first that calls them */
    return from->scripts[file - mod->files].load(L);
}

/* every mod's has the same: the first's */
void n64_lua_prelude(lua_State *L) {
    int status = sActive[0]->prelude(L);
    if (status == LUA_OK) { gN64LuaPrelude = clLvalue(L->top - 1)->p->k; }
    if (status != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
        printf("lua: coopdx's own didn't run: %s\n", lua_tostring(L, -1));
        lua_pop(L, 1);
        return;
    }
    n64_lua_sync_tables_start(L);
}

void n64_lua_close(lua_State *L) {
    n64_lua_fields_start(NULL);
    lua_close(L);
    void n64_lua_code_stop(void); /* n64/src/lua_code.c */
    n64_lua_code_stop();
    n64_draws_stop();
    n64_lua_hooks_stop();
    while (sChunks != NULL) {
        struct Chunk *next = sChunks->next;
        free(sChunks);
        gN64LuaHeap -= CHUNK;
        sChunks = next;
    }
    memset(sFree, 0, sizeof(sFree));
    memset(sRest, 0, sizeof(sRest));
    memset(sRestEnd, 0, sizeof(sRestEnd));
}
