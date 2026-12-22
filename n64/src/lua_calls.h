/* The hooks Lua mods have (n64/src/lua_calls.c): a bit each (enum LuaHookedEventType), set as one hooks it
 * (src/pc/lua/smlua_hooks.c's smlua_hook_event). coopdx's own dispatchers (n64smlua_call_event_hooks_ and the hook's name,
 * n64/src/lua_names.h) are paged code, so they're called only for those, and long. */
#pragma once
#include "types.h"
#include "pc/lua/smlua_hooks.h"

extern u32 gN64LuaHooked[(HOOK_MAX + 31) / 32];
#define LUA_HOOKED(hook) ((gN64LuaHooked[(hook) / 32] >> ((hook) % 32)) & 1)
