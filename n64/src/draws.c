/* What a mod's function that only draws drew, drawn again in its place. The app knows which of a mod's functions do nothing
 * but draw (netplay/app/src/convert/draws.rs): a scoreboard is one, which looks at each player, sorts them, and puts
 * together, takes apart and measures each one's text. Flood's took 3 ms a player of each frame, for a picture that is
 * nearly always the last one's, or has another number in it. So one that draws all it did where it did the last time (only
 * its texts may be others) isn't run again for KEPT_FOR frames: what it drew is kept as a list (n64/src/hud_kept.c), which
 * is drawn, and the HUD left set as it leaves it. One that moves something runs each frame.
 *
 * All that it takes for granted, that the functions it calls are still those the app looked at, is looked at as it runs. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "lprefix.h"
#include "lua.h"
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
#define KEPT_FOR 6   /* frames, with the one it ran in: a scoreboard some 5 times a second */
#define MOST 0x2000  /* bytes of a list */
#define NONE 0xFF

/* lua_AotAssumed as Lua has it, in RAM: the mod's own is paged in from the cartridge, and would be each time */
struct Assumed { TString *name, *field; /* (the scripts' own strings, which Lua keeps while it's on) */ lua_AotFunction function; u32 whose; };

static struct Kept {
    Proto *p;
    u32 given;  /* its arguments' sum, and what the HUD was set to as it was called */
    u32 where;  /* the sum of all it drew but its texts */
    u32 frame;  /* the last it was called in, and the one its list is of */
    u32 made;
    Gfx *list;  /* NULL: none */
    f32 z;      /* what it adds to the HUD's depth */
    u32 state[N64_HUD_STATE]; /* what the HUD's set to after it */
    struct N64TextEnd end;
    struct N64Used used;
    struct Assumed *assumed; /* what it takes for granted (NULL: not looked at yet) */
    u32 count;
    Table *own; /* its mod's globals, those of all behind them (coopdx's _ENV and _G) */
} sKept[KEPT];

bool gN64DrawsNoted, gN64HudModFont;
TValue *gN64LuaPrelude;
static u8 sNoted = NONE;  /* the one running: since when, what it drew (0: nothing), and where the frame's list and pool were */
static u32 sNotedFrame, sWhere;
static bool sNoMore;
static Gfx *sFrom;
static u8 *sPool;
static f32 sZ;

#define SUM(sum, x) (((sum) ^ (u32) (x)) * 0x01000193)

void n64_drew(u32 what, const void *of, const f32 *args, u32 count) {
    u32 sum = SUM(sWhere, what + 1);
    if (what != N64_DREW_TEXT) { sum = SUM(sum, of); }
    for (u32 i = 0; i < count; i++) { sum = SUM(sum, ((const u32 *) args)[i]); }
    sWhere = sum;
}

void n64_drew_no_more(void) {
    sNoMore = true;
}

static void draw_again(const struct Kept *k) {
    gSPDisplayList(gDisplayListHead++, k->list);
    gDjuiHudUtilsZ += k->z;
    djui_hud_state_set(k->state);
    gN64HudModFont = false;
    gN64TextEnd = k->end;
    n64_hud_used_again(&k->used);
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
    gN64DrawsNoted = false;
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
    if (k->list != NULL && gGlobalTimer - k->made < KEPT_FOR) {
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
    bzero(&gN64Used, sizeof(gN64Used));
    gN64DrawsNoted = true;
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

void n64_draws_done(lua_State *L, Proto *p) {
    struct Kept *k = &sKept[sNoted];
    sNoted = NONE;
    gN64DrawsNoted = false;
    drop(k);
    bool same = k->where == sWhere && sWhere != 0 && !sNoMore && gN64Used.count <= N64_USED;
    k->where = sWhere;
    if (!same) { return; }
    if (k->assumed == NULL) {
        const lua_AotDraws *d = luaV_aotdrawsof(p);
        lua_getfield(L, LUA_REGISTRYINDEX, gLuaActiveMod->relativePath);
        k->own = ttistable(L->top - 1) ? hvalue(L->top - 1) : NULL;
        lua_pop(L, 1);
        k->assumed = k->own != NULL ? malloc(d->count * sizeof(*k->assumed)) : NULL;
        if (k->assumed == NULL) { return; }
        k->count = d->count;
        for (u32 i = 0; i < k->count; i++) {
            const lua_AotAssumed *a = &d->assumed[i];
            k->assumed[i] = (struct Assumed) { luaS_new(L, a->name), a->field != NULL ? luaS_new(L, a->field) : NULL, a->function, a->whose };
        }
    }
    Table *all = hvalue(luaH_getint(hvalue(&G(L)->l_registry), LUA_RIDX_GLOBALS));
    for (u32 i = 0; i < k->count; i++) {
        if (!is_still(k->own, all, &k->assumed[i])) { return; }
    }
    k->list = n64_hud_keep(sFrom, sPool, MOST);
    k->made = gGlobalTimer;
    k->z = gDjuiHudUtilsZ - sZ;
    djui_hud_state_get(k->state);
    k->end = gN64TextEnd;
    k->used = gN64Used;
}

/* Lua's closed, and its prototypes with it */
void n64_draws_stop(void) {
    for (u32 i = 0; i < KEPT; i++) { forget(&sKept[i]); }
    sNoted = NONE;
    gN64DrawsNoted = false;
}
