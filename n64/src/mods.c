/* The built-in mods (n64/src/mods.h): which there are and each one's id, which are on as the host sends them, what
 * the host shares with its players, the players' messages to the host, and their storage in the save; and the
 * hooks coopdx dispatches by hand
 * (src/pc/lua/smlua_hooks.c): the HUD's, and the others (nametags, collision), which no built-in mod uses
 * yet, so they call only Lua's. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "macros.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/packets/packet.h"
#include "pc/djui/djui_hud_utils.h"
#include "mods.h"
#include "lua_calls.h"
#include "mod_assets.h"
#include "moves.h"
#include "hud_kept.h"
#include "hack_save.h"

static const struct BuiltinMod *const sGameMods[] = {
    &gModFasterSwimming,
    &gModPersonalStarCount,
    &gModHorse,
    &gModHideAndSeek,
};
const struct BuiltinMod *gBuiltinMods[MAX_MODS];
u8 gBuiltinModCount = 0;
u32 gBuiltinModsEnabled = 0;
STATIC_ASSERT(MAX_MODS <= 32, "a bit each in gBuiltinModsEnabled");
/* Each one's id, which every console that has it gives it: its name's hash, then its pack's checksum's (the game's
 * own, 0), as a console can have a mod of one name from two packs (two versions of it, one delivered before). */
static u32 sIds[MAX_MODS];
static u8 sGameModCount; /* the game's own, first */
static bool sStorageRead; /* n64_mods_init's done: a mod added after reads its own */
static void storage_read(u8 i);

/* FNV-1a, on from h */
static u32 hash(u32 h, const void *bytes, u32 length) {
    for (u32 i = 0; i < length; i++) { h = (h ^ ((const u8 *) bytes)[i]) * 0x01000193; }
    return h;
}

static void add(const struct BuiltinMod *mod, u32 checksum) {
    sIds[gBuiltinModCount] = hash(hash(0x811C9DC5, mod->name, strlen(mod->name)), &checksum, sizeof(checksum));
    gBuiltinMods[gBuiltinModCount++] = mod;
}

void n64_mods_list(void) {
    for (u32 i = 0; i < ARRAY_COUNT(sGameMods); i++) {
        if (sGameMods[i] != NULL) { add(sGameMods[i], 0); }
    }
    sGameModCount = gBuiltinModCount;
}

bool n64_mod_add(const struct BuiltinMod *mod, u32 checksum) {
    if (gBuiltinModCount == MAX_MODS) { return false; }
    add(mod, checksum);
    if (sStorageRead) { storage_read(gBuiltinModCount - 1); }
    return true;
}

const struct BuiltinMod *n64_mod_named(const char *name) {
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        if (strcmp(gBuiltinMods[i]->name, name) == 0) { return gBuiltinMods[i]; }
    }
    return NULL;
}

enum ModMessage {
    MOD_SHARED,  /* host to players: a mod's shared values */
    MOD_TO_HOST, /* player to host: a message for the host's copy of a mod */
};
#define MOD_MESSAGE_MAX 900 /* in a coopdx packet (PACKET_LENGTH) */

static u8 mod_index(const struct BuiltinMod *mod) {
    u8 i = 0;
    while (gBuiltinMods[i] != mod) { i++; }
    return i;
}

/* the mod of an id, by its index: gBuiltinModCount if this console hasn't it */
static u8 id_index(u32 id) {
    u8 i = 0;
    while (i < gBuiltinModCount && sIds[i] != id) { i++; }
    return i;
}

u32 n64_mod_id(const struct BuiltinMod *mod) {
    return sIds[mod_index(mod)];
}

bool n64_mod_enabled(const struct BuiltinMod *mod) {
    return (gBuiltinModsEnabled >> mod_index(mod)) & 1;
}

void n64_mod_enable(const struct BuiltinMod *mod, bool on) {
    u32 bit = 1u << mod_index(mod);
    gBuiltinModsEnabled = on ? gBuiltinModsEnabled | bit : gBuiltinModsEnabled & ~bit;
}

/* whether a word of a's is one of b's */
static bool share_word(const char *a, const char *b) {
    for (const char *x = a; *x != '\0'; x++) {
        if (*x == ' ' || (x != a && x[-1] != ' ')) { continue; }
        u32 n = 0;
        while (x[n] != '\0' && x[n] != ' ') { n++; }
        for (const char *y = b; *y != '\0'; y++) {
            if ((y == b || y[-1] == ' ') && strncmp(x, y, n) == 0 && (y[n] == '\0' || y[n] == ' ')) { return true; }
        }
    }
    return false;
}

