/* The console's Lua (n64/lua, whose functions are mods' made C by the app; n64/src/lua_host.c). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>
#include "lua.h"
#include "pc/lua/smlua_cobject.h"

lua_State *n64_lua_open(void); /* a state with coopdx's Lua's libraries (those the console has) */
void n64_lua_close(lua_State *L); /* and its memory given back */
void n64_lua_collect(void); /* gLuaState's garbage */
void n64_lua_globals(lua_State *L); /* coopdx's names, as they're used (n64/src/lua_globals.c) */

extern u32 gN64LuaHeap; /* what it has of the heap */
extern bool gN64LuaOut; /* a mod's call has ended for want of memory since Lua started */
void n64_lua_ended(int status); /* a mod's call has, as Lua gives it */

/* The game's objects' fields read and written with no call (n64/src/lua_fields.c) */
struct LuaObjectField;
void n64_lua_fields_start(lua_State *L);
void n64_lua_field_keep(lua_State *L, u16 lot, const struct LuaObjectField *found);
void n64_lua_code_warm(void); /* n64/src/lua_code.c: what's noted (n64_lua_code_warm_too) made ready to be run */
bool n64_lua_field_kept(lua_State *L, struct LuaObjectField *f);
struct LuaObjectField *n64_lua_field_find(u16 lot, const char *key, struct LuaObjectField *found); /* (paged) */
CObject *n64_lua_object_push(lua_State *L, u16 lot, const void *p);
void n64_lua_object_keep(lua_State *L);
void n64_lua_object_forget(const void *p, u16 lot);
void n64_lua_object_made(const void *p);
bool n64_lua_object_may(const void *p);
void n64_lua_objects_made(lua_State *L);
void n64_lua_sync_tables_start(lua_State *L);
int n64_lua_global(lua_State *L);
int n64_lua_global_find(lua_State *L);

/* What coopdx's Lua (src/pc/lua/smlua.c) does otherwise here: a mod's script pushed (or its error), and its own Lua run */
struct Mod;
struct ModFile;
int n64_lua_load_file(lua_State *L, struct Mod *mod, struct ModFile *file);
void n64_lua_prelude(lua_State *L);
/* gActiveMods made of these mods, for coopdx's Lua to load; FALSE: no room */
struct laot_Mod;
bool n64_lua_activate(const struct laot_Mod *const *mods, u32 count);
bool n64_lua_activate_more(u32 i); /* and those of characters' moves after them: the i-th */
