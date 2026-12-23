#include <stdio.h>
#include "../network.h"
#include "pc/lua/smlua.h"
#include "pc/debuglog.h"
#ifdef TARGET_N64
#include "pc/mods/mods.h"
#include "n64/src/lua_calls.h"
#endif

/////////////////////////////////////////////////////////////

void network_send_lua_sync_table_request(void) {
    SOFT_ASSERT(gNetworkType == NT_CLIENT);
    PACKET_NEW(p);
    packet_init(&p, PACKET_LUA_SYNC_TABLE_REQUEST, true, PLMT_NONE);
    network_send_to((gNetworkPlayerServer != NULL) ? gNetworkPlayerServer->localIndex : 0, &p);
    LOG_INFO("sending lua sync table request");
}

void network_receive_lua_sync_table_request(struct Packet* p) {
    SOFT_ASSERT(gNetworkType == NT_SERVER);
    SOFT_ASSERT(p->localIndex < MAX_PLAYERS);
    smlua_sync_table_send_all(p->localIndex);
    LOG_INFO("received lua sync table request");
}

#ifdef TARGET_N64
// The console sends a frame's fields in one packet, not each in its own: a reliable one is some of its heap until each
// player has it, and a joining player gets every field. Its count of fields, then each: as coopdx's packet, but the mod
// by its key (n64/src/lua_calls.c).
void network_send_to_many(struct Packet* p, const u8* localIndices, u8 count); // src/pc/network/network.c
static struct Packet sFields;
static u8 sFieldCount;
static u16 sFieldCountAt; // its place in the packet
static u8 sFieldsTo;
// The players (a bit each, by their local indices) that have MOST_WAITING of these not acknowledged: a mod can change a
// field each frame, and coopdx keeps a player that's gone quiet 15 seconds, all of them waiting. So they're sent none, nor
// is what the others' packets change passed on to them (packet.c: with another player changing a field each frame they'd
// never have had them all), then, once they've had those, every field as it is.
#define MOST_WAITING 64
u32 gN64LuaBehind = 0;

bool network_lua_sync_table_behind(u8 localIndex) {
    if (network_reliable_waiting(localIndex, PACKET_LUA_SYNC_TABLE) >= MOST_WAITING) { gN64LuaBehind |= 1u << localIndex; }
    return (gN64LuaBehind >> localIndex) & 1;
}

void network_send_lua_sync_table_fields(void) {
    if (sFieldCount == 0) { return; }
    sFields.buffer[sFieldCountAt] = sFieldCount;
    sFieldCount = 0;
    if (sFieldsTo != 0) {
        network_send_to(sFieldsTo, &sFields);
    } else if (gNetworkType == NT_SERVER) {
        u8 to[MAX_PLAYERS], count = 0;
        for (u8 i = 1; i < MAX_PLAYERS; i++) {
            if (gNetworkPlayers[i].connected && !network_lua_sync_table_behind(i)) { to[count++] = i; }
        }
        network_send_to_many(&sFields, to, count);
    } else if (gNetworkPlayerServer != NULL && !network_lua_sync_table_behind(gNetworkPlayerServer->localIndex)) {
        network_send(&sFields); // (to the host, which sends it on)
    }
}

// (from n64/src/lua_calls.c, each frame that someone's behind)
void network_send_lua_sync_table_again(UNUSED struct Packet* p) {
    for (u8 i = 1; i < MAX_PLAYERS; i++) {
        if (!((gN64LuaBehind >> i) & 1)) { continue; }
        bool connected = gNetworkPlayers[i].connected;
        if (connected && network_reliable_waiting(i, PACKET_LUA_SYNC_TABLE) != 0) { continue; }
        gN64LuaBehind &= ~(1u << i);
        if (connected) { smlua_sync_table_send_all_again(gNetworkType == NT_SERVER ? i : 0); }
    }
    network_send_lua_sync_table_fields();
}