/* coopdx's rule (src/pc/mods/mods_utils.c's mods_update_selectable), but for two of the game's own: Hide & Seek waits
 * while HORSE is played */
bool n64_mod_clashes(u8 i) {
    if (((gBuiltinModsEnabled >> i) & 1) || gBuiltinMods[i]->incompatible == NULL) { return false; }
    for (u8 k = 0; k < gBuiltinModCount; k++) {
        if (!((gBuiltinModsEnabled >> k) & 1) || (i < sGameModCount && k < sGameModCount)) { continue; }
        const char *other = gBuiltinMods[k]->incompatible;
        if (other != NULL && share_word(gBuiltinMods[i]->incompatible, other)) { return true; }
    }
    return false;
}

/* ---- which are on: the host's, by their ids ---- */

void n64_mods_write_enabled(struct Packet *p) {
    u8 count = 0;
    for (u8 i = 0; i < gBuiltinModCount; i++) { count += (gBuiltinModsEnabled >> i) & 1; }
    /* (n64/src/lua_calls.c) with them just switched on, Lua's to start again this frame, the number it will have: told the
     * last one's, a player that joins in that frame started it for the join and again for the new number, 3.4 seconds of
     * Flood's in one frame, past the watchdog's 3 */
    u16 game = gN64LuaGame + n64_lua_mods_stale();
    packet_write(p, &game, sizeof(u16));
    packet_write(p, &count, sizeof(u8));
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        if ((gBuiltinModsEnabled >> i) & 1) { packet_write(p, &sIds[i], sizeof(u32)); }
    }
    n64_moves_write(p);
}

/* those this console has (a guest's own others off) */
void n64_mods_read_enabled(struct Packet *p) {
    u8 count = 0;
    packet_read(p, &gN64LuaGame, sizeof(u16));
    packet_read(p, &count, sizeof(u8));
    gBuiltinModsEnabled = 0;
    for (u8 k = 0; k < count && k < MAX_MODS; k++) {
        u32 id = 0;
        packet_read(p, &id, sizeof(u32));
        u8 i = id_index(id);
        if (i < gBuiltinModCount) {
            gBuiltinModsEnabled |= 1u << i;
        } else {
            printf("mods: the host's mod %08x isn't one this console has\n", id);
        }
    }
    n64_moves_read(p);
}

/* ---- shared values: the host's, sent when they change and when someone joins ---- */

static u8 *sSentShared[32]; /* what the host sent last */
static u32 sSharedSent;     /* a bit each: sent since the last join or enabling */
/* Each mod's sends of its values, numbered: reliable packets aren't ordered, and one sent again (lost the first
 * time) can come after a newer one, which took a player's values back (HORSE's run back before its start, its
 * watchers out to the castle). The host's last number, and a player's last taken, in this game (sSharedTaken). */
static u16 sSharedNumber[32];
static u32 sSharedTaken;

static void send_shared(u8 i) {
    const struct BuiltinMod *mod = gBuiltinMods[i];
    struct Packet p = { 0 };
    u8 kind = MOD_SHARED;
    u16 number = ++sSharedNumber[i];
    packet_init(&p, PACKET_N64_MOD, true, PLMT_NONE);
    packet_write(&p, &kind, sizeof(u8));
    packet_write(&p, &sIds[i], sizeof(u32));
    packet_write(&p, &number, sizeof(u16));
    packet_write(&p, (u16 *) &mod->sharedSize, sizeof(u16));
    packet_write(&p, mod->shared, mod->sharedSize);
    network_send(&p);
}

/* whether any that's on has a hook on a search for a floor (src/game/platform_displacement.c) */
bool n64_find_floor_hooked(void) {
    if (LUA_HOOKED(HOOK_ON_FIND_FLOOR)) { return true; }
    for (u32 i = 0; i < gBuiltinModCount && (gBuiltinModsEnabled >> i) != 0; i++) {
        if (((gBuiltinModsEnabled >> i) & 1) && gBuiltinMods[i]->hooks.HOOK_ON_FIND_FLOOR != NULL) { return true; }
    }
    return false;
}
/* and on a surface being added (src/engine/surface_load.c) */
bool n64_add_surface_hooked(void) {
    if (LUA_HOOKED(HOOK_ON_ADD_SURFACE)) { return true; }
    for (u32 i = 0; i < gBuiltinModCount && (gBuiltinModsEnabled >> i) != 0; i++) {
        if (((gBuiltinModsEnabled >> i) & 1) && gBuiltinMods[i]->hooks.HOOK_ON_ADD_SURFACE != NULL) { return true; }
    }
    return false;
}

