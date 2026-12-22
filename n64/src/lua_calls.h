/* The hooks Lua mods have (n64/src/lua_calls.c): a bit each (enum LuaHookedEventType), set as one hooks it
 * (src/pc/lua/smlua_hooks.c's smlua_hook_event). coopdx's own dispatchers (n64smlua_call_event_hooks_ and the hook's name,
 * n64/src/lua_names.h) are paged code, so they're called only for those, and long. */
#pragma once
#include "types.h"
#include "pc/lua/smlua_hooks.h"

extern u32 gN64LuaHooked[(HOOK_MAX + 31) / 32];
/* and the game's behaviors they've hooked, a bit each */
extern u32 gN64LuaBehaviors[32];
static inline void n64_lua_behavior_hooked(u32 id) {
    if (id < 32 * 32) { gN64LuaBehaviors[id / 32] |= 1u << id % 32; } /* (a mod's own are past those) */
}
#define LUA_HOOKED(hook) ((gN64LuaHooked[(hook) / 32] >> ((hook) % 32)) & 1)
