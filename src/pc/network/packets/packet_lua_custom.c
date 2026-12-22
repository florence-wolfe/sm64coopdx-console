#include <stdio.h>
#include "../network.h"
#include "pc/mods/mod.h"
#include "pc/lua/smlua.h"
#include "pc/lua/smlua_utils.h"
#include "pc/debuglog.h"
#ifdef TARGET_N64
#include "pc/mods/mods.h"
#include "n64/src/lua_calls.h"

// whose message it is: false if that's not on here
static bool read_mod(struct Packet* p, u16* modIndex) {
    u32 mod = 0;
    packet_read(p, &mod, sizeof(u32));
    *modIndex = n64_lua_mod_of_key(mod);
    return *modIndex < gActiveMods.entryCount;
}
#endif

void network_send_lua_custom(bool broadcast) {
    lua_State* L = gLuaState;
    u8 zero = 0;
    s32 paramIndex = 1;

    if (!L) {
        LOG_ERROR("Sent lua custom packet when lua is dead");
        return;
    }

    // figure out mod index
    if (gLuaActiveMod == NULL) {
        LOG_LUA_LINE("Could not figure out the current active mod!");
        return;
    }
#ifdef TARGET_N64
    u32 modIndex = n64_lua_mod_key(gLuaActiveMod->index); // (n64/src/lua_calls.c)
    network_send_lua_sync_table_fields(); // what it set before the message goes before it
#else
    u16 modIndex = gLuaActiveMod->index;
#endif

    // get local index
    s32 toLocalIndex = 0;
    if (!broadcast) {
        toLocalIndex = smlua_to_integer(L, paramIndex++);
        if (toLocalIndex <= 0 || toLocalIndex >= MAX_PLAYERS) {
            LOG_LUA_LINE("Tried to send packet to invalid local index: %d", toLocalIndex)
            return;
        }
        if (!gSmLuaConvertSuccess) {
            LOG_LUA("Invalid 'localIndex' type");
            return;
        }
    }

    // get reliability
    bool reliability = smlua_to_boolean(L, paramIndex++);
    if (!gSmLuaConvertSuccess) {
        LOG_LUA("Invalid 'reliable' type");
        return;
    }

    // write packet header
    struct Packet p = { 0 };
    packet_init(&p, PACKET_LUA_CUSTOM, reliability, PLMT_NONE);
    packet_write(&p, &modIndex, sizeof(modIndex));
    u8* keyCount = &p.buffer[p.cursor];
    packet_write(&p, &zero, sizeof(u8));

    // make sure value passed in is a table
    s32 tableIndex = paramIndex;
    if (lua_type(L, tableIndex) != LUA_TTABLE) {
        LOG_LUA_LINE("Tried to send a packet with a non-table");
        return;
    }

    // iterate table
    s32 iterateIndex = lua_gettop(L);
    lua_pushnil(L);  // first key
    while (lua_next(L, iterateIndex) != 0) {
        // convert and write key
        struct LSTNetworkType lntKey = smlua_to_lnt(L, -2);
        if (!gSmLuaConvertSuccess) {
            LOG_LUA_LINE("Failed to convert key to LNT (tx)");
            return;
        }
        if (!packet_write_lnt(&p, &lntKey)) {
            return;
        }

        // convert and write value
        struct LSTNetworkType lntValue = smlua_to_lnt(L, -1);
        if (!gSmLuaConvertSuccess) {
            LOG_LUA_LINE("Failed to convert value to LNT (tx)");
            return;
        }
#ifdef TARGET_N64
        // (a console's packet is 1 KB, a PC's 3: past its end nothing's written, and the rest would be sent)
        if (p.cursor + lntKey.size + lntValue.size + sizeof(u32) >= PACKET_LENGTH || *keyCount == 255) {
            LOG_LUA_LINE("Tried to send a packet with too much for the console: more than %u bytes", PACKET_LENGTH);
            return;
        }
#endif
        if (!packet_write_lnt(&p, &lntValue)) {
            return;
        }

        // increment key count
        *keyCount = *keyCount + 1;
        lua_pop(L, 1); // pop value
    }
    lua_pop(L, 1); // pop key

    // send packet
    if (broadcast) {
        network_send(&p);
    } else {
        network_send_to(toLocalIndex, &p);
    }
}

void network_receive_lua_custom(struct Packet* p) {
    lua_State* L = gLuaState;
    u16 modIndex = 0;
    u8  keyCount = 0;
#ifdef TARGET_N64
    if (!read_mod(p, &modIndex)) { return; }
#else
    packet_read(p, &modIndex, sizeof(u16));
#endif
    packet_read(p, &keyCount, sizeof(u8));

    if (!L) {
        LOG_ERROR("Received lua custom packet when lua is dead");
        return;
    }

    lua_newtable(L);
    s32 tableIndex = lua_gettop(L);
    for(u16 i = 0; i < keyCount; i++) {
        struct LSTNetworkType lntKey = { 0 };
        if (!packet_read_lnt(p, &lntKey)) {
            LOG_LUA_LINE("Failed to convert key to LNT (rx)");
            return;
        }
        smlua_push_lnt(&lntKey);
        if (lntKey.type == LST_NETWORK_TYPE_STRING) { free(lntKey.value.string); } // (Lua has its own)

        struct LSTNetworkType lntValue = { 0 };
        if (!packet_read_lnt(p, &lntValue)) {
            LOG_LUA_LINE("Failed to convert value to LNT (rx)");
            return;
        }
        smlua_push_lnt(&lntValue);
        if (lntValue.type == LST_NETWORK_TYPE_STRING) { free(lntValue.value.string); }

        lua_settable(L, -3);
    }

    smlua_call_event_hooks(HOOK_ON_PACKET_RECEIVE, modIndex, tableIndex);
    lua_pop(L, 1); // pop table
}

  ////////////////
 // bytestring //
