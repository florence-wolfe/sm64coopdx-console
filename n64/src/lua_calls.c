/* The game's calls to coopdx's Lua (src/pc/lua/smlua*.c, whose code is paged in from the cartridge, n64/sm64.ld), which
 * is there only while a Lua mod is on: each by coopdx's name for it, giving what it does with no mods when there's none,
 * else calling coopdx's (n64/src/lua_names.h's name), long, as paged code is. And the packs' Lua mods (n64/src/
 * characters.c), each one of the console's mods (n64/src/mods.h): which are on starts Lua again, as coopdx does with
 * the mods its host chose. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include "sm64.h"
#include "types.h"
#include "macros.h"
#include "behavior_table.h"
#include "audio/load.h"
#include "audio/external.h"
#include "game/area.h"
#include "game/camera.h"
#include "game/envfx_snow.h"
#include "game/first_person_cam.h"
#include "game/hardcoded.h"
#include "game/hud.h"
#include "game/ingame_menu.h"
#include "game/level_geo.h"
#include "game/mario.h"
#include "game/object_helpers.h"
#include "game/object_list_processor.h"
#include "game/rendering_graph_node.h"
#include "game/save_file.h"
#include "game/skybox.h"
#include "pc/pc_main.h"
#include "pc/crash_handler.h"
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_audio_utils.h"
#include "pc/lua/utils/smlua_level_utils.h"
#include "pc/lua/utils/smlua_misc_utils.h"
#include "pc/lua/utils/smlua_camera_utils.h"
#include "pc/mods/mods.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/packets/packet.h"
#include "laotmod.h"
#include "characters.h"
#include "mods.h"
#include "host_settings.h"
#include "lobby.h"
#include "mod_assets.h"
#include "moves.h"
#include "paging.h"
#include "lua_host.h"
#include "lua_calls.h"
#include "lua_hooks.h"
#include "hack_save.h"
#include "apart.h"
#include "tint.h"
#include "lapi.h"
#include "ldebug.h"
#include "lfunc.h"

struct Mods gActiveMods = { 0 };
static bool sOn; /* Lua has its mods (or is getting them) */
u32 gN64LuaHooked[(HOOK_MAX + 31) / 32];
u32 gN64LuaBehaviors[32];
STATIC_ASSERT(id_bhv_max_count <= 32 * 32, "a bit each in gN64LuaBehaviors");
u32 gN64LuaLoadErrors; /* those of its mods' scripts as they loaded, for the tests */
u32 gN64LuaStarts;     /* and how often it has started with some */

/* The title screen and file select are the console's, before a game: on PC mods are only ever in one. So what they do each
 * frame and draw waits for it (Flood's, with the Mario head's, was 18 pages more than the 40 kept: 86 ms a frame), but what
 * the network brings doesn't: its host's game may be under way. The game starts within a frame, whose update was in the
 * menus: it's called then, before the frame's others, as on PC each comes after an update (Usamune gets ready in its first). */
static bool sUpdated; /* since the menus */
bool n64_lua_playing(u32 hook) {
    extern bool n64smlua_call_event_hooks_HOOK_UPDATE(void) __attribute__((long_call));
    switch (hook) {
        case HOOK_JOINED_GAME:
        case HOOK_ON_PLAYER_CONNECTED:
        case HOOK_ON_PLAYER_DISCONNECTED:
        case HOOK_ON_PACKET_RECEIVE:
        case HOOK_ON_PACKET_BYTESTRING_RECEIVE: return true;
        default: break;
    }
    if (n64_lobby_in_menus()) {
        sUpdated = false;
        return false;
    }
    if (!sUpdated) {
        sUpdated = true;
        if (hook != HOOK_UPDATE) { n64smlua_call_event_hooks_HOOK_UPDATE(); }
    }
    return true;
}