/* each frame, after the network's update (src/pc/pc_main.c's smlua_update) */
void n64_mods_update(void) {
    static u32 sConnected; /* a bit for each player's global index */
    static u32 sEnabled;
    if (gBuiltinModsEnabled != sEnabled) { /* what the mods set in the player list is theirs to set again */
        for (u8 i = 0; i < MAX_PLAYERS; i++) { network_player_set_description(&gNetworkPlayers[i], NULL, 0, 0, 0, 0); }
        sEnabled = gBuiltinModsEnabled;
    }
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        if (gBuiltinMods[i]->keep != NULL) { gBuiltinMods[i]->keep(); }
    }
    void n64_lua_mods_update(void); /* n64/src/lua_calls.c */
    n64_lua_mods_update();
    smlua_call_event_hooks(HOOK_UPDATE);
    network_send_lua_sync_table_fields(); /* the frame's */
    n64_mod_assets_update();
    n64_hud_kept_update();
    if (gNetworkType != NT_CLIENT) { sSharedTaken = 0; } /* a game joined next numbers its own */
    if (gNetworkType != NT_SERVER) { return; }
    u32 connected = 0;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected) { connected |= 1u << gNetworkPlayers[i].globalIndex; }
    }
    if (connected & ~sConnected) { sSharedSent = 0; } /* someone joined: everyone gets everything again */
    sConnected = connected;
    if (network_player_connected_count() < 2) { return; }
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        const struct BuiltinMod *mod = gBuiltinMods[i];
        if (!((gBuiltinModsEnabled >> i) & 1) || mod->sharedSize == 0) {
            sSharedSent &= ~(1u << i);
            continue;
        }
        if (sSentShared[i] == NULL) { sSentShared[i] = malloc(mod->sharedSize); }
        if ((sSharedSent >> i) & 1 && memcmp(sSentShared[i], mod->shared, mod->sharedSize) == 0) { continue; }
        send_shared(i);
        memcpy(sSentShared[i], mod->shared, mod->sharedSize);
        sSharedSent |= 1u << i;
    }
}

/* ---- messages to the host ---- */

void n64_mod_send_to_host(const struct BuiltinMod *mod, const void *data, u16 length) {
    if (gNetworkType != NT_CLIENT) {
        u8 self = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
        if (mod->on_message != NULL) { mod->on_message(self, data, length); }
        return;
    }
    if (gNetworkPlayerServer == NULL || length > MOD_MESSAGE_MAX) { return; }
    struct Packet p = { 0 };
    u8 kind = MOD_TO_HOST;
    packet_init(&p, PACKET_N64_MOD, true, PLMT_NONE);
    packet_write(&p, &kind, sizeof(u8));
    packet_write(&p, &sIds[mod_index(mod)], sizeof(u32));
    packet_write(&p, &length, sizeof(u16));
    packet_write(&p, (void *) data, length);
    network_send_to(gNetworkPlayerServer->localIndex, &p);
}

void network_receive_n64_mod(struct Packet *p) {
    static u8 sData[MOD_MESSAGE_MAX];
    u8 kind;
    u32 id;
    u16 length, number = 0;
    packet_read(p, &kind, sizeof(u8));
    packet_read(p, &id, sizeof(u32));
    if (kind == MOD_SHARED) { packet_read(p, &number, sizeof(u16)); }
    packet_read(p, &length, sizeof(u16));
    u8 i = id_index(id);
    if (i >= gBuiltinModCount || length > MOD_MESSAGE_MAX) { return; }
    const struct BuiltinMod *mod = gBuiltinMods[i];
    packet_read(p, sData, length);
    if (kind == MOD_SHARED && gNetworkType == NT_CLIENT && length == mod->sharedSize) {
        if (((sSharedTaken >> i) & 1) && (s16) (number - sSharedNumber[i]) <= 0) { return; } /* older */
        sSharedNumber[i] = number;
        sSharedTaken |= 1u << i;
        memcpy(mod->shared, sData, length);
    } else if (kind == MOD_TO_HOST && gNetworkType == NT_SERVER && mod->on_message != NULL
               && (((gBuiltinModsEnabled >> i) & 1) || mod->keep != NULL) && p->localIndex < MAX_PLAYERS) {
        mod->on_message(gNetworkPlayers[p->localIndex].globalIndex, sData, length);
    }
}

