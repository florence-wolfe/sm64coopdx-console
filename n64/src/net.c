/* The console's network: coopdx's (src/pc/network), as its PC players have it, but over the console's link
 * (n64/src/link.h) to the computer that relays its packets, in place of a socket: in coopdx's socket
 * system's place (n64/override/pc/network/socket/socket.h), which coopdx's network uses. A player's address
 * is its console's peer on the link: as with coopdx's sockets, clients send only to the host, which passes
 * on what's for the others. Every console plays a game of its own (n64_network_host, as
 * coopdx's single player hosts one), until its computer has it join another's. Packets go only to other
 * consoles running the same build: uncompressed (src/pc/network/packets/packet.c), no mods. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "pc/configfile.h"
#include "pc/debuglog.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/socket/socket.h"
#include "pc/utils/misc.h"
#include "game/area.h"
#include "game/hardcoded.h"
#include "game/level_update.h"
#include "game/save_file.h"
#include "pc/djui/djui_language.h"
#include "pc/djui/djui_popup.h"
#include "link.h"
#include "host_settings.h"
#include "characters.h"
#include "hack_save.h"

u8 *gOverrideEeprom = NULL; /* a joined game's save, the host's (src/game/save_file.c) */
char gN64RoomCode[16];      /* its game's room code, from its computer, for the player list; empty for none */
u32 gN64NetDropped;         /* packets the link had no room for: lost, as datagrams can be */

/* Each player's peer, by local index, as coopdx's socket system keeps each one's address
 * (src/pc/network/socket/socket.c): [0] is the last packet's, which a player connecting from it gets. */
static u8 sPeers[MAX_PLAYERS] = { [0 ... MAX_PLAYERS - 1] = LINK_PEER_NONE };
static void control(const u8 *data, u16 length);

static bool ns_initialize(UNUSED enum NetworkType type, UNUSED bool reconnecting) { return true; }
static s64 ns_get_id(UNUSED u8 localIndex) { return 0; }
static char *ns_get_id_str(UNUSED u8 localIndex) { return "console"; }
static void ns_save_id(u8 localIndex, UNUSED s64 networkId) {
    if (localIndex > 0 && localIndex < MAX_PLAYERS) { sPeers[localIndex] = sPeers[0]; }
}
static void ns_clear_id(u8 localIndex) {
    if (localIndex > 0 && localIndex < MAX_PLAYERS) { sPeers[localIndex] = LINK_PEER_NONE; }
}
static void *ns_dup_addr(u8 localIndex) {
    u8 *peer = malloc(sizeof(u8));
    if (peer != NULL) { *peer = sPeers[localIndex]; }
    return peer;
}
static bool ns_match_addr(void *addr1, void *addr2) { return *(u8 *) addr1 == *(u8 *) addr2; }
static void ns_get_lobby(char *destination, UNUSED u32 destLength) { destination[0] = '\0'; }
static void ns_shutdown(UNUSED bool reconnecting) {}

/* The other consoles' packets: from a connected player whose peer it is, or from someone unknown (a join
 * request, or its answer). Each is read into the packet it's received as, where coopdx's network_receive makes
 * two copies of it; the cartridge's datagrams are 3 bytes past a word, as a packet's buffer is, so it's by words. */
_Static_assert(offsetof(struct Packet, buffer) % 4 == 3, "the link's datagrams are read a word at a time");
static struct Packet sPacket;
static u8 sFrom; /* whose the last was */

/* `length` bytes that came from `peer`, in sPacket's buffer: all that's to be done of them (NOW); or, as this console loads a level, what others wait
 * for (EARLY; false: there's no more to do), and the rest once it has (LATE) */
