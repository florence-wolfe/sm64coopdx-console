/* The console's versions of coopdx's PC systems that the game code calls: Lua mods, DynOS, the menus
 * (djui), the mouse, the lighting engine, and networking to other players. None are on the console (yet),
 * so each does what coopdx does when it has nothing to do: no mods loaded, no packs, no menu open, no
 * other players. Declared by coopdx's own headers, so each matches what its callers expect. */
#include <ultra64.h>
#include <stdlib.h>
#include "types.h"
#include "course_table.h"
#include "seq_ids.h"
#include "game/segment2.h"
#include "pc/dialog_table.h"
#include "gfx_dimensions.h"
#include "behavior_table.h"
#include "engine/lighting_engine.h"
#include "game/main.h"
#include "data/dynos.c.h"
#include "pc/configfile.h"
#include "pc/debug_context.h"
#include "pc/nametags.h"
#include "pc/platform.h"
#include "pc/fs/fs.h"
#include "pc/controller/controller_mouse.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_hud_utils.h"
#include "pc/djui/djui_panel_pause.h"
#include "pc/djui/djui_panel_menu_options.h"
#include "pc/mods/mods.h"
#include "pc/network/network.h"
#include "pc/network/lag_compensation.h"
#include "pc/network/sync_object.h"
#include "game/level_update.h"
#include "object_fields.h"
#include "pc/network/packets/packet.h"
#include "pc/lua/smlua.h"
#include "pc/lua/smlua_hooks.h"
#include "pc/lua/smlua_utils.h"
#include "pc/lua/utils/smlua_audio_utils.h"
#include "pc/lua/utils/smlua_camera_utils.h"
#include "pc/lua/utils/smlua_gfx_utils.h"
#include "pc/lua/utils/smlua_level_utils.h"
#include "pc/lua/utils/smlua_text_utils.h"

/* ---- settings: coopdx's defaults (src/pc/configfile.c), but where noted ---- */

/* Vanilla's draw distance (1x), not coopdx's default, "infinite" (6): that culls nothing far away and
 * moves the far plane so far the projection's normalization (gSPPerspNormalize) underflows on the
 * console. */
unsigned int configDrawDistance = 1;
bool configFadeoutDistantSounds = false;
unsigned int configSoundOutput = 0;
unsigned int configEnableRomhackCamera = 0;
bool configRomhackCameraBowserFights = false;
bool configRomhackCameraHasCollision = true;
bool configRomhackCameraSwitchable = false;
bool configRomhackCameraDPadBehavior = false;
bool configRomhackCameraFollowing = true;
bool configCameraToxicGas = true;
struct PlayerPalette configPlayerPalette = { { { 0x00, 0x00, 0xff }, { 0xff, 0x00, 0x00 }, { 0xff, 0xff, 0xff },
    { 0x72, 0x1c, 0x0e }, { 0x73, 0x06, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0xff, 0x00, 0x00 }, { 0xff, 0x00, 0x00 } } };
bool configMenuStaffRoll = false;
unsigned int configMenuLevel = 0;
unsigned int configMenuSound = 0;
bool configMenuRandom = false;
bool configMenuDemos = false;
unsigned int configPlayerModel = 0;

/* The free camera is off: these only matter while it's on. */
bool camera_config_is_free_cam_enabled(void) { return false; }
bool camera_config_is_analog_cam_enabled(void) { return false; }
bool camera_config_is_mouse_look_enabled(void) { return false; }
bool camera_config_is_dpad_enabled(void) { return false; }
bool camera_config_is_collision_enabled(void) { return true; }
bool camera_config_is_x_inverted(void) { return false; }
bool camera_config_is_y_inverted(void) { return false; }
bool camera_config_get_centering(void) { return false; }
u32 camera_config_get_x_sensitivity(void) { return 100; }
u32 camera_config_get_y_sensitivity(void) { return 100; }
u32 camera_config_get_aggression(void) { return 0; }
u32 camera_config_get_pan_level(void) { return 0; }
u32 camera_config_get_deceleration(void) { return 0; }

