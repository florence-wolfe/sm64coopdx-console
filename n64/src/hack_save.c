/* A ROM hack's own save, so that its stars aren't among the player's own (on a PC they are, for good, unless its player picks an empty file first). While
 * one's on (n64/src/lua_calls.c's n64_lua_hack) the save in use is the hack's: four files, as the player's, each with its other copy, the one with
 * the letter that's being played. Off, it's the player's own again, which nothing has written to. It's in the packs' mods' list in the cartridge's save (n64/src/mods.c),
 * by its folder's name, as what a mod's scripts save, whichever version of the mod it is; the game reads and writes it there as it does its own (src/game/save_file.c),
 * from gN64SaveAt on.
 *
 * A guest has its host's save in memory (gOverrideEeprom). A hack's comes with the mods that are on, and is in use as the guest comes to
 * that world: each console as it has loaded the hack's scripts, so not all at once. So what they tell each other of stars and doors says whose save it's for. */
#include <ultra64.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sm64.h"
#include "types.h"
#include "macros.h"
#include "course_table.h"
#include "game/area.h"
#include "game/level_update.h"
#include "game/save_file.h"
#include "pc/djui/djui_popup.h"
#include "pc/network/network.h"
#include "pc/utils/misc.h"
#include "mods.h"
#include "mods/hide_and_seek.h"
#include "lobby.h"
#include "lua_calls.h"
#include "laotmod.h"
#include "hack_save.h"

#define FILE_MAGIC 0x4441 /* src/game/save_file.c's SAVE_FILE_MAGIC */
STATIC_ASSERT(sizeof(struct SaveBuffer) % 8 == 0 && sizeof(struct SaveFile) * 2 % 8 == 0, "a file's two copies are whole blocks");

extern struct SaveBuffer gSaveBuffer; /* src/buffers/buffers.c */
s32 n64_save_read(u16 block, void *buffer, u32 bytes); /* n64/src/save.c */
void n64_save_write(u16 block, const void *buffer, u32 bytes);
void n64_joined_save(const void *save); /* src/pc/network/packets/packet_join.c */
void n64_file_select_files(void);       /* src/menu/file_select.c */

/* a guest's: its host's save for the world it's coming to */
static struct SaveBuffer *sNext;
static u32 sNextOf;

static u16 sum_of(const struct SaveFile *f) {
    u16 sum = 0;
    for (u32 i = 0; i < sizeof(*f) - 2; i++) { sum += ((const u8 *) f)[i]; }
    return sum;
}
/* A file as the game has one it saves: the first copy's sum tells whether both are whole */
static void sign(struct SaveFile *f) {
    f->signature.magic = FILE_MAGIC;
    f->signature.chksum = sum_of(f);
}

/* The name of a hack's entry in the list (not its files' nor its storage's: n64/src/mod_files.c, n64/src/mod_storage.c), and that name's hash, what the
 * entry's header has of it */
#define NAME_MOST 128
static u32 entry_name(char name[NAME_MOST], const struct laot_Mod *hack) {
    struct StorageHeader files_header(const char *mod); /* n64/src/mod_files.c */
    if (hack == NULL) { return 0; }
    snprintf(name, NAME_MOST, "%s*", hack->path);
    struct StorageHeader h = files_header(name);
    return (u32) h.mod << 16 | h.name;
}

/* where a save's data are: its first block. FALSE: it has none */
static bool place(u32 of, u16 *block) {
    struct StorageHeader h;
    u32 at = n64_storage_list();
    *block = 0;
    if (at == 0 || of == 0) { return at != 0; }
    for (; at < STORAGE_END && n64_save_read(at, &h, sizeof(h)) == 0 && h.magic == STORAGE_MAGIC; at += 1 + (h.size + 7) / 8) {
        *block = at + 1;
        if (h.mod == of >> 16 && h.name == (u16) of && h.size == sizeof(struct SaveBuffer)) { return true; }
    }
    return false;
}

