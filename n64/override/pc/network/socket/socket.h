/* The console version of src/pc/network/socket/socket.h: the console has no sockets (its link is the
 * cart's USB, milestone 2), only the declarations other headers refer to. */
#pragma once
#include "pc/network/network.h"
typedef int SOCKET;
extern struct NetworkSystem gNetworkSystemSocket;
extern char gGetHostName[];
SOCKET socket_initialize(void);
void socket_shutdown(SOCKET socket);
