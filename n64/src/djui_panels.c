/* The console's pause and player panels, in place of coopdx's (src/pc/djui/djui_panel_pause.c,
 * djui_panel_player.c): theirs, less what needs a keyboard (names, hex codes), files (palette presets
 * saved and loaded) or menus the console doesn't have (DynOS, options, server settings, mods). The pause
 * screen opens the pause panel with R (src/game/ingame_menu.c). */
#include <ultra64.h>
#include <string.h>
#include "sm64.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_panel.h"
#include "pc/djui/djui_panel_menu.h"
#include "pc/djui/djui_panel_pause.h"
#include "pc/djui/djui_panel_player.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/configfile.h"
#include "game/camera.h"
#include "game/characters.h"
#include "game/level_update.h"
#include "game/player_palette.h"

/* ---- pause ---- */

bool gDjuiPanelPauseCreated = false;

static void djui_panel_pause_resume(UNUSED struct DjuiBase *caller) {
    djui_panel_shutdown();
}

void djui_panel_pause_create(struct DjuiBase *caller) {
    if (gDjuiPanelPauseCreated) { return; }

    struct DjuiThreePanel *panel = djui_panel_menu_create(DLANG(PAUSE, PAUSE_TITLE), false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_button_create(body, DLANG(PAUSE, PLAYER), DJUI_BUTTON_STYLE_NORMAL, djui_panel_player_create);
    djui_button_create(body, DLANG(PAUSE, RESUME), DJUI_BUTTON_STYLE_NORMAL, djui_panel_pause_resume);

    djui_panel_add(caller, panel, NULL);
    gInteractableOverridePad = true;
    gDjuiPanelPauseCreated = true;
}

/* ---- player: character and colors ---- */

/* coopdx's presets (palettes/*.ini), in its order (the characters'). */
static const struct PresetPalette sPresetPalettes[] = {
    { "Mario", { { { 0x00, 0x00, 0xff }, { 0xff, 0x00, 0x00 }, { 0xff, 0xff, 0xff }, { 0x72, 0x1c, 0x0e }, { 0x73, 0x06, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0xff, 0x00, 0x00 }, { 0xff, 0x00, 0x00 } } } },
    { "Luigi", { { { 0x00, 0x00, 0xff }, { 0x00, 0xff, 0x00 }, { 0xff, 0xff, 0xff }, { 0x72, 0x1c, 0x0e }, { 0x73, 0x06, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0x00, 0xff, 0x00 }, { 0x00, 0xff, 0x00 } } } },
    { "Toad", { { { 0xff, 0xff, 0xff }, { 0x4c, 0x2c, 0xd3 }, { 0xff, 0xff, 0xff }, { 0x68, 0x40, 0x1b }, { 0x73, 0x06, 0x00 }, { 0xfe, 0xd5, 0xa1 }, { 0xff, 0x00, 0x00 }, { 0xff, 0x00, 0x00 } } } },
    { "Waluigi", { { { 0x16, 0x16, 0x27 }, { 0x61, 0x26, 0xb0 }, { 0xff, 0xff, 0xff }, { 0xfe, 0x76, 0x00 }, { 0x73, 0x53, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0x61, 0x26, 0xb0 }, { 0xff, 0xde, 0x00 } } } },
    { "Wario", { { { 0x7f, 0x20, 0x7a }, { 0xff, 0xbd, 0x00 }, { 0xff, 0xff, 0xff }, { 0x0e, 0x72, 0x1c }, { 0x73, 0x53, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0xff, 0xbd, 0x00 }, { 0x00, 0x00, 0xff } } } },
};
#define PRESET_COUNT (sizeof(sPresetPalettes) / sizeof(sPresetPalettes[0]))

static unsigned int sPalettePresetIndex = 0;
static unsigned int sCurrentPlayerPart = PANTS;
static unsigned int sSliderChannels[3] = { 0 };

static struct DjuiSelectionbox *sPalettePresetSelection = NULL;
static struct DjuiSlider *sSliderR = NULL;
static struct DjuiSlider *sSliderG = NULL;
static struct DjuiSlider *sSliderB = NULL;
static struct DjuiRect *sColorRect = NULL;

struct DjuiText *gDjuiPaletteToggle = NULL; /* src/game/camera.c's palette editor shows it while Z toggles the cap */

static unsigned int djui_panel_player_palette_index(void) {
    for (u32 i = 0; i < PRESET_COUNT; i++) {
        if (memcmp(&configPlayerPalette, &sPresetPalettes[i].palette, sizeof(struct PlayerPalette)) == 0) { return i + 1; }
    }
    return 0;
}

static void djui_panel_player_update_palette_display(void) {
    if (memcmp(&gNetworkPlayers[0].overridePalette, &gNetworkPlayers[0].palette, sizeof(struct PlayerPalette)) == 0) {
        gNetworkPlayers[0].overridePalette = configPlayerPalette;
    }
    gNetworkPlayers[0].palette = configPlayerPalette;
}

static void djui_panel_player_update_color_rect(void) {
    if (sColorRect) {
        djui_base_set_color(&sColorRect->base, sSliderChannels[0], sSliderChannels[1], sSliderChannels[2], 0xFF);
    }
}

static void djui_panel_player_edit_palette_part_changed(UNUSED struct DjuiBase *caller) {
    for (int i = 0; i < 3; i++) { sSliderChannels[i] = configPlayerPalette.parts[sCurrentPlayerPart][i]; }
    djui_slider_update_value(&sSliderR->base);
    djui_slider_update_value(&sSliderG->base);
    djui_slider_update_value(&sSliderB->base);
    djui_panel_player_update_color_rect();
}

static void djui_panel_player_edit_palette_slider_changed(size_t index) {
    configPlayerPalette.parts[sCurrentPlayerPart][index] = sSliderChannels[index];
    djui_panel_player_update_palette_display();
    djui_panel_player_update_color_rect();
}

static void djui_panel_player_edit_palette_red_changed(UNUSED struct DjuiBase *caller) {
    djui_panel_player_edit_palette_slider_changed(0);
}

static void djui_panel_player_edit_palette_green_changed(UNUSED struct DjuiBase *caller) {
    djui_panel_player_edit_palette_slider_changed(1);
}

static void djui_panel_player_edit_palette_blue_changed(UNUSED struct DjuiBase *caller) {
    djui_panel_player_edit_palette_slider_changed(2);
}

/* Leaving the editor (Back, or unpausing) sends the colors, and shows whether they're a preset's. */
static void (*sSavedDestroy)(struct DjuiBase *);
static void djui_panel_player_edit_palette_destroy(struct DjuiBase *caller) {
    if (gNetworkType != NT_NONE) { network_send_player_settings(); }
    sColorRect = NULL;
    gDjuiPaletteToggle = NULL;
    if (sPalettePresetSelection) {
        sPalettePresetIndex = djui_panel_player_palette_index();
        djui_selectionbox_update_value(&sPalettePresetSelection->base);
    }
    (*sSavedDestroy)(caller);
}

static struct DjuiText *djui_panel_player_cap_toggle_create(struct DjuiBase *body) {
    struct DjuiText *text = djui_text_create(body, DLANG(PLAYER, CAP_TOGGLE));
    djui_text_set_alignment(text, DJUI_HALIGN_CENTER, DJUI_VALIGN_TOP);
    djui_base_set_size_type(&text->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&text->base, 1.0f, 64);
    return text;
}

static struct DjuiSlider *djui_panel_player_slider_create(struct DjuiBase *body, const char *message, unsigned int *value,
                                                         u8 r, u8 g, u8 b, void (*on_value_change)(struct DjuiBase *)) {
    struct DjuiSlider *slider = djui_slider_create(body, message, value, 0, 255, on_value_change);
    djui_base_set_color(&slider->rectValue->base, r, g, b, 255);
    djui_base_set_gradient(&slider->rectValue->base, false);
    slider->updateRectValueColor = false;
    return slider;
}

static void djui_panel_player_edit_palette_create(struct DjuiBase *caller) {
    gDjuiInPlayerMenu = true;

    char *partStrings[PLAYER_PART_MAX] = { DLANG(PLAYER, OVERALLS), DLANG(PLAYER, SHIRT), DLANG(PLAYER, GLOVES), DLANG(PLAYER, SHOES),
                                           DLANG(PLAYER, HAIR), DLANG(PLAYER, SKIN), DLANG(PLAYER, CAP), DLANG(PLAYER, EMBLEM) };

    struct DjuiThreePanel *panel = djui_panel_menu_create(DLANG(PLAYER, PALETTE), true);
    sSavedDestroy = panel->base.destroy;
    panel->base.destroy = djui_panel_player_edit_palette_destroy;
    struct DjuiBase *body = djui_three_panel_get_body(panel);

    sCurrentPlayerPart = PANTS;
    djui_selectionbox_create(body, DLANG(PLAYER, PART), partStrings, PLAYER_PART_MAX, &sCurrentPlayerPart,
                             djui_panel_player_edit_palette_part_changed);

    for (int i = 0; i < 3; i++) { sSliderChannels[i] = configPlayerPalette.parts[PANTS][i]; }
    sSliderR = djui_panel_player_slider_create(body, DLANG(PLAYER, RED), &sSliderChannels[0], 255, 0, 0,
                                               djui_panel_player_edit_palette_red_changed);
    sSliderG = djui_panel_player_slider_create(body, DLANG(PLAYER, GREEN), &sSliderChannels[1], 0, 255, 0,
                                               djui_panel_player_edit_palette_green_changed);
    sSliderB = djui_panel_player_slider_create(body, DLANG(PLAYER, BLUE), &sSliderChannels[2], 0, 0, 255,
                                               djui_panel_player_edit_palette_blue_changed);

    struct DjuiRect *space = djui_rect_create(body);
    djui_base_set_alignment(&space->base, DJUI_HALIGN_CENTER, DJUI_VALIGN_TOP);
    djui_base_set_size_type(&space->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&space->base, 0.95f, 32);
    djui_base_set_color(&space->base, 0, 0, 0, 0);
    djui_base_set_border_width(&space->base, 2);
    djui_base_set_border_color(&space->base, 173, 173, 173, 255);
    sColorRect = djui_rect_create(&space->base);
    djui_base_set_size_type(&sColorRect->base, DJUI_SVT_RELATIVE, DJUI_SVT_RELATIVE);
    djui_base_set_gradient(&sColorRect->base, false);
    djui_panel_player_update_color_rect();

    djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back);
    gDjuiPaletteToggle = djui_panel_player_cap_toggle_create(body);

    djui_panel_add(caller, panel, NULL);
}