enum When { NOW, EARLY, LATE };
static bool take(u8 peer, u16 length, enum When when) {
    sPeers[0] = peer;
    u8 localIndex = UNKNOWN_LOCAL_INDEX;
    for (u8 i = 1; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected && sPeers[i] == peer) {
            localIndex = i;
            break;
        }
    }
    if (sPeers[0] != sFrom) { /* the answers to the last one's (network_send_ack), which go to sPeers[0] */
        sPeers[0] = sFrom;
        network_send_acks();
        sPeers[0] = sFrom = peer;
    }
    if (length < sizeof(u32)) { return false; }
    /* A guest takes nothing before the answer to its join, nor says that it has it, so that it's sent again. What the host
     * sent after the answer can be here first, that one lost or late: with a list of the players, sent as another joined, the
     * answer was ignored (network_receive_join), and settings just changed it set back. No save, settings or mods, or the
     * last ones. */
    if (gNetworkType == NT_CLIENT && gNetworkPlayerLocal == NULL && sPacket.buffer[0] != PACKET_JOIN
        && !network_allow_unknown_local_index(sPacket.buffer[0])) {
        return false;
    }
    if (localIndex != UNKNOWN_LOCAL_INDEX) { gNetworkPlayers[localIndex].lastReceived = clock_elapsed(); }
    memset(&sPacket, 0, offsetof(struct Packet, buffer));
    sPacket.localIndex = localIndex;
    sPacket.cursor = 3;
    sPacket.addr = &sPeers[0];
    sPacket.dataLength = length - sizeof(u32); /* its hash */
    if (!packet_check_hash(&sPacket)) {
        LOG_ERROR("invalid packet hash!");
        return false;
    }
    memset(&sPacket.buffer[length], 0, MIN(PACKET_LENGTH - length, 32)); /* not the last one's, for what reads past its end */
    if (when == EARLY) { return packet_receive_early(&sPacket); }
    if (when == LATE) { packet_receive_late(&sPacket); } else { packet_receive(&sPacket); }
    return true;
}

/* A host passes on what its players tell each other, so for as long as its console loaded a level, half a second to a second, the others had nothing of each
 * other, nor an answer, and sent again what must arrive. So then too it reads what comes, at points of the load (n64_net_meanwhile), answers it and
 * passes it on; and keeps it, to take the rest of it in once the level's there, before what comes later. */
struct Held {
    struct Held *next;
    u16 length;
    u8 peer;
    bool early; /* else nothing's been done of it: one who isn't a player yet */
    u8 data[];
};
#define HELD_MOST 256
static struct Held *sHeld, **sHeldEnd = &sHeld;
static u32 sHeldCount, sLastRead;

void n64_net_meanwhile(void) {
    void *n64_malloc_top(size_t size); /* n64/src/libc.c: not between what the level keeps */
    u32 players = 0;
    u16 length;
    u8 peer;
    if (gNetworkType != NT_SERVER || osGetCount() - sLastRead < 46875 * 30) { return; } /* (as often as in the game) */
    sLastRead = osGetCount();
    for (u32 i = 1; i < MAX_PLAYERS; i++) { players += gNetworkPlayers[i].connected; }
    if (players < 2) { return; }
    sFrom = sPeers[0];
    while (sHeldCount < HELD_MOST && (length = link_recv(&peer, sPacket.buffer, PACKET_LENGTH)) != 0) {
        if (peer == LINK_PEER_COMPUTER && length <= PACKET_LENGTH) { control(sPacket.buffer, length); }
        struct Held *held = peer != LINK_PEER_COMPUTER && length <= PACKET_LENGTH ? n64_malloc_top(sizeof(struct Held) + length) : NULL;
        if (held == NULL) { continue; } /* (as one that's lost: what must arrive comes again, as it isn't answered) */
        *held = (struct Held) { .length = length, .peer = peer };
        memcpy(held->data, sPacket.buffer, length);
        for (u32 i = 1; i < MAX_PLAYERS; i++) { held->early |= gNetworkPlayers[i].connected && sPeers[i] == peer; }
        if (held->early && !take(peer, length, EARLY)) {
            free(held);
            continue;
        }
        *sHeldEnd = held;
        sHeldEnd = &held->next;
        sHeldCount++;
    }
    network_send_acks();
    link_flush();
}