/* ---- the screen: the console's own ---- */

struct GfxDimensions gfx_current_dimensions = { SCREEN_WIDTH, SCREEN_HEIGHT, 4.0f / 3.0f, 1.0f, 0 };

/* coopdx's (src/pc/lua/utils/smlua_gfx_utils.c): a display list's length, its end or closing branch
 * included. The opcodes are compared as bytes: Fast3D's G_ENDDL and other immediate ones are negative
 * ints (gbi.h's G_IMMFIRST), which GFX_OP's byte never equals. */
u32 gfx_get_length_no_sentinel(const Gfx *gfx) {
    if (!gfx) { return 0; }
    for (u32 i = 0;; ++i) {
        u8 op = GFX_OP(gfx + i);
        if (op == (u8) G_ENDDL || (op == (u8) G_DL && C0(gfx + i, 16, 1) == G_DL_NOPUSH)) { return i + 1; }
    }
}

/* ---- the menus (djui): none open ---- */

bool gDjuiInMainMenu = false;
bool gDjuiInPlayerMenu = false;
bool gDjuiDisabled = true;
bool gDjuiChatBoxFocus = false;
bool gDjuiConsoleFocus = false;
bool gDjuiPanelPauseCreated = false;
char gDjuiConsoleTmpBuffer[CONSOLE_MAX_TMP_BUFFER];
bool gInteractableOverridePad = false;
OSContPad gInteractablePad = { 0 };
struct MainMenuSounds gMainMenuSounds[] = { { "Title Screen", SEQ_MENU_TITLE_SCREEN } };

void djui_render(void) {}
void djui_reset_hud_params(void) {}
void djui_hud_clear_interp_data(void) {}
void djui_gfx_displaylist_begin(void) {}
void djui_gfx_displaylist_end(void) {}
void djui_base_set_visible(UNUSED struct DjuiBase *base, UNUSED bool visible) {}
void djui_panel_pause_create(UNUSED struct DjuiBase *caller) {}
struct DjuiText *gDjuiPaletteToggle = NULL;
char *djui_language_get(UNUSED const char *section, const char *key) { return (char *) key; }
void djui_language_replace(char *src, char *dst, int size, UNUSED char key, UNUSED char *value) {
    snprintf(dst, size, "%s", src);
}
void djui_language_replace2(char *src, char *dst, int size, UNUSED char key1, UNUSED char *value1,
                            UNUSED char key2, UNUSED char *value2) {
    snprintf(dst, size, "%s", src);
}
void djui_popup_create(UNUSED const char *message, UNUSED int lines) {}
/* Names are ASCII on the console. */
char *djui_unicode_next_char(char *text) { return *text ? text + 1 : text; }
bool djui_unicode_valid_char(const char *text) { return (u8) *text >= ' ' && (u8) *text < 0x7F; }
void djui_console_message_create(UNUSED const char *message, UNUSED enum ConsoleMessageLevel level) {}
void nametags_render(void) {}
void nametags_reset(void) {}

/* ---- the mouse: none ---- */

bool mouse_relative_enabled = false;
u32 mouse_window_buttons = 0;
u32 mouse_window_buttons_pressed = 0;
u32 mouse_window_buttons_released = 0;
s32 mouse_x = 0;
s32 mouse_y = 0;
f32 mouse_scroll_x = 0;
f32 mouse_scroll_y = 0;
u32 mouse_scroll_timestamp = 0;
void controller_mouse_read_window(void) {}

/* ---- the lighting engine: no lights ---- */

s16 le_add_light(UNUSED f32 x, UNUSED f32 y, UNUSED f32 z, UNUSED u8 r, UNUSED u8 g, UNUSED u8 b,
                 UNUSED f32 radius, UNUSED f32 intensity) { return -1; }
void le_remove_light(UNUSED s16 id) {}
void le_set_light_pos(UNUSED s16 id, UNUSED f32 x, UNUSED f32 y, UNUSED f32 z) {}
void le_set_ambient_color(UNUSED u8 r, UNUSED u8 g, UNUSED u8 b) {}
void le_clear(void) {}

