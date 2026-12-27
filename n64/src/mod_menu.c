/* A mod's own menu, opened from the pause menu's Mods, or every mod's at once from its Mod Menu (n64/src/djui_panels.c): what it adds
 * to coopdx's (src/pc/djui/djui_panel_mod_menu.c), and its commands, which a PC's players type in the chat. A command that
 * takes words has them in a list of its own, each a row that runs it with one: those of its description's "[on|off]", as
 * coopdx's chat box completes them, and those the mod answers with when it's run without, "/flood start [ level_id | random ]".
 * What no list has is typed with the controller. This code is paged in from the cartridge (n64/sm64.ld). */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sm64.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_panel.h"
#include "pc/djui/djui_panel_menu.h"
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_misc_utils.h"
#include "pc/mods/mods.h"
#include "game/level_update.h"
#include "lobby.h"
#include "mod_menu.h"
#include "moves.h"

#define ROWS 5         /* a page's, with room under them for what a command does */
#define COMMAND_MAX 96 /* the longest, with its words */

const char *n64_lua_chat_command(int index, const char **description, struct Mod **mod); /* src/pc/lua/smlua_hooks.c */

bool n64_mod_menu_has(struct Mod *mod) {
    const char *description;
    struct Mod *of;
    if (gLuaState == NULL || n64_lobby_in_menus()) { return false; }
    for (s32 i = 0; i < gHookedModMenuElementsCount; i++) {
        if (mod == NULL || gHookedModMenuElements[i].mod == mod) { return true; }
    }
    for (s32 i = 0; n64_lua_chat_command(i, &description, &of) != NULL; i++) {
        if (mod == NULL || of == mod) { return true; }
    }
    return false;
}

/* ---- a panel of rows, a page of them at a time, with Back and a text under them ---- */

static struct DjuiThreePanel *sPanel; /* the one being made */
static struct DjuiPaginated *sPages;
static struct DjuiBase *sTyped;       /* the row what's typed on is done, its press's end to run it */

/* the cursor's place on a row, the same on each, so that from one it goes to the next */
static void place(struct DjuiBase *row, f32 *x, f32 *y) {
    *x = row->elem.x + row->elem.width * 0.9f;
    *y = row->elem.y + row->elem.height * 0.75f;
}

static void shape(struct DjuiBase *row, s32 tag) {
    row->tag = tag;
    row->get_cursor_hover_location = place;
    djui_base_set_size(row, 1.0f, 32);
}

/* A page turned (L and R, or its buttons): the cursor to its first row. And it doesn't go to a button that can't be pressed. */
static s32 sPage;
static void turned(struct DjuiBase *base, UNUSED bool *skip) {
    struct DjuiPaginated *pages = (struct DjuiPaginated *) base;
    pages->prevButton->base.interactable->enabled = pages->prevButton->base.enabled;
    pages->nextButton->base.interactable->enabled = pages->nextButton->base.enabled;
    if (pages->startIndex == sPage) { return; }
    sPage = pages->startIndex;
    s32 i = 0;
    for (struct DjuiBaseChild *row = pages->layout->base.child; row != NULL; row = row->next, i++) {
        if (i < pages->startIndex || row->base->interactable == NULL) { continue; }
        djui_cursor_input_controlled_center(row->base);
        return;
    }
}

/* where its rows go */
static struct DjuiBase *panel_begin(void) {
    sPanel = djui_panel_menu_create(DLANG(PAUSE, MOD_MENU_TITLE), false);
    struct DjuiBase *body = djui_three_panel_get_body(sPanel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    sPages = djui_paginated_create(body, ROWS);
    djui_flow_layout_set_margin(sPages->layout, 4);
    djui_text_set_text(sPages->prevButton->text, "< L");
    djui_text_set_text(sPages->nextButton->text, "R >");
    sPages->base.on_render_pre = turned;
    sPage = 0;
    sTyped = NULL;
    return &sPages->layout->base;
}

static void panel_end(struct DjuiBase *caller, const char *text, void (*update)(struct DjuiBase *, bool *)) {
    struct DjuiBase *body = djui_three_panel_get_body(sPanel);
    djui_paginated_calculate_height(sPages);
    djui_base_set_size(&djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back)->base, 1.0f, 32);
    struct DjuiText *under = djui_panel_text_create(body, text);
    djui_base_set_size(&under->base, 1.0f, 64);
    under->base.on_render_pre = update;
    djui_panel_add(caller, sPanel, NULL);
}

