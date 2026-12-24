/* coopdx's names in Lua, its constants and functions, which are in the cartridge until a script first uses one
 * (n64/tools/lua_globals.py's table, build/n64gen/lua_globals.s): what _G has none of comes here (its metatable's
 * __index), and is _G's own from then on. A function coopdx has and the console hasn't yet is a stand-in, which says so
 * in the log the first time it's called, and gives nothing. */
#include <ultra64.h>
#include <string.h>
#include "types.h"
#include "pc/network/network.h"
#include "pc/network/packets/packet.h"
#include "game/object_list_processor.h"
#include "lua_host.h"
#include "lprefix.h"
#include "lauxlib.h"
#include "lobject.h"
#include "ltable.h"
#include "lvm.h"

#define SLOTS 8192
extern const u32 gN64LuaSlots[SLOTS], gN64LuaRecords[];
enum { INT, UINT, FLOAT, STRING, FUNCTION, CONSOLE };
struct Record {
    union { u32 u; s32 i; f32 f; const char *s; lua_CFunction function; } value;
    u8 kind;
    char name[];
};
static const s32 sConsoles[] = { MAX_PLAYERS, PACKET_LENGTH, MAX_RX_SEQ_IDS, OBJECT_POOL_CAPACITY };

static int stand_in(lua_State *L) {
    if (!lua_toboolean(L, lua_upvalueindex(2))) {
        printf("lua: %s isn't on the console yet\n", lua_tostring(L, lua_upvalueindex(1)));
        lua_pushboolean(L, 1);
        lua_replace(L, lua_upvalueindex(2));
    }
    return 0;
}

static const struct Record *find(const char *name) {
    u32 h = 0x811C9DC5;
    for (const char *c = name; *c != '\0'; c++) { h = (h ^ (u8) *c) * 0x01000193; }
    for (u32 i = h % SLOTS; gN64LuaSlots[i] != 0; i = (i + 1) % SLOTS) {
        if (gN64LuaSlots[i] >> 24 != h >> 24) { continue; }
        const struct Record *r = (const struct Record *) &gN64LuaRecords[gN64LuaSlots[i] & 0xFFFFFF];
        if (strcmp(r->name, name) == 0) { return r; }
    }
    return NULL;
}

/* whether coopdx has it (n64/lua/lvm.c's aotcoopdxs) */
int n64_lua_global_is(const char *name) { return find(name) != NULL; }

/* __index(_G, key), from n64_lua_global (n64/src/lua_fields.c) */
int n64_lua_global_find(lua_State *L) {
    const struct Record *r = lua_type(L, 2) == LUA_TSTRING ? find(lua_tostring(L, 2)) : NULL;
    if (r == NULL) { return 0; }
    switch (r->kind) {
        case INT: lua_pushinteger(L, r->value.i); break;
        case UINT: lua_pushinteger(L, r->value.u); break;
        case FLOAT: lua_pushnumber(L, r->value.f); break;
        case STRING: lua_pushstring(L, r->value.s); break;
        case CONSOLE: lua_pushinteger(L, sConsoles[r->value.u]); break;
        case FUNCTION:
            if (r->value.function != NULL) {
                lua_pushcfunction(L, r->value.function);
            } else {
                lua_pushvalue(L, 2);
                lua_pushboolean(L, 0);
                lua_pushcclosure(L, stand_in, 2);
            }
            break;
    }
    lua_pushvalue(L, 2);
    lua_pushvalue(L, -2);
    lua_rawset(L, 1);
    return 1;
}

/* Whether global `name`, which has `v` (nil: it's in the cartridge still), is coopdx's own, that a mod's compiled code takes
 * for granted (n64/lua/lvm.c's luaV_aotready; `g`, of the table of which this is the console's) */
int luaV_aotcoopdxs(const TValue *v, const char *name, const lua_AotGranted *g) {
    const struct Record *r = find(name);
    if (r == NULL) { /* one of the game's objects, or an array of them (smlua_cobject_init_globals) */
        if (g->kind != LUA_AOTNATIVE) { return false; }
        if (ttistable(v)) { v = luaH_getint(hvalue(v), 0); }
        return ttisfulluserdata(v) && ((const CObject *) getudatamem(uvalue(v)))->pointer == gN64LuaNatives[g->i];
    }
    if (ttisnil(v)) { return true; }
    switch (r->kind) {
        case INT: return ttisinteger(v) && ivalue(v) == r->value.i;
        case UINT: return ttisinteger(v) && ivalue(v) == r->value.u;
        case FLOAT: return ttisfloat(v) && fltvalue(v) == r->value.f;
        case CONSOLE: return ttisinteger(v) && ivalue(v) == sConsoles[r->value.u];
        case FUNCTION: return r->value.function != NULL ? ttislcf(v) && fvalue(v) == r->value.function : ttisCclosure(v) && clCvalue(v)->f == stand_in;
        default: return false;
    }
}

void n64_lua_globals(lua_State *L) {
    lua_pushglobaltable(L);
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, n64_lua_global);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_pop(L, 1);
}