#define PAGED(type, name, ...) extern type n64##name(__VA_ARGS__) __attribute__((long_call))
/* coopdx's `name`, when Lua's on; else `none` */
#define CALL(type, name, params, args, none)          \
    extern type n64##name params __attribute__((long_call)); \
    type name params { return sOn ? n64##name args : (none); }

CALL(int, smlua_call_hook, (lua_State *L, int nargs, int nresults, int errfunc, struct Mod *mod, struct ModFile *file),
     (L, nargs, nresults, errfunc, mod, file), 0)
CALL(bool, smlua_call_action_hook, (enum LuaActionHookType hookType, struct MarioState *m, s32 *cancel),
     (hookType, m, cancel), false)
CALL(u32, smlua_get_action_interaction_type, (struct MarioState *m), (m), 0)

/* These are asked of every object, each frame, and coopdx looks through all those hooked: only for one that is */
#define CALL_HOOKED(type, name, param, arg, id, none)    \
    extern type n64##name param __attribute__((long_call)); \
    type name param { return sOn && hooked(id) ? n64##name(arg) : (none); }
static inline bool hooked(u32 id) {
    return id >= 32 * 32 || ((gN64LuaBehaviors[id / 32] >> id % 32) & 1);
}
CALL_HOOKED(const BehaviorScript *, smlua_override_behavior, (const BehaviorScript *behavior), behavior, get_id_from_behavior(behavior), behavior)
CALL_HOOKED(const BehaviorScript *, smlua_get_original_behavior_from_id, (enum BehaviorId id), id, id, NULL)
CALL_HOOKED(const BehaviorScript *, smlua_get_behavior_command, (const BehaviorScript *behavior), behavior, get_id_from_behavior(behavior), behavior)
CALL_HOOKED(const char *, smlua_get_behavior_name_from_id, (enum BehaviorId id), id, id, NULL)
CALL(CObject *, smlua_push_object, (lua_State *L, u16 lot, void *p, void *extraInfo), (L, lot, p, extraInfo), NULL)
CALL(s64, smlua_get_integer_mod_variable, (u16 modIndex, const char *variable), (modIndex, variable), 0)
CALL(s64, smlua_get_any_integer_mod_variable, (const char *variable), (variable), 0)
CALL(LuaFunction, smlua_get_function_mod_variable, (u16 modIndex, const char *variable), (modIndex, variable), 0)
CALL(bool, smlua_mod_warning, (bool once), (once), false)
CALL(int, smlua_pcall, (lua_State *L, int nargs, int nresults, int errfunc), (L, nargs, nresults, errfunc), 0)
CALL(f32 *, smlua_get_vec3f_for_play_sound, (f32 *pos), (pos), pos)

PAGED(void, smlua_call_behavior_hook, struct Object *object);
void smlua_call_behavior_hook(struct Object *object) {
    if (sOn && hooked(get_id_from_behavior(object->behavior))) { n64smlua_call_behavior_hook(object); }
}
PAGED(void, smlua_mod_error, void);
void smlua_mod_error(void) {
    if (sOn) { n64smlua_mod_error(); }
}
PAGED(void, smlua_logline, void);
void smlua_logline(void) {
    if (sOn) { n64smlua_logline(); }
}
PAGED(void, smlua_cobject_invalidate, void *ptr, u16 lot);
void smlua_cobject_invalidate(void *ptr, u16 lot) {
    if (sOn && n64_lua_object_may(ptr)) { n64smlua_cobject_invalidate(ptr, lot); }
}
PAGED(void, smlua_free, void *ptr, u16 lot);
void smlua_free(void *ptr, u16 lot) {
    if (sOn) {
        n64smlua_free(ptr, lot);
    } else {
        free(ptr);
    }
}

/* ---- what mods share: coopdx's sync tables and messages (src/pc/network/packets/packet_lua_*.c) ---- */

PAGED(void, network_send_lua_sync_table_request, void);
void network_send_lua_sync_table_request(void) {
    if (sOn) { n64network_send_lua_sync_table_request(); }
}
/* Received ones while mods are loaded apart (below), which may be theirs: kept till they're there, then as if they came now */
struct Kept {
    struct Kept *next;
    void (*receiver)(struct Packet *);
    u8 packet[]; /* its start, up to what it has */
};
#define KEPT_MOST 128
static struct Kept *sKept, **sKeptEnd = &sKept;
static u32 sKeptCount;
static bool sUnknown; /* the last was one's that isn't loaded */
static void keep_packet(void (*receiver)(struct Packet *), const struct Packet *p) {
    u32 size = offsetof(struct Packet, buffer) + p->dataLength;
    struct Kept *kept = sKeptCount < KEPT_MOST ? malloc(sizeof(struct Kept) + size) : NULL;
    if (kept == NULL) { return; } /* (as one that's lost) */
    *kept = (struct Kept) { .receiver = receiver };
    memcpy(kept->packet, p, size);
    *sKeptEnd = kept;
    sKeptEnd = &kept->next;
    sKeptCount++;
}
static void receive(void (*receiver)(struct Packet *), struct Packet *p);
static void kept_packets(bool received) {
    while (sKept != NULL) {
        struct Kept *kept = sKept;
        sKept = kept->next;
        struct Packet p;
        memcpy(&p, kept->packet, offsetof(struct Packet, buffer));
        memcpy(p.buffer, kept->packet + offsetof(struct Packet, buffer), p.dataLength);
        if (received) { receive(kept->receiver, &p); }
        free(kept);
    }
    sKeptEnd = &sKept;
    sKeptCount = 0;
}
/* Received ones, in a call of Lua's own: what one that isn't as it should be leaves on its stack goes with it, and an
 * error in it (a nil for a key, no memory) isn't the console's end. */
static int receive_in(lua_State *L) {
    void (*receive)(struct Packet *) = (void (*)(struct Packet *)) lua_touserdata(L, 1);
    struct Packet *p = lua_touserdata(L, 2);
    lua_settop(L, 0);
    receive(p);
    return 0;
}
static void receive(void (*receiver)(struct Packet *), struct Packet *p) {
    sUnknown = false;
    if (!sOn) {
        if (gN64Apart) { keep_packet(receiver, p); }
        return;
    }
    lua_pushcfunction(gLuaState, receive_in);
    lua_pushlightuserdata(gLuaState, (void *) receiver);
    lua_pushlightuserdata(gLuaState, p);
    if (lua_pcall(gLuaState, 2, 0, 0) != LUA_OK) {
        n64_lua_log("", "a packet of mods' not taken: %s", lua_tostring(gLuaState, -1));
        lua_pop(gLuaState, 1);
    }
    if (gN64Apart && sUnknown && p != NULL) { keep_packet(receiver, p); }
}
PAGED(void, network_receive_lua_sync_table_request, struct Packet *p);
void network_receive_lua_sync_table_request(struct Packet *p) { receive(n64network_receive_lua_sync_table_request, p); }
PAGED(void, network_receive_lua_sync_table, struct Packet *p);
void network_receive_lua_sync_table(struct Packet *p) { receive(n64network_receive_lua_sync_table, p); }
PAGED(void, network_receive_lua_custom, struct Packet *p);
void network_receive_lua_custom(struct Packet *p) { receive(n64network_receive_lua_custom, p); }
PAGED(void, network_receive_lua_custom_bytestring, struct Packet *p);
void network_receive_lua_custom_bytestring(struct Packet *p) { receive(n64network_receive_lua_custom_bytestring, p); }

CALL(bool, network_lua_sync_table_behind, (u8 localIndex), (localIndex), false)
PAGED(void, network_send_lua_sync_table_fields, void);
PAGED(void, network_send_lua_sync_table_again, struct Packet *p);
void network_send_lua_sync_table_fields(void) {
    extern u32 gN64LuaBehind; /* src/pc/network/packets/packet_lua_sync_table.c */
    if (!sOn) { return; }
    n64network_send_lua_sync_table_fields();
    if (gN64LuaBehind != 0) { receive(n64network_send_lua_sync_table_again, NULL); }
}

/* What a mod writes in the save: only in its file's other copy (coopdx's backup slot), or in a ROM hack's, never the player's own. Flood sets
 * the caps and doors it wants before it goes to that copy, which on PC leaves them in the player's file for good. */
static bool may_write_save(void) {
    extern u8 gSaveFileUsingBackupSlot; /* src/game/save_file.c */
    static bool sSaid;
    if (gN64SaveOf != 0) { return true; }
    if (!gSaveFileUsingBackupSlot && !sSaid) {
        sSaid = true;
        printf("lua: what a mod sets in the player's own save file isn't\n");
    }
    return gSaveFileUsingBackupSlot;
}
void n64_lua_save_file_set_flags(u32 flags) {
    if (may_write_save()) { save_file_set_flags(flags); }
}
void n64_lua_save_file_clear_flags(u32 flags) {
    if (may_write_save()) { save_file_clear_flags(flags); }
}
void n64_lua_save_file_set_star_flags(s32 fileIndex, s32 courseIndex, u32 starFlags) {
    if (may_write_save()) { save_file_set_star_flags(fileIndex, courseIndex, starFlags); }
}
void n64_lua_save_file_remove_star_flags(s32 fileIndex, s32 courseIndex, u32 starFlagsToRemove) {
    if (may_write_save()) { save_file_remove_star_flags(fileIndex, courseIndex, starFlagsToRemove); }
}
void n64_lua_save_file_set_cannon_unlocked(void) {
    if (may_write_save()) { save_file_set_cannon_unlocked(); }
}
void n64_lua_save_file_set_course_coin_score(s32 fileIndex, s32 courseIndex, u8 coinScore) {
    if (may_write_save()) { save_file_set_course_coin_score(fileIndex, courseIndex, coinScore); }
}
void n64_lua_touch_coin_score_age(UNUSED s32 fileIndex, UNUSED s32 courseIndex) {} /* (the files' own, for the file select) */
void n64_lua_save_file_erase(s32 fileIndex) { /* (which is both copies) */
    if (gN64SaveOf != 0) {
        save_file_erase(fileIndex);
    } else if (may_write_save() && fileIndex == gCurrSaveFileNum - 1) {
        save_file_erase_current_backup_save();
    }
}

/* ---- the packs' Lua mods ---- */

#define MAX_LUA_MODS 4
/* Those of characters' moves (n64/src/moves.c) are among them, but not the console's mods: which it has loaded is up to who plays */
#define MAX_ALL (MAX_LUA_MODS + MAX_MOVES)
static const struct laot_Mod *sLuaMods[MAX_ALL];
static struct N64ModAssets sLuaAssets[MAX_ALL];
static struct BuiltinMod sListed[MAX_ALL];
static u32 sSums[MAX_ALL]; /* their packs' checksums */
static u32 sLuaModCount;
static const struct laot_Mod *sLoaded[MAX_ALL]; /* those on when Lua started, then the characters' */
static u32 sLoadedCount, sLoadedOn;
static bool is_moves(const struct laot_Mod *mod) { return mod->character_count != 0; }
/* The number of the game of Lua's: the host's, which goes with its mods that are on (n64/src/mods.c), one more each time
 * they start again: its players' start again with it. What the last game's consoles still send isn't this one's (a sync
 * table's fields are numbered from its start: one from before would keep out all those after). */
u16 gN64LuaGame;
static u16 sLoadedGame;
static bool sLoadedJoined; /* and whether another console was the host */

bool n64_lua_mod_add(const struct laot_Mod *mod, u32 assets, u16 firstImport, u32 checksum) {
    u32 same = 0;
    for (u32 i = 0; i < sLuaModCount; i++) { same += is_moves(sLuaMods[i]) == is_moves(mod); }
    if (same == (is_moves(mod) ? MAX_MOVES : MAX_LUA_MODS)) { return false; }
    struct BuiltinMod *listed = &sListed[sLuaModCount];
    listed->name = mod->name;
    listed->description = mod->description != NULL ? mod->description : "";
    listed->incompatible = mod->incompatible;
    if (!is_moves(mod) && !n64_mod_add(listed, checksum)) { return false; }
    gN64MovesPacks += is_moves(mod);
    sSums[sLuaModCount] = checksum;
    sLuaAssets[sLuaModCount] = (struct N64ModAssets) { mod, assets, firstImport };
    sLuaMods[sLuaModCount++] = mod;
    return true;
}

const struct laot_Mod *n64_lua_mod(u32 i) {
    return i < sLuaModCount ? sLuaMods[i] : NULL;
}

/* those on now, into `mods`: how many */
static u32 mods_on(const struct laot_Mod **mods) {
    u32 count = 0;
    for (u32 i = 0; i < sLuaModCount; i++) {
        if (!is_moves(sLuaMods[i]) && n64_mod_enabled(&sListed[i])) { mods[count++] = sLuaMods[i]; }
    }
    return count;
}

/* the k-th of characters' moves; NULL: no more */
const struct laot_Mod *n64_lua_moves(u32 k) {
    for (u32 i = 0; i < sLuaModCount; i++) {
        if (is_moves(sLuaMods[i]) && k-- == 0) { return sLuaMods[i]; }
    }
    return NULL;
}
u32 n64_lua_moves_sum(const struct laot_Mod *mod) {
    for (u32 i = 0; i < sLuaModCount; i++) {
        if (sLuaMods[i] == mod) { return sSums[i]; }
    }
    return 0;
}
/* from src/pc/lua/smlua.c: the i-th mod's scripts are about to be loaded */
void n64_lua_loading(u32 i) {
    if (is_moves(sLoaded[i])) { n64_moves_numbers(n64_lua_moves_sum(sLoaded[i])); }
}
s32 n64_lua_loaded(const struct laot_Mod *mod) {
    for (u32 i = 0; sOn && i < sLoadedCount; i++) {
        if (sLoaded[i] == mod) { return i; }
    }
    return -1;
}
bool n64_lua_pack_on(u32 checksum) {
    for (u32 i = 0; i < sLuaModCount; i++) {
        if (sSums[i] == checksum && !is_moves(sLuaMods[i]) && n64_mod_enabled(&sListed[i])) { return true; }
    }
    return false;
}
s32 n64_lua_pack_index(u32 checksum) {
    for (u32 i = 0; i < sLuaModCount; i++) {
        struct Mod *mod = sSums[i] == checksum && !is_moves(sLuaMods[i]) ? n64_lua_mod_running(&sListed[i]) : NULL;
        if (mod != NULL) { return mod->index; }
    }
    return -1;
}
static bool is_mode(const struct laot_Mod *mod) { return mod->incompatible != NULL && strstr(mod->incompatible, "gamemode") != NULL; }
/* whether a mod that's on is a game mode; and whether any mod is on */
bool n64_lua_game_mode(void) {
    for (u32 i = 0; i < sLoadedOn; i++) {
        if (is_mode(sLoaded[i])) { return true; }
    }
    return false;
}
bool n64_lua_mods_on(void) { return sLoadedOn != 0; }

static const struct BuiltinMod *listed(const struct laot_Mod *mod) {
    u32 i = 0;
    while (sLuaMods[i] != mod) { i++; }
    return &sListed[i];
}
/* whether a mod's levels stand in for the game's: a ROM hack, whose world is another */
static bool is_world(const struct laot_Mod *mod) { return n64_levels_instead(sSums[listed(mod) - sListed]); }
/* (one that has but a level or two for the game's own isn't: coopdx's word for a hack is among those of the mods it can't be on with) */
const struct laot_Mod *n64_lua_hack(void) {
    const struct laot_Mod *on[MAX_LUA_MODS];
    u32 count = mods_on(on);
    for (u32 i = 0; i < count; i++) {
        if (is_world(on[i]) && on[i]->incompatible != NULL && strstr(on[i]->incompatible, "romhack") != NULL) { return on[i]; }
    }
    return NULL;
}
struct Mod *n64_lua_mod_running(const struct BuiltinMod *mod) {
    for (u32 i = 0; sOn && i < sLoadedCount; i++) {
        if (listed(sLoaded[i]) == mod) { return gActiveMods.entries[i]; }
    }
    return NULL;
}
u32 n64_lua_mod_key(u16 index) {
    if (index >= sLoadedCount) { return 0; }
    const struct BuiltinMod *mod = listed(sLoaded[index]);
    return (is_moves(sLoaded[index]) ? sSums[mod - sListed] : n64_mod_id(mod)) + sLoadedGame * 0x9E3779B1u;
}
u16 n64_lua_mod_of_key(u32 key) {
    for (u32 i = 0; i < sLoadedCount; i++) {
        if (n64_lua_mod_key(i) == key) { return i; }
    }
    sUnknown = true;
    return 0xFFFF;
}

PAGED(void, smlua_init, void);
PAGED(void, smlua_shutdown, void);

/* What mods change of the game's by coopdx's functions, as it was: coopdx does so as a game ends (src/pc/network/
 * network.c's network_shutdown), where here a mod can be switched off in one. */
static void undo_changes(void) {
    void n64_dialog_texts_free(void); /* n64/src/stubs.c */
    void n64_quads_forget(void); /* n64/src/levels.c */
    extern u8 gOverrideFreezeCamera;
    extern s16 gTTCSpeedSetting;
    extern u8 gOverrideHideActSelectHud; /* src/menu/star_select.c */
    extern s32 gOverrideBank;            /* src/audio/load.c */
    gOverrideHideActSelectHud = 0;
    gOverrideBank = -1;
    gPauseMenuHidden = false;
    gFirstPersonCamera.enabled = gFirstPersonCamera.forcePitch = gFirstPersonCamera.forceYaw = false;
    first_person_reset();
    save_file_set_using_backup_slot(false); /* the player's own file, which they left alone */
    gOverrideFreezeCamera = false;
    gOverrideHideHud = FALSE;
    gOverrideNear = 0;
    gOverrideFar = 0;
    gOverrideFOV = 0;
    gRoomOverride = -1;
    gOverrideBackground = -1;
    gOverrideEnvFx = ENVFX_MODE_NO_OVERRIDE;
    gOverrideAllowToxicGasCamera = FALSE;
    camera_reset_overrides();
    romhack_camera_reset_settings();
    gTTCSpeedSetting = 0;
    gOverrideDialogPos = 0;
    gOverrideDialogColor = 0;
    gDialogMinWidth = 0;
    n64_dialog_texts_free();
    n64_quads_forget();
    djui_reset_popup_disabled_override();
    gSkyboxColor[0] = gSkyboxColor[1] = gSkyboxColor[2] = 0xFF;
    n64_tint_forget();
    gLuaVolumeMaster = gLuaVolumeLevel = gLuaVolumeSfx = gLuaVolumeEnv = 127;
    audio_custom_update_volume();
    if (gCurrentArea != NULL && !n64_lobby_in_menus()
        && (!gSequencePlayers[SEQ_PLAYER_LEVEL].enabled || get_current_background_music() != (gCurrentArea->musicParam2 & 0xFF))) {
        play_music(SEQ_PLAYER_LEVEL, gCurrentArea->musicParam2, 0); /* the level's, which a mod with songs of its own stops (nothing, if it's under a boss's) */
    }
    for (u32 i = 0; i < MAX_PLAYERS; i++) { /* the players' own characters and colors */
        gNetworkPlayers[i].overrideModelIndex = gNetworkPlayers[i].modelIndex;
        network_player_reset_override_palette(&gNetworkPlayers[i]);
    }
    n64_host_settings_mods(false);
    gTimeStopState = 0; /* (a menu's) */
    if (gMarioStates[0].action & ACT_FLAG_CUSTOM_ACTION) { force_idle_state(&gMarioStates[0]); } /* no one has him do it any more */
}

static void load_drop(void);
void smlua_shutdown(void) {
    load_drop();
    if (!sOn) { return; }
    n64smlua_shutdown();
    sOn = false;
    if (gN64MovesPacks != 0) { n64_moves_stop(); }
    undo_changes();
    sLoadedCount = sLoadedOn = 0;
    n64_mod_assets_on(NULL, 0);
    n64_lua_activate(sLoaded, 0);
}

static void assets_on(void) {
    struct N64ModAssets assets[MAX_ALL];
    for (u32 i = 0; i < sLoadedCount; i++) { assets[i] = sLuaAssets[listed(sLoaded[i]) - sListed]; }
    n64_mod_assets_on(assets, sLoadedCount);
}

/* ---- mods loaded apart from the game (n64/src/apart.c), characters' moves and those switched on in one ----
 *
 * A mod's scripts take up to a second and a half, in which the game stood still, here and, as a host passes on what the others tell each other,
 * for everyone. So they're loaded in what time the frames have left. Till all that's done the game has Lua as it was before: off, or with the mods
 * that are on, of whose hooks and packets it doesn't see any that are the new one's (gN64LuaApartFrom). What's one's and the other's of what
 * they both have is changed as they take turns. */
#define VIEWED(X)                                                                                                                        \
    X(gN64LuaOut) X(sOn) X(sLoadedCount) X(sLoadedOn) X(gActiveMods.entryCount) X(gLuaState) X(gLuaLoadingMod) X(gLuaActiveMod) X(gLuaActiveModFile)   \
    X(gLuaLastHookMod) X(gPcDebug.lastModRun) X(gLuaInitializingScript) X(gSmLuaConvertSuccess) X(gN64LuaHooksFrom)                        \
    X(gN64LuaHooked) X(gN64LuaBehaviors) X(gN64GeoHooks)
#define VIEWED_SIZE(it) + sizeof(it)
static u8 sOther[0 VIEWED(VIEWED_SIZE)]; /* the other's */
#define VIEWED_OUT 0 /* where gN64LuaOut is in it */
static struct lua_longjmp *sErrorJmp; /* what the scripts' errors go back to, while the game's its turn: none of the game's */
#define NONE_APART 0x7FFF
s32 gN64LuaApartFrom = NONE_APART;
static bool sLoading, sLoads; /* there's one, or it's done and n64_lua_mods_update hasn't seen that */
static u32 sLoadsOn;          /* of the mods that are on, those that are being loaded: sLoadedOn to be */
static bool sCollects;        /* what a level left is collected so */

void n64_hud_change(bool begins); /* src/pc/djui/djui_hud_utils.c: what they set for what they draw is each its own too */
static void view_save(void) {
    u8 *at = sOther;
#define VIEWED_SAVE(it) memcpy(at, &it, sizeof(it)), at += sizeof(it);
    VIEWED(VIEWED_SAVE)
    n64_hud_change(true);
}
static void view_change(void) {
    u8 *at = sOther, was[sizeof(gN64LuaBehaviors)];
#define VIEWED_CHANGE(it) memcpy(was, &it, sizeof(it)), memcpy(&it, at, sizeof(it)), memcpy(at, was, sizeof(it)), at += sizeof(it);
    VIEWED(VIEWED_CHANGE)
    n64_hud_change(false);
}

static void turn(bool scripts) {
    if (scripts) {
        u32 hooked[ARRAY_COUNT(gN64LuaHooked)], behaviors[ARRAY_COUNT(gN64LuaBehaviors)];
        bool geo = gN64GeoHooks;
        memcpy(hooked, gN64LuaHooked, sizeof(hooked));
        memcpy(behaviors, gN64LuaBehaviors, sizeof(behaviors));
        view_change();
        for (u32 i = 0; i < ARRAY_COUNT(hooked); i++) { gN64LuaHooked[i] |= hooked[i]; } /* (those that are on may have hooked more) */
        for (u32 i = 0; i < ARRAY_COUNT(behaviors); i++) { gN64LuaBehaviors[i] |= behaviors[i]; }
        gN64GeoHooks |= geo;
        gN64LuaApartFrom = NONE_APART;
        if (gLuaState != NULL) {
            gLuaState->errorJmp = sErrorJmp;
            gLuaState->hookmask = LUA_MASKAPART;
        }
        return;
    }
    if (gLuaState != NULL) {
        sErrorJmp = gLuaState->errorJmp;
        gLuaState->errorJmp = NULL;
        gLuaState->hookmask = 0;
    }
    if (!gN64Apart) { /* it's all there: as Lua is for its scripts it is for the game now */
        sLoading = false;
        return;
    }
    s32 from = sLoadedCount - 1;
    view_change();
    gN64LuaApartFrom = from;
}

/* From n64/lua/ldo.c, as a script that's loaded so calls a function: the game goes on, if the turn's over, as if that function had it do so before
 * it does anything else. But not where one of the game's functions has called the script's, which may have something half done (but `require`). */
static int leave(UNUSED lua_State *L) {
    n64_apart_pause();
    return 0;
}
void n64_lua_apart_call(lua_State *L, UNUSED const TValue *called) {
#ifdef N64_AUTOPLAY
    static const void *sBefore; /* for the log: what ran since the last call */
    gN64ApartAt = sBefore;
    sBefore = ttislcf(called) ? (const void *) fvalue(called) : ttisLclosure(called) ? (const void *) clLvalue(called)->p->aot : NULL;
#endif
    int smlua_custom_require(lua_State *L); /* src/pc/lua/smlua_require.c */
    if (!N64_APART_OVER()) { return; }
    for (CallInfo *ci = L->ci; ci != &L->base_ci; ci = ci->previous) {
        if (!isLua(ci) && !(ttislcf(ci->func) && fvalue(ci->func) == smlua_custom_require)) { return; }
    }
    luaD_checkstack(L, LUA_MINSTACK);
    L->hookmask = 0;
    lua_pushcfunction(L, leave);
    lua_call(L, 0, 0);
    L->hookmask = LUA_MASKAPART;
}

static u32 sBegan, sErrors, sHeap;
static bool sMore; /* one mod beside those that are on */
static bool sRoom; /* the last's scripts had */
void n64_lua_apart_alone(void) {
    if (!sMore) { n64_apart_pause(); }
}

/* what's loading isn't any more, wherever its scripts are: Lua as they have it, to be closed, its stack left for good */
static void load_drop(void) {
    if (sCollects && gN64Apart) { n64_apart_drop(); }
    sLoads = sCollects = false;
    kept_packets(false);
    if (!sLoading) { return; }
    sLoading = false;
    n64_apart_drop();
    view_change();
    gN64LuaApartFrom = NONE_APART;
    lua_State *L = gLuaState;
    if (L == NULL) { return; }
    L->errorJmp = NULL;
    L->hookmask = 0;
    L->allowhook = 1;
    L->nCcalls = 0;
    luaF_close(L, L->stack);
    L->ci = &L->base_ci;
    L->top = L->ci->func + 1;
}

static void load(void) {
    void smlua_init_more(int index) __attribute__((long_call)); /* src/pc/lua/smlua.c */
    if (sMore) { smlua_init_more(sLoadedCount - 1); } else { n64smlua_init(); }
    if (gLuaState == NULL) { return; }
    gN64LuaLoadErrors = gN64LuaErrors - sErrors;
    if (!sMore) { gN64LuaStarts++; }
    n64_lua_collect(); /* what loading left */
    if (gN64ApartWorks) { /* and what their first frame would have read from the cartridge */
        extern __typeof__(n64_lua_hooks_warm) n64_lua_hooks_warm __attribute__((long_call));
        n64_lua_hooks_warm(NULL);
        n64_lua_code_warm();
    }
}
/* the game from where one starts */
static void from_the_start(void) {
    extern s16 gChangeLevel; /* src/game/level_update.c */
    init_mario_from_save_file(); /* his stars are the save's, whatever a mod gave him */
    if (!warp_to_level(gLevelValues.entryLevel, 1, 0)) { gChangeLevel = gLevelValues.entryLevel; } /* (by a warp there's no intro) */
}

/* loaded, now or apart */
static bool sGame; /* it's as the mods on have changed in a game */
static bool sWorld; /* and one of those that have come on is another world */
static void loaded(void) {
    if (sWorld) { n64_hack_save_use(n64_lua_hack()); }
    if (gLuaState == NULL) { /* (sLoaded kept: not tried again until the mods on change) */
        sOn = false;
        printf("lua: no room for it\n");
        return;
    }
    bool other;
    memcpy(&other, sOther + VIEWED_OUT, sizeof(other)); /* (the game's, if it's been apart; as it was before, if not) */
    sRoom = !gN64LuaOut;
    gN64LuaOut |= other;
    printf("lua: %s loaded in %u ms, %d bytes of the heap\n", sMore ? "one more" : "mods", (osGetCount() - sBegan) / 46875, gN64LuaHeap - sHeap);
    if (sGame && sLoadedJoined) { /* as it is for one that joins with them on */
        network_send_lua_sync_table_request();
        PAGED(void, smlua_call_event_hooks_HOOK_JOINED_GAME, void);
        if (LUA_HOOKED(HOOK_JOINED_GAME)) { n64smlua_call_event_hooks_HOOK_JOINED_GAME(); }
    }
    kept_packets(true);
    if (sWorld && !n64_lobby_in_menus()) { from_the_start(); } /* (else its game starts there: n64/src/lobby.c's lvl_n64_game_begin) */
    sWorld = false;
}

static void go(bool apart) {
    if (apart && n64_apart_begin(load, turn)) {
        sLoading = sLoads = true;
        sLoadsOn = sLoadedOn;
        turn(false);
        return;
    }
    load();
    loaded();
}

/* Whether the game that was is over, now that other mods are on: in a level of a mod's, which is nothing without it (nor has its number
 * then), or as a game mode isn't on any more, whose doings are all over the level, or another world */
static bool over(void) {
    if (sLoadedOn == 0 || n64_lobby_in_menus()) { return false; }
    if (gCurrLevelNum >= CUSTOM_LEVEL_NUM_START) { return true; }
    const struct laot_Mod *on[MAX_LUA_MODS];
    u32 count = mods_on(on);
    for (u32 i = 0; i < sLoadedOn; i++) {
        u32 k = 0;
        while (k < count && on[k] != sLoaded[i]) { k++; }
        if (k == count && (is_mode(sLoaded[i]) || is_world(sLoaded[i]))) { return true; }
    }
    return false;
}
/* Whether one that has come on is another world */
static bool world(void) {
    const struct laot_Mod *on[MAX_LUA_MODS];
    u32 count = mods_on(on);
    for (u32 i = 0; i < count; i++) {
        u32 k = 0;
        while (k < sLoadedOn && sLoaded[k] != on[i]) { k++; }
        if (k == sLoadedOn && is_world(on[i])) { return true; }
    }
    return false;
}

/* Lua, with the mods that are on and the characters' moves wanted: `again`, as a game of its mods' starts (or for the moves alone); `apart`: in
 * the time the next frames have left. On a PC the mods that are on don't change while there's a game: coopdx goes back to where one starts
 * as it ends (src/pc/network/network.c's network_shutdown). */
static void start(bool again, bool apart) {
    bool ends = again && over(), begins = again && world();
    smlua_shutdown();
    if (!begins) { n64_hack_save_use(n64_lua_hack()); } /* (else as it comes: loaded) */
    if (ends && !begins) { from_the_start(); }
    view_save();
    sRoom = false;
    sLoadedCount = sLoadedOn = mods_on(sLoaded);
    sLoadedJoined = gNetworkType == NT_CLIENT;
    if (again && !sLoadedJoined) {
        gN64LuaGame++;
        n64_host_settings_send(); /* its players', if there are */
    }
    sLoadedGame = gN64LuaGame;
    if (gN64MovesPacks != 0) { sLoadedCount += n64_moves_wanted(&sLoaded[sLoadedCount]); }
    sUpdated = true; /* (not in a hook that a script sets off as it loads) */
    if (sLoadedCount == 0) { return; }
    djui_lua_error_clear(); /* (said again, if there's one again) */
    sGame = again && apart;
    sWorld = begins;
    sBegan = osGetCount();
    sErrors = gN64LuaErrors;
    sHeap = 0;
    if (!n64_lua_activate(sLoaded, sLoadedCount)) {
        printf("lua: no room for its mods' files\n");
        return;
    }
    assets_on();
    n64_host_settings_mods(true);
    sOn = true;
    sMore = false;
    go(apart);
}

/* as a game starts, the host's or joined, and as the mods on change */
void smlua_init(void) {
    if (gN64MovesPacks != 0) { n64_moves_again(); }
    start(true, false);
}

/* Lua without the characters' moves that had no room, or that no one wants any more: off, with no mods on */
void n64_lua_without(void) {
    if (sLoadedOn != 0) { start(false, false); } else { smlua_shutdown(); }
}

/* The characters' moves wanted that Lua hasn't loaded (n64/src/moves.c), one of them: beside its mods, which go on, or Lua started for it. It
 * goes on in the next frames: n64_lua_more_goes; then n64_lua_more_room says whether its scripts had room. */
void n64_lua_more(const struct laot_Mod *mod) {
    if (!sOn) {
        start(false, true);
        return;
    }
    view_save();
    sRoom = false;
    sBegan = osGetCount();
    sErrors = gN64LuaErrors;
    sHeap = gN64LuaHeap;
    sLoaded[sLoadedCount++] = mod;
    assets_on();
    if (!n64_lua_activate_more(sLoadedCount - 1)) {
        sLoadedCount--;
        assets_on();
        return;
    }
    gN64LuaOut = sGame = false;
    sMore = true;
    go(true);
}
bool n64_lua_more_goes(void) { return sLoads; }
bool n64_lua_more_room(void) { return sRoom; }

bool n64_lua_mods_stale(void) {
    if (gNetworkType == NT_CLIENT) { /* the host's, as it has started them again; joining, coopdx's join starts them */
        return gNetworkPlayerServer != NULL && (!sLoadedJoined || gN64LuaGame != sLoadedGame);
    }
    const struct laot_Mod *on[MAX_LUA_MODS];
    u32 count = mods_on(on);
    if (sLoadedJoined || count != (sLoading ? sLoadsOn : sLoadedOn)) { return true; }
    for (u32 i = 0; i < count; i++) {
        if (on[i] != sLoaded[i]) { return true; }
    }
    return false;
}

static bool delivered(u32 i) {
    return sLuaAssets[i].rom >= N64_PACKS_DELIVERED;
}

bool n64_lua_mods_delivered_off(void) {
    bool on = sLoading;
    gN64MovesOff = true; /* (till those packs are gone) */
    for (u32 i = 0; i < sLuaModCount; i++) {
        if (!delivered(i)) { continue; }
        if (!is_moves(sLuaMods[i])) { n64_mod_enable(&sListed[i], false); }
        for (u32 k = 0; k < sLoadedCount; k++) { on |= sLoaded[k] == sLuaMods[i]; }
    }
    if (on) { smlua_init(); }
    return on;
}

void n64_lua_mods_delivered_forget(void) {
    u32 kept = 0;
    while (kept < sLuaModCount && !delivered(kept)) { kept++; }
    for (u32 i = kept; i < sLuaModCount; i++) {
        if (is_moves(sLuaMods[i])) { gN64MovesPacks--; } else { n64_mod_remove(&sListed[i]); }
    }
    sLuaModCount = kept;
    gN64MovesOff = false;
    n64_mod_textures_forget((const void *) n64_paging_drop(N64_PACKS_DELIVERED));
    n64_host_settings_keep();
}

/* What the last level left of Lua's is collected as the next is loaded, 40 to 150 ms: meanwhile that waits some 120 for the last one's sound
 * (src/audio/heap.c), so that's done then, but for what's left of it once the level's there (n64_lua_mods_update), or all if there was no wait. */
static s16 sLevel;
static void collect_turn(UNUSED bool works) {}
void n64_lua_meanwhile(void) {
    if (!sOn || gLuaState == NULL || gLuaState->ci != &gLuaState->base_ci) { return; } /* (a script's call may be what waits) */
    if (!gN64Apart && sLevel != gCurrLevelNum) {
        sCollects = n64_apart_begin(n64_lua_collect, collect_turn);
        if (sCollects) { sLevel = gCurrLevelNum; }
    }
    if (sCollects && gN64Apart) { n64_apart_turn(46875); }
}

/* each frame (n64/src/mods.c), before its hooks */
void n64_lua_mods_update(void) {
    void n64_lua_code_update(void); /* n64/src/lua_code.c */
    if (sLoads && !sLoading) {
        sLoads = false;
        loaded();
    }
    while (sCollects && gN64Apart) { n64_apart_turn(46875000); }
    sCollects = false;
    if (sOn && !gN64Apart && sLevel != gCurrLevelNum) { n64_lua_collect(); }
    if (!gN64Apart) { sLevel = gCurrLevelNum; }
    if (sOn) { n64_lua_code_update(); }
    if (gN64LuaStorageChanged && gGlobalTimer % 32 == 0) { n64_lua_storage_write(); }
    if (n64_lua_mods_stale()) { /* the game goes on while they're loaded */
        if (gN64MovesPacks != 0) { n64_moves_again(); }
        start(true, true);
        if (sLoads && sLoadsOn != 0) {
            char text[96];
            snprintf(text, sizeof(text), sLoadsOn == 1 ? "%s is loading..." : "%s and others are loading...", sLoaded[0]->name);
            djui_popup_create(text, 1);
        }
    }
    if (gN64MovesPacks != 0) { n64_moves_update(); }
}
