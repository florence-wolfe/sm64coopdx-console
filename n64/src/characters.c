/* The character pool: the characters but Mario (coopdx's other four and the packs', n64/characters/), each a block
 * in the ROM (n64/tools/characters.py) that's loaded when a player picks it, into the RAM that held coopdx's
 * four all the time (REGION_1B to REGIONS_END, n64/regions.h). A block is put where there's room, its pointers
 * made to point there (the build lists them), and its body's and caps' geo layouts made into graph nodes, which
 * go right after its data: its block is all the memory a character takes, and goes as a whole.
 *
 * A character is used while a player has picked it (network_player_update_model asks for it every frame) or an
 * object is drawn with one of its models (a cap on the ground, in a box). One that isn't is kept until its room
 * is wanted for another; then it's let go, its models forgotten (objects asking for them get the error model),
 * and its memory reused once the RSP and RDP have drawn the frames sent (waited for, which a character's load
 * costs anyway), so a player switching characters goes from one to the other. A character that doesn't fit
 * while the others are in use is drawn as Mario until something's let go.
 *
 * A pack character's voices are a bank in its block, its samples' ADPCM in the ROM after the blocks: they play
 * on their own channel (src/audio/external.c), and a character is used while one of them sounds.
 *
 * The characters come in packs (n64/src/characters.h), which the game looks for in the ROM as it starts: its own
 * (coopdx's four), then each one put after it, up to the end mark. It counts their characters and makes its tables
 * that long, gCharacters too (coopdx's five, then each other character in the order found, MAX_PACK_CHARACTERS at
 * most); it keeps each character's row, and finds the game's functions the pack's blocks use by their names.
 * Where a pack comes from is only its place in the ROM's addresses.
 *
 * The player's computer can put more packs in the cartridge's memory while the game runs (N64_PACKS_DELIVERED,
 * n64/src/characters.h), and then says so: the game makes its tables again, with their characters after the ROM's
 * (n64_characters_deliver), and again without them when the computer says they're not to be had any more. The ROM's
 * characters stay loaded through it, each block given its new row.
 *
 * A pack can have levels too (a mod's, the app's netplay/app/src/convert/level.rs makes them): their rows are kept
 * here, in the order found, and n64/src/levels.c loads one when a warp goes to it. And mods, in C, which the game keeps
 * once it has read their code, or in Lua, whose code stays in the cartridge: a delivered pack's goes with it, and a game
 * that had it on or was in a level of the pack's starts over first (delivered_left). */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sm64.h"
#include "types.h"
#include "n64/regions.h"
#include "n64/src/characters.h"
#include "n64/src/mods.h"
#include "n64/src/paging.h"
#include "n64/src/lobby.h"
#include "n64/src/lua_calls.h"
#include "n64/src/moves.h"
#include "n64/src/mod_sounds.h"
#include "laotmod.h"
#include "engine/graph_node.h"
#include "engine/geo_layout.h"
#include "game/characters.h"
#include "game/hardcoded.h"
#include "game/memory.h"
#include "game/object_list_processor.h"
#include "game/mario_misc.h"
#include "game/level_update.h"
#include "game/object_helpers.h"
#include "data/dynos.c.h"
#include "behavior_data.h"
#include "pc/configfile.h"
#include "pc/djui/djui_panel.h"
#include "pc/djui/djui_panel_pause.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "audio/internal.h"
#include "audio/load.h"
#include "pc/lua/utils/smlua_level_utils.h"

extern u8 _n64_charactersSegmentRomStart[];
extern Gfx mario_cap_seg3_dl_03022F48[];
extern Gfx mario_cap_m_logo_decal[];
void n64_models_forget(void *start, void *end); /* n64/src/models.c */

#define ALIGN16(val) (((val) + 0xF) & ~0xF)
#define POOL_START ((u8 *) REGION_1B)
#define POOL_END ((u8 *) REGIONS_END)
#define MAX_LOADED 16
#define FREE_AFTER 3 /* frames: the RSP draws a frame's lists while the next is made */

static struct Loaded {
    const struct N64CharacterAsset *asset; /* NULL: a free slot */
    u8 *start, *end;                       /* its block: its data, then its graph nodes */
    u32 used;                              /* the frame it was last used */
    u32 letGo;                             /* the frame it was let go, its memory free FREE_AFTER frames after; 0: kept */
} sLoaded[MAX_LOADED];
/* The tables by a character's index in gCharacters, made as the game starts, as long as the characters found. */
static struct N64CharacterAsset *sAssets;         /* each character's row, from its pack */
static const struct N64CharacterAsset **sAssetOf; /* NULL: Mario */
static struct Loaded **sLoadedOf;
static u32 *sPackOf;                              /* its pack's checksum */
/* The most characters the packs add: each one listed takes about 2 KB of the heap, loaded or not (its gCharacters
 * entry, its row and its icon), and the game at its fullest leaves about 260 KB of it with none (the tour's check,
 * n64/src/autoplay.c). */
#define MAX_PACK_CHARACTERS 64
static u8 sPackCharacters;                        /* the packs' characters added so far */
/* The game's functions the packs' blocks use, every pack's names' in turn (a row's firstImport is its pack's first); and the
 * names of those the game hasn't: functions that a character's mod has in Lua for its model (lua_geo). */
static void **sImports;
static char **sLuaNames;
static u16 sImportCount;
static u8 (*sIcons)[512];                         /* the pack characters' life icons */
static u32 sFrame = 1;
/* The pool's state changes (a block let go or freed): a character that didn't fit is tried again then, or
 * RETRY_AFTER frames on (another player's that it waited for may have stopped being used). */