/* ---- Lua mods: none loaded ---- */

lua_State *gLuaState = NULL;
struct Mod *gLuaLoadingMod = NULL;
u8 gSmLuaConvertSuccess = false;
u8 gSmLuaSuppressErrors = false;
struct GrowingArray *gHookedBehaviors = NULL;
struct Mods gActiveMods = { 0 };
struct CourseActNames gReplacedCourseActNameTable[COURSE_END + 1] = { 0 };

#undef SMLUA_EVENT_HOOK
#define OUTPUT
#define SMLUA_EVENT_HOOK(hookEventType, hookReturn, ...) \
    bool smlua_call_event_hooks_##hookEventType(__VA_ARGS__) { return false; }
#include "pc/lua/smlua_hook_events.inl"
#undef OUTPUT
#undef SMLUA_EVENT_HOOK

int smlua_call_hook(UNUSED lua_State *L, UNUSED int nargs, UNUSED int nresults, UNUSED int errfunc,
                    UNUSED struct Mod *activeMod, UNUSED struct ModFile *activeModFile) { return 0; }
void smlua_call_behavior_hook(UNUSED struct Object *object) {}
bool smlua_call_action_hook(UNUSED enum LuaActionHookType hookType, UNUSED struct MarioState *m, UNUSED s32 *cancel) {
    return false;
}
u32 smlua_get_action_interaction_type(UNUSED struct MarioState *m) { return 0; }
const BehaviorScript *smlua_override_behavior(const BehaviorScript *behavior) { return behavior; }
const BehaviorScript *smlua_get_original_behavior_from_id(UNUSED enum BehaviorId id) { return NULL; }
const BehaviorScript *smlua_get_behavior_command(const BehaviorScript *behavior) { return behavior; }
const char *smlua_get_behavior_name_from_id(UNUSED enum BehaviorId id) { return NULL; }
void smlua_mod_error(void) {}
void smlua_free(void *ptr, UNUSED u16 lot) { free(ptr); } /* no Lua object to invalidate, but freed */
void smlua_cobject_invalidate(UNUSED void *ptr, UNUSED u16 lot) {}
CObject *smlua_push_object(UNUSED lua_State *L, UNUSED u16 lot, UNUSED void *p, UNUSED void *extraInfo) { return NULL; }
s64 smlua_get_integer_mod_variable(UNUSED u16 modIndex, UNUSED const char *variable) { return 0; }
s64 smlua_get_any_integer_mod_variable(UNUSED const char *variable) { return 0; }
LuaFunction smlua_get_function_mod_variable(UNUSED u16 modIndex, UNUSED const char *variable) { return 0; }
bool smlua_audio_utils_override(UNUSED u8 sequenceId, UNUSED s32 *bankId, UNUSED void **seqData) { return false; }
struct CustomLevelInfo *smlua_level_util_get_info(UNUSED s16 levelNum) { return NULL; }
bool mods_get_all_pausable(void) { return true; }
void smlua_logline(void) {}
bool smlua_mod_warning(UNUSED bool once) { return false; }
int smlua_pcall(UNUSED lua_State *L, UNUSED int nargs, UNUSED int nresults, UNUSED int errfunc) { return 0; }
f32 *smlua_get_vec3f_for_play_sound(f32 *pos) { return pos; }
/* The vanilla dialog, which the dialog table (src/pc/dialog_table.c) starts from: smlua_text_utils.c's. */
const struct DialogEntry *smlua_text_utils_dialog_get_unmodified(enum DialogId dialogId) {
    if (!IS_VALID_VANILLA_DIALOG(dialogId)) { return NULL; }
    void **dialogTableOrg = segmented_to_virtual(seg2_dialog_original);
    return segmented_to_virtual(dialogTableOrg[dialogId]);
}
void smlua_text_utils_dialog_restore(UNUSED enum DialogId dialogId) {}
void lua_pushinteger(UNUSED lua_State *L, UNUSED lua_Integer n) {}
int lua_rawgeti(UNUSED lua_State *L, UNUSED int idx, UNUSED lua_Integer n) { return 0; }