void network_send_lua_sync_table(u8 toLocalIndex, u64 seq, u16 modRemoteIndex, u16 lntKeyCount, struct LSTNetworkType* lntKeys, struct LSTNetworkType* lntValue) {
    if (gLuaState == NULL || network_player_connected_count() < 2) { return; }
    if (lntKeyCount >= MAX_UNWOUND_LNT) { LOG_ERROR("Tried to send too many lnt keys"); return; }
    if (toLocalIndex >= MAX_PLAYERS) { toLocalIndex = 0; }

    // whole, or not at all: a string that can't be sent would leave the packet with part of its field
    u16 size = sizeof(u64) + sizeof(u32) + sizeof(u8) + lntValue->size;
    bool empty = lntValue->type == LST_NETWORK_TYPE_STRING && lntValue->value.string[0] == '\0';
    for (s32 i = 0; i < lntKeyCount; i++) {
        size += lntKeys[i].size;
        empty = empty || (lntKeys[i].type == LST_NETWORK_TYPE_STRING && lntKeys[i].value.string[0] == '\0');
    }
    if (empty) { LOG_ERROR("attempted to send lua variable with invalid string length: 0"); return; }

    if (sFieldCount != 0 && (sFieldsTo != toLocalIndex || sFieldCount == 255
                             || sFields.cursor + size + sizeof(u32) >= PACKET_LENGTH)) { // (its hash after it)
        network_send_lua_sync_table_fields();
    }
    if (sFieldCount == 0) {
        packet_init(&sFields, PACKET_LUA_SYNC_TABLE, true, PLMT_NONE);
        sFieldsTo = toLocalIndex;
        sFieldCountAt = sFields.cursor;
        packet_write(&sFields, &sFieldCount, sizeof(u8));
    }
    u32 mod = n64_lua_mod_key(modRemoteIndex);
    u8 count = lntKeyCount;
    packet_write(&sFields, &seq, sizeof(u64));
    packet_write(&sFields, &mod, sizeof(u32));
    packet_write(&sFields, &count, sizeof(u8));
    for (s32 i = 0; i < lntKeyCount; i++) { packet_write_lnt(&sFields, &lntKeys[i]); }
    packet_write_lnt(&sFields, lntValue);
    sFieldCount++;
}
#else
void network_send_lua_sync_table(u8 toLocalIndex, u64 seq, u16 modRemoteIndex, u16 lntKeyCount, struct LSTNetworkType* lntKeys, struct LSTNetworkType* lntValue) {
    if (gLuaState == NULL) { return; }
    if (lntKeyCount >= MAX_UNWOUND_LNT) { LOG_ERROR("Tried to send too many lnt keys"); return; }

    PACKET_NEW(p);
    packet_init(&p, PACKET_LUA_SYNC_TABLE, true, PLMT_NONE);
    packet_write(&p, &seq, sizeof(u64));
    packet_write(&p, &modRemoteIndex, sizeof(u16));
    packet_write(&p, &lntKeyCount, sizeof(u16));

    //LOG_INFO("TX SYNC (%llu):", seq);
    for (s32 i = 0; i < lntKeyCount; i++) {
        if (!packet_write_lnt(&p, &lntKeys[i])) { return; }
        //LOG_INFO("  %s", smlua_lnt_to_str(&lntKeys[i]));
    }
    //LOG_INFO("    -> %s", smlua_lnt_to_str(lntValue));
    //LOG_INFO("  count %u", lntKeyCount);

    if (!packet_write_lnt(&p, lntValue)) { return; }

    if (toLocalIndex == 0 || toLocalIndex >= MAX_PLAYERS) {
        network_send(&p);
    } else {
        network_send_to(toLocalIndex, &p);
    }
}
#endif

#ifdef TARGET_N64
static bool receive_field(struct Packet* p) {
#else
void network_receive_lua_sync_table(struct Packet* p) {
    if (gLuaState == NULL) { return; }
#endif

    u64 seq = 0;
    u16 modRemoteIndex = 0;
    u16 lntKeyCount = 0;
    struct LSTNetworkType lntKeys[MAX_UNWOUND_LNT] = { 0 };
    struct LSTNetworkType lntValue = { 0 };

    packet_read(p, &seq, sizeof(u64));
#ifdef TARGET_N64
    u32 mod = 0;
    u8 count = 0;
    bool whole = false;
    packet_read(p, &mod, sizeof(u32));
    packet_read(p, &count, sizeof(u8));
    modRemoteIndex = n64_lua_mod_of_key(mod);
    lntKeyCount = count;
    if (lntKeyCount >= MAX_UNWOUND_LNT) { LOG_ERROR("Tried to receive too many lnt keys"); return false; }
#else
    packet_read(p, &modRemoteIndex, sizeof(u16));
    packet_read(p, &lntKeyCount, sizeof(u16));
    if (lntKeyCount >= MAX_UNWOUND_LNT) { LOG_ERROR("Tried to receive too many lnt keys"); return; }
#endif

    //LOG_INFO("RX SYNC (%llu):", seq);
    for (s32 i = 0; i < lntKeyCount; i++) {
        if (!packet_read_lnt(p, &lntKeys[i])) { goto cleanup; }
        //LOG_INFO("  %s", smlua_lnt_to_str(&lntKeys[i]));
    }
    //LOG_INFO("    -> %s", smlua_lnt_to_str(&lntValue));
    //LOG_INFO("  count %u", lntKeyCount);

    if (!packet_read_lnt(p, &lntValue)) { goto cleanup; }

#ifdef TARGET_N64
    if (p->error) { LOG_ERROR("Packet read error"); goto cleanup; }
    whole = true;
    // (one that's not on here, or of the host's mods before it changed them, isn't anyone's)
    if (modRemoteIndex < gActiveMods.entryCount) {
        smlua_set_sync_table_field_from_network(seq, modRemoteIndex, lntKeyCount, lntKeys, &lntValue);
    }
#else
    if (p->error) { LOG_ERROR("Packet read error"); return; }
    smlua_set_sync_table_field_from_network(seq, modRemoteIndex, lntKeyCount, lntKeys, &lntValue);
#endif

cleanup:
    for (s32 i = 0; i < lntKeyCount; i++) {
        if (lntKeys[i].type != LST_NETWORK_TYPE_STRING) { continue; }
        if (lntKeys[i].value.string == NULL) { continue; }
        free(lntKeys[i].value.string);
        lntKeys[i].value.string = NULL;
    }
    if (lntValue.type == LST_NETWORK_TYPE_STRING && lntValue.value.string != NULL) {
        free(lntValue.value.string);
        lntValue.value.string = NULL;
    }
#ifdef TARGET_N64
    return whole;
#endif
}

#ifdef TARGET_N64
void network_receive_lua_sync_table(struct Packet* p) {
    u8 count = 0;
    packet_read(p, &count, sizeof(u8));
    while (count-- > 0 && receive_field(p)) {}
}
#endif
