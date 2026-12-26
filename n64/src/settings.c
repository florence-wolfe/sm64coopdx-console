/* The console's own settings, in its save after vanilla's: the SRAM's blocks from 64 (n64/src/save.c; vanilla's save
 * is blocks 0-63, all of a 4 kbit EEPROM's).
 * The player's own, which stay with them in any game: their character and colors (coopdx's config file on
 * PC); and the game's settings and mods it picks when it hosts (n64/src/host_settings.c). Read at boot
 * (n64_game_init), written when the pause menu's panels close (n64/src/djui_panels.c) if they changed. With
 * no SRAM (a flashcart whose save type is set by hand to another) they last until power-off. */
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
#include "moves.h"

#define SETTINGS_BLOCK 64
#define SETTINGS_MAGIC 0x4353 /* "CS" */
#define SETTINGS_VERSION 3

struct ConsoleSettings {
    u16 magic;
    u8 version;
    u8 sum; /* the bytes after it, added */
    u8 playerModel;
    u8 unused[3];
    struct PlayerPalette palette;
    struct HostSettings host; /* from version 2: version 1's end here */
    struct N64MovesSaved moves; /* from version 3: characters' own moves, on or off (n64/src/moves.h) */
};
static const u16 sSizes[] = { offsetof(struct ConsoleSettings, host), offsetof(struct ConsoleSettings, moves), sizeof(struct ConsoleSettings) }; /* each version's */
STATIC_ASSERT(sizeof(struct ConsoleSettings) == 8 * 8, "the settings fill the save's blocks up to the mods' (n64/src/mods.c's STORAGE_BLOCK)");

extern s8 gEepromProbe; /* src/game/game_init.c: 16 kbit, the SRAM there */
s32 n64_save_read(u16 block, void *buffer, u32 bytes); /* n64/src/save.c */
void n64_save_write(u16 block, const void *buffer, u32 bytes);
static struct ConsoleSettings sSaved; /* what the save has */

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
    s->moves = gN64MovesSaved;
    s->sum = settings_sum(s, sizeof(*s));
}

void n64_settings_load(void) {
    if (gEepromProbe != EEPROM_TYPE_16K) {
        printf("settings: not kept (no SRAM)\n");
        return;
    }
    struct ConsoleSettings s;
    n64_save_read(SETTINGS_BLOCK, &s, sizeof(s));
    if (s.magic != SETTINGS_MAGIC || s.version == 0 || s.version > SETTINGS_VERSION || s.sum != settings_sum(&s, sSizes[s.version - 1])) {
        printf("settings: none saved\n");
        settings_current(&sSaved);
        return;
    }
    configPlayerModel = s.playerModel < CT_MAX ? s.playerModel : CT_MARIO;
    configPlayerPalette = s.palette;
    if (s.version >= 2) { n64_host_settings_load(&s.host); } /* an older version's: the defaults, saved with the next change */
    if (s.version >= 3) { gN64MovesSaved = s.moves; }
    sSaved = s;
    printf("settings: loaded: character %u, shirt %02x%02x%02x\n", configPlayerModel,
           configPlayerPalette.parts[SHIRT][0], configPlayerPalette.parts[SHIRT][1], configPlayerPalette.parts[SHIRT][2]);
}

void n64_settings_save(void) {
    if (gEepromProbe != EEPROM_TYPE_16K) { return; }
    struct ConsoleSettings s;
    settings_current(&s);
    if (memcmp(&s, &sSaved, sizeof(s)) == 0) { return; }
    n64_save_write(SETTINGS_BLOCK, &s, sizeof(s));
    sSaved = s;
    printf("settings: saved: character %u, shirt %02x%02x%02x\n", s.playerModel, s.palette.parts[SHIRT][0],
           s.palette.parts[SHIRT][1], s.palette.parts[SHIRT][2]);
}
