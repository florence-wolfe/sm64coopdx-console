/* Built-in mods: coopdx's mods (mods/, in Lua on PC), written in C and built into the console's game, which
 * has no room for Lua. A mod hooks coopdx's events as its Lua would (hook_event): one function for each of
 * coopdx's hooks (src/pc/lua/smlua_hook_events.inl), with the game's own C signature, the outputs through
 * their pointers. Each returns whether it set its outputs: for coopdx's hooks that stop at the first that
 * did (HOOK_RETURN_ON_OUTPUT_SET); for the others it's ignored. The game calls the enabled mods' hooks where
 * coopdx calls Lua's (build/n64gen/mod_hooks.c, from n64/tools/mod_hooks.py). */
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
};

/* Every console's, in the same order (n64/src/mods.c): which are on is the host's choice. */
extern const struct BuiltinMod *const gBuiltinMods[];
extern const u8 gBuiltinModCount;
extern u32 gBuiltinModsEnabled; /* bit i: gBuiltinMods[i] */

extern const struct BuiltinMod gModFasterSwimming;
