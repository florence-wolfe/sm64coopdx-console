/* The built-in mods (n64/src/mods.h): which there are, what the host shares with its players, the players'
 * messages to the host, and their storage on the EEPROM; and the hooks coopdx dispatches by hand
 * (src/pc/lua/smlua_hooks.c): the HUD's, and the others (nametags, collision), which no built-in mod uses
 * yet, so they call none. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "macros.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/packets/packet.h"
#include "mods.h"

static const struct BuiltinMod *const sGameMods[] = {
    &gModFasterSwimming,
    &gModPersonalStarCount,
    &gModHorse,
    &gModHideAndSeek,
};
const struct BuiltinMod *gBuiltinMods[MAX_MODS];
u8 gBuiltinModCount = 0;
u32 gBuiltinModsEnabled = 0;
STATIC_ASSERT(MAX_MODS <= 32, "a bit each in gBuiltinModsEnabled");

void n64_mods_list(void) {
    for (u32 i = 0; i < ARRAY_COUNT(sGameMods); i++) {
        if (sGameMods[i] != NULL) { gBuiltinMods[gBuiltinModCount++] = sGameMods[i]; }
    }
}

bool n64_mod_add(const struct BuiltinMod *mod) {
    if (gBuiltinModCount == MAX_MODS) { return false; }
    gBuiltinMods[gBuiltinModCount++] = mod;
    return true;
}

const struct BuiltinMod *n64_mod_named(const char *name) {
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        if (strcmp(gBuiltinMods[i]->name, name) == 0) { return gBuiltinMods[i]; }
    }
    return NULL;
}

enum ModMessage {
    MOD_SHARED,  /* host to players: a mod's shared values */
    MOD_TO_HOST, /* player to host: a message for the host's copy of a mod */
};
#define MOD_MESSAGE_MAX 900 /* in a coopdx packet (PACKET_LENGTH) */

static u8 mod_index(const struct BuiltinMod *mod) {
    u8 i = 0;
    while (gBuiltinMods[i] != mod) { i++; }
    return i;
}

bool n64_mod_enabled(const struct BuiltinMod *mod) {
    return (gBuiltinModsEnabled >> mod_index(mod)) & 1;
}

/* ---- shared values: the host's, sent when they change and when someone joins ---- */

static u8 *sSentShared[32]; /* what the host sent last */
static u32 sSharedSent;     /* a bit each: sent since the last join or enabling */
/* Each mod's sends of its values, numbered: reliable packets aren't ordered, and one sent again (lost the first
 * time) can come after a newer one, which took a player's values back (HORSE's run back before its start, its
 * watchers out to the castle). The host's last number, and a player's last taken, in this game (sSharedTaken). */
static u16 sSharedNumber[32];
static u32 sSharedTaken;

static void send_shared(u8 i) {
    const struct BuiltinMod *mod = gBuiltinMods[i];
    struct Packet p = { 0 };
    u8 kind = MOD_SHARED;
    u16 number = ++sSharedNumber[i];
    packet_init(&p, PACKET_N64_MOD, true, PLMT_NONE);
    packet_write(&p, &kind, sizeof(u8));
    packet_write(&p, &i, sizeof(u8));
    packet_write(&p, &number, sizeof(u16));
    packet_write(&p, (u16 *) &mod->sharedSize, sizeof(u16));
    packet_write(&p, mod->shared, mod->sharedSize);
    network_send(&p);
}

/* each frame, after the network's update (src/pc/pc_main.c's smlua_update) */
void n64_mods_update(void) {
    static u32 sConnected; /* a bit for each player's global index */
    static u32 sEnabled;
    if (gBuiltinModsEnabled != sEnabled) { /* what the mods set in the player list is theirs to set again */
        for (u8 i = 0; i < MAX_PLAYERS; i++) { network_player_set_description(&gNetworkPlayers[i], NULL, 0, 0, 0, 0); }
        sEnabled = gBuiltinModsEnabled;
    }
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        if (gBuiltinMods[i]->keep != NULL) { gBuiltinMods[i]->keep(); }
    }
    smlua_call_event_hooks(HOOK_UPDATE);
    if (gNetworkType != NT_CLIENT) { sSharedTaken = 0; } /* a game joined next numbers its own */
    if (gNetworkType != NT_SERVER) { return; }
    u32 connected = 0;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected) { connected |= 1u << gNetworkPlayers[i].globalIndex; }
    }
    if (connected & ~sConnected) { sSharedSent = 0; } /* someone joined: everyone gets everything again */
    sConnected = connected;
    if (network_player_connected_count() < 2) { return; }
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        const struct BuiltinMod *mod = gBuiltinMods[i];
        if (!((gBuiltinModsEnabled >> i) & 1) || mod->sharedSize == 0) {
            sSharedSent &= ~(1u << i);
            continue;
        }
        if (sSentShared[i] == NULL) { sSentShared[i] = malloc(mod->sharedSize); }
        if ((sSharedSent >> i) & 1 && memcmp(sSentShared[i], mod->shared, mod->sharedSize) == 0) { continue; }
        send_shared(i);
        memcpy(sSentShared[i], mod->shared, mod->sharedSize);
        sSharedSent |= 1u << i;
    }
}