#define RETRY_AFTER 8
static u32 sPoolChanges;
static struct { u32 changes, frame; } *sFailed;
/* The delivered packs (n64_characters_deliver). */
#ifdef N64_AUTOPLAY
u32 gN64PacksAt = 0x02000000;
#endif
static struct Character *sFive;            /* coopdx's five (src/game/characters.c): gCharacters with no pack's */
static u8 sRomCharacters;                  /* the characters without the delivered ones, which come after */
static bool sDelivered;                    /* the tables have them */
static bool sDropping;                     /* the tables are about to be made again: no delivered one is loaded */
static volatile bool sRemaking;            /* the tables are being made again: the sound thread finds no voices */
static u32 sDeliveredSums[N64_PACKS_DELIVERED_MAX]; /* each delivered pack's checksum */
static u8 sDeliveredPacks;
/* The packs' levels, each one's number CUSTOM_LEVEL_NUM_START on in the order found. */
static struct PackLevels {
    struct PackLevels *next;
    u32 count, checksum;
    bool instead;
    struct N64LevelAsset rows[];
} *sLevels;
/* The packs' mods added, each its pack's checksum and row: the ROM's packs' as the game starts, a delivered pack's as it's
 * first delivered, each kept (its code may be running, its objects' behaviors may be its) until the game restarts, but for
 * a delivered one in Lua, which goes with its pack. */
static struct { u32 checksum, row; bool goes; } sModsAdded[MAX_MODS];
static u32 sModsAddedCount;
static u32 sModsHeap; /* the heap their code takes */

static void set_cap_enemy(u8 character, const struct N64CharacterAsset *a, u8 *data) {
    struct Character *c = &gCharacters[character];
    c->capEnemyGfx = (data != NULL && a->capEnemy[0]) ? (Gfx *) (data + a->capEnemy[0]) : mario_cap_seg3_dl_03022F48;
    c->capEnemyDecalGfx = (data != NULL && a->capEnemy[1]) ? (Gfx *) (data + a->capEnemy[1]) : mario_cap_m_logo_decal;
}

void n64_rom_read(u8 *dst, u32 rom, u32 size) {
    OSIoMesg io;
    OSMesgQueue queue;
    OSMesg mesg;
    osCreateMesgQueue(&queue, &mesg, 1);
    osInvalDCache(dst, size);
    while (size != 0) {
        u32 n = size < 0x4000 ? size : 0x4000;
        osPiStartDma(&io, OS_MESG_PRI_NORMAL, OS_READ, rom, dst, n, &queue);
        osRecvMesg(&queue, NULL, OS_MESG_BLOCK);
        dst += n, rom += n, size -= n;
    }
}

/* A pack's Lua geo function (a name the game hasn't), the node's by the name: its mod's, called while the one it's drawn for
 * has its moves on (n64/src/moves.c); else a switch's case 0. */
Gfx *n64_lua_geo(s32 callContext, struct GraphNode *node, UNUSED void *context) {
    if (callContext != GEO_CONTEXT_RENDER) { return NULL; }
    if (gN64MovesPacks != 0 && n64_moves_geo(node, (const char *) ((struct FnGraphNode *) node)->luaTokenIndex)) { return NULL; }
    if (node->type == GRAPH_NODE_TYPE_SWITCH_CASE) { ((struct GraphNodeSwitchCase *) node)->selectedCase = 0; }
    return NULL;
}
void *n64_geo_function(void *function, u32 *name) {
    for (u32 i = 0; i < sImportCount; i++) {
        if (function != NULL && function == sLuaNames[i]) {
            *name = (u32) function;
            return n64_lua_geo;
        }
    }
    *name = 0;
    return function;
}

/* A block read and linked: but a relocation or import at no word of its data, or of a name the packs haven't, which the
 * app's check refuses a pack for (netplay/app/src/check.rs), and so the game doesn't write past it. */
void n64_block_load(u8 *at, u32 rom, u32 size, u16 relocs, u16 imports, u16 firstImport) {
    n64_rom_read(at, rom, ALIGN16(size + relocs * 4 + imports * 8));
    u32 *reloc = (u32 *) (at + size);
    for (u32 i = 0; i < relocs; i++) {
        if (reloc[i] < size && size - reloc[i] >= 4 && !(reloc[i] & 3)) { *(u32 *) (at + reloc[i]) += (u32) at; }
    }
    u32 *import = reloc + relocs;
    for (u32 i = 0; i < imports; i++) {
        u32 place = import[2 * i], name = firstImport + (import[2 * i + 1] >> 16);
        void *address = name < sImportCount ? sImports[name] != NULL ? sImports[name] : sLuaNames[name] : NULL;
        if (place < size && size - place >= 4 && !(place & 3)) {
            *(u32 *) (at + place) = (u32) (address != NULL ? address : n64_lua_geo);
        }
    }
}

/* A pack's mod (n64/src/mods.h): its block of code read into the heap and linked there (struct N64CodeReloc), its
 * zeroed bytes zeroed, and the caches told (the instructions are fetched from memory, where the data cache hasn't
 * written them yet, and the instruction cache may have lines of what the heap had there before); then it's one of the
 * game's mods, known by its name and its pack's checksum. Not one that uses a name the game hasn't (names: its
 * pack's). */
