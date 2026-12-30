/* A personal star count, sm64-splitscreen-online's whose stars for coopdx's players: each save file remembers,
 * by its players' names, who first got each of its stars. The L player list shows each player's count in
 * coopdx's description column (as grubshine's Lite Personal Starcount does), and the act selector the
 * owner's head over each collected star's number. The owners go with the save, so they're the host's: kept
 * in its save (the mod's storage), shared with its players for the file it plays. A console collecting a
 * star tells the host, which gives it to that player's name if no one has it yet. A file's stars from before
 * the host first played it are the host's; starting a file that doesn't exist (new, or erased) forgets its
 * owners. The host's owners are its own saves', and a ROM hack's of the hack's own (n64/src/hack_save.c): on another (HORSE's, n64/src/mods/horse.c)
 * it keeps none.
 * The owners are kept whether the mod's on or off (`keep`, n64_personal_star_count_collected): the mod only
 * shows them, so switched on in the middle of a game it has every star's since the file began. */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include "sm64.h"
#include "behavior_table.h"
#include "level_table.h"
#include "game/area.h"
#include "game/characters.h"
#include "game/save_file.h"
#include "pc/djui/djui_hud_utils.h"
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_obj_utils.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "n64/src/lobby.h"
#include "n64/src/mods.h"
#include "n64/src/hack_save.h"

#define NAMES 8
#define NAME_LENGTH 16
#define SLOTS (26 * 7) /* by course number, 7 each: the castle's (0, its flags 24-30), then the courses' */

struct FileOwners {
    char names[NAMES][NAME_LENGTH]; /* not terminated at full length */
    u8 characters[NAMES];           /* each name's when it last got a star, for the act selector's heads */
    u8 owners[SLOTS / 2];           /* a nibble each: 0 no one, else 1 + the name's index */
    u8 seen;                        /* the host has played the file: its stars from before are the host's */
};

static struct FileOwners sStorage[NUM_SAVE_FILES]; /* the console's own files', or its ROM hack's */
static u32 sOwnersOf;                              /* whose they are (gN64SaveOf) */
static struct FileOwners sShared;                  /* the host's, for the file played */

extern u8 *gOverrideEeprom; /* the save in use when it isn't the console's own (n64/src/net.c) */

static u8 owner_of(const struct FileOwners *f, u16 slot) {
    return (f->owners[slot / 2] >> (slot % 2 * 4)) & 0xF;
}

static void set_owner(struct FileOwners *f, u16 slot, u8 owner) {
    u8 shift = slot % 2 * 4;
    f->owners[slot / 2] = (f->owners[slot / 2] & ~(0xF << shift)) | (owner << shift);
}

static bool collected(s32 file, u16 slot) {
    return save_file_get_star_flags(file, slot / 7 - 1) & (1 << (slot % 7));
}

static u16 star_count(const struct FileOwners *f, s32 file, u8 owner) {
    u16 n = 0;
    for (u16 slot = 0; slot < SLOTS; slot++) { n += owner_of(f, slot) == owner && collected(file, slot); }
    return n;
}

/* the name's index, -1 for none; with add, a new one's, in an empty place or one whose name owns no stars */
static s32 name_index(struct FileOwners *f, s32 file, const char *name, bool add) {
    for (s32 i = 0; i < NAMES; i++) {
        if (f->names[i][0] != '\0' && strncmp(f->names[i], name, NAME_LENGTH) == 0) { return i; }
    }
    for (s32 i = 0; add && i < NAMES; i++) {
        if (f->names[i][0] != '\0' && star_count(f, file, i + 1) != 0) { continue; }
        for (u16 slot = 0; slot < SLOTS; slot++) {
            if (owner_of(f, slot) == i + 1) { set_owner(f, slot, 0); }
        }
        strncpy(f->names[i], name, NAME_LENGTH);
        return i;
    }
    return -1;
}

static s32 current_file(void) {
    s32 file = gCurrSaveFileNum - 1;
    return file >= 0 && file < NUM_SAVE_FILES ? file : -1;
}

/* the host's own: its file's owners, as it starts playing it, and shared */
static bool sInGame;
static void owners_there(void) { /* those of the save in use */
    if (sOwnersOf == gN64SaveOf) { return; }
    sOwnersOf = gN64SaveOf;
    sInGame = FALSE;
    n64_mod_storage_again(&gModPersonalStarCount);
}
static void host_update(s32 file) {
    owners_there();
    struct FileOwners *f = &sStorage[file];
    bool inGame = !n64_lobby_in_menus();
    if (inGame && !sInGame) {
        if (!save_file_exists(file)) { /* new, or erased: no stars, and no one's */
            bzero(f, sizeof(*f));
            f->seen = TRUE;
            n64_mod_storage_save(&gModPersonalStarCount);
        } else if (!f->seen) { /* its stars so far are the host's */
            struct NetworkPlayer *self = &gNetworkPlayers[0];
            s32 i = name_index(f, file, self->name, TRUE);
            for (u16 slot = 0; slot < SLOTS && i >= 0; slot++) {
                if (collected(file, slot) && owner_of(f, slot) == 0) { set_owner(f, slot, i + 1); }
            }
            if (i >= 0) { f->characters[i] = self->overrideModelIndex; }
            f->seen = TRUE;
            n64_mod_storage_save(&gModPersonalStarCount);
        }
    }
    sInGame = inGame;
    sShared = *f;
}