/* ---- messages to the host ---- */

void n64_mod_send_to_host(const struct BuiltinMod *mod, const void *data, u16 length) {
    if (gNetworkType != NT_CLIENT) {
        u8 self = gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
        if (mod->on_message != NULL) { mod->on_message(self, data, length); }
        return;
    }
    if (gNetworkPlayerServer == NULL || length > MOD_MESSAGE_MAX) { return; }
    struct Packet p = { 0 };
    u8 kind = MOD_TO_HOST, i = mod_index(mod);
    packet_init(&p, PACKET_N64_MOD, true, PLMT_NONE);
    packet_write(&p, &kind, sizeof(u8));
    packet_write(&p, &i, sizeof(u8));
    packet_write(&p, &length, sizeof(u16));
    packet_write(&p, (void *) data, length);
    network_send_to(gNetworkPlayerServer->localIndex, &p);
}

void network_receive_n64_mod(struct Packet *p) {
    static u8 sData[MOD_MESSAGE_MAX];
    u8 kind, i;
    u16 length, number = 0;
    packet_read(p, &kind, sizeof(u8));
    packet_read(p, &i, sizeof(u8));
    if (kind == MOD_SHARED) { packet_read(p, &number, sizeof(u16)); }
    packet_read(p, &length, sizeof(u16));
    if (i >= gBuiltinModCount || length > MOD_MESSAGE_MAX) { return; }
    const struct BuiltinMod *mod = gBuiltinMods[i];
    packet_read(p, sData, length);
    if (kind == MOD_SHARED && gNetworkType == NT_CLIENT && length == mod->sharedSize) {
        if (((sSharedTaken >> i) & 1) && (s16) (number - sSharedNumber[i]) <= 0) { return; } /* older */
        sSharedNumber[i] = number;
        sSharedTaken |= 1u << i;
        memcpy(mod->shared, sData, length);
    } else if (kind == MOD_TO_HOST && gNetworkType == NT_SERVER && mod->on_message != NULL
               && (((gBuiltinModsEnabled >> i) & 1) || mod->keep != NULL) && p->localIndex < MAX_PLAYERS) {
        mod->on_message(gNetworkPlayers[p->localIndex].globalIndex, sData, length);
    }
}

/* ---- storage: a 16 kbit EEPROM's blocks after the console's settings (n64/src/settings.c's 64-69), each
 * mod's that has some in turn, a block of header (its magic, index, size and the data's sum) and its data;
 * with a 4 kbit EEPROM, none. Read and written through the image of the chip (n64/src/eeprom.c), which gets
 * a block a frame. ---- */

#define STORAGE_BLOCK 72
#define STORAGE_MAGIC 0x4D53 /* "MS" */
struct StorageHeader {
    u16 magic;
    u8 mod;
    u8 sum;
    u16 size;
    u16 unused;
};
STATIC_ASSERT(sizeof(struct StorageHeader) == 8, "a block");

extern s8 gEepromProbe; /* src/game/game_init.c */
s32 n64_eeprom_read(u16 block, void *buffer, u32 bytes); /* n64/src/eeprom.c */
void n64_eeprom_write(u16 block, const void *buffer, u32 bytes);
static u8 *sSavedStorage[32]; /* what the EEPROM has: header and data, whole blocks */

static u16 storage_blocks(const struct BuiltinMod *mod) {
    return 1 + (mod->storageSize + 7) / 8;
}

static u16 storage_block(u8 index) {
    u16 block = STORAGE_BLOCK;
    for (u8 i = 0; i < index; i++) {
        if (gBuiltinMods[i]->storageSize != 0) { block += storage_blocks(gBuiltinMods[i]); }
    }
    return block;
}

static u8 storage_sum(const u8 *data, u16 size) {
    u8 sum = 0;
    for (u16 i = 0; i < size; i++) { sum += data[i]; }
    return sum;
}