static void ns_update(void) {
    u16 length;
    u8 peer;
    sFrom = sPeers[0];
    sLastRead = osGetCount();
    while (sHeld != NULL) {
        struct Held *held = sHeld;
        sHeld = held->next;
        memcpy(sPacket.buffer, held->data, held->length);
        take(held->peer, held->length, held->early ? LATE : NOW);
        free(held);
    }
    sHeldEnd = &sHeld;
    sHeldCount = 0;
    while ((length = link_recv(&peer, sPacket.buffer, PACKET_LENGTH)) != 0) {
        if (length > PACKET_LENGTH) {
            LOG_ERROR("dropped a packet of %u bytes", length);
        } else if (peer == LINK_PEER_COMPUTER) {
            control(sPacket.buffer, length);
        } else {
            take(peer, length, NOW);
        }
    }
    network_send_acks();
}

/* To a player's peer; local index 0 is the packet's address (an answer to someone unknown). As coopdx's
 * sockets, a host sends only to its clients, and a client only to its host. */
static int ns_send(u8 localIndex, void *addr, u8 *data, u16 dataLength) {
    if (localIndex != 0) {
        if (gNetworkType == NT_SERVER && gNetworkPlayers[localIndex].type != NPT_CLIENT) { return SOCKET_ERROR; }
        if (gNetworkType == NT_CLIENT && gNetworkPlayers[localIndex].type != NPT_SERVER) { return SOCKET_ERROR; }
    }
    u8 peer = (localIndex == 0 && addr != NULL) ? *(u8 *) addr : sPeers[localIndex];
    if (peer == LINK_PEER_NONE) { return SOCKET_ERROR; }
    if (!link_send(peer, data, dataLength)) { gN64NetDropped++; }
    return 0;
}

/* A host's datagram for several of its players at once (src/pc/network/network.c's network_send_to_many), its
 * computer sending each its copy (LINK_PEER_MANY: how many, their peers, the datagram). False, and nothing sent,
 * if one isn't a client with a peer. */
bool n64_net_send_many(const u8 *localIndices, u8 count, const u8 *data, u16 dataLength) {
    u8 many[1 + MAX_PLAYERS];
    if (gNetworkType != NT_SERVER || count > MAX_PLAYERS) { return false; }
    many[0] = count;
    for (u8 k = 0; k < count; k++) {
        u8 i = localIndices[k];
        if (i == 0 || i >= MAX_PLAYERS || gNetworkPlayers[i].type != NPT_CLIENT || sPeers[i] == LINK_PEER_NONE) {
            return false;
        }
        many[1 + k] = sPeers[i];
    }
    if (!link_send_two(LINK_PEER_MANY, many, 1 + count, data, dataLength)) { gN64NetDropped++; }
    return true;
}

struct NetworkSystem gNetworkSystemSocket = {
    .initialize = ns_initialize,
    .get_id = ns_get_id,
    .get_id_str = ns_get_id_str,
    .save_id = ns_save_id,
    .clear_id = ns_clear_id,
    .dup_addr = ns_dup_addr,
    .match_addr = ns_match_addr,
    .update = ns_update,
    .send = ns_send,
    .get_lobby_id = ns_get_lobby,
    .get_lobby_secret = ns_get_lobby,
    .shutdown = ns_shutdown,
    .requireServerBroadcast = true,
    .name = "Console link",
};

/* A game of its own: this console its server and only player (n64_game_init, and after leaving a game). */
void n64_network_host(void) {
    gNetworkType = NT_SERVER;
    network_player_connected(NPT_LOCAL, 0, configPlayerModel, &configPlayerPalette, configPlayerName, "0");
}

/* Joining the game its computer links it to, as coopdx's PC client does once it has the host's mods (none
 * here): no players until the host's answer (src/pc/network/packets/packet_join.c). */
static void join(void) {
    network_forget_all_reliable();
    network_player_shutdown(false);
    network_player_init(); /* its own colors and character again, as coopdx's network_shutdown has them: the title's Mario
                            * head is colored with them, and one made before the host's answer was black */
    sPeers[0] = 0; /* the host, as coopdx's socket client starts with the host's address */
    gNetworkType = NT_CLIENT;
    network_send_join_request();
}