/* ---- DynOS: no packs, no custom levels ---- */

void *dynos_swap_cmd(void *cmd) { return cmd; }
void *dynos_update_cmd(UNUSED void *cmd) { return NULL; }
void dynos_update_gfx(void) {}
void dynos_gfx_swap_animations(UNUSED void *ptr) {}
Gfx *dynos_gfx_get_writable_display_list(Gfx *gfx) { return gfx; }
void dynos_smlua_clear_gfx_command_cache(void) {}
void dynos_actor_override(UNUSED struct Object *obj, UNUSED void **aSharedChild) {}
bool dynos_actor_get_mod_index_and_token(UNUSED struct GraphNode *graphNode, UNUSED u32 tokenIndex,
                                         UNUSED s32 *modIndex, UNUSED s32 *modFileIndex,
                                         UNUSED const char **token) { return false; }
bool dynos_behavior_get_active_mod_index(UNUSED BehaviorScript *bhvScript, UNUSED s32 *modIndex,
                                         UNUSED s32 *modFileIndex) { return false; }
const char *dynos_behavior_get_token(UNUSED BehaviorScript *bhvScript, UNUSED u32 index) { return NULL; }
Collision *dynos_collision_get(UNUSED const char *collisionName) { return NULL; }
const char *dynos_level_get_token(UNUSED u32 index) { return NULL; }
bool dynos_level_is_vanilla_level(UNUSED s32 level) { return true; }
void dynos_level_load_background(UNUSED void *ptr) {}
bool dynos_warp_to_start_level(void) { return false; }
const void *dynos_geolayout_get(UNUSED const char *name) { return NULL; }
Trajectory *dynos_level_get_trajectory(UNUSED const char *name) { return NULL; }
struct MovtexQuadCollection *dynos_movtexqc_get_from_id(UNUSED u32 id) { return NULL; }
struct MovtexQuadCollection *dynos_movtexqc_get_from_index(UNUSED s32 index) { return NULL; }

/* ---- networking: no other players (n64/src/n64_main.c makes the console its game's server) ---- */

enum NetworkType gNetworkType = NT_NONE;
struct ServerSettings gServerSettings = { 0 };
bool gNetworkAreaLoaded = true;
bool gNetworkAreaSyncing = false;
u32 gNetworkAreaTimer = 0;

bool gNetworkSentJoin = false;
bool gCurrentlyJoining = false;
struct NetworkSystem *gNetworkSystem = NULL; /* only remote players use it */
bool network_allow_mod_dev_mode(void) { return false; }
void network_forget_all_reliable_from(UNUSED u8 localIndex) {}

/* What network_update does for a player alone (src/pc/network/network.c): an area counts as loaded 10
 * frames after it's set up, and the player alone in it then has it synced; the area timer counts the
 * game's frames but in a single player's pause. Objects on the area timer (thwomps, platforms, Koopa the
 * Quick's race) move only while their area is synced and their timer behind it (cur_obj_update). And the
 * sync objects an area's change forgot are freed a few frames later (sync_objects_update).
 * In play or paused, what network_update_objects does but send (src/pc/network/packets/packet_object.c, not
 * the console's): a sync object whose object is gone is forgotten, and each one's owner set, which many
 * behaviors ask (sync_object_is_owned_locally) before what only the owner does. A player alone owns them
 * all; unset, none was owned (Klepto dropped his star but still held it). Alone, coopdx's test
 * (sync_object_should_own) comes to that but for a behavior's own rule, so only those are asked: its
 * distances to every player were 1 ms of a frame in BOB. */
