/* The game's calls of mods' functions (n64/src/lua_hooks.c). */
#pragma once
#include <ultra64.h>
#include "lua.h"

void n64_lua_push_function(lua_State *L, const void *function, int reference);
void n64_lua_push_mario(lua_State *L, int i);
void n64_lua_hooks_stop(void); /* Lua's closed */
extern int gN64LuaHooksFrom; /* src/pc/lua/smlua_hooks.c's */
int smlua_hooked_count(int hookType);
void n64_lua_hooks_warm(const u8 *numbers); /* (paged) */
void n64_lua_code_warm_too(const void *function); /* n64/src/lua_code.c */
extern s32 gN64LuaApartFrom; /* the mods from there on are being loaded (n64/src/lua_calls.c): what they've hooked isn't called yet */
int smlua_hook_event(lua_State *L);
int smlua_hook_character_event(lua_State *L);
int smlua_hook_mod_menu_button(lua_State *L);

/* An event's calls (n64/tools/lua_hook_events.py): what protects them from an error is set once, before the first; one in
 * a call comes back to `log` it and goes on with the next. */
#include "lprefix.h"
#include "lstate.h"
#include "ldo.h"
struct Mod;
struct ModFile;
struct N64LuaCalls {
    luaD_Calls lua;
    struct Mod *mod; /* the ones that were running, and how deep, before them */
    struct ModFile *file;
    s32 depth;
};
void n64_lua_calls_begin(lua_State *L, struct N64LuaCalls *calls);
void n64_lua_call_in(lua_State *L, struct N64LuaCalls *calls, int nargs, int nresults, struct Mod *mod, struct ModFile *file);
void n64_lua_call_failed(lua_State *L, struct N64LuaCalls *calls);
#define N64_LUA_CALLS_BEGIN(from, log)      \
    struct N64LuaCalls calls;               \
    volatile int i = from;                  \
    n64_lua_calls_begin(L, &calls);         \
    if (setjmp(calls.lua.jump.b) != 0) {    \
        n64_lua_call_failed(L, &calls);     \
        log                                 \
        i++;                                \
    }
#define N64_LUA_CALLS_END(result)           \
    do {                                    \
        luaD_callsend(L, &calls.lua);       \
        return result;                      \
    } while (0)
extern s32 gN64ContextDepth[]; /* n64/src/frame.c: how deep in each of coopdx's contexts the game is */