static bool add_mod(const struct N64ModAsset *row, u32 rom, u32 checksum, u16 firstImport, const char *names) {
    extern u32 gHeapUsed; /* n64/src/libc.c */
    u32 heap = gHeapUsed, read = ALIGN16(row->size + row->relocs * sizeof(struct N64CodeReloc));
    u8 *at = malloc(MAX(read, row->size + row->bss));
    if (at == NULL) {
        printf("mods: no room for %s's code (%u bytes)\n", row->name, MAX(read, row->size + row->bss));
        return false;
    }
    n64_rom_read(at, rom + row->rom, read);
    const struct N64CodeReloc *r = (const struct N64CodeReloc *) (at + row->size);
    for (u32 i = 0; i < row->relocs; i++, r++) {
        u32 value = (u32) at;
        if (r->symbol != N64_RELOC_SELF) {
            value = (u32) sImports[firstImport + r->symbol];
            if (value == 0) {
                const char *name = names;
                for (u32 k = 0; k < r->symbol; k++) { name += strlen(name) + 1; }
                printf("mods: %s uses %s, which this game hasn't\n", row->name, name);
                free(at);
                return false;
            }
        }
        value += r->addend;
        u32 *p = (u32 *) (at + (r->place & 0x3FFFFFFF));
        switch (r->place >> 30) {
            case N64_RELOC_32: *p = value; break;
            case N64_RELOC_26: *p = (*p & 0xFC000000) | ((value >> 2) & 0x03FFFFFF); break;
            case N64_RELOC_HI16: *p = (*p & 0xFFFF0000) | (((value + 0x8000) >> 16) & 0xFFFF); break;
            case N64_RELOC_LO16: *p = (*p & 0xFFFF0000) | (value & 0xFFFF); break;
        }
    }
    bzero(at + row->size, row->bss);
    osWritebackDCache(at, row->size + row->bss);
    osInvalICache(at, row->size);
    const struct BuiltinMod *mod = (const struct BuiltinMod *) (at + row->mod);
    if (!n64_mod_add(mod, checksum)) {
        printf("mods: the list is full, without %s\n", row->name);
        free(at);
        return false;
    }
    sModsHeap += gHeapUsed - heap;
    printf("mods: %s (%s) at %08x: %u bytes and %u zeroed, %u relocations\n", mod->name, row->name, (u32) at,
           row->size, row->bss, row->relocs);
    return true;
}

/* A pack's compiled Lua mod: paged, where its pages have addresses read into the heap. */
static bool add_lua_mod(const struct N64ModAsset *row, u32 rom, u32 checksum, u16 firstImport) {
    u32 size = ALIGN16(row->relocs * sizeof(u16));
    u16 *fixes = malloc(size);
    if (fixes == NULL) {
        printf("mods: no room for %s's Lua\n", row->name);
        return false;
    }
    n64_rom_read((u8 *) fixes, rom + row->rom + row->size, size);
    u32 at = n64_paging_add(rom + row->rom, row->size, fixes);
    if (at == 0) {
        printf("mods: no room to page %s's Lua (%u bytes)\n", row->name, row->size);
        free(fixes);
        return false;
    }
    const struct laot_Mod *mod = (const struct laot_Mod *) (at + row->mod);
    if (!n64_lua_mod_add(mod, rom + row->rom + row->size + size, firstImport, checksum)) {
        printf("mods: the list is full, without %s\n", row->name); /* (its area kept, unused) */
        return false;
    }
    printf("mods: %s (%s) paged at %08x: %u scripts, %u bytes, %u of the heap\n", mod->name, row->name, at, mod->count,
           row->size, size);
    return true;
}

u32 n64_mods_heap(void) {
    return sModsHeap;
}

/* the row of the level that stands in for one of the game's, of a mod that's on, and its pack's checksum; or NULL */
static const struct N64LevelAsset *instead_of(s16 levelNum, u32 *checksum) {
    for (struct PackLevels *p = levelNum != 0 ? sLevels : NULL; p != NULL; p = p->next) {
        if (!p->instead || !n64_lua_pack_on(p->checksum)) { continue; }
        *checksum = p->checksum;
        for (u32 i = 0; i < p->count; i++) {
            if (p->rows[i].instead == levelNum) { return &p->rows[i]; }
        }
    }
    return NULL;
}

const struct N64LevelAsset *n64_level_asset(s16 levelNum) {
    u32 checksum;
    if (levelNum < CUSTOM_LEVEL_NUM_START) { return instead_of(levelNum, &checksum); }
    struct CustomLevelInfo *info = smlua_level_util_get_info(levelNum);
    if (info != NULL) { return (const struct N64LevelAsset *) info->script; }
    s32 i = levelNum - CUSTOM_LEVEL_NUM_START;
    for (struct PackLevels *p = i >= 0 ? sLevels : NULL; p != NULL; i -= p->count, p = p->next) {
        if (i < (s32) p->count) { return &p->rows[i]; }
    }
    return NULL;
}

/* the mod a level is of, or -1: it's the game's (data/dynos_level.cpp's DynOS_Level_GetModIndex) */
s32 dynos_level_get_mod_index(s32 level) {
    u32 checksum;
    if (level < CUSTOM_LEVEL_NUM_START) { return instead_of(level, &checksum) != NULL ? n64_lua_pack_index(checksum) : -1; }
    struct CustomLevelInfo *info = smlua_level_util_get_info(level);
    return info != NULL ? info->modIndex : -1;
}

bool n64_levels_instead(u32 checksum) {
    for (struct PackLevels *p = sLevels; p != NULL; p = p->next) {
        if (p->checksum == checksum && p->instead) { return true; }
    }
    return false;
}

/* what level_register looks for a level's script with: here its pack's row, which has its script */
LevelScript *dynos_get_level_script(const char *scriptEntryName) {
    for (struct PackLevels *p = sLevels; p != NULL; p = p->next) {
        for (u32 i = 0; i < p->count; i++) {
            if (strcmp(p->rows[i].name, scriptEntryName) == 0) { return (LevelScript *) &p->rows[i]; }
        }
    }
    return NULL;
}