/* ---- running a command ---- */

const char *gN64MenuCommand;
static char sUsage[384]; /* how it goes on, as its mod says */

static void words_create(struct DjuiBase *caller, const char *command, const char *words, bool alone);

/* As typed in the chat, in the game and not its pause menu, which is over then: unless the mod says which words are missing */
static void run(struct DjuiBase *caller, const char *command) {
    extern s16 gMenuMode; /* src/game/ingame_menu.c */
    s16 paused = gMenuMode;
    char typed[COMMAND_MAX];
    snprintf(typed, sizeof(typed), "%s", command);
    sUsage[0] = '\0';
    gN64MenuCommand = typed;
    gMenuMode = -1;
    smlua_call_chat_command_hook(typed);
    gMenuMode = paused;
    gN64MenuCommand = NULL;
    if (sUsage[0] != '\0' && sCurrPlayMode == PLAY_MODE_PAUSED) { /* (not out of the level, say) */
        words_create(caller, command, sUsage, false);
        return;
    }
    djui_panel_shutdown();
    game_unpause();
}

/* "/time set [TIME] to set the time", "/flood speed number": the command, and after it a list or a word that stands for one */
bool n64_mod_menu_usage(const char *message) {
    char text[sizeof(sUsage)];
    djui_text_get_uncolored_string(text, sizeof(text), message);
    char *after = strstr(text, gN64MenuCommand);
    if (after == NULL) { return false; }
    bool first = after == text;
    after += strlen(gN64MenuCommand);
    if (*after != ' ') { return false; } /* (another's, which starts as this one) */
    while (*after == ' ') { after++; }
    bool list = *after == '[' && strchr(after, ']') != NULL, word = first && *after != '\0' && strchr(after, ' ') == NULL;
    if (!list && !word) { return false; }
    snprintf(sUsage, sizeof(sUsage), "%s", after);
    return true;
}

/* ---- typing with the controller, on a row: letters are up from nothing, digits down ---- */

static const char sKeys[] = "-.9876543210 abcdefghijklmnopqrstuvwxyz_,'!?";
#define NOTHING 12 /* a space: nothing yet */
static char sLine[COMMAND_MAX]; /* what's typed so far, a command and its space before it */
static u8 sFirst;               /* where that starts */
static u8 sMost;                /* the longest it may be */
static u8 sKey;                 /* the one it's at */

static struct LuaHookedModMenuElement *element_of(struct DjuiBase *row) { /* NULL: it's a command's row */
    return row->tag >= 0 && row->tag < gHookedModMenuElementsCount ? &gHookedModMenuElements[row->tag] : NULL;
}

static void typing_show(struct DjuiBase *row, const char *key) {
    struct LuaHookedModMenuElement *element = element_of(row);
    char text[COMMAND_MAX + 96];
    snprintf(text, sizeof(text), "%s%s%s%s", element != NULL ? element->name : "", element != NULL ? ": " : "", sLine, key);
    djui_text_set_text(((struct DjuiButton *) row)->text, text);
}

static void typing_key(struct DjuiBase *row) {
    char key[16];
    snprintf(key, sizeof(key), "\\#ffff00\\%c", sKey == NOTHING ? '_' : sKeys[sKey]);
    typing_show(row, key);
}

