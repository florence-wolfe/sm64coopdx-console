/* The console's Lua (n64/lua, whose functions are mods' made C by the app; n64/src/lua_host.c). */
#pragma once
#include "lua.h"

lua_State *n64_lua_open(void); /* a state with coopdx's Lua's libraries (those the console has) */
void n64_lua_close(lua_State *L); /* and its memory given back */

extern u32 gN64LuaHeap; /* what it has of the heap */