/* each frame, the mod on or off */
static void keep(void) {
    s32 file = current_file();
    if (file >= 0 && gNetworkType != NT_CLIENT && gOverrideEeprom == NULL) { host_update(file); }
}

/* each player's count, in the player list */
static bool update(void) {
    s32 file = current_file();
    if (file < 0) { return false; }
    u16 counts[NAMES + 1] = { 0 }; /* by owner */
    for (u16 course = 0; course < SLOTS / 7; course++) {
        u8 flags = save_file_get_star_flags(file, course - 1);
        for (u8 star = 0; star < 7; star++) {
            if (flags & (1 << star)) { counts[owner_of(&sShared, course * 7 + star)]++; }
        }
    }
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (!np->connected) { continue; }
        s32 name = name_index(&sShared, file, np->name, FALSE);
        char text[16];
        snprintf(text, sizeof(text), "Stars: %u", counts[name + 1] * (name >= 0));
        network_player_set_description(np, text, 255, 220, 64, 255);
    }
    return false;
}

struct Collected {
    u32 of; /* whose save it's in */
    u8 slot;
};

/* This console's player got a star (not a key, nor the grand star): the host's to give. The game's own call
 * (src/game/interaction.c's interact_star_or_key), not a hook's, which only a mod that's on gets. */
void n64_personal_star_count_collected(struct Object *obj) {
    if (gCurrLevelNum == LEVEL_BOWSER_1 || gCurrLevelNum == LEVEL_BOWSER_2 || gCurrLevelNum == LEVEL_BOWSER_3) {
        return;
    }
    u8 star = (obj->oBehParams >> 24) & 0x1F;
    if (star >= 7 || gCurrCourseNum < 0 || gCurrCourseNum > 25) { return; }
    struct Collected c = { gN64SaveOf, gCurrCourseNum * 7 + star };
    n64_mod_send_to_host(&gModPersonalStarCount, &c, sizeof(c));
}

/* on the host: the star's the player's if no one has it */
static void on_message(u8 fromGlobalIndex, const u8 *data, u16 length) {
    s32 file = current_file();
    struct NetworkPlayer *np = network_player_from_global_index(fromGlobalIndex);
    struct Collected c;
    if (file < 0 || np == NULL || length != sizeof(c) || gOverrideEeprom != NULL) { return; }
    memcpy(&c, data, sizeof(c));
    if (c.slot >= SLOTS || c.of != gN64SaveOf) { return; }
    owners_there();
    struct FileOwners *f = &sStorage[file];
    if (owner_of(f, c.slot) != 0) { return; }
    s32 i = name_index(f, file, np->name, TRUE);
    if (i < 0) { return; }
    f->characters[i] = np->overrideModelIndex;
    set_owner(f, c.slot, i + 1);
    n64_mod_storage_save(&gModPersonalStarCount);
}

/* the act selector: over each collected star's number, its owner's head (src/menu/star_select.c's numbers) */
static bool hud_render(UNUSED void (*resetFunc)(void)) {
    s32 file = current_file();
    if (file < 0 || gCurrCourseNum <= 0 || obj_get_first_with_behavior_id(id_bhvActSelector) == NULL) { return false; }
    u8 stars = save_file_get_star_flags(file, gCurrCourseNum - 1);
    s32 obtained = save_file_get_course_star_count(file, gCurrCourseNum - 1) - ((stars >> 6) & 1);
    s32 visible = 0; /* bhv_act_selector_init's */
    for (s32 got = 0; got != obtained; visible++) { got += (stars >> visible) & 1; }
    if (visible == obtained && visible != 6) { visible++; }
    djui_hud_set_resolution(RESOLUTION_N64);
    for (s32 act = 1; act <= visible; act++) {
        u8 owner = (stars >> (act - 1)) & 1 ? owner_of(&sShared, gCurrCourseNum * 7 + act - 1) : 0;
        if (owner == 0) { continue; }
        u8 character = sShared.characters[owner - 1] < CT_MAX ? sShared.characters[owner - 1] : CT_MARIO;
        s32 x = 139 - visible * 17 + act * 34;
        /* over the number (y 38 from the top, 12 high), as sm64-splitscreen-online has it: coopdx's head of a
         * player in the act is above it */
        djui_hud_render_texture(&gCharacters[character].hudHeadTexture, x - 4, 38 + 6 - 8, 1, 1);
    }
    return false;
}

const struct BuiltinMod gModPersonalStarCount = {
    .name = "Personal Star Count",
    .description = "Who got each star: counts in the player list, heads in the act selector.",
    .hooks = { .HOOK_UPDATE = update, .HOOK_ON_HUD_RENDER = hud_render },
    .shared = &sShared,
    .sharedSize = sizeof(sShared),
    .storage = sStorage,
    .storageSize = sizeof(sStorage),
    .on_message = on_message,
    .keep = keep,
};
