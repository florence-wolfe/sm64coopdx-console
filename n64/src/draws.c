/* What a mod's function that only draws drew, drawn again in its place. The app knows which of a mod's functions do nothing
 * but draw (netplay/app/src/convert/draws.rs): a scoreboard is one, which looks at each player, sorts them, and puts
 * together, takes apart and measures each one's text. Flood's took 3 ms a player of each frame, for a picture that is
 * nearly always the last one's, or has another number in it. So one that draws all it did where it did the last time (only
 * its texts may be others, and where one goes on after another on its line) isn't run again for some frames, the more the
 * longer it takes: what it drew is kept as a list (n64/src/hud_kept.c), which is drawn, and the HUD left set as it leaves
 * it. One that moves something runs each frame.
 *
 * All that it takes for granted, that the functions it calls are still those the app looked at, is looked at as it runs. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "lprefix.h"
#include "lua.h"
#include "lauxlib.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
#include "lvm.h"
#include "game/level_update.h"
#include "pc/djui/djui_hud_utils.h"
#include "pc/lua/smlua.h"
#include "pc/mods/mod.h"
#include "hud_kept.h"
#include "draws.h"

#define KEPT 16
/* how many frames one's list is drawn, with the one it ran in: some 5 times a second at most, and so few that what it takes
 * comes to EACH of a frame's time, but once a second at least (Flood's scoreboard takes 12 ms) */
#define KEPT_LEAST 6
#define KEPT_MOST 30
#define EACH (46875 / 2) /* half a millisecond, by the CPU's counter */
#define LONG (46875 * 7) /* one that takes this long makes its frame a late one: as seldom as any */
#define MOST 0x4000  /* bytes of a list */
#define NONE 0xFF

/* lua_AotAssumed as Lua has it, in RAM: the mod's own is paged in from the cartridge, and would be each time */
struct Assumed { TString *name, *field; /* (name_of's) */ lua_AotFunction function; u32 whose; };

static struct Kept {
    Proto *p;
    u32 given;  /* its arguments' sum, and what the HUD was set to as it was called */
    u32 where;  /* the sum of all it drew but its texts */
    u32 frame;  /* the last it was called in, the one its list is of, and how many it's drawn for */
    u32 made;
    u32 lasts;
    Gfx *list;  /* NULL: none */
    f32 z;      /* what it adds to the HUD's depth */
    u32 state[N64_HUD_STATE]; /* what the HUD's set to after it */
    struct N64TextEnd end;
    u32 cells[N64_CELLS_USED]; /* of mods' textures, that it draws */
    bool steady; /* it drew all it did where it had, the last time it ran: all of it goes in its list the next */
    u32 retry, apart; /* but from this frame on: its list couldn't be kept, so for so many each of what it draws is, by itself (n64/src/hud_kept.c) */
    struct Assumed *assumed; /* what it takes for granted (NULL: not looked at yet) */
    u32 count, known; /* how much, and how much of it is there: there may have been no memory for a name */
    Table *own; /* its mod's globals, those of all behind them (coopdx's _ENV and _G) */
} sKept[KEPT];

bool gN64DrawsNoted, gN64HudModFont;
u32 gN64CellsUsed[N64_CELLS_USED];
TValue *gN64LuaPrelude;
static u8 sNoted = NONE;  /* the one running: since when, what it drew (0: nothing), and where the frame's list and pool were */
static u32 sNotedFrame, sWhere;
static bool sNoMore;
static Gfx *sFrom;
static u8 *sPool;
static f32 sZ;
static u32 sBegan; /* the CPU's counter's */
static f32 sLine;  /* the last text's top, if there was one */
static bool sText;

#define SUM(sum, x) (((sum) ^ (u32) (x)) * 0x01000193)

