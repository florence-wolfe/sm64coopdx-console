/* HORSE, the basketball game with a star's time as the shot (sm64-splitscreen-online's, for a room's
 * players): the setter picks a star and gets it in a time, then each other player runs it in turn; one slower,
 * or who doesn't get it, earns a letter of the word, and the round's fastest sets the next star. The word's
 * letters (MARIO's five unless the host picks another word) put a player out; the last one in wins.
 * So far, the word and the game's start: with the mod on, the file select's sound button is HORSE's, which
 * takes the room into a game on a save of its own, in file A's place in memory only (no stars, every cap
 * switch pressed), dropped when the room is back in the menus. */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include "sm64.h"
#include "game/save_file.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_panel.h"
#include "pc/djui/djui_panel_menu.h"
#include "pc/network/network.h"
#include "n64/src/host_settings.h"
#include "n64/src/mods.h"
#include "horse.h"

#define WORD_MAX 8

static char sStorage[WORD_MAX] = "MARIO"; /* the host's word, on its EEPROM: A to Z, not terminated at full length */
static char sShared[WORD_MAX];            /* the host's word, for everyone */

extern u8 *gOverrideEeprom;           /* the save in use when it isn't the console's own (n64/src/net.c) */
extern struct SaveBuffer gSaveBuffer; /* src/game/save_file.c */

static bool update(void) {
    if (gNetworkType != NT_CLIENT) { memcpy(sShared, sStorage, WORD_MAX); }
    return false;
}

const char *n64_horse_word(void) {
    return sShared;
}

/* ---- the word's panel, from the Mods panel: a letter each, the host's to change ---- */

static unsigned int sLetters[WORD_MAX]; /* 0 none, else 1 + the letter's place in A to Z */

/* the letters chosen, the gaps closed up; a word has one at least */
static void word_changed(UNUSED struct DjuiBase *caller) {
    char word[WORD_MAX] = { 0 };
    u8 n = 0;
    for (u8 i = 0; i < WORD_MAX; i++) {
        if (sLetters[i] != 0) { word[n++] = 'A' + sLetters[i] - 1; }
    }
    if (n != 0) { memcpy(sStorage, word, WORD_MAX); }
}

static void word_panel_destroy(UNUSED struct DjuiBase *caller) {
    if (gNetworkType != NT_CLIENT) { n64_mod_storage_save(&gModHorse); }
}

static void word_panel_create(struct DjuiBase *caller) {
    static char *sChoices[27] = { "-", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                  "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z" };
    const char *word = gNetworkType != NT_CLIENT ? sStorage : sShared;
    struct DjuiThreePanel *panel = djui_panel_menu_create("HORSE", false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4); /* room for the letters and Back */
    for (u8 i = 0; i < WORD_MAX; i++) {
        char label[16];
        snprintf(label, sizeof(label), "Letter %u", i + 1);
        sLetters[i] = word[i] >= 'A' && word[i] <= 'Z' ? word[i] - 'A' + 1 : 0;
        struct DjuiSelectionbox *box = djui_selectionbox_create(body, label, sChoices, 27, &sLetters[i], word_changed);
        if (!n64_host_settings_editable()) { djui_base_set_enabled(&box->base, false); }
    }
    djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back);

    struct DjuiPanel *p = djui_panel_add(caller, panel, NULL);
    if (p) { p->on_panel_destroy = word_panel_destroy; }
}

/* ---- the game's save ---- */

static u8 sHorseSave[sizeof(struct SaveBuffer)]; /* the host's: HORSE's, which nothing writes to the cartridge */
static u8 sHostSave[sizeof(struct SaveBuffer)];  /* a player's: the host's save from before, back after */
static bool sPlaying;

bool n64_horse_button(void) {
    return n64_mod_enabled(&gModHorse);
}

/* The game's start on the HORSE button (n64/src/lobby.c), file A's: the host's save becomes HORSE's own,
 * before its players get it with the start; a player keeps the host's save it had for after. */
void n64_horse_begin(void) {
    if (gNetworkType != NT_CLIENT) {
        bzero(sHorseSave, sizeof(sHorseSave));
        gOverrideEeprom = sHorseSave;
        save_file_load_all(TRUE);
        gSaveBuffer.files[0][0].flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP
                                        | SAVE_FLAG_HAVE_VANISH_CAP;
        gSaveFileModified = TRUE;
        save_file_do_save(0, TRUE);
    } else if (gOverrideEeprom != NULL) {
        memcpy(sHostSave, gOverrideEeprom, sizeof(sHostSave));
    }
    sPlaying = TRUE;
}

/* Back in the menus (n64/src/lobby.c): the save from before the game */
void n64_horse_end(void) {
    if (!sPlaying) { return; }
    sPlaying = FALSE;
    if (gOverrideEeprom == sHorseSave) {
        gOverrideEeprom = NULL; /* the host's own */
    } else if (gOverrideEeprom != NULL) {
        memcpy(gOverrideEeprom, sHostSave, sizeof(sHostSave));
    }
    save_file_load_all(TRUE);
}

const struct BuiltinMod gModHorse = {
    .name = "HORSE",
    .description = "A star's time as the shot: match the setter's, or earn a letter of the word.",
    .hooks = { .HOOK_UPDATE = update },
    .shared = sShared,
    .sharedSize = sizeof(sShared),
    .storage = sStorage,
    .storageSize = sizeof(sStorage),
    .panelName = "HORSE Word",
    .panel = word_panel_create,
};