const struct N64Builtin *n64_builtin(const char *name) {
    u32 low = 1, high = (u32) gN64Builtins[0].address + 1;
    while (low < high) {
        u32 middle = (low + high) / 2;
        s32 order = strcmp(name, gN64Builtins[middle].name);
        if (order == 0) { return &gN64Builtins[middle]; }
        if (order < 0) { high = middle; } else { low = middle + 1; }
    }
    return NULL;
}

/* A pack's characters, from its head (its header, rows, names and icons, read from rom): the game's functions its
 * names are, then each row kept as its character's, a coopdx character's its own and any other's the next after
 * those added. FALSE: without a mod of it. */
static bool add_pack(u32 rom, const struct N64PackHeader *h) {
    const struct N64CharacterAsset *rows = (const struct N64CharacterAsset *) (h + 1);
    const struct N64LevelAsset *levels = (const struct N64LevelAsset *) &rows[h->characters];
    const struct N64ModAsset *mods = (const struct N64ModAsset *) &levels[h->levels];
    const char *names = (const char *) &mods[h->mods], *name = names;
    u16 firstImport = sImportCount;
    bool models = h->characters != 0 || (h->mods != 0 && mods[0].paged == 2); /* characters', and the shapes of theirs (n64/src/moves.c) */
    for (u32 i = 0; i < h->imports; i++, name += strlen(name) + 1) {
        void *address = NULL; /* none the game has: a block's Lua geo function's (n64_lua_geo), not a mod's */
        for (u32 k = 0; k < gN64ExportCount; k++) {
            if (strcmp(name, gN64Exports[k].name) == 0) { address = gN64Exports[k].address; }
        }
        if (name[0] == '@') {
            const struct N64Builtin *its = n64_builtin(name + 1);
            address = its != NULL ? its->address : NULL;
            if (address == NULL) { printf("characters: the game hasn't %s\n", name + 1); }
        }
        sLuaNames[sImportCount] = address == NULL && models ? strdup(name) : NULL;
        sImports[sImportCount++] = address;
    }
    for (u32 i = 0; i < h->characters; i++) {
        u8 index = rows[i].character;
        if (index >= CT_N64_PACK || rows[i].base >= CT_N64_PACK) { /* not one of coopdx's: no character's */
            printf("characters: %s, of character %u and base %u, isn't one this game takes\n", rows[i].name, index,
                   rows[i].base);
            continue;
        }
        if (index == 0) {
            if (sPackCharacters == MAX_PACK_CHARACTERS) {
                printf("characters: the list is full, without %s\n", rows[i].name);
                continue;
            }
            index = CT_N64_PACK + sPackCharacters++;
        }
        struct N64CharacterAsset *a = &sAssets[index];
        *a = rows[i];
        a->character = index;
        a->firstImport = firstImport;
        a->rom += rom;
        a->voiceRom += rom;
        sAssetOf[index] = a;
        sPackOf[index] = h->checksum;
        if (a->character >= CT_N64_PACK) { /* its base's character, but for its name and models */
            struct Character *c = &gCharacters[a->character];
            const struct Character *mario = &gCharacters[CT_MARIO];
            u32 k = a->character - CT_N64_PACK;
            *c = gCharacters[a->base];
            c->type = a->character;
            c->name = a->name;
            c->modelId = N64_PACK_MODEL_ID(k, 0);
            /* a cap it hasn't is Mario's, which is always loaded (its base's is in its base's block) */
            c->capModelId = a->geos[1] ? N64_PACK_MODEL_ID(k, 1) : mario->capModelId;
            c->capMetalModelId = a->geos[2] ? N64_PACK_MODEL_ID(k, 2) : mario->capMetalModelId;
            c->capWingModelId = a->geos[3] ? N64_PACK_MODEL_ID(k, 3) : mario->capWingModelId;
            c->capMetalWingModelId = a->geos[4] ? N64_PACK_MODEL_ID(k, 4) : mario->capMetalWingModelId;
            if (a->icon != NULL) { /* its place in the pack: kept, as the HUD draws it */
                memcpy(sIcons[k], (const u8 *) h + (u32) a->icon, sizeof(sIcons[k]));
                c->hudHeadTexture.texture = a->icon = sIcons[k];
            }
        }
        /* its voices on their channel, as urgent as Mario's (coopdx's other four's too: vanilla's sound player, the
         * console's, has no channel for their banks, src/audio/external.c) */
        for (s32 k = 0; k < CHAR_SOUND_MAX; k++) {
            if (!(a->voices >> k & 1)) { continue; }
            gCharacters[a->character].sounds[k] =
                (gCharacters[CT_MARIO].sounds[k] & ~(SOUNDARGS_MASK_BANK | SOUNDARGS_MASK_SOUNDID))
                | (SOUND_BANK_LUIGI_VOICE << SOUNDARGS_SHIFT_BANK) | (gN64VoiceIds[k] << SOUNDARGS_SHIFT_SOUNDID);
        }
        set_cap_enemy(a->character, a, NULL);
    }
    struct PackLevels *its = h->levels != 0 ? malloc(sizeof(*its) + h->levels * sizeof(*its->rows)) : NULL;
    if (its != NULL) {
        struct PackLevels **last = &sLevels;
        while (*last != NULL) { last = &(*last)->next; }
        *last = its;
        its->next = NULL;
        its->count = h->levels;
        its->checksum = h->checksum;
        its->instead = false;
        for (u32 i = 0; i < h->levels; i++) {
            struct N64LevelAsset *l = &its->rows[i];
            *l = levels[i];
            l->firstImport = firstImport;
            l->rom += rom;
            its->instead |= l->instead != 0;
        }
    }
    /* its mods, but those added already (as the tables were made before) */
    bool all = TRUE;
    for (u32 i = 0; i < h->mods; i++) {
        bool added = FALSE;
        for (u32 k = 0; k < sModsAddedCount; k++) {
            added |= sModsAdded[k].checksum == h->checksum && sModsAdded[k].row == i;
        }
        if (added) { continue; }
        if (sModsAddedCount < MAX_MODS
            && (mods[i].paged ? add_lua_mod(&mods[i], rom, h->checksum, firstImport) : add_mod(&mods[i], rom, h->checksum, firstImport, names))) {
            sModsAdded[sModsAddedCount].checksum = h->checksum;
            sModsAdded[sModsAddedCount].goes = mods[i].paged && rom >= N64_PACKS_DELIVERED;
            sModsAdded[sModsAddedCount++].row = i;
        } else {
            all = FALSE;
        }
    }
    printf("characters: the pack at %08x: %u characters, %u levels, %u mods, checksum %08x\n", rom, h->characters,
           h->levels, h->mods, h->checksum);
    return all;
}

