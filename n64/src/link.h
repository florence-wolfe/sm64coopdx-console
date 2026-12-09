/* The console's link to the computer that relays its packets to the other consoles (its network,
 * n64/src/net.c): datagrams, in order, none lost but when a ring is full. In Ares it's a mailbox in RAM
 * that the relay reads and writes through Ares's debugger (n64/src/link_ares.c, n64/tools/relay.py). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>

/* What the computer has this console do: nothing (no computer, so a game of its own), host a game, or
 * join one. */
enum LinkRole { LINK_ROLE_NONE, LINK_ROLE_HOST, LINK_ROLE_JOIN };

void link_init(void);
enum LinkRole link_role(void);
/* false when the outgoing ring has no room for it */
bool link_send(const u8 *data, u16 length);
/* The next datagram's length, 0 when none: its bytes in data, up to max (a longer one's are cut off). */
u16 link_recv(u8 *data, u16 max);
