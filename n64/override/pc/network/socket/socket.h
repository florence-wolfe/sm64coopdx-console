/* The console version of src/pc/network/socket/socket.h: the console has no sockets, only the
 * declarations other headers refer to. Its link to the computer that relays its packets stands in for
 * coopdx's socket system (n64/src/net.c), which coopdx's network picks by default and to reconnect. */
#pragma once
#include "pc/network/network.h"
typedef int SOCKET;
#define SOCKET_ERROR (-1)
extern struct NetworkSystem gNetworkSystemSocket;
extern char gGetHostName[];
SOCKET socket_initialize(void);
void socket_shutdown(SOCKET socket);
