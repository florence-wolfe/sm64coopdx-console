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
#include "game/level_info.h"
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
#include "pc/gfx/gfx_pc.h"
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
#include "pc/network/ban_list.h"
#include "pc/network/moderator_list.h"
#include "pc/crash_handler.h"
#include "pc/djui/djui_panel_modlist.h"
#include "pc/djui/djui_panel_join_message.h"
#include "pc/lua/utils/smlua_misc_utils.h"
#include "pc/lua/smlua.h"
#include "pc/lua/smlua_hooks.h"
#include "pc/lua/smlua_utils.h"
#include "pc/lua/utils/smlua_audio_utils.h"
#include "audio/external.h"
#include "pc/lua/utils/smlua_camera_utils.h"
#include "pc/lua/utils/smlua_gfx_utils.h"
#include "pc/lua/utils/smlua_level_utils.h"
#include "pc/lua/utils/smlua_text_utils.h"

/* ---- settings: coopdx's defaults (src/pc/configfile.c), but where noted ---- */

/* Vanilla's draw distance (1x), not coopdx's default, "infinite" (6): that culls nothing far away and
 * moves the far plane so far the projection's normalization (gSPPerspNormalize) underflows on the
 * console. */
unsigned int configDrawDistance = 1;
bool configDisablePopups = false;
unsigned int configStickDeadzone = 16; /* DJUI's menus' (src/game/game_init.c): a stick within it centred */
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
/* The console has no settings file: its settings are these. */
const char *configfile_name(void) { return ""; }
void configfile_save(UNUSED const char *filename) {}
unsigned int configDjuiTheme = DJUI_THEME_DARK;
bool configDjuiThemeCenter = true;
bool configDjuiThemeGradients = true;
unsigned int configDjuiThemeFont = FONT_NORMAL;
unsigned int configDjuiScale = 0;
bool configExCoopTheme = false;
bool configShowPing = false;
char configPlayerName[MAX_CONFIG_STRING] = "Player";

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
void camera_config_enable_free_cam(UNUSED bool enable) {}
void camera_config_enable_analog_cam(UNUSED bool enable) {}
void camera_config_enable_mouse_look(UNUSED bool enable) {}
void camera_config_enable_dpad(UNUSED bool enable) {}
void camera_config_enable_collisions(UNUSED bool enable) {}
void camera_config_enable_centering(UNUSED bool enable) {}
void camera_config_invert_x(UNUSED bool invert) {}
void camera_config_invert_y(UNUSED bool invert) {}
void camera_config_set_x_sensitivity(UNUSED u32 value) {}
void camera_config_set_y_sensitivity(UNUSED u32 value) {}
void camera_config_set_aggression(UNUSED u32 value) {}
void camera_config_set_pan_level(UNUSED u32 value) {}
void camera_config_set_deceleration(UNUSED u32 value) {}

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
bool gDjuiChatBoxFocus = false;
bool gDjuiConsoleFocus = false;
char gDjuiConsoleTmpBuffer[CONSOLE_MAX_TMP_BUFFER];
struct MainMenuSounds gMainMenuSounds[] = { { "Title Screen", SEQ_MENU_TITLE_SCREEN } };

void djui_console_message_create(UNUSED const char *message, UNUSED enum ConsoleMessageLevel level) {}
void djui_console_toggle(void) {}
bool djui_console_is_open(void) { return false; }
struct DjuiConsole *gDjuiConsole = NULL;
struct DjuiThreePanel *gDjuiModList = NULL;
bool gDjuiPanelJoinMessageVisible = false;
bool gDjuiPanelMainCreated = false;
bool gDjuiShuttingDown = false;
bool gDjuiChangingTheme = false;

/* ---- the mouse: none ---- */

bool mouse_relative_enabled = false;
u32 mouse_window_buttons = 0;
u32 mouse_window_buttons_pressed = 0;
u32 mouse_window_buttons_released = 0;
s32 mouse_x = 0;
s32 mouse_y = 0;
s32 mouse_window_x = 0;
s32 mouse_window_y = 0;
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
bool le_is_enabled(void) { return false; }
enum LEMode le_get_mode(void) { return LE_MODE_AFFECT_ALL_SHADED_AND_COLORED; }
void le_get_ambient_color(VEC_OUT Color out) { out[0] = out[1] = out[2] = 127; }
void le_calculate_lighting_color(UNUSED Vec3f pos, VEC_OUT Color out, UNUSED f32 lightIntensityScalar) { out[0] = out[1] = out[2] = 255; }
void le_calculate_lighting_color_with_normal(UNUSED Vec3f pos, UNUSED Vec3f normal, VEC_OUT Color out, UNUSED f32 lightIntensityScalar) {
    out[0] = out[1] = out[2] = 255;
}
void le_calculate_lighting_dir(UNUSED Vec3f pos, VEC_OUT Vec3f out) { out[0] = out[1] = out[2] = 0; }
s16 le_get_light_count(void) { return 0; }
bool le_light_exists(UNUSED s16 id) { return false; }
void le_get_light_pos(UNUSED s16 id, VEC_OUT Vec3f out) { out[0] = out[1] = out[2] = 0; }
void le_get_light_color(UNUSED s16 id, VEC_OUT Color out) { out[0] = out[1] = out[2] = 0; }
f32 le_get_light_radius(UNUSED s16 id) { return 0; }
f32 le_get_light_intensity(UNUSED s16 id) { return 0; }
bool le_get_light_use_surface_normals(UNUSED s16 id) { return false; }