/* What the computer said (n64/src/link.h), done before the next frame's network update: not in the middle
 * of the receiving one. */
static u8 sRoleAsked;            /* LINK_HOST or LINK_JOIN, 0 for none */
static char sRoleName[32];
static u32 sPeersGone[256 / 32]; /* a bit for each peer */
static bool sRoomAsked;          /* taken after the role asked before it, whose leaving a game clears the code */
static char sRoomCode[sizeof(gN64RoomCode)];
static u8 sPacksAsked;           /* 0 none; else 1 + LINK_PACKS's byte */
static char sTyped[2 * (LINK_CHAT_MAX + 1)]; /* lines typed there, each to its end's '\0' */
static u16 sTypedLength;

/* The host gone: its popup, once this console's own game is up (n64_network_update). Its game starts over, a
 * level's loading and fade in, which would have taken the popup's whole lifetime. */
static u8 sHostGonePopup; /* 0 none; else 1 + the frames of normal play since */

static void control(const u8 *data, u16 length) {
    if (length >= 1 && (data[0] == LINK_HOST || data[0] == LINK_JOIN)) {
        sRoleAsked = data[0];
        u16 n = length - 1 < sizeof(sRoleName) - 1 ? length - 1 : sizeof(sRoleName) - 1;
        memcpy(sRoleName, data + 1, n);
        sRoleName[n] = '\0';
    } else if (length >= 2 && data[0] == LINK_PEER_GONE) {
        sPeersGone[data[1] / 32] |= 1u << (data[1] % 32);
    } else if (length >= 1 && data[0] == LINK_ROOM) {
        u16 n = length - 1 < sizeof(sRoomCode) - 1 ? length - 1 : sizeof(sRoomCode) - 1;
        memcpy(sRoomCode, data + 1, n);
        sRoomCode[n] = '\0';
        sRoomAsked = true;
    } else if (length >= 2 && data[0] == LINK_PACKS) {
        sPacksAsked = 1 + (data[1] != 0);
    } else if (length >= 2 && length <= 1 + LINK_CHAT_MAX && data[0] == LINK_CHAT && sTypedLength + length <= sizeof(sTyped)) {
        memcpy(sTyped + sTypedLength, data + 1, length - 1);
        sTypedLength += length;
        sTyped[sTypedLength - 1] = '\0';
    }
}

/* The packs its computer put in the cartridge's memory, had or no longer (n64/src/characters.c), which can take a few
 * frames, or a level's load; then what it has, to its computer. */
static void take_packs(void) {
    const u32 *checksums;
    if (!n64_characters_deliver(sPacksAsked - 1)) { return; }
    u32 count = n64_characters_delivered(&checksums);
    u8 report[2 + sizeof(gN64PackAbi) + N64_PACKS_DELIVERED_MAX * sizeof(*checksums)];
    report[0] = LINK_PACKS;
    report[1] = sPacksAsked - 1;
    memcpy(report + 2, &gN64PackAbi, sizeof(gN64PackAbi)); /* big-endian, as the console is */
    memcpy(report + 2 + sizeof(gN64PackAbi), checksums, count * sizeof(*checksums));
    link_send(LINK_PEER_COMPUTER, report, 2 + sizeof(gN64PackAbi) + count * sizeof(*checksums));
    sPacksAsked = 0;
}

/* Its computer has this console host a game (its own, as it plays without one) or join its computer's,
 * as the player named; one already in another game leaves it first. */
static void take_role(void) {
    snprintf(configPlayerName, MAX_CONFIG_STRING, "%s", sRoleName);
    bool inAnother = gNetworkType == NT_CLIENT || network_player_any_connected();
    if (sRoleAsked == LINK_JOIN) {
        if (inAnother) { network_shutdown(true, false, false, false); }
        join();
    } else if (gNetworkType == NT_CLIENT) {
        network_shutdown(true, false, false, false);
    } else {
        n64_network_host(); /* the same game, under the name */
    }
    sRoleAsked = 0;
}

/* A peer's connection gone: on a host, that player left; on a client, the host is gone, and the game with
 * it (coopdx would find out from its timeouts, 15 seconds later). */