static void djui_panel_player_value_changed(UNUSED struct DjuiBase *caller) {
    djui_panel_player_update_palette_display();

    if (configPlayerModel >= CT_MAX) { configPlayerModel = CT_MARIO; }
    if (gNetworkPlayers[0].overrideModelIndex == gNetworkPlayers[0].modelIndex) { gNetworkPlayers[0].overrideModelIndex = configPlayerModel; }

    gNetworkPlayers[0].modelIndex = configPlayerModel;
    network_player_update_model(0);

    if (gNetworkType != NT_NONE) { network_send_player_settings(); }
}

static void djui_panel_player_update_preset_palette(UNUSED struct DjuiBase *caller) {
    if (sPalettePresetIndex < 1) { return; }
    configPlayerPalette = sPresetPalettes[sPalettePresetIndex - 1].palette;
    djui_panel_player_update_palette_display();

    if (gNetworkType != NT_NONE) { network_send_player_settings(); }
}

static void djui_panel_player_destroy(UNUSED struct DjuiBase *caller) {
    void n64_settings_save(void); /* n64/src/settings.c: the character and colors, if they changed */
    gDjuiInPlayerMenu = false;
    sPalettePresetSelection = NULL;
    n64_settings_save();
}

void djui_panel_player_create(struct DjuiBase *caller) {
    if (gCamera && gCamera->cutscene == 0) { gCamera->cutscene = CUTSCENE_PALETTE_EDITOR; }
    gDjuiInPlayerMenu = true;

    struct DjuiThreePanel *panel = djui_panel_menu_create(DLANG(PLAYER, PLAYER_TITLE), true);
    struct DjuiBase *body = djui_three_panel_get_body(panel);

    char *characterChoices[CT_MAX] = { 0 };
    for (int i = 0; i < CT_MAX; i++) { characterChoices[i] = gCharacters[i].name; }
    djui_selectionbox_create(body, DLANG(PLAYER, MODEL), characterChoices, CT_MAX, &configPlayerModel, djui_panel_player_value_changed);

    char *palettePresets[PRESET_COUNT + 1] = { DLANG(PALETTE, CUSTOM) };
    for (u32 i = 0; i < PRESET_COUNT; i++) { palettePresets[i + 1] = (char *) sPresetPalettes[i].name; }
    sPalettePresetIndex = djui_panel_player_palette_index();
    sPalettePresetSelection = djui_selectionbox_create(body, DLANG(PLAYER, PALETTE_PRESET), palettePresets, PRESET_COUNT + 1,
                                                       &sPalettePresetIndex, djui_panel_player_update_preset_palette);

    djui_button_create(body, DLANG(PLAYER, EDIT_PALETTE), DJUI_BUTTON_STYLE_NORMAL, djui_panel_player_edit_palette_create);
    djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back);
    gDjuiPaletteToggle = djui_panel_player_cap_toggle_create(body);

    struct DjuiPanel *p = djui_panel_add(caller, panel, NULL);
    if (!p) { return; }
    p->on_panel_destroy = djui_panel_player_destroy;
}