/* at boot, after the console's settings */
void n64_mods_init(void) {
    if (gEepromProbe != EEPROM_TYPE_16K) { return; }
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        const struct BuiltinMod *mod = gBuiltinMods[i];
        if (mod->storageSize == 0) { continue; }
        u16 bytes = storage_blocks(mod) * 8;
        if (storage_block(i) + storage_blocks(mod) > 256 || (sSavedStorage[i] = calloc(bytes, 1)) == NULL) { continue; }
        if (n64_eeprom_read(storage_block(i), sSavedStorage[i], bytes) != 0) { continue; }
        struct StorageHeader *h = (struct StorageHeader *) sSavedStorage[i];
        u8 *data = sSavedStorage[i] + 8;
        /* None saved: the first save writes every block that isn't the chip's already. (Taken for zeros,
         * the blocks a mod left zero stayed a blank chip's 0xFF: the sum never held, and each start had none
         * saved again.) A mod's storage that has grown since keeps what was saved of it, the rest as the mod
         * has it. */
        if (h->magic == STORAGE_MAGIC && h->mod == i && h->size <= mod->storageSize
            && h->sum == storage_sum(data, h->size)) {
            memcpy(mod->storage, data, h->size);
        }
    }
}

/* the blocks that changed */
void n64_mod_storage_save(const struct BuiltinMod *mod) {
    u8 i = mod_index(mod);
    if (sSavedStorage[i] == NULL) { return; }
    u16 bytes = storage_blocks(mod) * 8;
    u8 *now = calloc(bytes, 1);
    if (now == NULL) { return; }
    struct StorageHeader *h = (struct StorageHeader *) now;
    h->magic = STORAGE_MAGIC;
    h->mod = i;
    h->size = mod->storageSize;
    h->sum = storage_sum(mod->storage, mod->storageSize);
    memcpy(now + 8, mod->storage, mod->storageSize);
    u16 written = 0;
    for (u16 b = 0; b < bytes / 8; b++) {
        if (memcmp(now + b * 8, sSavedStorage[i] + b * 8, 8) == 0) { continue; }
        n64_eeprom_write(storage_block(i) + b, now + b * 8, 8);
        memcpy(sSavedStorage[i] + b * 8, now + b * 8, 8);
        written++;
    }
    free(now);
    if (written != 0) { printf("mods: %s: saved %u blocks\n", mod->name, written); }
}

/* ---- the hooks coopdx dispatches by hand ---- */

/* the mods' HUD, each from the HUD's defaults (resetFunc), as coopdx's */
static bool hud_render(bool behind, void (*resetFunc)(void)) {
    bool called = false;
    for (u8 i = 0; i < gBuiltinModCount; i++) {
        const struct ModHooks *hooks = &gBuiltinMods[i]->hooks;
        bool (*render)(void (*)(void)) = behind ? hooks->HOOK_ON_HUD_RENDER_BEHIND : hooks->HOOK_ON_HUD_RENDER;
        if (!((gBuiltinModsEnabled >> i) & 1) || render == NULL) { continue; }
        if (resetFunc != NULL) { resetFunc(); }
        render(resetFunc);
        called = true;
    }
    if (called && resetFunc != NULL) { resetFunc(); }
    return called;
}

bool smlua_call_event_hooks_HOOK_ON_HUD_RENDER(void (*resetFunc)(void)) { return hud_render(false, resetFunc); }
bool smlua_call_event_hooks_HOOK_ON_HUD_RENDER_BEHIND(void (*resetFunc)(void)) { return hud_render(true, resetFunc); }
bool smlua_call_event_hooks_HOOK_ON_NAMETAGS_RENDER(UNUSED s32 playerIndex, UNUSED Vec3f pos,
                                                    UNUSED const char **playerNameOverride) { return false; }
bool smlua_call_event_hooks_HOOK_ON_FIND_WALL_COLLISION(UNUSED f32 posX, UNUSED f32 posY, UNUSED f32 posZ,
                                                        UNUSED struct WallCollisionData *colData,
                                                        UNUSED s32 *numCollisions) { return false; }
bool smlua_call_event_hooks_HOOK_ON_FIND_CEIL(UNUSED f32 posX, UNUSED f32 posY, UNUSED f32 posZ,
                                              UNUSED struct Surface **pceil, UNUSED f32 *height) { return false; }
bool smlua_call_event_hooks_HOOK_ON_FIND_FLOOR(UNUSED f32 posX, UNUSED f32 posY, UNUSED f32 posZ,
                                               UNUSED struct Surface **pfloor, UNUSED f32 *height) { return false; }
bool smlua_call_event_hooks_HOOK_ON_FIND_WATER_LEVEL(UNUSED f32 x, UNUSED f32 z, UNUSED f32 *waterLevel) {
    return false;
}
bool smlua_call_event_hooks_HOOK_ON_FIND_POISON_GAS_LEVEL(UNUSED f32 x, UNUSED f32 z, UNUSED f32 *gasLevel) {
    return false;
}
bool smlua_call_event_hooks_HOOK_ON_FIND_SURFACE_ON_RAY(UNUSED Vec3f orig, UNUSED Vec3f dir,
                                                        UNUSED struct Surface **hit_surface, UNUSED Vec3f hit_pos) {
    return false;
}
