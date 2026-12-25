/* The console's link to the computer that relays its packets to the other consoles (its network,
 * n64/src/net.c): datagrams, in order, none lost but when a ring is full. In Ares it's a mailbox in RAM
 * that the computer reads and writes through Ares's debugger (n64/src/link_ares.c; netplay/app,
 * n64/tools/relay.py).
 *
 * Each datagram has a peer: on a host's console, which of its game's other consoles it's from or for, a
 * number its computer gives each (from 1; LINK_PEER_NONE is none); on the others', the host's, 0. Those
 * with LINK_PEER_COMPUTER are between the console and its computer: control messages, their first byte
 * their kind. Without a computer, the console plays a game of its own. */
#pragma once
#include <ultra64.h>
#include <stdbool.h>

#define LINK_PEER_NONE 0xFF
#define LINK_PEER_COMPUTER 0xFE
/* A host's console's datagram for several of its peers at once (n64/src/net.c's n64_net_send_many): its first
 * byte how many, then each one's peer, then the datagram, which the computer sends each of them. */
#define LINK_PEER_MANY 0xFD
/* The control messages' and the datagrams' version: the computer's must be the same
 * (netplay/app/src/console.rs). 2: LINK_PEER_MANY. 3: LINK_PACKS. 4: packs' levels and mods' code, which the game runs
 * as they come, so a computer whose app gives it only the player's own and checks the rest
 * (netplay/app/src/check.rs). 5: LINK_CHAT. */
#define LINK_PROTOCOL 5
enum LinkControl {
    LINK_HELLO = 1,     /* console to computer, every second: LINK_PROTOCOL (4 bytes) */
    LINK_HOST = 2,      /* computer to console: host a game, as the player named by the rest (up to 31 bytes) */
    LINK_JOIN = 3,      /* computer to console: join its computer's game, as the player named by the rest */
    LINK_PEER_GONE = 4, /* computer to console: the connection to a peer (1 byte) is gone */
    LINK_TEST_VANISH = 5, /* console to computer, test builds' (n64/tools/relay.py): drop this console's
                             connections, as if it went offline: each side told its peers are gone */
    LINK_ROOM = 6,      /* computer to console: its game's room code, the rest (up to 15 bytes), which the player
                           list shows; none: no room */
    LINK_PACKS = 7,     /* computer to console: have the character packs the computer put in the cartridge's memory
                           (1 byte: 1, or 0 for only the ROM's; n64/src/characters.h). Console to computer, once it
                           has them or no longer has: that byte, the packs this game reads (gN64PackAbi, 4 bytes)
                           and each one's checksum that it has from there (4 bytes each) */
    LINK_CHAT = 8,      /* computer to console: a line its player typed there, a command or something to say, the rest (up to
                           LINK_CHAT_MAX bytes). Console to computer: a line its chat shows, for the player to read there */
};
#define LINK_CHAT_MAX 499 /* coopdx's chat's (MAX_CHAT_MSG_LENGTH), less its end */

void link_init(void);
/* false when the outgoing ring has no room for it */
bool link_send(u8 peer, const u8 *data, u16 length);
/* the same, its bytes in two places */
bool link_send_two(u8 peer, const u8 *first, u16 firstLength, const u8 *data, u16 length);
/* Once a frame, at the end of the network update (n64/src/net.c): for a link that does its sending and
 * receiving in a thread of its own (a SummerCart64's, whose commands take a few hundred microseconds),
 * what link_send kept goes out and what came in is fetched, for link_recv, once the game waits. */
void link_flush(void);
/* The next datagram's length, 0 when none: its bytes in data, up to max (a longer one's are cut off), and
 * its peer in *peer. */
u16 link_recv(u8 *peer, u8 *data, u16 max);
/* Every 60 frames (n64/src/frame.c): what the link cost, for the link that counts it. */
void link_report(void);