/* The packs from rom on, in turn, each one's head read into the heap for the while (the pool has the characters
 * loaded): their characters counted (gCharacterCount) or added; how many names they have. */
static u32 read_packs(u32 rom, bool add) {
    static struct N64PackHeader sHeader ALIGNED16; /* data cache lines of its own, as what the ROM is read into needs */
    const struct N64PackHeader *h = &sHeader;
    bool delivered = rom == N64_PACKS_DELIVERED;
    u32 names = 0;
    for (;; rom += h->size) {
        n64_rom_read((u8 *) &sHeader, rom, sizeof(sHeader));
        if (memcmp(h->magic, N64_PACK_MAGIC, sizeof(h->magic)) != 0 || h->size == 0) { break; }
        if (h->abi != gN64PackAbi) {
            if (add) {
                printf("characters: the pack at %08x isn't one this game reads (made for %08x, not %08x)\n", rom,
                       h->abi, gN64PackAbi);
            }
            continue;
        }
        struct N64PackHeader *pack = malloc(h->head);
        if (pack == NULL) { continue; } /* a head no pack has (the heap says so) */
        n64_rom_read((u8 *) pack, rom, h->head);
        names += h->imports;
        const struct N64CharacterAsset *rows = (const struct N64CharacterAsset *) (pack + 1);
        for (u32 i = 0; !add && i < h->characters; i++) {
            if (rows[i].character == 0 && gCharacterCount < CT_N64_PACK + MAX_PACK_CHARACTERS) { gCharacterCount++; }
        }
        if (add && add_pack(rom, pack) && delivered && sDeliveredPacks < ARRAY_COUNT(sDeliveredSums)) {
            sDeliveredSums[sDeliveredPacks++] = h->checksum; /* (its computer sees it isn't had without its mod) */
        }
        free(pack);
    }
    return names;
}

/* The tables, for the ROM's packs' characters and, delivered, the delivered packs' after them. */
static void make_tables(bool delivered) {
    u32 names = read_packs((u32) _n64_charactersSegmentRomStart, FALSE);
    sRomCharacters = gCharacterCount;
    if (delivered) { names += read_packs(N64_PACKS_DELIVERED, FALSE); }
    u32 packs = gCharacterCount - CT_N64_PACK;
    if (packs != 0) { /* coopdx's five (src/game/characters.c), then the packs', and the packs' icons */
        struct Character *all = malloc(gCharacterCount * sizeof(*all));
        memcpy(all, gCharacters, CT_N64_PACK * sizeof(*all));
        gCharacters = all;
        sIcons = malloc(packs * sizeof(*sIcons));
    }
    sAssets = calloc(gCharacterCount, sizeof(*sAssets));
    sAssetOf = calloc(gCharacterCount, sizeof(*sAssetOf));
    sLoadedOf = calloc(gCharacterCount, sizeof(*sLoadedOf));
    sPackOf = calloc(gCharacterCount, sizeof(*sPackOf));
    sFailed = calloc(gCharacterCount, sizeof(*sFailed));
    sImports = malloc(names * sizeof(*sImports));
    sLuaNames = malloc(names * sizeof(*sLuaNames));
    read_packs((u32) _n64_charactersSegmentRomStart, TRUE);
    if (delivered) { read_packs(N64_PACKS_DELIVERED, TRUE); }
    gCharacterCount = CT_N64_PACK + sPackCharacters; /* those added (a head the heap had no room for this time) */
}

void n64_characters_init(void) {
    sFive = gCharacters;
    make_tables(FALSE);
}

/* Whether a block's character is used: a player has picked it (a player's Mario is given its picked character's
 * model each frame, network_player_update_model, so the one switching away from it no longer uses it), or an object
 * but a player's Mario is drawn with one of its models (a cap in a box, on the ground): its graph nodes are in the
 * block. */
static bool in_block(struct Loaded *l, const void *p) {
    return (const u8 *) p >= l->start && (const u8 *) p < l->end;
}

/* Whether a voice of the block's sounds: a note playing one of its samples (or releasing it). */
static bool voice_sounding(struct Loaded *l) {
    for (s32 i = 0; l->asset->voices != 0 && gNotes != NULL && i < gMaxSimultaneousNotes; i++) {
        if (gNotes[i].enabled && in_block(l, gNotes[i].sound)) { return true; }
    }
    return false;
}