////////////////

#define MAX_BYTESTRING_LENGTH (PACKET_LENGTH - 15)

void network_send_lua_custom_bytestring(bool broadcast) {
    lua_State* L = gLuaState;
    s32 paramIndex = 1;

    if (!L) {
        LOG_ERROR("Sent lua custom bytestring packet when lua is dead");
        return;
    }

    // figure out mod index
    if (gLuaActiveMod == NULL) {
        LOG_LUA_LINE("Could not figure out the current active mod!");
        return;
    }
#ifdef TARGET_N64
    u32 modIndex = n64_lua_mod_key(gLuaActiveMod->index); // (n64/src/lua_calls.c)
    network_send_lua_sync_table_fields(); // what it set before the message goes before it
#else
    u16 modIndex = gLuaActiveMod->index;
#endif

    // get local index
    s32 toLocalIndex = 0;
    if (!broadcast) {
        toLocalIndex = smlua_to_integer(L, paramIndex++);
        if (toLocalIndex <= 0 || toLocalIndex >= MAX_PLAYERS) {
            LOG_LUA_LINE("Tried to send bytestring packet to invalid local index: %d", toLocalIndex)
            return;
        }
        if (!gSmLuaConvertSuccess) {
            LOG_LUA("Invalid 'localIndex' type");
            return;
        }
    }

    // get reliability
    bool reliability = smlua_to_boolean(L, paramIndex++);
    if (!gSmLuaConvertSuccess) {
        LOG_LUA("Invalid 'reliable' type");
        return;
    }

    // write packet header
    struct Packet p = { 0 };
    packet_init(&p, PACKET_LUA_CUSTOM_BYTESTRING, reliability, PLMT_NONE);
    packet_write(&p, &modIndex, sizeof(modIndex));

    // make sure value passed in is a string
    s32 bytestringIndex = paramIndex;
    if (lua_type(L, bytestringIndex) != LUA_TSTRING) {
        LOG_LUA_LINE("Tried to send a bytestring packet with a non-string");
        return;
    }

    // get string information
    size_t totalLength = 0;
    const char* bytestring = lua_tolstring(L, bytestringIndex, &totalLength);

    // check length
    if (totalLength <= 0 || totalLength > MAX_BYTESTRING_LENGTH) {
        LOG_LUA_LINE("Tried to send a bytestring packet with an invalid length '%llu'. Must be above 0 and below '%u'", (u64)totalLength, MAX_BYTESTRING_LENGTH);
    }

    // write length
    u16 bytestringLength = totalLength;
    packet_write(&p, &bytestringLength, sizeof(u16));

    // write bytestring
    packet_write(&p, (char*)bytestring, totalLength);

    // send packet
    if (broadcast) {
        network_send(&p);
    } else {
        network_send_to(toLocalIndex, &p);
    }
}

void network_receive_lua_custom_bytestring(struct Packet* p) {
    lua_State* L = gLuaState;
    u16 modIndex = 0;
    u16 bytestringLength = 0;
#ifdef TARGET_N64
    if (!read_mod(p, &modIndex)) { return; }
#else
    packet_read(p, &modIndex, sizeof(u16));
#endif
    packet_read(p, &bytestringLength, sizeof(u16));

    if (!L) {
        LOG_ERROR("Received lua custom bytestring packet when lua is dead");
        return;
    }

    if (bytestringLength == 0 || bytestringLength > MAX_BYTESTRING_LENGTH) {
        LOG_ERROR("Received lua custom bytestring packet with an invalid length");
        return;
    }

#ifdef TARGET_N64
    // from the packet itself
    if (p->cursor + bytestringLength >= PACKET_LENGTH) {
        LOG_ERROR("Received malformed lua custom bytestring packet");
        return;
    }
    const char* sBytestring = (const char*) &p->buffer[p->cursor];
#else
    // read byte string
    static char sBytestring[MAX_BYTESTRING_LENGTH + 1] = "";
    packet_read(p, &sBytestring, bytestringLength);

    if (p->error) {
        LOG_ERROR("Received malformed lua custom bytestring packet");
        return;
    }
#endif

    // push bytestring
    lua_pushlstring(L, sBytestring, bytestringLength);
    s32 bytestringIndex = lua_gettop(L);

    // call hook
    smlua_call_event_hooks(HOOK_ON_PACKET_BYTESTRING_RECEIVE, modIndex, bytestringIndex);
    lua_pop(L, 1); // pop bytestring
}