/* ---- storage: the save's blocks after the console's settings (n64/src/settings.c's 64-69), each mod's
 * that has some a block of header (its magic, its place, size and the data's sum) and its data: the game's mods' from
 * block 72, each in turn; then the packs' mods', one after another as each first came, each one's place in its header
 * its name's hash, found wherever it is (a console's packs differ from one start to the next, and come as it plays),
 * and kept there while it fits (else moved past the others, its old place given up). A Lua mod's files are in that list
 * too (n64/src/mod_files.c), and a ROM hack's save (n64/src/hack_save.c); with that in use, Personal Star Count's owners of its files' stars, its own
 * storage's place in the list by both names. With no SRAM, none. The save is the cartridge's SRAM, in the EEPROM's 8-byte blocks before it
 * (n64/src/save.c). ---- */

#define STORAGE_BLOCK 72
STATIC_ASSERT(sizeof(struct StorageHeader) == 8, "a block");

extern s8 gEepromProbe; /* src/game/game_init.c */
s32 n64_save_read(u16 block, void *buffer, u32 bytes); /* n64/src/save.c */
void n64_save_write(u16 block, const void *buffer, u32 bytes);
static u8 *sSavedStorage[MAX_MODS]; /* what the save has: header and data, whole blocks */
static u16 sStorageAt[MAX_MODS];    /* their first block */

static u16 storage_blocks(u16 size) {
    return 1 + (size + 7) / 8;
}

/* the game's mods' blocks before its k-th's */
static u16 game_storage(u32 k) {
    u16 block = STORAGE_BLOCK;
    for (u32 j = 0; j < k; j++) {
        if (sGameMods[j] != NULL && sGameMods[j]->storageSize != 0) { block += storage_blocks(sGameMods[j]->storageSize); }
    }
    return block;
}

/* whether it's in the list */
static bool listed(u8 i) {
    return i >= sGameModCount || (gN64SaveOf != 0 && gBuiltinMods[i] == &gModPersonalStarCount);
}

/* its header but its size and sum */
static void storage_header(u8 i, struct StorageHeader *h) {
    bzero(h, sizeof(*h));
    h->magic = STORAGE_MAGIC;
    if (!listed(i)) {
        while (sGameMods[h->mod] != gBuiltinMods[i]) { h->mod++; }
        return;
    }
    const char *name = gBuiltinMods[i]->name;
    u32 key = hash(i < sGameModCount ? gN64SaveOf : 0x811C9DC5, name, strlen(name)) & 0xFFFFFF;
    if (key == 0) { key = 1; } /* never a place given up's */
    h->mod = key >> 16;
    h->name = key;
}

static u8 storage_sum(const u8 *data, u16 size) {
    u8 sum = 0;
    for (u16 i = 0; i < size; i++) { sum += data[i]; }
    return sum;
}

/* What's saved at block under the mod's header, into its storage, if whole. (None saved: the first save writes
 * every block that isn't the chip's already. Taken for zeros, the blocks a mod left zero stayed a blank chip's 0xFF:
 * the sum never held, and each start had none saved again.) A mod's storage that has grown since keeps what was saved
 * of it, the rest as the mod has it. */
static void storage_take(u16 block, const struct StorageHeader *key, const struct BuiltinMod *mod) {
    struct StorageHeader h;
    if (n64_save_read(block, &h, sizeof(h)) != 0 || h.magic != key->magic || h.mod != key->mod
        || h.name != key->name || h.size > mod->storageSize) {
        return;
    }
    u8 *data = malloc((h.size + 7) / 8 * 8);
    if (data != NULL && n64_save_read(block + 1, data, (h.size + 7) / 8 * 8) == 0
        && h.sum == storage_sum(data, h.size)) {
        memcpy(mod->storage, data, h.size);
    }
    free(data);
}

/* A mod's storage, where it's saved: a game's mod's at its place; a pack's mod's in the packs' list, where it was,
 * else past the list's end, its header written now for the list to go on past it to those after. */
