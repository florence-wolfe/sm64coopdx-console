/* The console's pause and player panels, in place of coopdx's (src/pc/djui/djui_panel_pause.c,
 * djui_panel_player.c): theirs, less what needs a keyboard (names, hex codes), files (palette presets
 * saved and loaded) or menus the console doesn't have (DynOS, options); and the game's settings and mods,
 * coopdx's host's (djui_panel_host_settings.c, djui_panel_host_mods.c), which only the host changes and its
 * players see. The pause screen opens the pause panel with R (src/game/ingame_menu.c). */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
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
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_misc_utils.h"
#include "pc/mods/mods.h"
#include "host_settings.h"
#include "lobby.h"
#include "mods.h"
#include "characters.h"

/* ---- pause ---- */

bool gDjuiPanelPauseCreated = false;

static void djui_panel_pause_resume(UNUSED struct DjuiBase *caller) {
    djui_panel_shutdown();
}

static void djui_panel_pause_return_to_menus(UNUSED struct DjuiBase *caller) {
    djui_panel_shutdown();
    n64_lobby_return_to_menus();
}

/* ---- the game's settings and mods: the host's (n64/src/host_settings.c) ---- */

static unsigned int sInteraction, sKnockback, sPvp, sStarExit, sBounds;
static bool sSkipIntro, sPauseAnywhere, sBubbleDeath, sNametags;
static bool sModOn[32];
static struct DjuiCheckbox *sModBoxes[32];

/* on a player's console, the host's to see, not to change */
static void djui_panel_host_only(struct DjuiBase *base) {
    if (!n64_host_settings_editable()) { djui_base_set_enabled(base, false); }
}

static void djui_panel_host_destroy(UNUSED struct DjuiBase *caller) {
    void n64_settings_save(void); /* n64/src/settings.c: the console's own, if they changed */
    n64_settings_save();
}

static void djui_panel_game_settings_changed(UNUSED struct DjuiBase *caller) {
    gServerSettings.playerInteractions = sInteraction;
    gServerSettings.playerKnockbackStrength = sKnockback == 0 ? 10 : sKnockback == 1 ? 25 : 60;
    gServerSettings.pvpType = sPvp;
    gServerSettings.stayInLevelAfterStar = sStarExit;
    gServerSettings.bouncyLevelBounds = sBounds;
    gServerSettings.skipIntro = sSkipIntro;
    gServerSettings.pauseAnywhere = sPauseAnywhere;
    gServerSettings.bubbleDeath = sBubbleDeath;
    gServerSettings.nametags = sNametags;
    n64_host_settings_keep();
}