static s32 sAreaFrames;
void network_on_init_area(void) {
    sAreaFrames = 0;
    gNetworkAreaLoaded = false;
    gNetworkAreaSyncing = true;
    gNetworkAreaTimer = 0;
}
void n64_network_update(void) { /* src/game/game_init.c, each frame */
    struct NetworkPlayer *np = gNetworkPlayerLocal;
    if (!gNetworkAreaLoaded && ++sAreaFrames >= 10 && np != NULL) {
        gNetworkAreaLoaded = true;
        gNetworkAreaSyncing = false;
        network_player_update_course_level(np, gCurrCourseNum, gCurrActStarNum, gCurrLevelNum, gCurrAreaIndex);
        np->currLevelSyncValid = true;
        np->currAreaSyncValid = true;
    }
    if (!network_check_singleplayer_pause()) {
        gNetworkAreaTimer++;
    }
    if (sCurrPlayMode == PLAY_MODE_NORMAL || sCurrPlayMode == PLAY_MODE_PAUSED) {
        bool alone = network_player_connected_count() == 1;
        for (struct SyncObject *so = sync_object_get_first(); so != NULL; so = sync_object_get_next()) {
            if (so->o == NULL) { continue; }
            if (so->o->oSyncID != so->id) {
                sync_object_forget(so->id);
                continue;
            }
            so->owned = (alone && so->override_ownership == NULL) || sync_object_should_own(so->id);
        }
    }
    sync_objects_update();
}
void network_shutdown(UNUSED bool sendLeaving, UNUSED bool exiting, UNUSED bool popup, UNUSED bool reconnecting) {}
void area_remove_sync_ids_add(UNUSED u32 syncId) {}
void network_mod_dev_mode_reload(void) {}
struct MarioState *lag_compensation_get_local_state(UNUSED struct NetworkPlayer *otherNp) { return &gMarioStates[0]; }
void lag_compensation_store(void) {}
void lag_compensation_clear(void) {}

void network_send_object(UNUSED struct Object *o) {}
void network_send_object_reliability(UNUSED struct Object *o, UNUSED bool reliable) {}
void network_send_spawn_objects(UNUSED struct Object *objects[], UNUSED u32 models[], UNUSED u8 objectCount) {}
void network_send_spawn_star(UNUSED struct Object *o, UNUSED u8 starType, UNUSED f32 x, UNUSED f32 y, UNUSED f32 z,
                             UNUSED u32 behParams, UNUSED u8 networkPlayerIndex) {}
void network_send_spawn_star_nle(UNUSED struct Object *o, UNUSED u32 params) {}
void network_send_collect_star(UNUSED struct Object *o, UNUSED s16 coinScore, UNUSED s16 starIndex) {}
void network_send_collect_item(UNUSED struct Object *o) {}
void network_send_collect_coin(UNUSED struct Object *o) {}
void network_send_level_respawn_info(UNUSED struct Object *o, UNUSED u8 respawnInfoBits) {}
void network_send_level_area_inform(void) {}
void network_send_save_file(UNUSED s32 fileIndex) {}
void network_send_save_set_flag(UNUSED s32 fileIndex, UNUSED s32 courseIndex, UNUSED u8 courseStars, UNUSED u32 flags) {}
void network_send_save_remove_flag(UNUSED s32 fileIndex, UNUSED s32 courseIndex, UNUSED u8 courseStarsToRemove,
                                   UNUSED u32 flagsToRemove) {}
void network_send_keep_alive(UNUSED u8 localIndex) {}
void network_send_ping(UNUSED struct NetworkPlayer *toNp) {}
void network_send_leaving(UNUSED u8 globalIndex) {}
void packet_ordered_clear(UNUSED u8 globalIndex) {}

/* ---- the PC platform ---- */

const char *fs_get_write_path(UNUSED const char *vpath) { return ""; }
bool fs_sys_mkdir(UNUSED const char *name) { return false; }
void sys_swap_backslashes(UNUSED char *buffer) {}
u8 gGfxPcResetTex1 = 0;
f32 clock_elapsed(void) { return (u32) (osGetTime() / 46875) / 1000.0f; /* the CPU counter's rate: 46.875 MHz */ }

void sys_fatal(const char *fmt, ...) {
    void n64_fatal(const char *message, u32 a, u32 b);
    n64_fatal(fmt, 0, 0);
    while (TRUE) {}
}
