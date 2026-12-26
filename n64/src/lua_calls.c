/* The game's calls to coopdx's Lua (src/pc/lua/smlua*.c, whose code is paged in from the cartridge, n64/sm64.ld), which
 * is there only while a Lua mod is on: each by coopdx's name for it, giving what it does with no mods when there's none,
 * else calling coopdx's (n64/src/lua_names.h's name), long, as paged code is. And the packs' Lua mods (n64/src/
 * characters.c), each one of the console's mods (n64/src/mods.h): which are on starts Lua again, as coopdx does with
 * the mods its host chose. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include "types.h"
#include "macros.h"
#include "behavior_table.h"
#include "game/camera.h"
#include "game/envfx_snow.h"
#include "game/first_person_cam.h"
#include "game/hud.h"
#include "game/ingame_menu.h"
#include "game/level_geo.h"
#include "game/object_helpers.h"
#include "game/rendering_graph_node.h"
#include "game/save_file.h"
#include "game/skybox.h"
#include "pc/pc_main.h"
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_audio_utils.h"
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
    if (!sOn) { return; }
    lua_pushcfunction(gLuaState, receive_in);
    lua_pushlightuserdata(gLuaState, (void *) receiver);
    lua_pushlightuserdata(gLuaState, p);
    if (lua_pcall(gLuaState, 2, 0, 0) != LUA_OK) {
        n64_lua_log("", "a packet of mods' not taken: %s", lua_tostring(gLuaState, -1));
        lua_pop(gLuaState, 1);
    }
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

/* What a mod writes in the save: only in its file's other copy (coopdx's backup slot), never the player's own. Flood sets
 * the caps and doors it wants before it goes to that copy, which on PC leaves them in the player's file for good. */
