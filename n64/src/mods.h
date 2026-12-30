/* Built-in mods: coopdx's mods (mods/, in Lua on PC), written in C and built into the console's game, which
 * has no room for Lua. A mod hooks coopdx's events as its Lua would (hook_event): one function for each of
 * coopdx's hooks (src/pc/lua/smlua_hook_events.inl), with the game's own C signature, the outputs through
 * their pointers. Each returns whether it set its outputs: for coopdx's hooks that stop at the first that
 * did (HOOK_RETURN_ON_OUTPUT_SET); for the others it's ignored. The game calls the enabled mods' hooks where
 * coopdx calls Lua's (build/n64gen/mod_hooks.c, from n64/tools/mod_hooks.py).
 * As a Lua mod has gGlobalSyncTable, network_send and mod_storage, a mod can have: values the host shares
 * (`shared`: each player's copy is the host's, sent when it changes and when someone joins), messages to the
 * host's copy of the mod (n64_mod_send_to_host, `on_message`), and storage in the console's save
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
    /* the kinds of mod it is that only one of can be on, words, as a coopdx mod's `-- incompatible:` ("gamemode"); NULL: none */
    const char *incompatible;
};

/* A console's (n64/src/mods.c): the game's, then its packs' (n64/src/characters.c), as it got them; consoles in a
 * game can have different ones, in different orders, and know each by its id (its name's and pack's). Which are on is
 * the host's choice, sent by their ids. */
#define MAX_MODS 32
extern const struct BuiltinMod *gBuiltinMods[MAX_MODS];
extern u8 gBuiltinModCount;
extern u32 gBuiltinModsEnabled; /* bit i: gBuiltinMods[i] */

void n64_mods_list(void); /* the game's own, as it starts: before its packs' */
bool n64_mod_add(const struct BuiltinMod *mod, u32 checksum); /* a pack's (its checksum), after them; FALSE: no room */
void n64_mod_remove(const struct BuiltinMod *mod); /* a delivered pack's in Lua, which goes with it */
const struct BuiltinMod *n64_mod_named(const char *name); /* NULL: none */
bool n64_mod_enabled(const struct BuiltinMod *mod);
void n64_mod_enable(const struct BuiltinMod *mod, bool on);
bool n64_mod_clashes(u8 i); /* gBuiltinMods[i], off, can't be switched on beside one that is */
u32 n64_mod_id(const struct BuiltinMod *mod); /* what it's called on every console */
/* to the host's copy of the mod (this console's own, delivered now, when it's the host) */
void n64_mod_send_to_host(const struct BuiltinMod *mod, const void *data, u16 length);
void n64_mod_storage_save(const struct BuiltinMod *mod);
void n64_mod_storage_again(const struct BuiltinMod *mod);

/* The mods' entries in the save, each a header and its data in whole blocks of 8 bytes (n64/src/mods.c) */
#define STORAGE_END 4096 /* the SRAM's 32 KB */
#define STORAGE_MAGIC 0x4D53 /* "MS" */
struct StorageHeader {
    u16 magic;
    u8 mod; /* a game's mod's place in sGameMods; a pack's mod's name's hash's top byte (0, name 0: given up) */
    u8 sum;
    u16 size;
    u16 name; /* the rest of a pack's mod's hash; 0 for a game's mod's (unused before packs had mods) */
};
u16 n64_storage_list(void); /* the packs' mods' first block, one entry after another from there; 0: nothing's saved */
/* a Lua mod's entry (n64/src/mod_files.c, paged): what's saved, to be freed, and `size` bytes after a header's room saved */
u8 *n64_files_saved(const char *mod, u32 *size) __attribute__((long_call));
bool n64_files_save(const char *mod, u8 *entry, u32 size) __attribute__((long_call));
/* what Lua mods changed in their storage, written (n64/src/mod_storage.c, paged), if there is any */
extern bool gN64LuaStorageChanged;
void n64_lua_storage_write(void) __attribute__((long_call));
/* the mods on, in a packet of the host's (the join, each change), and as one of the host's has them */
struct Packet;
void n64_mods_write_enabled(struct Packet *p);
void n64_mods_read_enabled(struct Packet *p);

/* weak: one made a pack's instead (N64_PACK_MODS, n64/Makefile) isn't the game's, and its address is NULL */
extern const struct BuiltinMod gModFasterSwimming __attribute__((weak));
extern const struct BuiltinMod gModPersonalStarCount __attribute__((weak));
extern const struct BuiltinMod gModHorse __attribute__((weak));
extern const struct BuiltinMod gModHideAndSeek __attribute__((weak));