void n64_drew(u32 what, const void *of, const f32 *args, u32 count) {
    u32 sum = SUM(sWhere, what + 1), i = 0;
    if (what != N64_DREW_TEXT) {
        sum = SUM(sum, of);
    } else { /* (its left, its top, its scales) */
        i = sText && args[1] == sLine; /* one on the last one's line is where that ended */
        sText = true;
        sLine = args[1];
    }
    for (; i < count; i++) { sum = SUM(sum, ((const u32 *) args)[i]); }
    sWhere = sum;
}

void n64_drew_no_more(void) {
    sNoMore = true;
}

static void draw_again(const struct Kept *k) {
    gSPDisplayList(gDisplayListHead++, k->list);
    for (u32 i = 0; i < ARRAY_COUNT(k->cells); i++) {
        for (u32 bits = k->cells[i], cell = 32 * i; bits != 0; bits >>= 1, cell++) {
            if (bits & 1) { n64_mod_texture_drawn(cell); }
        }
    }
    gDjuiHudUtilsZ += k->z;
    djui_hud_state_set(k->state);
    gN64HudModFont = false;
    gN64TextEnd = k->end;
}

static void drop(struct Kept *k) {
    n64_hud_let_go(k->list);
    k->list = NULL;
}

static void forget(struct Kept *k) {
    drop(k);
    free(k->assumed);
    bzero(k, sizeof(*k));
}

/* Its arguments: numbers and strings by what they are, all else by where it is */
static u32 given(const CallInfo *ci, const Proto *p) {
    u32 sum = djui_hud_state() + gN64HudModFont;
    for (u32 i = 0; i < p->numparams; i++) {
        const TValue *v = ci->u.l.base + i;
        sum = SUM(sum, ttype(v));
        if (ttisnil(v)) { continue; }
        if (ttisnumber(v)) {
            lua_Number n = nvalue(v);
            sum = SUM(SUM(sum, ((u32 *) &n)[0]), ((u32 *) &n)[1]);
        } else {
            sum = SUM(sum, ttislngstring(v) ? luaS_hashlongstr(tsvalue(v)) : (u32) val_(v).b);
        }
    }
    return sum;
}

int n64_draws_again(CallInfo *ci, Proto *p) {
    if (sNoted != NONE && sNotedFrame == gGlobalTimer) { return N64_DRAWS_RUN; } /* (inside another) */
    sNoted = NONE;
    gN64DrawsNoted = gN64HudWhole = false;
    u32 sum = given(ci, p), oldest = 0, i = 0;
    while (i < KEPT && (sKept[i].p != p || sKept[i].given != sum)) {
        if (gGlobalTimer - sKept[i].frame > gGlobalTimer - sKept[oldest].frame) { oldest = i; }
        i++;
    }
    if (i == KEPT) {
        forget(&sKept[oldest]);
        sKept[oldest] = (struct Kept) { .p = p, .given = sum, .frame = gGlobalTimer };
        return N64_DRAWS_RUN;
    }
    struct Kept *k = &sKept[i];
    u32 since = gGlobalTimer - k->frame;
    k->frame = gGlobalTimer;
    if (since != 1) { /* (twice in a frame; or not in the last one: what it draws with may have gone) */
        if (since != 0) { drop(k); }
        return N64_DRAWS_RUN;
    }
    if (k->list != NULL && gGlobalTimer - k->made < k->lasts) {
        draw_again(k);
        return N64_DRAWS_DRAWN;
    }
    sNoted = i;
    sNotedFrame = gGlobalTimer;
    sWhere = 0;
    sNoMore = false;
    sFrom = gDisplayListHead;
    sPool = gGfxPoolEnd;
    sZ = gDjuiHudUtilsZ;
    sText = false;
    sBegan = osGetCount();
    bzero(gN64CellsUsed, sizeof(gN64CellsUsed));
    gN64DrawsNoted = true;
    gN64HudWhole = k->steady && gGlobalTimer >= k->retry;
    return N64_DRAWS_NOTED;
}

