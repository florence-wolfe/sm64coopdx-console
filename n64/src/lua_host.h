/* The console's Lua (n64/lua, whose functions are mods' made C by the app; n64/src/lua_host.c). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>
#include "lua.h"

lua_State *n64_lua_open(void); /* a state with coopdx's Lua's libraries (those the console has) */
void n64_lua_close(lua_State *L); /* and its memory given back */
void n64_lua_collect(void); /* gLuaState's garbage */
void n64_lua_globals(lua_State *L); /* coopdx's names, as they're used (n64/src/lua_globals.c) */

extern u32 gN64LuaHeap; /* what it has of the heap */

/* What coopdx's Lua (src/pc/lua/smlua.c) does otherwise here: a mod's script pushed (or its error), and its own Lua run */
struct Mod;
struct ModFile;
int n64_lua_load_file(lua_State *L, struct Mod *mod, struct ModFile *file);
void n64_lua_prelude(lua_State *L);
/* gActiveMods made of these mods, for coopdx's Lua to load; FALSE: no room */
struct laot_Mod;
bool n64_lua_activate(const struct laot_Mod *const *mods, u32 count);