/* ---- the colors of the PC's renderer: as they are when no mod sets them ---- */

Vec3f gLightingDir = { 0 };
Color gLightingColor[2] = { { 255, 255, 255 }, { 255, 255, 255 } };
Color gVertexColor = { 255, 255, 255 };
Color gFogColor = { 255, 255, 255 };
f32 gFogIntensity = 1;
bool gFullbright = false;
bool get_shader_flag_enabled(UNUSED enum ShaderFlag flag) { return false; }
f32 get_shader_flag_value(UNUSED enum ShaderFlag flag) { return 0; }
bool get_global_shader_flags_enabled(void) { return false; }
void le_clear(void) {}

/* ---- Lua mods': what the console hasn't yet (the rest: n64/src/lua_calls.c) ---- */

bool gGameInited = true; /* what coopdx's hooks wait for */
struct PcDebug gPcDebug = { 0 };
void lua_profiler_start_counter(UNUSED struct Mod *mod) {}
void lua_profiler_stop_counter(UNUSED struct Mod *mod) {}
u8 gLuaVolumeMaster = 127, gLuaVolumeLevel = 127, gLuaVolumeSfx = 127, gLuaVolumeEnv = 127;
void audio_custom_update_volume(void) { /* coopdx's (src/pc/pc_main.c), with no volume settings but the mods' */
    f32 master = gLuaVolumeMaster / 127.0f;
    set_sequence_player_volume(SEQ_PLAYER_LEVEL, master * gLuaVolumeLevel / 127.0f);
    set_sequence_player_volume(SEQ_PLAYER_SFX, master * gLuaVolumeSfx / 127.0f);
    set_sequence_player_volume(SEQ_PLAYER_ENV, master * gLuaVolumeEnv / 127.0f);
}
void network_send_global_popup(UNUSED const char *message, UNUSED int lines) {} /* only here, yet */
static char sLastError[64];
void djui_lua_error(char *text, UNUSED struct DjuiColor color) { /* once a mod's: they can come every frame */
    void n64_popup(const char *message); /* n64/src/djui_n64.c */
    if (strncmp(sLastError, text, sizeof(sLastError) - 1) == 0) { return; }
    snprintf(sLastError, sizeof(sLastError), "%s", text);
    n64_popup(text);
}
void djui_lua_error_clear(void) { sLastError[0] = '\0'; }
bool mods_get_all_pausable(void) { return true; }
/* The vanilla dialog, which the dialog table (src/pc/dialog_table.c) starts from: smlua_text_utils.c's. */
const struct DialogEntry *smlua_text_utils_dialog_get_unmodified(enum DialogId dialogId) {
    if (!IS_VALID_VANILLA_DIALOG(dialogId)) { return NULL; }
    void **dialogTableOrg = segmented_to_virtual(seg2_dialog_original);
    return segmented_to_virtual(dialogTableOrg[dialogId]);
}
void smlua_text_utils_dialog_restore(enum DialogId dialogId) {
    struct DialogEntry *dialog = IS_VALID_VANILLA_DIALOG(dialogId) ? dialog_table_get(dialogId) : NULL;
    if (dialog == NULL || !dialog->replaced) { return; }
    free((u8 *) dialog->str);
    free(dialog->text);
    *dialog = *smlua_text_utils_dialog_get_unmodified(dialogId);
}
/* A mod's look at one: the text it reads is made then, and goes with Lua (src/pc/dialog_table.c makes all of them on PC) */
struct DialogEntry *smlua_text_utils_dialog_get(enum DialogId dialogId) {
    struct DialogEntry *dialog = dialog_table_get(dialogId);
    if (dialog != NULL && dialog->text == NULL) { dialog->text = convert_string_sm64_to_ascii(NULL, segmented_to_virtual(dialog->str)); }
    return dialog;
}
void n64_dialog_texts_free(void) {
    for (u32 i = 0; i < DIALOG_COUNT; i++) {
        struct DialogEntry *dialog = dialog_table_get(i);
        free(dialog->text);
        dialog->text = NULL;
    }
}

/* ---- DynOS: no packs, no custom levels (a mod's warps: n64/src/warps.c) ---- */