static void typing_focus(struct DjuiBase *row, OSContPad *pad) {
    static u16 sHeld;
    static u8 sFor; /* frames */
    u16 held = pad->button & (U_JPAD | D_JPAD | L_JPAD | R_JPAD);
    if (held == 0) { held = pad->stick_y > 32 ? U_JPAD : pad->stick_y < -32 ? D_JPAD : pad->stick_x < -32 ? L_JPAD : pad->stick_x > 32 ? R_JPAD : 0; }
    sFor = held == sHeld ? sFor + 1 : 0;
    sHeld = held;
    if (held == 0 || (sFor != 0 && (sFor < 12 || sFor % 3 != 0))) { return; }
    if (sFor > 200) { sFor = 12; }
    u32 length = strlen(sLine);
    if (held & U_JPAD) {
        sKey = (sKey + 1) % (sizeof(sKeys) - 1);
    } else if (held & D_JPAD) {
        sKey = (sKey + sizeof(sKeys) - 2) % (sizeof(sKeys) - 1);
    } else if ((held & R_JPAD) && length < sMost && (sKey != NOTHING || length > sFirst)) {
        sLine[length] = sKeys[sKey];
        sLine[length + 1] = '\0';
        sKey = NOTHING;
    } else if ((held & L_JPAD) && length > sFirst) { /* the last one again */
        const char *key = strchr(sKeys, sLine[length - 1]);
        sKey = key != NULL ? key - sKeys : NOTHING;
        sLine[length - 1] = '\0';
    }
    typing_key(row);
}

static void typing_ended(struct DjuiBase *row) {
    if (!(gInteractablePad.button & PAD_BUTTON_B)) { /* (A, whose end is typing_pressed's) */
        sTyped = row;
        return;
    }
    struct LuaHookedModMenuElement *element = element_of(row);
    sLine[sFirst] = '\0';
    if (element != NULL) { snprintf(sLine, sizeof(sLine), "%s", element->stringValue); }
    typing_show(row, element != NULL ? "" : "...");
}

static void typing_pressed(struct DjuiBase *row) {
    struct LuaHookedModMenuElement *element = element_of(row);
    if (sTyped != row) {
        if (element != NULL) {
            snprintf(sLine, sizeof(sLine), "%s", element->stringValue);
            sFirst = 0;
            sMost = element->length > 0 ? element->length - 1 : 0;
        } else { /* "/flood ..." */
            snprintf(sLine, sizeof(sLine), "%s", ((struct DjuiButton *) row)->text->message);
            sFirst = strlen(sLine) - 3;
            sLine[sFirst] = '\0';
            sMost = sizeof(sLine) - 2;
        }
        sKey = NOTHING;
        djui_interactable_set_input_focus(row);
        typing_key(row);
        return;
    }
    sTyped = NULL;
    u32 length = strlen(sLine);
    if (sKey != NOTHING && length < sMost) {
        sLine[length++] = sKeys[sKey];
        sLine[length] = '\0';
    }
    while (length > 0 && sLine[length - 1] == ' ') { sLine[--length] = '\0'; }
    if (element == NULL) {
        char command[COMMAND_MAX];
        snprintf(command, sizeof(command), "%s", sLine);
        sLine[sFirst] = '\0';
        typing_show(row, "..."); /* for the next time, back from the list it may open */
        run(row, command);
    } else if (gLuaState != NULL) {
        snprintf(element->stringValue, sizeof(element->stringValue), "%s", sLine);
        smlua_call_mod_menu_element_hook(element, row->tag);
        typing_show(row, "");
    }
}

static struct DjuiBase *typing_create(struct DjuiBase *rows, const char *label, s32 tag) {
    struct DjuiBase *row = &djui_button_create(rows, label, DJUI_BUTTON_STYLE_NORMAL, typing_pressed)->base;
    djui_interactable_hook_focus(row, NULL, typing_focus, typing_ended);
    shape(row, tag);
    return row;
}