static void storage_read(u8 i) {
    const struct BuiltinMod *mod = gBuiltinMods[i];
    if (mod->storageSize == 0) { return; }
    struct StorageHeader key, h;
    storage_header(i, &key);
    u16 blocks = storage_blocks(mod->storageSize), at, was = 0;
    if (!listed(i)) {
        at = was = game_storage(key.mod);
    } else {
        u16 wasBlocks = 0;
        for (at = game_storage(ARRAY_COUNT(sGameMods));
             at < STORAGE_END && n64_save_read(at, &h, sizeof(h)) == 0 && h.magic == STORAGE_MAGIC;
             at += storage_blocks(h.size)) {
            if (was == 0 && h.mod == key.mod && h.name == key.name) {
                was = at;
                wasBlocks = storage_blocks(h.size);
            }
        }
        if (was != 0 && (wasBlocks >= blocks || was + wasBlocks == at)) { at = was; } /* it fits, or none's after it */
    }
    if (at + blocks > STORAGE_END) {
        printf("mods: %s: no room for its storage\n", mod->name);
        return;
    }
    if (was != 0) { storage_take(was, &key, mod); }
    if ((sSavedStorage[i] = calloc(blocks * 8, 1)) == NULL) { return; }
    if (n64_save_read(at, sSavedStorage[i], blocks * 8) != 0) {
        free(sSavedStorage[i]);
        sSavedStorage[i] = NULL;
        return;
    }
    sStorageAt[i] = at;
    if (!listed(i)) { return; }
    if (was != 0 && was != at && n64_save_read(was, &h, sizeof(h)) == 0) { /* its old place given up */
        h.mod = h.name = 0;
        n64_save_write(was, &h, sizeof(h));
    }
    n64_mod_storage_save(mod);
}

/* at boot, after the console's settings */
void n64_mods_init(void) {
    if (gEepromProbe != EEPROM_TYPE_16K) { return; }
    sStorageRead = TRUE;
    for (u8 i = 0; i < gBuiltinModCount; i++) { storage_read(i); }
}

/* its storage as it's saved where it's kept now, which is another place (n64/src/mods/personal_star_count.c) */
void n64_mod_storage_again(const struct BuiltinMod *mod) {
    u8 i = mod_index(mod);
    bzero(mod->storage, mod->storageSize);
    free(sSavedStorage[i]);
    sSavedStorage[i] = NULL;
    if (sStorageRead) { storage_read(i); }
}

u16 n64_storage_list(void) {
    return sStorageRead ? game_storage(ARRAY_COUNT(sGameMods)) : 0;
}

/* the blocks that changed */
void n64_mod_storage_save(const struct BuiltinMod *mod) {
    u8 i = mod_index(mod);
    if (sSavedStorage[i] == NULL) { return; }
    u16 bytes = storage_blocks(mod->storageSize) * 8;
    u8 *now = calloc(bytes, 1);
    if (now == NULL) { return; }
    struct StorageHeader *h = (struct StorageHeader *) now;
    storage_header(i, h);
    h->size = mod->storageSize;
    h->sum = storage_sum(mod->storage, mod->storageSize);
    memcpy(now + 8, mod->storage, mod->storageSize);
    u16 written = 0;
    for (u16 b = 0; b < bytes / 8; b++) {
        if (memcmp(now + b * 8, sSavedStorage[i] + b * 8, 8) == 0) { continue; }
        n64_save_write(sStorageAt[i] + b, now + b * 8, 8);
        memcpy(sSavedStorage[i] + b * 8, now + b * 8, 8);
        written++;
    }
    free(now);
    if (written != 0) { printf("mods: %s: saved %u blocks\n", mod->name, written); }
}

/* those after it a place down (one in Lua shares no values here and has no storage: nothing of its own to give back) */
void n64_mod_remove(const struct BuiltinMod *mod) {
    u8 i = mod_index(mod), last = --gBuiltinModCount;
    u32 below = (1u << i) - 1;
    u32 *const bits[] = { &gBuiltinModsEnabled, &sSharedSent, &sSharedTaken };
    for (u32 k = 0; k < ARRAY_COUNT(bits); k++) { *bits[k] = (*bits[k] & below) | (*bits[k] >> 1 & ~below); }
    for (; i < last; i++) {
        gBuiltinMods[i] = gBuiltinMods[i + 1];
        sIds[i] = sIds[i + 1];
        sSentShared[i] = sSentShared[i + 1];
        sSharedNumber[i] = sSharedNumber[i + 1];
        sSavedStorage[i] = sSavedStorage[i + 1];
        sStorageAt[i] = sStorageAt[i + 1];
    }
    sSentShared[last] = sSavedStorage[last] = NULL;
    sSharedNumber[last] = 0;
}

