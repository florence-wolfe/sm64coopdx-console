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
 * Where a pack comes from is only its place in the ROM's addresses. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sm64.h"
#include "types.h"
#include "n64/regions.h"
#include "n64/src/characters.h"
#include "engine/graph_node.h"
#include "engine/geo_layout.h"
#include "game/characters.h"
#include "game/memory.h"
#include "game/object_list_processor.h"
#include "game/mario_misc.h"
#include "game/level_update.h"
#include "data/dynos.c.h"
#include "behavior_data.h"
#include "pc/network/network_player.h"
#include "audio/internal.h"
#include "audio/load.h"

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
/* The most characters the packs add: each one listed takes about 2 KB of the heap, loaded or not (its gCharacters
 * entry, its row and its icon), and the game at its fullest leaves about 260 KB of it with none (the tour's check,
 * n64/src/autoplay.c). */
#define MAX_PACK_CHARACTERS 64
static u8 sPackCharacters;                        /* the packs' characters added so far */
/* The game's functions the packs' blocks use, every pack's names' in turn (a row's firstImport is its pack's first). */
static void **sImports;
static u16 sImportCount;
static u8 (*sIcons)[512];                         /* the pack characters' life icons */
static u32 sFrame = 1;
/* The pool's state changes (a block let go or freed): a character that didn't fit is tried again then, or
 * RETRY_AFTER frames on (another player's that it waited for may have stopped being used). */
#define RETRY_AFTER 8
static u32 sPoolChanges;
static struct { u32 changes, frame; } *sFailed;

static void set_cap_enemy(u8 character, const struct N64CharacterAsset *a, u8 *data) {
    struct Character *c = &gCharacters[character];
    c->capEnemyGfx = (data != NULL && a->capEnemy[0]) ? (Gfx *) (data + a->capEnemy[0]) : mario_cap_seg3_dl_03022F48;
    c->capEnemyDecalGfx = (data != NULL && a->capEnemy[1]) ? (Gfx *) (data + a->capEnemy[1]) : mario_cap_m_logo_decal;
}

static void rom_read(u8 *dst, u32 rom, u32 size) {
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

/* A pack's Lua geo function (a name the game hasn't), until the game has it in C: a switch's case 0. */
static Gfx *lua_geo(s32 callContext, struct GraphNode *node, UNUSED void *context) {
    if (callContext == GEO_CONTEXT_RENDER && node->type == GRAPH_NODE_TYPE_SWITCH_CASE) {
        ((struct GraphNodeSwitchCase *) node)->selectedCase = 0;
    }
    return NULL;
}

/* A pack's characters, from its head (its header, rows, names and icons, read from rom): the game's functions its
 * names are, then each row kept as its character's, a coopdx character's its own and any other's the next after
 * those added. */
static void add_pack(u32 rom, const struct N64PackHeader *h) {
    const struct N64CharacterAsset *rows = (const struct N64CharacterAsset *) (h + 1);
    const char *name = (const char *) &rows[h->characters];
    u16 firstImport = sImportCount;
    for (u32 i = 0; i < h->imports; i++, name += strlen(name) + 1) {
        void *address = lua_geo;
        for (u32 k = 0; k < gN64ExportCount; k++) {
            if (strcmp(name, gN64Exports[k].name) == 0) { address = gN64Exports[k].address; }
        }
        sImports[sImportCount++] = address;
    }
    for (u32 i = 0; i < h->characters; i++) {
        u8 index = rows[i].character;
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
    printf("characters: the pack at %08x: %u characters, checksum %08x\n", rom, h->characters, h->checksum);
}

/* The packs in turn, each one's head read into the pool, which has nothing yet: their characters counted
 * (gCharacterCount) or added; how many names they have. */
static u32 read_packs(bool add) {
    const struct N64PackHeader *h = (const struct N64PackHeader *) POOL_START;
    u32 names = 0;
    for (u32 rom = (u32) _n64_charactersSegmentRomStart;; rom += h->size) {
        rom_read(POOL_START, rom, sizeof(*h));
        if (memcmp(h->magic, N64_PACK_MAGIC, sizeof(h->magic)) != 0 || h->size == 0) { break; }
        if (h->abi != gN64PackAbi || h->head > (u32) (POOL_END - POOL_START)) {
            if (add) {
                printf("characters: the pack at %08x isn't one this game reads (made for %08x, not %08x)\n", rom,
                       h->abi, gN64PackAbi);
            }
            continue;
        }
        rom_read(POOL_START, rom, h->head);
        names += h->imports;
        if (add) {
            add_pack(rom, h);
            continue;
        }
        const struct N64CharacterAsset *rows = (const struct N64CharacterAsset *) (h + 1);
        for (u32 i = 0; i < h->characters; i++) {
            if (rows[i].character == 0 && gCharacterCount < CT_N64_PACK + MAX_PACK_CHARACTERS) { gCharacterCount++; }
        }
    }
    return names;
}

void n64_characters_init(void) {
    u32 names = read_packs(FALSE);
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
    sFailed = calloc(gCharacterCount, sizeof(*sFailed));
    sImports = malloc(names * sizeof(*sImports));
    read_packs(TRUE);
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
static bool drawn_all_sent(void) {
    extern struct SPTask *sCurrentDisplaySPTask, *sNextDisplaySPTask;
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
    /* its graph nodes' room too: a quarter of its data (the pack's take 7-12%, n64/tools/characters.py) */
    /* not enough room: the unused let go, the longest unused first, until there is; their memory reused once the
     * frames sent are drawn (or FREE_AFTER frames on) */
    bool waited = FALSE;
    while (gap == NULL || gapSize < need + a->size / 4) {
        struct Loaded *oldest = NULL;
        for (s32 i = 0; i < MAX_LOADED; i++) {
            struct Loaded *l = &sLoaded[i];
            if (l->asset == NULL || l->letGo || block_used(l)) { continue; }
            if (oldest == NULL || l->used < oldest->used) { oldest = l; }
        }
        if (oldest == NULL) { return NULL; }
        let_go(oldest);
        if (!waited && !drawn_all_sent()) { return NULL; }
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
    rom_read(gap, a->rom, need);
    u32 *relocs = (u32 *) (gap + a->size);
    for (u32 i = 0; i < a->relocs; i++) {
        *(u32 *) (gap + relocs[i]) += (u32) gap;
    }
    u32 *imports = relocs + a->relocs;
    for (u32 i = 0; i < a->imports; i++) {
        *(u32 *) (gap + imports[2 * i]) = (u32) sImports[a->firstImport + (imports[2 * i + 1] >> 16)];
    }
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
    printf("characters: %s loaded at %08x, %u KB (graph nodes %u), %u us; %u KB free\n", a->name, (u32) gap,
           (u32) (slot->end - slot->start) / 1024, (u32) (slot->end - gap) - ALIGN16(a->size),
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
    return sAssetOf[character];
}

u8 n64_character_use(u8 index) {
    if (index >= CT_MAX) { return CT_MARIO; }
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
