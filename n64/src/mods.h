/* Built-in mods: coopdx's mods (mods/, in Lua on PC), written in C and built into the console's game, which
 * has no room for Lua. A mod hooks coopdx's events as its Lua would (hook_event): one function for each of
 * coopdx's hooks (src/pc/lua/smlua_hook_events.inl), with the game's own C signature, the outputs through
 * their pointers. Each returns whether it set its outputs: for coopdx's hooks that stop at the first that
 * did (HOOK_RETURN_ON_OUTPUT_SET); for the others it's ignored. The game calls the enabled mods' hooks where
 * coopdx calls Lua's (build/n64gen/mod_hooks.c, from n64/tools/mod_hooks.py).
 * As a Lua mod has gGlobalSyncTable, network_send and mod_storage, a mod can have: values the host shares
 * (`shared`: each player's copy is the host's, sent when it changes and when someone joins), messages to the
 * host's copy of the mod (n64_mod_send_to_host, `on_message`), and storage on the console's EEPROM
 * (`storage`, read at boot, written by n64_mod_storage_save). */
#pragma once
#include <stdbool.h>
#include "types.h"
#include "pc/lua/smlua_hooks.h"

#define OUTPUT
#define SMLUA_EVENT_HOOK(hookEventType, hookReturn, ...) bool (*hookEventType)(__VA_ARGS__);
struct ModHooks {
#include "pc/lua/smlua_hook_events.inl"
};
#undef SMLUA_EVENT_HOOK
#undef OUTPUT

struct BuiltinMod {
    const char *name;
    const char *description;
    struct ModHooks hooks;
    void *shared;
    u16 sharedSize;
    void *storage;
    u16 storageSize;
    /* on the host: a player's message (n64_mod_send_to_host), from its global index */
    void (*on_message)(u8 fromGlobalIndex, const u8 *data, u16 length);
    /* For a mod that keeps something while it's off, to show once it's on (Personal Star Count: who got each
     * star), or puts back what it changed once it's off (Hide & Seek: its save and the game's settings): called
     * each frame, on or off, before the hooks; and the host takes its players' messages while it's off too. */
    void (*keep)(void);
};

/* Every console's, in the same order (n64/src/mods.c): which are on is the host's choice. */
extern const struct BuiltinMod *const gBuiltinMods[];
extern const u8 gBuiltinModCount;
extern u32 gBuiltinModsEnabled; /* bit i: gBuiltinMods[i] */

bool n64_mod_enabled(const struct BuiltinMod *mod);
/* to the host's copy of the mod (this console's own, delivered now, when it's the host) */
void n64_mod_send_to_host(const struct BuiltinMod *mod, const void *data, u16 length);
void n64_mod_storage_save(const struct BuiltinMod *mod);

extern const struct BuiltinMod gModFasterSwimming;
extern const struct BuiltinMod gModPersonalStarCount;
extern const struct BuiltinMod gModHorse;
extern const struct BuiltinMod gModHideAndSeek;