/* Whether a global, or its field, is the function the app looked at; one there isn't has never been used, nor changed */
static bool is_still(Table *own, Table *all, const struct Assumed *a) {
    const TValue *v = luaH_getstr(own, a->name);
    if (ttisnil(v)) { v = luaH_getstr(all, a->name); }
    if (a->field != NULL) {
        if (ttisnil(v)) { return true; }
        if (!ttistable(v)) { return false; }
        v = luaH_getstr(hvalue(v), a->field);
    }
    if (ttisnil(v)) { return true; }
    if (a->whose == LUA_AOTCONSOLE) { return ttislcf(v) || ttisCclosure(v); }
    if (!ttisLclosure(v)) { return false; }
    Proto *p = clLvalue(v)->p;
    return a->whose == LUA_AOTPRELUDE ? p->k == gN64LuaPrelude : n64_lua_code_home(p) == a->function;
}

/* A name that a script has, as Lua has it: its own string, which is there while Lua's on (luaC_fixaot). But one of more than 40 letters is
 * another each time it's asked for, which nothing has, and is gone the next time Lua collects: that's kept here, once. */
static TString *name_of(lua_State *L, const char *name) {
    TString *s = luaS_new(L, name);
    if (isgray(s)) { return s; }
    luaL_getsubtable(L, LUA_REGISTRYINDEX, "names of what draws");
    if (lua_getfield(L, -1, name) == LUA_TNIL) {
        lua_pop(L, 1);
        lua_pushstring(L, name);
        lua_pushvalue(L, -1);
        lua_setfield(L, -3, name);
    }
    s = tsvalue(L->top - 1);
    lua_pop(L, 2);
    return s;
}

void n64_draws_done(lua_State *L, Proto *p) {
    struct Kept *k = &sKept[sNoted];
    u32 took = osGetCount() - sBegan;
    bool whole = gN64HudWhole;
    sNoted = NONE;
    gN64DrawsNoted = gN64HudWhole = false;
    drop(k);
    k->steady = k->where == sWhere && sWhere != 0 && !sNoMore;
    k->where = sWhere;
    if (!k->steady || !whole) { return; }
    k->apart = 2 * k->apart + 8; /* (if it isn't now: it's too big, the heap's full, or a function that it calls is another. Longer each time, as it may never be) */
    k->retry = gGlobalTimer + k->apart;
    if (k->assumed == NULL) {
        k->count = luaV_aotdrawsof(p)->count;
        k->known = 0;
        lua_getfield(L, LUA_REGISTRYINDEX, gLuaActiveMod->relativePath);
        k->own = ttistable(L->top - 1) ? hvalue(L->top - 1) : NULL;
        lua_pop(L, 1);
        k->assumed = k->own != NULL ? malloc(k->count * sizeof(*k->assumed)) : NULL;
        if (k->assumed == NULL) { return; }
    }
    for (; k->known < k->count; k->known++) {
        const lua_AotAssumed *a = &luaV_aotdrawsof(p)->assumed[k->known];
        k->assumed[k->known] = (struct Assumed) { name_of(L, a->name), a->field != NULL ? name_of(L, a->field) : NULL, a->function, a->whose };
    }
    Table *all = hvalue(luaH_getint(hvalue(&G(L)->l_registry), LUA_RIDX_GLOBALS));
    for (u32 i = 0; i < k->count; i++) {
        if (!is_still(k->own, all, &k->assumed[i])) { return; }
    }
    k->list = n64_hud_keep(sFrom, sPool, MOST);
    if (k->list == NULL) { return; }
    k->retry = k->apart = 0;
    k->made = gGlobalTimer;
    k->lasts = took > LONG ? KEPT_MOST : MAX(took / EACH, KEPT_LEAST);
    k->z = gDjuiHudUtilsZ - sZ;
    djui_hud_state_get(k->state);
    k->end = gN64TextEnd;
    memcpy(k->cells, gN64CellsUsed, sizeof(k->cells));
}

/* Lua's closed, and its prototypes with it */
void n64_draws_stop(void) {
    for (u32 i = 0; i < KEPT; i++) { forget(&sKept[i]); }
    sNoted = NONE;
    gN64DrawsNoted = gN64HudWhole = false;
}