static bool block_used(struct Loaded *l) {
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        if ((i == 0 || gNetworkPlayers[i].connected) && gNetworkPlayers[i].overrideModelIndex == l->asset->character) {
            return true;
        }
    }
    for (s32 i = 0; i < OBJECT_POOL_CAPACITY; i++) {
        struct Object *o = &gObjectPool[i];
        u8 *node = (u8 *) o->header.gfx.sharedChild;
        if (o->activeFlags != ACTIVE_FLAG_DEACTIVATED && o->behavior != bhvMario && node >= l->start && node < l->end) {
            return true;
        }
    }
    return voice_sounding(l);
}

static void let_go(struct Loaded *l) {
    void n64_bodies_forget(void); /* src/game/rendering_graph_node.c: the Marios drawn again, from last frame's lists */
    n64_models_forget(l->start, l->end);
    n64_bodies_forget();
    /* a voice of its started on the voices' channel and not yet sounding finds no instrument (src/audio/external.c) */
    if (gCtlEntries != NULL && in_block(l, gCtlEntries[gAlCtlHeader->seqCount].instruments)) {
        gCtlEntries[gAlCtlHeader->seqCount].numInstruments = 0;
    }
    set_cap_enemy(l->asset->character, l->asset, NULL);
    sLoadedOf[l->asset->character] = NULL;
    l->letGo = sFrame;
    sPoolChanges++;
    printf("characters: %s let go (%u KB)\n", l->asset->name, (u32) (l->end - l->start) / 1024);
}

/* Whether the RSP and RDP have drawn every frame sent, waited for (src/game/main.c's scheduler, which empties its
 * display tasks as the RDP finishes each): then nothing reads a block let go, and its memory is free at once. Up
 * to 100 ms; after that, it's free FREE_AFTER frames on. */
bool n64_drawn_all_sent(void) {
    extern struct SPTask *sCurrentDisplaySPTask, *sNextDisplaySPTask;
    bool n64_picture_whole(void); /* src/game/game_init.c */
    if (!n64_picture_whole()) { return FALSE; }
    for (u32 start = osGetCount(); osGetCount() - start < 46875000 / 10;) {
        if (*(struct SPTask *volatile *) &sCurrentDisplaySPTask == NULL
            && *(struct SPTask *volatile *) &sNextDisplaySPTask == NULL) {
            return TRUE;
        }
    }
    return FALSE;
}

/* The biggest stretch of the pool no block has (one let go still has its memory until it's freed). */
static u8 *biggest_gap(u32 *size) {
    u8 *at = POOL_START, *best = NULL;
    *size = 0;
    while (at < POOL_END) {
        u8 *next = POOL_END;
        for (s32 i = 0; i < MAX_LOADED; i++) {
            if (sLoaded[i].asset != NULL && sLoaded[i].start >= at && sLoaded[i].start < next) { next = sLoaded[i].start; }
        }
        if ((u32) (next - at) > *size) { *size = next - at; best = at; }
        if (next == POOL_END) { break; }
        u8 *end = next;
        for (s32 i = 0; i < MAX_LOADED; i++) {
            if (sLoaded[i].asset != NULL && sLoaded[i].start == next) { end = sLoaded[i].end; }
        }
        at = end;
    }
    return best;
}

static struct Loaded *load(const struct N64CharacterAsset *a) {
    u32 tables = a->relocs * 4 + a->imports * 8;
    u32 need = ALIGN16(a->size + tables);
    u32 gapSize;
    u8 *gap = biggest_gap(&gapSize);
    /* the room for its data and tables, or its data and graph nodes, which go where its tables were: as many bytes
     * as its row says (a quarter of its data where it says none: a pack made before rows did) */
    u32 nodesRoom = a->nodes != 0 ? a->nodes * 16 : a->size / 4;
    u32 room = need > ALIGN16(a->size) + nodesRoom ? need : ALIGN16(a->size) + nodesRoom;
    /* not enough room: the unused let go, the longest unused first, until there is; their memory reused once the
     * frames sent are drawn (or FREE_AFTER frames on) */
    bool waited = FALSE;
    while (gap == NULL || gapSize < room) {
        struct Loaded *oldest = NULL;
        for (s32 i = 0; i < MAX_LOADED; i++) {
            struct Loaded *l = &sLoaded[i];
            if (l->asset == NULL || l->letGo || block_used(l)) { continue; }
            if (oldest == NULL || l->used < oldest->used) { oldest = l; }
        }
        if (oldest == NULL) { return NULL; }
        let_go(oldest);
        if (!waited && !n64_drawn_all_sent()) { return NULL; }
        waited = TRUE;
        oldest->asset = NULL;
        gap = biggest_gap(&gapSize);
    }
    struct Loaded *slot = NULL;
    for (s32 i = 0; i < MAX_LOADED && slot == NULL; i++) {
        if (sLoaded[i].asset == NULL) { slot = &sLoaded[i]; }
    }
    if (slot == NULL) { return NULL; }

    OSTime start = osGetTime();
    n64_block_load(gap, a->rom, a->size, a->relocs, a->imports, a->firstImport);
    if (a->voices != 0) { /* its voices' samples, in the ROM after the blocks */
        struct N64VoiceBank *v = (struct N64VoiceBank *) (gap + a->voiceBank);
        for (u32 i = 0; i < v->sampleCount; i++) {
            v->samples[i]->sampleAddr += a->voiceRom;
        }
    }
    osWritebackDCache(gap, a->size); /* for the RSP, which reads the memory (display lists, the voices' codebooks) */

