/* The game's calls to coopdx's Lua (src/pc/lua/smlua*.c, whose code is paged in from the cartridge, n64/sm64.ld), which
 * is there only while a Lua mod is on: each by coopdx's name for it, giving what it does with no mods when there's none,
 * else calling coopdx's (n64/src/lua_names.h's name), long, as paged code is. And the packs' Lua mods (n64/src/
 * characters.c), each one of the console's mods (n64/src/mods.h): which are on starts Lua again, as coopdx does with
 * the mods its host chose. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include "types.h"
#include "macros.h"
#include "pc/lua/smlua.h"
#include "pc/mods/mods.h"
#include "laotmod.h"
#include "characters.h"
#include "mods.h"
#include "lua_host.h"

struct Mods gActiveMods = { 0 };
static bool sOn; /* Lua has its mods (or is getting them) */

#define PAGED(type, name, ...) extern type n64##name(__VA_ARGS__) __attribute__((long_call))
/* coopdx's `name`, when Lua's on; else `none` */
#define CALL(type, name, params, args, none)          \
    extern type n64##name params __attribute__((long_call)); \
    type name params { return sOn ? n64##name args : (none); }

CALL(int, smlua_call_hook, (lua_State *L, int nargs, int nresults, int errfunc, struct Mod *mod, struct ModFile *file),
     (L, nargs, nresults, errfunc, mod, file), 0)
CALL(bool, smlua_call_action_hook, (enum LuaActionHookType hookType, struct MarioState *m, s32 *cancel),
     (hookType, m, cancel), false)
CALL(u32, smlua_get_action_interaction_type, (struct MarioState *m), (m), 0)
CALL(const BehaviorScript *, smlua_override_behavior, (const BehaviorScript *behavior), (behavior), behavior)
CALL(const BehaviorScript *, smlua_get_original_behavior_from_id, (enum BehaviorId id), (id), NULL)
CALL(const BehaviorScript *, smlua_get_behavior_command, (const BehaviorScript *behavior), (behavior), behavior)
CALL(const char *, smlua_get_behavior_name_from_id, (enum BehaviorId id), (id), NULL)
CALL(CObject *, smlua_push_object, (lua_State *L, u16 lot, void *p, void *extraInfo), (L, lot, p, extraInfo), NULL)
CALL(s64, smlua_get_integer_mod_variable, (u16 modIndex, const char *variable), (modIndex, variable), 0)
CALL(s64, smlua_get_any_integer_mod_variable, (const char *variable), (variable), 0)
CALL(LuaFunction, smlua_get_function_mod_variable, (u16 modIndex, const char *variable), (modIndex, variable), 0)
CALL(bool, smlua_mod_warning, (bool once), (once), false)
CALL(int, smlua_pcall, (lua_State *L, int nargs, int nresults, int errfunc), (L, nargs, nresults, errfunc), 0)
CALL(f32 *, smlua_get_vec3f_for_play_sound, (f32 *pos), (pos), pos)

PAGED(void, smlua_call_behavior_hook, struct Object *object);
void smlua_call_behavior_hook(struct Object *object) {
    if (sOn) { n64smlua_call_behavior_hook(object); }
}
PAGED(void, smlua_mod_error, void);
void smlua_mod_error(void) {
    if (sOn) { n64smlua_mod_error(); }
}
PAGED(void, smlua_logline, void);
void smlua_logline(void) {
    if (sOn) { n64smlua_logline(); }
}
PAGED(void, smlua_cobject_invalidate, void *ptr, u16 lot);
void smlua_cobject_invalidate(void *ptr, u16 lot) {
    if (sOn) { n64smlua_cobject_invalidate(ptr, lot); }
}
PAGED(void, smlua_free, void *ptr, u16 lot);
void smlua_free(void *ptr, u16 lot) {
    if (sOn) {
        n64smlua_free(ptr, lot);
    } else {
        free(ptr);
    }
}

/* ---- the packs' Lua mods ---- */

#define MAX_LUA_MODS 4
static const struct laot_Mod *sLuaMods[MAX_LUA_MODS];
static struct BuiltinMod sListed[MAX_LUA_MODS];
static u32 sLuaModCount;
static const struct laot_Mod *sLoaded[MAX_LUA_MODS]; /* those on when Lua started */
static u32 sLoadedCount;

bool n64_lua_mod_add(const struct laot_Mod *mod, u32 checksum) {
    if (sLuaModCount == MAX_LUA_MODS) { return false; }
    struct BuiltinMod *listed = &sListed[sLuaModCount];
    listed->name = mod->name;
    listed->description = mod->description != NULL ? mod->description : "";
    if (!n64_mod_add(listed, checksum)) { return false; }
    sLuaMods[sLuaModCount++] = mod;
    return true;
}

const struct laot_Mod *n64_lua_mod(u32 i) {
    return i < sLuaModCount ? sLuaMods[i] : NULL;
}

/* those on now, into `mods`: how many */
static u32 mods_on(const struct laot_Mod **mods) {
    u32 count = 0;
    for (u32 i = 0; i < sLuaModCount; i++) {
        if (n64_mod_enabled(&sListed[i])) { mods[count++] = sLuaMods[i]; }
    }
    return count;
}

PAGED(void, smlua_init, void);
PAGED(void, smlua_shutdown, void);

void smlua_shutdown(void) {
    if (!sOn) { return; }
    n64smlua_shutdown();
    sOn = false;
    sLoadedCount = 0;
    n64_lua_activate(sLoaded, 0);
}

/* as a game starts, the host's or joined, and as the mods on change */
void smlua_init(void) {
    smlua_shutdown();
    sLoadedCount = mods_on(sLoaded);
    if (sLoadedCount == 0) { return; }
    u32 start = osGetCount();
    if (!n64_lua_activate(sLoaded, sLoadedCount)) {
        printf("lua: no room for its mods' files\n");
        return;
    }
    sOn = true;
    n64smlua_init();
    if (gLuaState == NULL) { /* (sLoaded kept: not tried again until the mods on change) */
        sOn = false;
        printf("lua: no room for it\n");
        return;
    }
    u32 heap = gN64LuaHeap, loaded = osGetCount();
    n64_lua_collect(); /* what loading left */
    printf("lua: %u mods loaded in %u ms, %u bytes of the heap, %u once collected (%u ms)\n", sLoadedCount,
           (loaded - start) / 46875, heap, gN64LuaHeap, (osGetCount() - loaded) / 46875);
}

/* each frame (n64/src/mods.c) */
void n64_lua_mods_update(void) {
    const struct laot_Mod *on[MAX_LUA_MODS];
    u32 count = mods_on(on);
    bool same = count == sLoadedCount;
    for (u32 i = 0; same && i < count; i++) { same = on[i] == sLoaded[i]; }
    if (!same) { smlua_init(); }
}
