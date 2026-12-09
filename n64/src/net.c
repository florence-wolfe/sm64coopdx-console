/* The console's network: coopdx's (src/pc/network), as its PC players have it, but over the console's link
 * (n64/src/link.h) to the computer that relays its packets, in place of a socket: in coopdx's socket
 * system's place (n64/override/pc/network/socket/socket.h), which coopdx's network uses. A player's address
 * is its console's peer on the link: as with coopdx's sockets, clients send only to the host, which passes
 * on what's for the others. Every console plays a game of its own (n64_network_host, as
 * coopdx's single player hosts one), until its computer has it join another's. Packets go only to other
 * consoles running the same build: uncompressed (src/pc/network/packets/packet.c), no mods. */
#include <ultra64.h>
#include <stdlib.h>
#include "types.h"
#include "pc/configfile.h"
#include "pc/debuglog.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/socket/socket.h"
#include "game/hardcoded.h"
#include "game/save_file.h"
#include "link.h"

u8 *gOverrideEeprom = NULL; /* a joined game's save, the host's (src/game/save_file.c) */
u32 gN64NetDropped;         /* packets the link had no room for: lost, as datagrams can be */

/* Each player's peer, by local index, as coopdx's socket system keeps each one's address
 * (src/pc/network/socket/socket.c): [0] is the last packet's, which a player connecting from it gets. */
static u8 sPeers[MAX_PLAYERS] = { [0 ... MAX_PLAYERS - 1] = LINK_PEER_NONE };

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
 * request, or its answer). */
static void ns_update(void) {
    static u8 sData[PACKET_LENGTH];
    u16 length;
    u8 peer;
    while ((length = link_recv(&peer, sData, sizeof(sData))) != 0) {
        if (length > sizeof(sData)) {
            LOG_ERROR("dropped a packet of %u bytes", length);
            continue;
        }
        sPeers[0] = peer;
        u8 localIndex = UNKNOWN_LOCAL_INDEX;
        for (u8 i = 1; i < MAX_PLAYERS; i++) {
            if (gNetworkPlayers[i].connected && sPeers[i] == peer) {
                localIndex = i;
                break;
            }
        }
        network_receive(localIndex, &sPeers[0], sData, length);
    }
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
    sPeers[0] = 0; /* the host, as coopdx's socket client starts with the host's address */
    gNetworkType = NT_CLIENT;
    network_send_join_request();
}

/* Each frame, before the game's (src/game/game_init.c): coopdx's network update (pc_main.c's), and what the
 * computer has this console do. */
void n64_network_update(void) {
    static enum LinkRole sRole;
    enum LinkRole role = link_role();
    if (role != sRole) {
        sRole = role;
        if (role == LINK_ROLE_JOIN && gNetworkType == NT_SERVER && !network_player_any_connected()) { join(); }
    }
    network_update();
}

/* Leaving a game (a kick, the host gone, the link lost): coopdx's PC players go back to its menu, a console
 * to a game of its own, on its own save, from the start. */
void network_shutdown(bool sendLeaving, UNUSED bool exiting, UNUSED bool popup, UNUSED bool reconnecting) {
    network_forget_all_reliable();
    if (gNetworkPlayerLocal != NULL && sendLeaving) { network_send_leaving(gNetworkPlayerLocal->globalIndex); }
    network_player_shutdown(false);
    packet_ordered_clear_all();
    gNetworkSentJoin = false;
    gNetworkPlayerServer = NULL;
    if (gOverrideEeprom != NULL) {
        gOverrideEeprom = NULL;
        save_file_load_all(TRUE);
    }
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