    /* its graph nodes, after its data, where its tables were */
    struct DynamicPool nodes = { 0 };
    nodes.arena = gap + ALIGN16(a->size);
    nodes.arenaEnd = gap + gapSize;
    struct Character *c = &gCharacters[a->character];
    u32 ids[5] = { c->modelId, c->capModelId, c->capMetalModelId, c->capWingModelId, c->capMetalWingModelId };
    for (s32 k = 0; k < 5 && !nodes.overflowed; k++) {
        if (k > 0 && a->geos[k] == 0) { continue; } /* a cap it hasn't */
        struct GraphNode *node = process_geo_layout(&nodes, gap + a->geos[k]);
        if (node != NULL && !nodes.overflowed) { dynos_model_store_geo(&ids[k], MODEL_POOL_PERMANENT, gap + a->geos[k], node); }
    }
    if (nodes.overflowed) {
        n64_models_forget(gap, gap + gapSize);
        printf("characters: %s's graph nodes don't fit (%u KB free after its %u KB)\n", a->name,
               (gapSize - ALIGN16(a->size)) / 1024, a->size / 1024);
        return NULL;
    }
    *slot = (struct Loaded) { .asset = a, .start = gap, .end = (u8 *) ALIGN16((u32) nodes.arena), .used = sFrame };
    sLoadedOf[a->character] = slot;
    set_cap_enemy(a->character, a, gap);
    u32 free;
    biggest_gap(&free);
    printf("characters: %s loaded at %08x, %u KB (graph nodes %u, room for %u), %u us; %u KB free\n", a->name,
           (u32) gap, (u32) (slot->end - slot->start) / 1024, (u32) (slot->end - gap) - ALIGN16(a->size), nodesRoom,
           (u32) ((osGetTime() - start) * 64 / 3000) /* the CPU count: 46.875 MHz */, free / 1024);
    return slot;
}

const u32 *n64_character_color_sites(const void *node) {
    for (s32 i = 0; i < MAX_LOADED; i++) {
        struct Loaded *l = &sLoaded[i];
        if (l->asset != NULL && (const u8 *) node >= l->start && (const u8 *) node < l->end) {
            return l->asset->colorSites ? (const u32 *) (l->start + l->asset->colorSites) : NULL;
        }
    }
    return NULL;
}

const struct N64VoiceBank *n64_character_voice(const f32 *pos) {
    if (sRemaking) { return NULL; }
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        struct MarioState *m = &gMarioStates[i];
        if (m->marioObj == NULL || m->marioObj->header.gfx.cameraToObject != pos || m->character == NULL) { continue; }
        struct Loaded *l = m->character->type < CT_MAX ? sLoadedOf[m->character->type] : NULL;
        return (l != NULL && l->asset->voices != 0) ? (const struct N64VoiceBank *) (l->start + l->asset->voiceBank)
                                                      : NULL;
    }
    return NULL;
}

bool n64_character_voice_sounding(u8 character) {
    return character < CT_MAX && sLoadedOf[character] != NULL && voice_sounding(sLoadedOf[character]);
}

bool n64_character_memory(const void *p) {
    return (const u8 *) p >= POOL_START && (const u8 *) p < POOL_END;
}

const struct N64CharacterAsset *n64_character_asset(u8 character) {
    return character < CT_MAX ? sAssetOf[character] : NULL; /* one there was before the list got shorter */
}

u32 n64_character_pack(u8 character) {
    return character < CT_MAX ? sPackOf[character] : 0;
}

u8 n64_character_of_pack(u32 checksum) {
    for (u32 i = CT_N64_PACK; i < CT_MAX; i++) {
        if (sPackOf[i] == checksum) { return i; }
    }
    return CT_MARIO;
}

u8 n64_character_use(u8 index) {
    if (index >= CT_MAX || (sDropping && index >= sRomCharacters)) { return CT_MARIO; }
    const struct N64CharacterAsset *a = sAssetOf[index];
    if (a == NULL) { return CT_MARIO; } /* Mario's, always loaded */
    struct Loaded *l = sLoadedOf[index];
    if (l == NULL) {
        if (sFailed[index].changes == sPoolChanges + 1 && sFrame - sFailed[index].frame < RETRY_AFTER) { return CT_MARIO; }
        l = load(a);
        if (l == NULL) {
            sFailed[index].changes = sPoolChanges + 1;
            sFailed[index].frame = sFrame;
            return CT_MARIO;
        }
    }
    l->used = sFrame;
    return index;
}

void n64_characters_update(void) {
    for (s32 i = 0; i < MAX_LOADED; i++) {
        struct Loaded *l = &sLoaded[i];
        if (l->asset != NULL && l->letGo && sFrame - l->letGo >= FREE_AFTER) {
            l->asset = NULL;
            sPoolChanges++;
        }
    }
    sFrame++;
}

/* The objects drawn with one of the block's models (a cap on the ground, the Mario of a player who left), which is
 * about to be forgotten: with Mario's in its place, his body for its body and his cap for each of its caps. */
static void models_to_marios(struct Loaded *l) {
    const struct Character *c = &gCharacters[l->asset->character], *mario = &gCharacters[CT_MARIO];
    u32 ids[5] = { c->modelId, c->capModelId, c->capMetalModelId, c->capWingModelId, c->capMetalWingModelId };
    u32 marios[5] = { mario->modelId, mario->capModelId, mario->capMetalModelId, mario->capWingModelId,
                      mario->capMetalWingModelId };
    for (s32 i = 0; i < OBJECT_POOL_CAPACITY; i++) {
        struct Object *o = &gObjectPool[i];
        if (o->activeFlags == ACTIVE_FLAG_DEACTIVATED || !in_block(l, o->header.gfx.sharedChild)) { continue; }
        s32 k = 4;
        while (k > 0 && o->header.gfx.sharedChild != dynos_model_get_geo(ids[k])) { k--; }
        obj_set_model(o, marios[k]);
    }
}

