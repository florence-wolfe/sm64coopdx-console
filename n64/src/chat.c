/* What the console's player types in the app (netplay/app's window, over the link: n64/src/net.c), done as coopdx's chat box does it
 * (src/pc/djui/djui_chat_box.c): a command, a mod's or coopdx's own, run on this console; anything else said to everyone in the
 * game. What the chat has, theirs too, shows in popups and in the app (n64/src/djui_n64.c). This code, coopdx's commands'
 * and its messages' is paged in from the cartridge (n64/sm64.ld). */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include "sm64.h"
#include "pc/chat_commands.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_chat_message.h"
#include "pc/network/network.h"

void n64_chat_typed(char *line) {
    extern bool gN64ChatForApp; /* n64/src/djui_n64.c */
    if (line[0] != '/') {
        if (gNetworkPlayerLocal == NULL) { return; } /* (joining a game) */
        djui_chat_message_create_from(gNetworkPlayerLocal->globalIndex, line);
        network_send_chat(line, gNetworkPlayerLocal->globalIndex);
    } else if (strcmp(line, "/help") == 0 || strcmp(line, "/?") == 0 || strcmp(line, "/") == 0) {
        gN64ChatForApp = true; /* a line for each command there is */
        display_chat_commands();
        gN64ChatForApp = false;
    } else if (!exec_chat_command(line)) {
        char unknown[96];
        snprintf(unknown, sizeof(unknown), "%s (/help)", DLANG(CHAT, UNRECOGNIZED));
        djui_chat_message_create(unknown);
    }
}