static bool may_write_save(void) {
    extern u8 gSaveFileUsingBackupSlot; /* src/game/save_file.c */
    static bool sSaid;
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
    if (may_write_save() && fileIndex == gCurrSaveFileNum - 1) { save_file_erase_current_backup_save(); }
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
/* whether a mod that's on is a game mode; and whether any mod is on */
bool n64_lua_game_mode(void) {
    for (u32 i = 0; i < sLoadedOn; i++) {
        if (sLoaded[i]->incompatible != NULL && strstr(sLoaded[i]->incompatible, "gamemode") != NULL) { return true; }
    }
    return false;
}
bool n64_lua_mods_on(void) { return sLoadedOn != 0; }

static const struct BuiltinMod *listed(const struct laot_Mod *mod) {
    u32 i = 0;
    while (sLuaMods[i] != mod) { i++; }
    return &sListed[i];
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
    return 0xFFFF;
}

PAGED(void, smlua_init, void);
PAGED(void, smlua_shutdown, void);

/* What mods change of the game's by coopdx's functions, as it was: coopdx does so as a game ends (src/pc/network/
 * network.c's network_shutdown), where here a mod can be switched off in one. */
static void undo_changes(void) {
    void n64_dialog_texts_free(void); /* n64/src/stubs.c */
    extern u8 gOverrideFreezeCamera;
    extern s16 gTTCSpeedSetting;
    extern u8 gOverrideHideActSelectHud; /* src/menu/star_select.c */
    extern s32 gOverrideBank;            /* src/audio/load.c */
    gOverrideHideActSelectHud = 0;
    gOverrideBank = -1;
    gPauseMenuHidden = false;
    gFirstPersonCamera.enabled = false;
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
    djui_reset_popup_disabled_override();
    gSkyboxColor[0] = gSkyboxColor[1] = gSkyboxColor[2] = 0xFF;
    gLuaVolumeMaster = gLuaVolumeLevel = gLuaVolumeSfx = gLuaVolumeEnv = 127;
    audio_custom_update_volume();
}

void smlua_shutdown(void) {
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

/* Lua, with the mods that are on and the characters' moves wanted: `again`, as a game of its mods' starts (or for the moves alone) */
static void start(bool again) {
    smlua_shutdown();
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
    u32 start = osGetCount(), errors = gN64LuaErrors;
    if (!n64_lua_activate(sLoaded, sLoadedCount)) {
        printf("lua: no room for its mods' files\n");
        return;
    }
    assets_on();
    sOn = true;
    n64smlua_init();
    if (gLuaState == NULL) { /* (sLoaded kept: not tried again until the mods on change) */
        sOn = false;
        printf("lua: no room for it\n");
        return;
    }
    gN64LuaStarts++;
    u32 heap = gN64LuaHeap, loaded = osGetCount();
    gN64LuaLoadErrors = gN64LuaErrors - errors;
    n64_lua_collect(); /* what loading left */
    printf("lua: %u mods loaded in %u ms, %u bytes of the heap, %u once collected (%u ms)\n", sLoadedCount,
           (loaded - start) / 46875, heap, gN64LuaHeap, (osGetCount() - loaded) / 46875);
}

/* as a game starts, the host's or joined, and as the mods on change */
void smlua_init(void) {
    if (gN64MovesPacks != 0) { n64_moves_again(); }
    start(true);
}

/* Lua without the characters' moves that had no room, or that no one wants any more: off, with no mods on */
void n64_lua_without(void) {
    if (sLoadedOn != 0) { start(false); } else { smlua_shutdown(); }
}

/* The characters' moves wanted that Lua hasn't loaded (n64/src/moves.c), one of them: beside its mods, which go on, or Lua started for it. FALSE:
 * its scripts had no room. */
bool n64_lua_more(const struct laot_Mod *mod) {
    void smlua_init_more(int index) __attribute__((long_call)); /* src/pc/lua/smlua.c */
    bool out = gN64LuaOut;
    gN64LuaOut = false;
    if (!sOn) {
        start(false);
    } else {
        u32 began = osGetCount(), heap = gN64LuaHeap;
        sLoaded[sLoadedCount++] = mod;
        assets_on();
        if (!n64_lua_activate_more(sLoadedCount - 1)) {
            sLoadedCount--;
            assets_on();
            return false;
        }
        smlua_init_more(sLoadedCount - 1);
        n64_lua_collect();
        printf("lua: %s's moves loaded in %u ms, %d bytes of the heap\n", mod->name, (osGetCount() - began) / 46875, gN64LuaHeap - heap);
    }
    bool room = sOn && !gN64LuaOut;
    gN64LuaOut |= out;
    return room;
}

bool n64_lua_mods_stale(void) {
    if (gNetworkType == NT_CLIENT) { /* the host's, as it has started them again; joining, coopdx's join starts them */
        return gNetworkPlayerServer != NULL && (!sLoadedJoined || gN64LuaGame != sLoadedGame);
    }
    const struct laot_Mod *on[MAX_LUA_MODS];
    u32 count = mods_on(on);
    if (sLoadedJoined || count != sLoadedOn) { return true; }
    for (u32 i = 0; i < count; i++) {
        if (on[i] != sLoaded[i]) { return true; }
    }
    return false;
}

static bool delivered(u32 i) {
    return sLuaAssets[i].rom >= N64_PACKS_DELIVERED;
}

bool n64_lua_mods_delivered_off(void) {
    bool on = false;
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

/* each frame (n64/src/mods.c), before its hooks */
void n64_lua_mods_update(void) {
    void n64_lua_code_update(void); /* n64/src/lua_code.c */
    static s16 sLevel; /* what the last one left, as the next has loaded: 40 ms, after its second */
    if (sOn && sLevel != gCurrLevelNum) { n64_lua_collect(); }
    sLevel = gCurrLevelNum;
    if (sOn) { n64_lua_code_update(); }
    if (gN64LuaStorageChanged && gGlobalTimer % 32 == 0) { n64_lua_storage_write(); }
    if (n64_lua_mods_stale()) {
        smlua_init();
        if (sLoadedJoined && sOn) { /* the host's changed them in the game: as it is for one that joins with them on */
            network_send_lua_sync_table_request();
            PAGED(void, smlua_call_event_hooks_HOOK_JOINED_GAME, void);
            if (LUA_HOOKED(HOOK_JOINED_GAME)) { n64smlua_call_event_hooks_HOOK_JOINED_GAME(); }
        }
    }
    if (gN64MovesPacks != 0) { n64_moves_update(); }
}