/* The delivered packs' mods and levels left, others about to be where they are in the cartridge: one in Lua that's on switched
 * off (another's game left first), and the game, if one was or it's in a level of theirs, started over, as when it leaves
 * another's (n64/src/net.c's network_shutdown): a level's objects may have a mod's behaviors, models and collision. FALSE
 * until that level's gone, and none of a mod's sounds is heard, which the sound thread reads from there. */
static bool delivered_left(void) {
    extern s16 gChangeLevel; /* src/game/level_update.c */
    extern u32 gN64LevelsGone; /* n64/src/models.c */
    bool n64_warping(void); /* n64/src/warps.c */
    static bool sLeaving;
    static u32 sGone;
    if (gNetworkType == NT_CLIENT) { network_shutdown(true, false, false, false); }
    bool in = !n64_lobby_in_menus() && gN64PackLevel != NULL && gN64PackLevel->rom >= N64_PACKS_DELIVERED;
    if ((n64_lua_mods_delivered_off() || in) && !sLeaving && !n64_lobby_in_menus()) {
        gChangeLevel = gLevelValues.entryLevel;
        sGone = gN64LevelsGone;
        sLeaving = TRUE;
    }
    if (sLeaving && (gChangeLevel != -1 || gN64LevelsGone == sGone || in || n64_warping())) { return FALSE; }
    sLeaving = FALSE;
    return !gN64ModSoundsOn;
}

bool n64_characters_deliver(bool delivered) {
    sDropping = delivered != sDelivered;
    if (!sDropping) { return TRUE; }
    /* First nothing may have a delivered character's models or voices, nor any block a row of the tables that go:
     * the delivered ones let go (from here on n64_character_use has them Mario), once their voices have ended, and
     * every block let go freed, a few frames on. */
    bool waiting = !delivered && !delivered_left();
    for (s32 i = 0; i < MAX_LOADED; i++) {
        struct Loaded *l = &sLoaded[i];
        if (l->asset == NULL || (!l->letGo && l->asset->character < sRomCharacters)) { continue; }
        waiting = TRUE;
        if (l->letGo || voice_sounding(l)) { continue; }
        models_to_marios(l);
        let_go(l);
    }
    if (waiting || !n64_drawn_all_sent()) { return FALSE; } /* (the frames sent draw the packs' icons) */
    if (gDjuiPanelPauseCreated) { djui_panel_shutdown(); } /* (its panels have the characters and mods there were) */
    if (!delivered) {
        n64_lua_mods_delivered_forget();
        u32 kept = 0;
        for (u32 i = 0; i < sModsAddedCount; i++) {
            if (!sModsAdded[i].goes) { sModsAdded[kept++] = sModsAdded[i]; }
        }
        sModsAddedCount = kept;
    }

    /* The tables made again. Meanwhile the sound thread, which runs whenever the game's waits (for the ROM), finds no
     * voices (n64_character_voice). What points into them is pointed into the new ones: each Mario's character,
     * and each block's row, the ROM's characters being where they were in the list. */
    u8 types[MAX_PLAYERS], kept[MAX_LOADED];
    sRemaking = TRUE;
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        types[i] = gMarioStates[i].character != NULL ? gMarioStates[i].character->type : CT_MARIO;
    }
    for (s32 i = 0; i < MAX_LOADED; i++) {
        kept[i] = sLoaded[i].asset != NULL ? sLoaded[i].asset->character : CT_MARIO; /* Mario's has no block */
    }
    if (gCharacters != sFive) {
        free(gCharacters);
        free(sIcons);
        gCharacters = sFive;
    }
    free(sAssets);
    free(sAssetOf);
    free(sLoadedOf);
    free(sPackOf);
    free(sFailed);
    free(sImports);
    for (u32 i = 0; i < sImportCount; i++) { free(sLuaNames[i]); }
    free(sLuaNames);
    gCharacterCount = CT_N64_PACK;
    while (sLevels != NULL) {
        struct PackLevels *next = sLevels->next;
        free(sLevels);
        sLevels = next;
    }
    sPackCharacters = sImportCount = sDeliveredPacks = 0;
    make_tables(delivered);
    for (s32 i = 0; i < MAX_LOADED; i++) {
        struct Loaded *l = &sLoaded[i];
        if (kept[i] == CT_MARIO) { continue; }
        l->asset = &sAssets[kept[i]];
        sLoadedOf[kept[i]] = l;
        set_cap_enemy(kept[i], l->asset, l->start);
    }
    /* a pick that's no character any more is Mario, as one the list never had (src/pc/network/network_player.c) */
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (gMarioStates[i].character != NULL) {
            gMarioStates[i].character = &gCharacters[types[i] < CT_MAX ? types[i] : CT_MARIO];
        }
        if (np->modelIndex >= CT_MAX) { np->modelIndex = CT_MARIO; }
        if (np->overrideModelIndex >= CT_MAX) { np->overrideModelIndex = CT_MARIO; }
    }
    if (configPlayerModel >= CT_MAX) { configPlayerModel = CT_MARIO; }
    sRemaking = FALSE;
    sDelivered = delivered;
    sDropping = FALSE;
    return TRUE;
}

u32 n64_characters_delivered(const u32 **checksums) {
    *checksums = sDeliveredSums;
    return sDeliveredPacks;
}