static bool typing(void) {
    return gInteractableFocus != NULL && gInteractableFocus->interactable->on_focus == typing_focus;
}
#define HOW_TO_TYPE "Up: a to z   Down: 0 to 9   Right: next\nLeft: back   A: done   B: cancel"

/* ---- a command's words ---- */

static void word_pressed(struct DjuiBase *caller) {
    char command[COMMAND_MAX];
    snprintf(command, sizeof(command), "%s", ((struct DjuiButton *) caller)->text->message);
    run(caller, command);
}

static void word_create(struct DjuiBase *rows, const char *command) {
    shape(&djui_button_create(rows, command, DJUI_BUTTON_STYLE_NORMAL, word_pressed)->base, -1);
}

/* the panel's text, but as something's typed */
static void words_text(struct DjuiBase *base, UNUSED bool *skip) {
    struct DjuiText *text = (struct DjuiText *) base;
    char *own = (char *) (uintptr_t) base->tag; /* put by while it says something else */
    if (typing()) {
        if (own == NULL) {
            base->tag = (uintptr_t) text->message;
            text->message = NULL;
        }
        djui_text_set_text(text, HOW_TO_TYPE);
    } else if (own != NULL) {
        free(text->message);
        text->message = own;
        base->tag = 0;
    }
}

/* the end of a choice of words, "[ start | speed ] - What it does"; NULL: it isn't one */
static const char *choice_end(const char *words) {
    const char *end = words[0] == '[' ? strchr(words, ']') : NULL, *more = strchr(words, '|');
    return more != NULL && more < end ? end : NULL;
}

/* what the command does, if it's said after its choice */
static const char *after_choice(const char *end) {
    for (end++; *end == ' ' || *end == '-'; end++) {}
    return end;
}

/* A command's list, of the words there's a choice of; then one to type others on, and `alone`, one with none. */
static void words_create(struct DjuiBase *caller, const char *command, const char *words, bool alone) {
    char line[COMMAND_MAX];
    struct DjuiBase *rows = panel_begin();
    const char *end = choice_end(words);
    if (end != NULL) {
        for (const char *word = words + 1, *next; word < end; word = next + 1) {
            for (next = word; next < end && *next != '|'; next++) {}
            while (*word == ' ') { word++; }
            s32 length = next - word;
            while (length > 0 && word[length - 1] == ' ') { length--; }
            if (length <= 0) { continue; }
            snprintf(line, sizeof(line), "%s %.*s", command, length, word);
            word_create(rows, line);
        }
        words = after_choice(end);
    }
    snprintf(line, sizeof(line), "%s ...", command);
    typing_create(rows, line, -1);
    if (alone) { word_create(rows, command); }
    panel_end(caller, words, words_text);
}

/* ---- the mod's ---- */

static void element_pressed(struct DjuiBase *caller) {
    struct LuaHookedModMenuElement *element = element_of(caller);
    if (gLuaState == NULL || element == NULL) { return; } /* (the host's switched it off meanwhile) */
    smlua_call_mod_menu_element_hook(element, caller->tag);
    struct DjuiText *text = element->element == MOD_MENU_ELEMENT_BUTTON ? ((struct DjuiButton *) caller)->text
                          : element->element == MOD_MENU_ELEMENT_CHECKBOX ? ((struct DjuiCheckbox *) caller)->text
                          : ((struct DjuiSlider *) caller)->text;
    djui_text_set_text(text, element->name); /* it may have another now */
}

/* what a button of a mod's does, if it's said: a character's mod's option (n64/src/moves.c) */
static const char *element_does(struct DjuiBase *row) {
    struct LuaHookedModMenuElement *element = element_of(row);
    if (element == NULL || element->element != MOD_MENU_ELEMENT_BUTTON || element->uintValue == 0) { return NULL; }
    lua_rawgeti(gLuaState, LUA_REGISTRYINDEX, element->uintValue);
    const char *does = lua_tostring(gLuaState, -1);
    lua_pop(gLuaState, 1);
    return does;
}

