/* The hooks Lua mods have (n64/src/lua_calls.c): a bit each (enum LuaHookedEventType), set as one hooks it
 * (src/pc/lua/smlua_hooks.c's smlua_hook_event). coopdx's own dispatchers (n64smlua_call_event_hooks_ and the hook's name,
 * n64/src/lua_names.h) are paged code, so they're called only for those, and long. */
#pragma once
#include "types.h"
#include "pc/lua/smlua_hooks.h"

extern u32 gN64LuaHooked[(HOOK_MAX + 31) / 32];
extern bool gN64GeoHooks; /* and of those for a model's nodes that they mark (src/game/rendering_graph_node.c), any */
extern bool gN64LuaParts; /* whether they ask where Mario's hands and other parts are drawn, which is kept only then (n64/src/lua_host.c) */
/* and the game's behaviors they've hooked, a bit each */
extern u32 gN64LuaBehaviors[32];
static inline void n64_lua_behavior_hooked(u32 id) {
    if (id < 32 * 32) { gN64LuaBehaviors[id / 32] |= 1u << id % 32; } /* (a mod's own are past those) */
}
/* What a mod is called in a packet: its id and the number of the game of Lua's it's of (the host's: another each time its
 * Lua mods start again), whatever its place in gActiveMods, each console's own; and whose a key is: its place, or 0xFFFF,
 * no mod's that's on here now. */
u32 n64_lua_mod_key(u16 index);
struct BuiltinMod;
bool n64_lua_pack_on(u32 checksum); /* whether the mod of a pack is on, its scripts loaded or about to be */
s32 n64_lua_pack_index(u32 checksum); /* that mod's place among those that run, or -1 */
const struct laot_Mod *n64_lua_hack(void); /* the ROM hack that's on, whose stars go in a save of its own (n64/src/hack_save.c); NULL: none */
struct Mod *n64_lua_mod_running(const struct BuiltinMod *mod); /* a mod's listed (n64/src/mods.h) as Lua has it; NULL: it isn't on */
u16 n64_lua_mod_of_key(u32 key);
void network_send_lua_sync_table_fields(void); /* what's to be sent of sync tables, sent (packet_lua_sync_table.c) */
extern u16 gN64LuaGame;
bool n64_lua_mods_stale(void); /* those on aren't those Lua started with: it starts again this frame */
/* The delivered packs' (n64/src/characters.c), after the ROM's: off, and whether Lua had one on (it stops now); and no
 * longer the game's, once nothing has anything of theirs. */
bool n64_lua_mods_delivered_off(void);
void n64_lua_mods_delivered_forget(void);

#define LUA_HOOKED(hook) (((gN64LuaHooked[(hook) / 32] >> ((hook) % 32)) & 1) && n64_lua_playing(hook))
bool n64_lua_playing(u32 hook); /* whether mods have it called now: not in the menus, but for the network's */