static void djui_panel_game_settings_create(struct DjuiBase *caller) {
    sInteraction = gServerSettings.playerInteractions;
    sKnockback = gServerSettings.playerKnockbackStrength <= 10 ? 0 : gServerSettings.playerKnockbackStrength <= 25 ? 1 : 2;
    sPvp = gServerSettings.pvpType;
    sStarExit = gServerSettings.stayInLevelAfterStar;
    sBounds = gServerSettings.bouncyLevelBounds;
    sSkipIntro = gServerSettings.skipIntro;
    sPauseAnywhere = gServerSettings.pauseAnywhere;
    sBubbleDeath = gServerSettings.bubbleDeath;
    sNametags = gServerSettings.nametags;

    /* its nine rows fit the console's 480 units only closer together, and without a Back button (B) */
    struct DjuiThreePanel *panel = djui_panel_menu_create(DLANG(HOST_SETTINGS, SETTINGS), false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    void (*changed)(struct DjuiBase *) = djui_panel_game_settings_changed;
    char *iChoices[3] = { DLANG(HOST_SETTINGS, NONSOLID), DLANG(HOST_SETTINGS, SOLID), DLANG(HOST_SETTINGS, FRIENDLY_FIRE) };
    djui_panel_host_only(&djui_selectionbox_create(body, DLANG(HOST_SETTINGS, PLAYER_INTERACTION), iChoices, 3, &sInteraction, changed)->base);
    char *kChoices[3] = { DLANG(HOST_SETTINGS, WEAK), DLANG(HOST_SETTINGS, NORMAL), DLANG(HOST_SETTINGS, TOO_MUCH) };
    djui_panel_host_only(&djui_selectionbox_create(body, DLANG(HOST_SETTINGS, KNOCKBACK_STRENGTH), kChoices, 3, &sKnockback, changed)->base);
    char *pChoices[2] = { DLANG(HOST_SETTINGS, CLASSIC_PVP), DLANG(HOST_SETTINGS, REVAMPED_PVP) };
    djui_panel_host_only(&djui_selectionbox_create(body, DLANG(HOST_SETTINGS, PVP_MODE), pChoices, 2, &sPvp, changed)->base);
    char *lChoices[3] = { DLANG(HOST_SETTINGS, LEAVE_LEVEL), DLANG(HOST_SETTINGS, STAY_IN_LEVEL), DLANG(HOST_SETTINGS, NONSTOP) };
    djui_panel_host_only(&djui_selectionbox_create(body, DLANG(HOST_SETTINGS, ON_STAR_COLLECTION), lChoices, 3, &sStarExit, changed)->base);
    char *bChoices[3] = { DLANG(HOST_SETTINGS, BOUNCY_BOUNDS_OFF), DLANG(HOST_SETTINGS, BOUNCY_BOUNDS_ON), DLANG(HOST_SETTINGS, BOUNCY_BOUNDS_ON_CAP) };
    djui_panel_host_only(&djui_selectionbox_create(body, DLANG(HOST_SETTINGS, BOUNCY_LEVEL_BOUNDS), bChoices, 3, &sBounds, changed)->base);
    djui_panel_host_only(&djui_checkbox_create(body, DLANG(HOST_SETTINGS, SKIP_INTRO_CUTSCENE), &sSkipIntro, changed)->base);
    djui_panel_host_only(&djui_checkbox_create(body, DLANG(HOST_SETTINGS, PAUSE_ANYWHERE), &sPauseAnywhere, changed)->base);
    djui_panel_host_only(&djui_checkbox_create(body, DLANG(HOST_SETTINGS, BUBBLE_ON_DEATH), &sBubbleDeath, changed)->base);
    djui_panel_host_only(&djui_checkbox_create(body, DLANG(HOST_SETTINGS, NAMETAGS), &sNametags, changed)->base);

    struct DjuiPanel *p = djui_panel_add(caller, panel, NULL);
    if (p) { p->on_panel_destroy = djui_panel_host_destroy; }
}

/* the host's to change, but for those that can't be on beside one that is, greyed as coopdx's */
static void djui_panel_mods_enable(void) {
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        djui_base_set_enabled(&sModBoxes[i]->base, n64_host_settings_editable() && !n64_mod_clashes(i));
    }
}

static void djui_panel_mods_changed(UNUSED struct DjuiBase *caller) {
    gBuiltinModsEnabled = 0;
    for (u8 i = 0; i < gBuiltinModCount; i++) { gBuiltinModsEnabled |= (u32) sModOn[i] << i; }
    n64_host_settings_keep();
    djui_panel_mods_enable();
}

static void djui_panel_mods_create(struct DjuiBase *caller) {
    struct DjuiThreePanel *panel = djui_panel_menu_create(DLANG(HOST_MODS, MODS), false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4); /* room for eight mods and Back */
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        sModOn[i] = (gBuiltinModsEnabled >> i) & 1;
        sModBoxes[i] = djui_checkbox_create(body, gBuiltinMods[i]->name, &sModOn[i], djui_panel_mods_changed);
    }
    djui_panel_mods_enable();
    djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back);

    struct DjuiPanel *p = djui_panel_add(caller, panel, NULL);
    if (p) { p->on_panel_destroy = djui_panel_host_destroy; }
}

/* ---- what the mods that are on add to it (coopdx's djui_panel_mod_menu.c), and their commands, which a PC's players type
 * in the chat ---- */

#define MOD_MENU_ROWS 5 /* a page's, with room under them for what a command does */

/* coopdx's (src/pc/lua/smlua_hooks.c), paged */
const char *n64_lua_chat_command(int index, const char **description, struct Mod **mod) __attribute__((long_call));
bool smlua_call_chat_command_hook(char *command) __attribute__((long_call));
void smlua_call_mod_menu_element_hook(struct LuaHookedModMenuElement *hooked, int index) __attribute__((long_call));