void *dynos_swap_cmd(void *cmd) { return cmd; }
void dynos_update_gfx(void) {}
void dynos_gfx_swap_animations(UNUSED void *ptr) {}
Gfx *dynos_gfx_get_writable_display_list(Gfx *gfx) { return gfx; }
void dynos_smlua_clear_gfx_command_cache(void) {}
void dynos_actor_override(UNUSED struct Object *obj, UNUSED void **aSharedChild) {}
void dynos_actor_register_modified_graph_node(UNUSED struct GraphNode *node) {} /* (what Lua changed goes with its level) */
bool dynos_behavior_get_active_mod_index(UNUSED BehaviorScript *bhvScript, UNUSED s32 *modIndex,
                                         UNUSED s32 *modFileIndex) { return false; }
const char *dynos_behavior_get_token(UNUSED BehaviorScript *bhvScript, UNUSED u32 index) { return NULL; }
const char *dynos_level_get_token(UNUSED u32 index) { return NULL; }
bool dynos_level_is_vanilla_level(s32 level) { return level < CUSTOM_LEVEL_NUM_START; } /* a pack's isn't (n64/src/levels.c) */
void dynos_level_load_background(UNUSED void *ptr) {}
Trajectory *dynos_level_get_trajectory(UNUSED const char *name) { return NULL; }
struct MovtexQuadCollection *dynos_movtexqc_get_from_id(UNUSED u32 id) { return NULL; }
struct MovtexQuadCollection *dynos_movtexqc_get_from_index(UNUSED s32 index) { return NULL; }

/* ---- networking: coopdx's (n64/src/net.c), but for what its mods, Lua, chat and menus do ---- */

struct Mods gLocalMods = { 0 };
struct Mods gRemoteMods = { 0 };
void mods_activate(UNUSED struct Mods *mods) {}
void dynos_behavior_hook_all_custom_behaviors(void) {}
bool ban_list_contains(UNUSED char *address) { return false; }
bool moderator_list_contains(UNUSED char *address) { return false; }
void network_send_moderator(UNUSED u8 toLocalIndex) {}
char gLastRemoteBhv[256] = "";
struct DjuiChatBox *gDjuiChatBox = NULL;
struct DjuiChatBox *djui_chat_box_create(void) { return NULL; }
void djui_panel_modlist_create(UNUSED struct DjuiBase *caller) {}
void djui_panel_join_message_error(UNUSED char *message) {}
/* the receivers of what the console doesn't send: mods' files, moderators' commands, popups */
void network_receive_mod_list_request(UNUSED struct Packet *p) {}
void network_receive_mod_list(UNUSED struct Packet *p) {}
void network_receive_mod_list_entry(UNUSED struct Packet *p) {}
void network_receive_mod_list_file(UNUSED struct Packet *p) {}
void network_receive_mod_list_done(UNUSED struct Packet *p) {}
void network_receive_download_request(UNUSED struct Packet *p) {}
void network_receive_download(UNUSED struct Packet *p) {}
void network_receive_custom(UNUSED struct Packet *p) {}
void network_send_chat_command(UNUSED u8 globalIndex, UNUSED enum ChatConfirmCommand ccc) {} /* (a moderator's: none here) */
void network_receive_chat_command(UNUSED struct Packet *p) {}
void network_receive_moderator(UNUSED struct Packet *p) {}
void network_receive_global_popup(UNUSED struct Packet *p) {}

struct MarioState *lag_compensation_get_local_state(UNUSED struct NetworkPlayer *otherNp) { return &gMarioStates[0]; }
void lag_compensation_store(void) {}
void lag_compensation_clear(void) {}
bool lag_compensation_get_local_state_ready(void) { return false; }
u32 lag_compensation_get_local_state_index(void) { return 0; }

/* ---- the PC platform ---- */

const char *fs_get_write_path(UNUSED const char *vpath) { return ""; }
bool fs_sys_mkdir(UNUSED const char *name) { return false; }
void sys_swap_backslashes(UNUSED char *buffer) {}
u8 gGfxPcResetTex1 = 0;
/* the CPU counter's rate: 46.875 MHz */
f32 clock_elapsed(void) { return (u32) (osGetTime() / 46875) / 1000.0f; }
bool clock_is_date(u8 month, u8 day) {
    const struct DateTime *now = get_date_and_time();
    return now->month == month - 1 && now->day == day;
}
f64 clock_elapsed_f64(void) { return (u32) (osGetTime() / 46875) / 1000.0; /* in ms: libgcc's u64 to double is MIPS32's */ }
u32 clock_elapsed_ticks(void) {
#ifdef N64_AUTOPLAY
    /* One console's tests count frames: the area's timer (network_update), which timed objects follow, then ticks
     * once a frame however long each takes, and a build's state sums are a faster one's (n64/src/autoplay.c) */
    extern bool gN64AutoplayFrameClock;
    extern u32 gGlobalTimer;
    if (gN64AutoplayFrameClock) { return gGlobalTimer; }
#endif
    return osGetTime() / 1562500; /* 30 a second */
}

void sys_fatal(const char *fmt, ...) {
    void n64_fatal(const char *message, u32 a, u32 b);
    n64_fatal(fmt, 0, 0);
    while (TRUE) {}
}
