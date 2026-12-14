/* The console's DJUI (coopdx's menus and HUD text, src/pc/djui): its own top level in place of
 * src/pc/djui/djui.c, which makes every one of coopdx's menus; coopdx's elements, panels, player list and
 * popups under it, drawn with the console's djui_gfx (n64/src/djui_gfx.c). Its panels are the console's
 * (n64/src/djui_panels.c). */
#include <ultra64.h>
#include "sm64.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_hud_utils.h"
#include "pc/djui/djui_panel.h"
#include "pc/djui/djui_panel_pause.h"
#include "pc/djui/djui_panel_playerlist.h"
#include "pc/djui/djui_popup.h"
#include "pc/djui/djui_unicode.h"
#include "pc/network/network.h"
#include "pc/lua/smlua_hooks.h"
#include "lobby.h"
#include "stages.h"
#include "game/game_init.h"
#include "game/ingame_menu.h"
#include "game/level_update.h"

struct DjuiRoot *gDjuiRoot = NULL;
static struct DjuiRoot *sDjuiRootBehind = NULL; /* under the game's pause menu */
bool gDjuiDisabled = false;
static bool sDjuiInited;

/* n64_game_init */
void djui_init(void) {
    djui_unicode_init();
    gDjuiRoot = djui_root_create();
    sDjuiRootBehind = djui_root_create();

    struct DjuiText *pauseOptions = djui_text_create(&sDjuiRootBehind->base, DLANG(MISC, R_BUTTON));
    djui_base_set_size_type(&pauseOptions->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&pauseOptions->base, 1.0f, 32);
    djui_base_set_location(&pauseOptions->base, 0, 16);
    djui_text_set_alignment(pauseOptions, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);

    djui_panel_playerlist_create(NULL);
    djui_cursor_create();
    sDjuiInited = true;
}

void djui_reset_hud_params(void) {
    djui_hud_set_resolution(RESOLUTION_DJUI);
    djui_hud_set_font(FONT_NORMAL);
    djui_hud_set_rotation(0, ROTATION_PIVOT_X_LEFT, ROTATION_PIVOT_Y_TOP);
    djui_hud_set_text_alignment(TEXT_HALIGN_LEFT, TEXT_VALIGN_TOP);
    djui_hud_reset_color();
    djui_hud_reset_text_color();
    djui_hud_set_filter(FILTER_NEAREST);
    djui_hud_reset_viewport();
    djui_hud_reset_scissor();
}

/* In the menus (n64/src/lobby.c), R opens the pause panel (the player's and the game's settings), as R does in
 * a game's pause menu (src/game/ingame_menu.c). */
static void menus_panel(void) {
    static u16 sButtons;
    u16 buttons = gPlayer1Controller->controllerData != NULL ? gPlayer1Controller->controllerData->button : 0;
    if (n64_lobby_in_menus() && !gDjuiPanelPauseCreated && (buttons & R_TRIG) && !(sButtons & R_TRIG)) {
        djui_panel_pause_create(NULL);
    }
    sButtons = buttons;
}

/* At the end of each frame's display list (end_master_display_list), over everything. */
void djui_render(void) {
    if (!sDjuiInited || gDjuiDisabled) { return; }
    u32 start = n64_game_clock();
    gDjuiHudUtilsZ = 0;
    djui_reset_hud_params();
    create_dl_ortho_matrix();
    djui_gfx_displaylist_begin();

    if (sCurrPlayMode == PLAY_MODE_PAUSED && !gDjuiPanelPauseCreated) {
        djui_base_render(&sDjuiRootBehind->base);
    }

    /* the mods' HUD (n64/src/mods.c), as coopdx's djui_render has it */
    smlua_call_event_hooks(HOOK_ON_HUD_RENDER, djui_reset_hud_params);

    /* The player list while L is held, as PC coopdx's while its key is (src/pc/djui/djui_interactable.c), where
     * the game has one (a mod's, Hide & Seek's, may not: it would show where its hiders are). */
    bool playerList = (gPlayer1Controller->buttonDown & L_TRIG) && !gDjuiPanelPauseCreated
                      && gServerSettings.enablePlayerList;
    djui_base_set_visible(&gDjuiPlayerList->base, playerList && gNetworkType != NT_NONE);

    menus_panel();
    djui_panel_update();
    djui_popup_update();
    djui_base_render(&gDjuiRoot->base);
    djui_cursor_update();
    djui_interactable_update();
    djui_gfx_displaylist_end();
    gN64StageCycles[N64_STAGE_DJUI] += n64_game_clock() - start;
}
