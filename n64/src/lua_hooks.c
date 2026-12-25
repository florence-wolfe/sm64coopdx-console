/* The game's calls of mods' functions: some 50 a frame in a round of Flood's, each of which took 2,000 cycles before the
 * function's first instruction, in ten functions of coopdx's and Lua's. This is all of it: coopdx's smlua_call_hook
 * (src/pc/lua/smlua_hooks.c), with Lua's own call of the function (n64/lua/ldo.c's luaD_handledcall). */
#include <ultra64.h>
#include <string.h>
#include "types.h"
#include "lprefix.h"
#include "lua.h"
#include "lauxlib.h"
#include "lobject.h"
#include "lstate.h"
#include "ldo.h"
#include "pc/debug_context.h"
#include "pc/pc_main.h"
#include "pc/lua/smlua.h"
#include "pc/network/network.h"
#include "lua_hooks.h"
#include "lua_host.h"

int smlua_error_handler(lua_State *L) __attribute__((long_call)); /* src/pc/lua/smlua.c, paged */

int n64smlua_call_hook(lua_State *L, int nargs, int nresults, UNUSED int errfunc, struct Mod *activeMod, struct ModFile *activeModFile) {
    if (!gGameInited) { return 0; } /* (none while the game starts) */
    struct Mod *mod = gLuaActiveMod;
    struct ModFile *file = gLuaActiveModFile;
    gLuaActiveMod = activeMod;
    gLuaActiveModFile = activeModFile;
    gLuaLastHookMod = activeMod;
    gSmLuaConvertSuccess = true;
    gN64ContextDepth[CTX_HOOK]++;
    int error = luaD_handledcall(L, nargs, nresults, smlua_error_handler);
    gN64ContextDepth[CTX_HOOK]--;
    n64_lua_ended(error);
    if (error != LUA_OK) { L->top--; } /* the error's value */
    gLuaActiveMod = mod;
    gLuaActiveModFile = file;
    return error;
}

/* The same of an event's, protected together (n64/src/lua_hooks.h) */
void n64_lua_calls_begin(lua_State *L, struct N64LuaCalls *calls) {
    calls->mod = gLuaActiveMod;
    calls->file = gLuaActiveModFile;
    calls->depth = gN64ContextDepth[CTX_HOOK];
    luaD_callsbegin(L, &calls->lua, smlua_error_handler);
}
static void leave(const struct N64LuaCalls *calls) {
    gN64ContextDepth[CTX_HOOK] = calls->depth;
    gLuaActiveMod = calls->mod;
    gLuaActiveModFile = calls->file;
}
void n64_lua_call_in(lua_State *L, struct N64LuaCalls *calls, int nargs, int nresults, struct Mod *mod, struct ModFile *file) {
    if (!gGameInited) { /* (none while the game starts: it gives nothing) */
        L->top -= nargs + 1;
        for (; nresults > 0; nresults--) { setnilvalue(L->top++); }
        return;
    }
    gLuaActiveMod = mod;
    gLuaActiveModFile = file;
    gLuaLastHookMod = mod;
    gSmLuaConvertSuccess = true;
    gN64ContextDepth[CTX_HOOK]++;
    luaD_callsone(L, nargs, nresults);
    leave(calls);
}
void n64_lua_call_failed(lua_State *L, struct N64LuaCalls *calls) {
    n64_lua_ended(calls->lua.jump.status);
    luaD_callsfailed(L, &calls->lua);
    leave(calls);
}

/* A hooked function, which the registry's `reference` keeps; NULL: one that isn't Lua's, or another in its place now */
void n64_lua_push_function(lua_State *L, const void *function, int reference) {
    if (function == NULL) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, reference);
        return;
    }
    setclLvalue(L, L->top, (LClosure *) function);
    L->top++;
}

/* gMarioStates[i], as Lua had them when it was first asked for one: in a table of their own, so that they stay */
static Udata *sMarios[MAX_PLAYERS];
void n64_lua_push_mario(lua_State *L, int i) {
    if (sMarios[0] == NULL) {
        lua_getglobal(L, "gMarioStates");
        lua_createtable(L, MAX_PLAYERS, 0);
        for (u32 k = 0; k < MAX_PLAYERS; k++) {
            lua_rawgeti(L, -2, k);
            sMarios[k] = uvalue(L->top - 1);
            lua_rawseti(L, -2, k + 1);
        }
        luaL_ref(L, LUA_REGISTRYINDEX);
        lua_pop(L, 1);
    }
    setuvalue(L, L->top, sMarios[i]);
    L->top++;
}
void n64_lua_hooks_stop(void) {
    bzero(sMarios, sizeof(sMarios));
}