/* ---- the hooks coopdx dispatches by hand ---- */

/* `hook`'s, with no built-in mod's: Lua's, if one hooked it */
#define LUA_ONLY(hook, params, args)                                               \
    bool n64smlua_call_event_hooks_##hook params __attribute__((long_call));       \
    bool smlua_call_event_hooks_##hook params { return LUA_HOOKED(hook) && n64smlua_call_event_hooks_##hook args; }
bool n64smlua_call_event_hooks_HOOK_ON_HUD_RENDER(void (*resetFunc)(void)) __attribute__((long_call));
bool n64smlua_call_event_hooks_HOOK_ON_HUD_RENDER_BEHIND(void (*resetFunc)(void)) __attribute__((long_call));

/* the mods' HUD, each from the HUD's defaults (resetFunc), as coopdx's */
static bool hud_render(bool behind, void (*resetFunc)(void)) {
    bool called = false;
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        const struct ModHooks *hooks = &gBuiltinMods[i]->hooks;
        bool (*render)(void (*)(void)) = behind ? hooks->HOOK_ON_HUD_RENDER_BEHIND : hooks->HOOK_ON_HUD_RENDER;
        if (!((gBuiltinModsEnabled >> i) & 1) || render == NULL) { continue; }
        if (resetFunc != NULL) { resetFunc(); }
        f32 hidden = gN64HudHidden;
        gN64HudHidden = 0; /* laid out by the whole screen */
        render(resetFunc);
        gN64HudHidden = hidden;
        called = true;
    }
    if (called && resetFunc != NULL) { resetFunc(); }
    /* Lua's: those behind the HUD can be its other hook's too (hud_set_render_behind_hud) */
    if (behind && (LUA_HOOKED(HOOK_ON_HUD_RENDER_BEHIND) || LUA_HOOKED(HOOK_ON_HUD_RENDER))) {
        called |= n64smlua_call_event_hooks_HOOK_ON_HUD_RENDER_BEHIND(resetFunc);
    } else if (!behind && LUA_HOOKED(HOOK_ON_HUD_RENDER)) {
        called |= n64smlua_call_event_hooks_HOOK_ON_HUD_RENDER(resetFunc);
    }
    return called;
}

bool smlua_call_event_hooks_HOOK_ON_HUD_RENDER(void (*resetFunc)(void)) { return hud_render(false, resetFunc); }
bool smlua_call_event_hooks_HOOK_ON_HUD_RENDER_BEHIND(void (*resetFunc)(void)) { return hud_render(true, resetFunc); }
LUA_ONLY(HOOK_ON_NAMETAGS_RENDER, (s32 playerIndex, Vec3f pos, const char **playerNameOverride), (playerIndex, pos, playerNameOverride))
LUA_ONLY(HOOK_ON_FIND_WALL_COLLISION, (f32 posX, f32 posY, f32 posZ, struct WallCollisionData *colData, s32 *numCollisions),
         (posX, posY, posZ, colData, numCollisions))
LUA_ONLY(HOOK_ON_FIND_CEIL, (f32 posX, f32 posY, f32 posZ, struct Surface **pceil, f32 *height), (posX, posY, posZ, pceil, height))
LUA_ONLY(HOOK_ON_FIND_FLOOR, (f32 posX, f32 posY, f32 posZ, struct Surface **pfloor, f32 *height), (posX, posY, posZ, pfloor, height))
LUA_ONLY(HOOK_ON_FIND_WATER_LEVEL, (f32 x, f32 z, f32 *waterLevel), (x, z, waterLevel))
LUA_ONLY(HOOK_ON_FIND_POISON_GAS_LEVEL, (f32 x, f32 z, f32 *gasLevel), (x, z, gasLevel))
LUA_ONLY(HOOK_ON_FIND_SURFACE_ON_RAY, (Vec3f orig, Vec3f dir, struct Surface **hit_surface, Vec3f hit_pos), (orig, dir, hit_surface, hit_pos))