static struct DjuiText *djui_panel_text_create(struct DjuiBase *body, const char *message) {
    struct DjuiText *text = djui_text_create(body, message);
    djui_base_set_size_type(&text->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&text->base, 1.0f, 32);
    djui_base_set_color(&text->base, 220, 220, 220, 255);
    djui_text_set_alignment(text, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
    return text;
}

static bool djui_panel_mod_menu_has_any(void) {
    const char *description;
    struct Mod *mod;
    return gLuaState != NULL && !n64_lobby_in_menus()
           && (gHookedModMenuElementsCount > 0 || n64_lua_chat_command(0, &description, &mod) != NULL);
}

static void djui_panel_mod_menu_element(struct DjuiBase *caller) {
    s32 index = caller->tag;
    struct LuaHookedModMenuElement *hooked = &gHookedModMenuElements[index];
    if (gLuaState == NULL || index >= gHookedModMenuElementsCount) { return; } /* (the host's switched it off meanwhile) */
    smlua_call_mod_menu_element_hook(hooked, index);
    struct DjuiText *text = hooked->element == MOD_MENU_ELEMENT_BUTTON ? ((struct DjuiButton *) caller)->text
                          : hooked->element == MOD_MENU_ELEMENT_CHECKBOX ? ((struct DjuiCheckbox *) caller)->text
                          : ((struct DjuiSlider *) caller)->text;
    djui_text_set_text(text, hooked->name); /* it may have another now */
}

/* As typed in the chat, with nothing after it: in the game, not in its pause menu */
static void djui_panel_mod_menu_command(struct DjuiBase *caller) {
    struct Mod *mod;
    const char *description, *command = gLuaState != NULL ? n64_lua_chat_command(caller->tag, &description, &mod) : NULL;
    char typed[64];
    snprintf(typed, sizeof(typed), "/%s", command != NULL ? command : "");
    djui_panel_shutdown();
    game_unpause();
    if (command != NULL) { smlua_call_chat_command_hook(typed); }
}

/* what the command the cursor is on does, as its mod says it */
static void djui_panel_mod_menu_describe(struct DjuiBase *base, UNUSED bool *skip) {
    const char *description = NULL;
    struct Mod *mod;
    struct DjuiBase *on = gDjuiHovered;
    if (gLuaState != NULL && on != NULL && on->interactable->on_click == djui_panel_mod_menu_command) { n64_lua_chat_command(on->tag, &description, &mod); }
    djui_text_set_text((struct DjuiText *) base, description != NULL ? description : "");
}

/* the cursor's place on a row, the same on each, so that from one it goes to the next */
static void djui_panel_mod_menu_place(struct DjuiBase *row, f32 *x, f32 *y) {
    *x = row->elem.x + row->elem.width * 0.9f;
    *y = row->elem.y + row->elem.height * 0.75f;
}

/* A page turned (L and R, or its buttons): the cursor to its first row. And it doesn't go to a button that can't be pressed. */
static s32 sModMenuPage;
static void djui_panel_mod_menu_turned(struct DjuiBase *base, UNUSED bool *skip) {
    struct DjuiPaginated *pages = (struct DjuiPaginated *) base;
    pages->prevButton->base.interactable->enabled = pages->prevButton->base.enabled;
    pages->nextButton->base.interactable->enabled = pages->nextButton->base.enabled;
    if (pages->startIndex == sModMenuPage) { return; }
    sModMenuPage = pages->startIndex;
    s32 i = 0;
    for (struct DjuiBaseChild *row = pages->layout->base.child; row != NULL; row = row->next, i++) {
        if (i < pages->startIndex || row->base->interactable == NULL) { continue; }
        djui_cursor_input_controlled_center(row->base);
        return;
    }
}

static struct DjuiBase *djui_panel_mod_menu_row(struct DjuiBase *rows, struct LuaHookedModMenuElement *e) {
    void (*pressed)(struct DjuiBase *) = djui_panel_mod_menu_element;
    switch (e->element) {
        case MOD_MENU_ELEMENT_TEXT:     return &djui_panel_text_create(rows, e->name)->base;
        case MOD_MENU_ELEMENT_BUTTON:   return &djui_button_create(rows, e->name, DJUI_BUTTON_STYLE_NORMAL, pressed)->base;
        case MOD_MENU_ELEMENT_CHECKBOX: return &djui_checkbox_create(rows, e->name, &e->boolValue, pressed)->base;
        case MOD_MENU_ELEMENT_SLIDER:   return &djui_slider_create(rows, e->name, &e->uintValue, e->sliderMin, e->sliderMax, pressed)->base;
        default:                        return NULL; /* (text to type) */
    }
}

static void djui_panel_mod_menu_create(struct DjuiBase *caller) {
    struct DjuiThreePanel *panel = djui_panel_menu_create(DLANG(PAUSE, MOD_MENU_TITLE), false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    struct DjuiPaginated *pages = djui_paginated_create(body, MOD_MENU_ROWS);
    djui_flow_layout_set_margin(pages->layout, 4);
    djui_text_set_text(pages->prevButton->text, "< L");
    djui_text_set_text(pages->nextButton->text, "R >");
    pages->base.on_render_pre = djui_panel_mod_menu_turned;
    sModMenuPage = 0;
    struct DjuiBase *rows = &pages->layout->base;

    for (u32 m = 0; m < gActiveMods.entryCount; m++) {
        struct Mod *mod = gActiveMods.entries[m], *of;
        const char *command, *description;
        bool named = gActiveMods.entryCount == 1;
        for (s32 i = 0; i < gHookedModMenuElementsCount; i++) {
            if (gHookedModMenuElements[i].mod != mod) { continue; }
            if (!named) { djui_panel_text_create(rows, mod->name); }
            named = true;
            struct DjuiBase *row = djui_panel_mod_menu_row(rows, &gHookedModMenuElements[i]);
            if (row == NULL) { continue; }
            row->tag = i;
            row->get_cursor_hover_location = djui_panel_mod_menu_place;
            djui_base_set_size(row, 1.0f, 32);
        }
        for (s32 i = 0; (command = n64_lua_chat_command(i, &description, &of)) != NULL; i++) {
            if (of != mod) { continue; }
            if (!named) { djui_panel_text_create(rows, mod->name); }
            named = true;
            char typed[64];
            snprintf(typed, sizeof(typed), "/%s", command);
            struct DjuiBase *row = &djui_button_create(rows, typed, DJUI_BUTTON_STYLE_NORMAL, djui_panel_mod_menu_command)->base;
            row->tag = i;
            row->get_cursor_hover_location = djui_panel_mod_menu_place;
            djui_base_set_size(row, 1.0f, 32);
        }
    }
    djui_paginated_calculate_height(pages);
    djui_base_set_size(&djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back)->base, 1.0f, 32);
    struct DjuiText *what = djui_panel_text_create(body, "");
    djui_base_set_size(&what->base, 1.0f, 64);
    what->base.on_render_pre = djui_panel_mod_menu_describe;

    djui_panel_add(caller, panel, NULL);
}

void djui_panel_pause_create(struct DjuiBase *caller) {
    if (gDjuiPanelPauseCreated) { return; }

    struct DjuiThreePanel *panel = djui_panel_menu_create(DLANG(PAUSE, PAUSE_TITLE), false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_button_create(body, DLANG(PAUSE, PLAYER), DJUI_BUTTON_STYLE_NORMAL, djui_panel_player_create);
    djui_button_create(body, DLANG(PAUSE, SERVER_SETTINGS), DJUI_BUTTON_STYLE_NORMAL, djui_panel_game_settings_create);
    djui_button_create(body, "Mods", DJUI_BUTTON_STYLE_NORMAL, djui_panel_mods_create);
    if (djui_panel_mod_menu_has_any()) {
        djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 6); /* room for one more */
        djui_button_create(body, DLANG(PAUSE, MOD_MENU), DJUI_BUTTON_STYLE_NORMAL, djui_panel_mod_menu_create);
    }
    if (!n64_lobby_in_menus() && n64_host_settings_editable()) { /* a game's host: back to the menus, the room with it */
        djui_button_create(body, "Return to Menu", DJUI_BUTTON_STYLE_NORMAL, djui_panel_pause_return_to_menus);
    }
    djui_button_create(body, DLANG(PAUSE, RESUME), DJUI_BUTTON_STYLE_NORMAL, djui_panel_pause_resume);

    djui_panel_add(caller, panel, NULL);
    gInteractableOverridePad = true;
    gDjuiPanelPauseCreated = true;
}

/* ---- player: character and colors ---- */

/* coopdx's presets (palettes/*.ini), in its order (the characters'). */
static const struct PresetPalette sPresetPalettes[CT_N64_PACK] = {
    { "Mario", { { { 0x00, 0x00, 0xff }, { 0xff, 0x00, 0x00 }, { 0xff, 0xff, 0xff }, { 0x72, 0x1c, 0x0e }, { 0x73, 0x06, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0xff, 0x00, 0x00 }, { 0xff, 0x00, 0x00 } } } },
    { "Luigi", { { { 0x00, 0x00, 0xff }, { 0x00, 0xff, 0x00 }, { 0xff, 0xff, 0xff }, { 0x72, 0x1c, 0x0e }, { 0x73, 0x06, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0x00, 0xff, 0x00 }, { 0x00, 0xff, 0x00 } } } },
    { "Toad", { { { 0xff, 0xff, 0xff }, { 0x4c, 0x2c, 0xd3 }, { 0xff, 0xff, 0xff }, { 0x68, 0x40, 0x1b }, { 0x73, 0x06, 0x00 }, { 0xfe, 0xd5, 0xa1 }, { 0xff, 0x00, 0x00 }, { 0xff, 0x00, 0x00 } } } },
    { "Waluigi", { { { 0x16, 0x16, 0x27 }, { 0x61, 0x26, 0xb0 }, { 0xff, 0xff, 0xff }, { 0xfe, 0x76, 0x00 }, { 0x73, 0x53, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0x61, 0x26, 0xb0 }, { 0xff, 0xde, 0x00 } } } },
    { "Wario", { { { 0x7f, 0x20, 0x7a }, { 0xff, 0xbd, 0x00 }, { 0xff, 0xff, 0xff }, { 0x0e, 0x72, 0x1c }, { 0x73, 0x53, 0x00 }, { 0xfe, 0xc1, 0x79 }, { 0xff, 0xbd, 0x00 }, { 0x00, 0x00, 0xff } } } },
};
#define PRESET_COUNT CT_MAX

/* Each character's own colors, a preset under its name, by its index in gCharacters: coopdx's five's, then the
 * packs' (each one's first palette, n64/src/characters.c; one with none has its base's colors). */
static struct PlayerPalette preset_palette(u32 character) {
    const struct N64CharacterAsset *a = n64_character_asset(character);
    if (a == NULL || !a->hasPalette) { return sPresetPalettes[a != NULL ? a->base : CT_MARIO].palette; }
    struct PlayerPalette palette;
    for (s32 part = 0; part < PLAYER_PART_MAX; part++) {
        palette.parts[part][0] = a->palette[part] >> 16;
        palette.parts[part][1] = a->palette[part] >> 8;
        palette.parts[part][2] = a->palette[part];
    }
    return palette;
}

static unsigned int sPalettePresetIndex = 0;
static unsigned int sCurrentPlayerPart = PANTS;
static unsigned int sSliderChannels[3] = { 0 };

static struct DjuiSelectionbox *sPalettePresetSelection = NULL;
/* The character's and the preset's whole names, under their boxes, which show their places in the list (a box has
 * room for a name's start only). */
static struct DjuiText *sCharacterName = NULL;
static struct DjuiText *sPresetName = NULL;
static struct DjuiSlider *sSliderR = NULL;
static struct DjuiSlider *sSliderG = NULL;
static struct DjuiSlider *sSliderB = NULL;
static struct DjuiRect *sColorRect = NULL;

static void djui_panel_player_update_preset_name(void) {
    if (!sPresetName) { return; }
    djui_text_set_text(sPresetName, sPalettePresetIndex == 0 ? DLANG(PALETTE, CUSTOM) : gCharacters[sPalettePresetIndex - 1].name);
}

struct DjuiText *gDjuiPaletteToggle = NULL; /* src/game/camera.c's palette editor shows it while Z toggles the cap */

static unsigned int djui_panel_player_palette_index(void) {
    for (u32 i = 0; i < PRESET_COUNT; i++) {
        struct PlayerPalette palette = preset_palette(i);
        if (memcmp(&configPlayerPalette, &palette, sizeof(struct PlayerPalette)) == 0) { return i + 1; }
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
        djui_panel_player_update_preset_name();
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
    if (sCharacterName) { djui_text_set_text(sCharacterName, gCharacters[configPlayerModel].name); }
    if (gNetworkPlayers[0].overrideModelIndex == gNetworkPlayers[0].modelIndex) { gNetworkPlayers[0].overrideModelIndex = configPlayerModel; }
    /* a preset's colors follow the character, to its own; colors the player made stay */
    if (djui_panel_player_palette_index() != 0) {
        configPlayerPalette = preset_palette(configPlayerModel);
        djui_panel_player_update_palette_display();
        if (sPalettePresetSelection) {
            sPalettePresetIndex = djui_panel_player_palette_index();
            djui_selectionbox_update_value(&sPalettePresetSelection->base);
            djui_panel_player_update_preset_name();
        }
    }

    gNetworkPlayers[0].modelIndex = configPlayerModel;
    /* not network_player_update_model(0) now, while DJUI draws, at the frame's end: the next frame's network
     * update applies it (src/pc/network/network.c), before that frame's drawing (the character switched from,
     * let go, still drawn by this one, n64/src/characters.c) */

    if (gNetworkType != NT_NONE) { network_send_player_settings(); }
}

static void djui_panel_player_update_preset_palette(UNUSED struct DjuiBase *caller) {
    djui_panel_player_update_preset_name();
    if (sPalettePresetIndex < 1) { return; }
    configPlayerPalette = preset_palette(sPalettePresetIndex - 1);
    djui_panel_player_update_palette_display();

    if (gNetworkType != NT_NONE) { network_send_player_settings(); }
}

static void djui_panel_player_destroy(UNUSED struct DjuiBase *caller) {
    void n64_settings_save(void); /* n64/src/settings.c: the character and colors, if they changed */
    gDjuiInPlayerMenu = false;
    sPalettePresetSelection = NULL;
    sCharacterName = sPresetName = NULL;
    n64_settings_save();
}

void djui_panel_player_create(struct DjuiBase *caller) {
    if (!n64_lobby_in_menus() && gCamera && gCamera->cutscene == 0) { gCamera->cutscene = CUTSCENE_PALETTE_EDITOR; }
    gDjuiInPlayerMenu = true;

    struct DjuiThreePanel *panel = djui_panel_menu_create(DLANG(PLAYER, PLAYER_TITLE), true);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    /* half the rows' usual space between them, for the names': the body has 384 units under the header (the
     * screen's 480 at DJUI's 0.5), its rows 8 + 4 * (8 + 32) + 3 * (8 + 64), the cap's two lines last */
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 8);

    /* the boxes' choices, each its place in its list (the boxes copy them): the characters', then the presets' (the
     * player's own colors, then each character's); from the heap, as their number is the game's to find and $fp
     * isn't the stack's (gDisplayListHead's, so no array of a length found here) */
    char **places = malloc((PRESET_COUNT + 1) * sizeof(*places));
    char (*texts)[8] = malloc((PRESET_COUNT + 1) * sizeof(*texts));
    for (u32 i = 0; i < PRESET_COUNT + 1; i++) { places[i] = texts[i]; }
    for (u32 i = 0; i < CT_MAX; i++) { sprintf(texts[i], "%u/%u", i + 1, (u32) CT_MAX); }
    djui_selectionbox_create(body, DLANG(PLAYER, MODEL), places, CT_MAX, &configPlayerModel, djui_panel_player_value_changed);
    sCharacterName = djui_panel_text_create(body, "");
    djui_text_set_text(sCharacterName, gCharacters[configPlayerModel < CT_MAX ? configPlayerModel : CT_MARIO].name);

    for (u32 i = 0; i < PRESET_COUNT + 1; i++) { sprintf(texts[i], "%u/%u", i + 1, (u32) PRESET_COUNT + 1); }
    sPalettePresetIndex = djui_panel_player_palette_index();
    sPalettePresetSelection = djui_selectionbox_create(body, DLANG(PLAYER, PALETTE_PRESET), places, PRESET_COUNT + 1,
                                                       &sPalettePresetIndex, djui_panel_player_update_preset_palette);
    sPresetName = djui_panel_text_create(body, "");
    djui_panel_player_update_preset_name();
    free(places);
    free(texts);

    djui_button_create(body, DLANG(PLAYER, EDIT_PALETTE), DJUI_BUTTON_STYLE_NORMAL, djui_panel_player_edit_palette_create);
    djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back);
    gDjuiPaletteToggle = djui_panel_player_cap_toggle_create(body);

    struct DjuiPanel *p = djui_panel_add(caller, panel, NULL);
    if (!p) { return; }
    p->on_panel_destroy = djui_panel_player_destroy;
}
