/* The console's own settings, on its EEPROM after vanilla's save: a 16 kbit EEPROM's blocks from 64 (the
 * ROM's header asks for one, n64/asm/rom_header.s; vanilla's save is blocks 0-63, all of a 4 kbit one's).
 * The player's own, which stay with them in any game: their character and colors (coopdx's config file on
 * PC); and the game's settings and mods it picks when it hosts (n64/src/host_settings.c). Read at boot
 * (n64_game_init), written when the pause menu's panels close (n64/src/djui_panels.c) if they changed. With
 * a 4 kbit EEPROM (a flashcart whose save type is set by hand) they last until power-off. */
#include <ultra64.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "pc/configfile.h"
#include "game/characters.h"
#include "game/main.h"
#include "game/rumble_init.h"
#include "game/player_palette.h"
#include "host_settings.h"

#define SETTINGS_BLOCK 64
#define SETTINGS_MAGIC 0x4353 /* "CS" */
#define SETTINGS_VERSION 2

struct ConsoleSettings {
    u16 magic;
    u8 version;
    u8 sum; /* the bytes after it, added */
    u8 playerModel;
    u8 unused[3];
    struct PlayerPalette palette;
    struct HostSettings host; /* from version 2: version 1's end here */
};
#define SETTINGS_V1_SIZE offsetof(struct ConsoleSettings, host)
STATIC_ASSERT(sizeof(struct ConsoleSettings) % 8 == 0, "the settings fill whole EEPROM blocks");

extern s8 gEepromProbe; /* src/game/game_init.c */
static struct ConsoleSettings sSaved; /* what the EEPROM has */

static u8 settings_sum(struct ConsoleSettings *s, u32 size) {
    u8 sum = 0;
    for (u8 *b = (u8 *) s + 4; b < (u8 *) s + size; b++) { sum += *b; }
    return sum;
}

static void settings_current(struct ConsoleSettings *s) {
    bzero(s, sizeof(*s));
    s->magic = SETTINGS_MAGIC;
    s->version = SETTINGS_VERSION;
    s->playerModel = configPlayerModel;
    s->palette = configPlayerPalette;
    n64_host_settings_own(&s->host);
    s->sum = settings_sum(s, sizeof(*s));
}

void n64_settings_load(void) {
    if (gEepromProbe != EEPROM_TYPE_16K) {
        printf("settings: not kept (EEPROM type %d, not 16 kbit)\n", gEepromProbe);
        return;
    }
    struct ConsoleSettings s;
    if (osEepromLongRead(&gSIEventMesgQueue, SETTINGS_BLOCK, (u8 *) &s, sizeof(s)) != 0) {
        printf("settings: the EEPROM didn't answer\n");
        return;
    }
    bool v1 = s.magic == SETTINGS_MAGIC && s.version == 1 && s.sum == settings_sum(&s, SETTINGS_V1_SIZE);
    if (!v1 && (s.magic != SETTINGS_MAGIC || s.version != SETTINGS_VERSION || s.sum != settings_sum(&s, sizeof(s)))) {
        printf("settings: none saved\n");
        settings_current(&sSaved);
        return;
    }
    configPlayerModel = s.playerModel < CT_MAX ? s.playerModel : CT_MARIO;
    configPlayerPalette = s.palette;
    if (!v1) { n64_host_settings_load(&s.host); } /* version 1's: the defaults, saved with the next change */
    sSaved = s;
    printf("settings: loaded: character %u, shirt %02x%02x%02x\n", configPlayerModel,
           configPlayerPalette.parts[SHIRT][0], configPlayerPalette.parts[SHIRT][1], configPlayerPalette.parts[SHIRT][2]);
}

void n64_settings_save(void) {
    if (gEepromProbe != EEPROM_TYPE_16K) { return; }
    struct ConsoleSettings s;
    settings_current(&s);
    if (memcmp(&s, &sSaved, sizeof(s)) == 0) { return; }
    block_until_rumble_pak_free(); /* the frame's controller read, if it's going on (src/game/game_init.c) */
    if (osEepromLongWrite(&gSIEventMesgQueue, SETTINGS_BLOCK, (u8 *) &s, sizeof(s)) == 0) {
        sSaved = s;
        printf("settings: saved: character %u, shirt %02x%02x%02x\n", s.playerModel, s.palette.parts[SHIRT][0],
               s.palette.parts[SHIRT][1], s.palette.parts[SHIRT][2]);
    }
}