static void element_create(struct DjuiBase *rows, s32 i) {
    struct LuaHookedModMenuElement *e = &gHookedModMenuElements[i];
    char label[MOD_MENU_STRING_LENGTH + 80];
    switch (e->element) {
        case MOD_MENU_ELEMENT_TEXT:     djui_panel_text_create(rows, e->name); return;
        case MOD_MENU_ELEMENT_BUTTON:   shape(&djui_button_create(rows, e->name, DJUI_BUTTON_STYLE_NORMAL, element_pressed)->base, i); return;
        case MOD_MENU_ELEMENT_CHECKBOX: shape(&djui_checkbox_create(rows, e->name, &e->boolValue, element_pressed)->base, i); return;
        case MOD_MENU_ELEMENT_SLIDER:   shape(&djui_slider_create(rows, e->name, &e->uintValue, e->sliderMin, e->sliderMax, element_pressed)->base, i); return;
        case MOD_MENU_ELEMENT_INPUTBOX:
            snprintf(label, sizeof(label), "%s: %s", e->name, e->stringValue);
            typing_create(rows, label, i);
            return;
        default: return;
    }
}

static void command_pressed(struct DjuiBase *caller) {
    struct Mod *mod;
    const char *description, *name = gLuaState != NULL ? n64_lua_chat_command(caller->tag, &description, &mod) : NULL;
    char command[COMMAND_MAX], text[sizeof(sUsage)];
    snprintf(command, sizeof(command), "/%s", name != NULL ? name : "");
    djui_text_get_uncolored_string(text, sizeof(text), name != NULL ? description : "");
    const char *words = strchr(text, '[');
    if (words != NULL && strchr(words, ']') != NULL) {
        words_create(caller, command, words, true);
    } else {
        run(caller, command);
    }
}

/* what the row the cursor is on does, as its mod says it, a command's but for the words that its list has; or how to type */
static void mod_text(struct DjuiBase *base, UNUSED bool *skip) {
    char text[sizeof(sUsage)];
    const char *said = typing() ? HOW_TO_TYPE : "";
    struct Mod *mod;
    struct DjuiBase *on = gDjuiHovered;
    if (gLuaState != NULL && on != NULL && on->interactable->on_click == command_pressed && n64_lua_chat_command(on->tag, &said, &mod) != NULL) {
        djui_text_get_uncolored_string(text, sizeof(text), said);
        const char *end = choice_end(text);
        if (end != NULL) { said = *after_choice(end) != '\0' ? after_choice(end) : "A: what goes with it"; }
    } else if (gLuaState != NULL && on != NULL && on->interactable->on_click == element_pressed && element_does(on) != NULL) {
        said = element_does(on);
    }
    djui_text_set_text((struct DjuiText *) base, said);
}

void n64_mod_menu_create(struct DjuiBase *caller, struct Mod *mod) {
    if (gN64MovesPacks != 0) { n64_moves_options(); }
    struct DjuiBase *rows = panel_begin();
    for (u32 m = 0; m < gActiveMods.entryCount; m++) {
        struct Mod *one = gActiveMods.entries[m], *of;
        const char *name, *description;
        if (mod != NULL ? one != mod : !n64_mod_menu_has(one)) { continue; }
        if (mod == NULL && gActiveMods.entryCount > 1) { djui_panel_text_create(rows, one->name); }
        for (s32 i = 0; i < gHookedModMenuElementsCount; i++) {
            if (gHookedModMenuElements[i].mod == one) { element_create(rows, i); }
        }
        for (s32 i = 0; (name = n64_lua_chat_command(i, &description, &of)) != NULL; i++) {
            if (of != one) { continue; }
            char command[COMMAND_MAX];
            snprintf(command, sizeof(command), "/%s", name);
            shape(&djui_button_create(rows, command, DJUI_BUTTON_STYLE_NORMAL, command_pressed)->base, i);
        }
    }
    panel_end(caller, "", mod_text);
}