static void peer_gone(u8 peer) {
    if (gNetworkType == NT_CLIENT) {
        if (peer == 0) { network_shutdown(false, false, true, false); } /* its popup, as a timeout's */
        return;
    }
    for (u8 i = 1; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected && sPeers[i] == peer) {
            network_player_disconnected(gNetworkPlayers[i].globalIndex);
        }
    }
}

/* Each frame, before the game's (src/game/game_init.c): coopdx's network update (pc_main.c's), what the
 * computer asked, and every second this console's hello to it. */
void n64_network_update(void) {
    static u32 sFrames;
    if (sFrames++ % 30 == 0) {
        u8 hello[5] = { LINK_HELLO, LINK_PROTOCOL >> 24, LINK_PROTOCOL >> 16, LINK_PROTOCOL >> 8, LINK_PROTOCOL };
        link_send(LINK_PEER_COMPUTER, hello, sizeof(hello));
    }
    if (sRoleAsked != 0) { take_role(); }
    if (sHostGonePopup != 0) { /* a second of the new game's normal play, past its fade in */
        bool playing = sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive;
        sHostGonePopup = playing ? sHostGonePopup + 1 : 1;
        if (sHostGonePopup > 30) {
            djui_popup_create(DLANG(NOTIF, SERVER_CLOSED), 1);
            sHostGonePopup = 0;
        }
    }
    if (sRoomAsked) {
        memcpy(gN64RoomCode, sRoomCode, sizeof(gN64RoomCode));
        sRoomAsked = false;
    }
    void n64_lobby_update(void); /* n64/src/lobby.c */
    n64_lobby_update();
    for (u32 peer = 0; peer < 256; peer++) {
        if (sPeersGone[peer / 32] & (1u << (peer % 32))) {
            sPeersGone[peer / 32] &= ~(1u << (peer % 32));
            peer_gone(peer);
        }
    }
    if (sPacksAsked != 0) { take_packs(); }
    if (sTypedLength != 0) {
        void n64_chat_typed(char *line) __attribute__((long_call)); /* n64/src/chat.c */
        for (u16 at = 0; at < sTypedLength; at += strlen(sTyped + at) + 1) { n64_chat_typed(sTyped + at); }
        sTypedLength = 0;
    }
    network_update();
    void n64_mods_update(void); /* n64/src/mods.c */
    n64_mods_update();
    link_flush(); /* the frame's sending and receiving, once the game waits (n64/src/link.h) */
}

/* Leaving a game (a kick, the host gone, the link lost): coopdx's PC players go back to its menu, a console
 * to a game of its own, on its own save and settings, from the start. */
void network_shutdown(bool sendLeaving, UNUSED bool exiting, bool popup, bool reconnecting) {
    network_forget_all_reliable();
    if (!reconnecting) { gN64RoomCode[0] = '\0'; } /* not in the room's game any more */
    if (gNetworkPlayerLocal != NULL && sendLeaving) { network_send_leaving(gNetworkPlayerLocal->globalIndex); }
    network_player_shutdown(false);
    sHostGonePopup = popup ? 1 : 0; /* the host gone: "Disconnected: Server closed", as on PC, once it shows */
    packet_ordered_clear_all();
    gNetworkSentJoin = false;
    gNetworkPlayerServer = NULL;
    if (gOverrideEeprom != NULL) {
        gOverrideEeprom = NULL;
        if (gNetworkType == NT_CLIENT) { gN64SaveOf = gN64SaveAt = 0; } /* (its own ROM hack's, if one's on, as its mods start again) */
        save_file_load_all(TRUE);
    }
    n64_host_settings_restore();
    n64_network_host();
    extern s16 gChangeLevel;
    gChangeLevel = gLevelValues.entryLevel;
}

/* The host restarting its game, asking its players to join again (a PC host's mods reloading): leave, and
 * join again. */
void network_reconnect_begin(void) {
    network_shutdown(false, false, false, true);
    join();
}

bool network_allow_mod_dev_mode(void) { return false; }
void network_mod_dev_mode_reload(void) {}