/* The save in use from now on, a hack's or the player's own, what has changed in the one before saved first; as a guest, its host's for that world. */
void n64_hack_save_use(const struct laot_Mod *hack) {
    char name[NAME_MOST];
    u32 of = entry_name(name, hack);
    if (of == gN64SaveOf) { return; }
    if (gNetworkType == NT_CLIENT) {
        struct SaveBuffer *save = sNext != NULL && sNextOf == of ? sNext : calloc(1, sizeof(*save)); /* (its pack gone, the host's still on: none) */
        if (save != NULL) { n64_joined_save(save); }
        if (save != sNext) { free(save); }
        free(sNext);
        sNext = NULL;
    } else {
        if (gSaveFileModified) { save_file_do_save(gCurrSaveFileNum - 1, TRUE); }
        if (!place(of, &gN64SaveAt) && of != 0) { /* its first time */
            u8 *entry = calloc(sizeof(struct StorageHeader) + sizeof(struct SaveBuffer), 1);
            if (entry != NULL) { n64_files_save(name, entry, sizeof(struct SaveBuffer)); }
            free(entry);
            if (!place(of, &gN64SaveAt)) {
                gN64SaveAt = STORAGE_END; /* no room: it's in memory only, read as empty and written nowhere (n64/src/save.c) */
                djui_popup_create("No room in the save for its stars:\nthey're gone once it's off", 2);
            }
        }
    }
    gN64SaveOf = of;
    save_file_load_all(TRUE);
    update_all_mario_stars();
    if (n64_lobby_in_file_select()) { n64_file_select_files(); }
    printf("save: %s's, at block %u: %d stars in the file\n", hack != NULL ? hack->name : "the player", gN64SaveAt, gMarioStates[0].numStars);
}

/* To a guest, with the mods that are on (as it joins, as they change, as the host starts a file): the save of the world they make, to which this host may have yet to
 * come itself; each file signed, which one that has changed since it was last saved isn't: read as not whole, a guest had none of its host's stars. */
void n64_hack_save_tell(struct Packet *p) {
    char name[NAME_MOST];
    u32 of = entry_name(name, n64_lua_hack());
    u16 at;
    struct SaveBuffer *save = calloc(1, sizeof(*save));
    if (save == NULL) {
        p->error = true;
        return;
    }
    if (of == gN64SaveOf && !n64_hide_and_seek_save()) {
        *save = gSaveBuffer;
        for (u32 i = 0; i < NUM_SAVE_FILES; i++) { sign(&save->files[i][0]); }
    } else if (place(of, &at)) {
        n64_save_read(at, save, sizeof(*save));
    }
    packet_write(p, &of, sizeof(of));
    packet_write(p, save, sizeof(*save));
    free(save);
}

/* a guest's, with the mods its host has switched on or off */
void n64_hack_save_next(struct Packet *p) {
    free(sNext);
    sNext = NULL;
    packet_read(p, &sNextOf, sizeof(sNextOf));
    if (sNextOf == gN64SaveOf || (sNext = malloc(sizeof(*sNext))) == NULL) { return; }
    packet_read(p, sNext, sizeof(*sNext));
}

/* Stars and flags for another save than the one in use, from a console that has come to another world before this one, or hasn't yet: in the save they're for, if this
 * console's the host; else in the one it's coming to. */
void n64_hack_save_add(u32 of, s32 file, u8 slot, s32 course, u8 stars, u32 flags) {
    struct SaveFile copies[2], *f = copies;
    u16 at = 0;
    bool guest = gNetworkType == NT_CLIENT;
    if ((u32) file >= NUM_SAVE_FILES || slot > 1 || course < -1 || course >= COURSE_COUNT) { return; }
    if (guest ? sNext == NULL || sNextOf != of : !place(of, &at)) { return; }
    if (guest) {
        f = sNext->files[file];
    } else {
        at += offsetof(struct SaveBuffer, files[file]) / 8;
        n64_save_read(at, copies, sizeof(copies));
        if (f->signature.magic != FILE_MAGIC || f->signature.chksum != sum_of(f)) { bzero(copies, sizeof(copies)); }
    }
    f[slot].flags |= flags;
    if (course >= 0) { f[slot].courseStars[course] |= stars; }
    sign(f);
    if (!guest) { n64_save_write(at, copies, sizeof(copies)); }
}
