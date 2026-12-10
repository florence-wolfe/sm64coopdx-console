/* The console's lobby, its menus (n64/src/lobby.c): what vanilla's title screen and file select call. */
#ifndef N64_LOBBY_H
#define N64_LOBBY_H

#include <ultra64.h>
#include "types.h"

enum LobbyPress { LOBBY_PRESS_CLICK, LOBBY_PRESS_COIN_MODE, LOBBY_PRESS_START, LOBBY_PRESS_NONE = 0xFF };

bool n64_lobby_watching(void);
bool n64_lobby_in_menus(void);
bool n64_lobby_in_file_select(void);
bool n64_lobby_host_in_game(void);     /* a player's: the host in a game, as its last screen message had it */
s32 n64_lobby_title(s32 ret);
OSContPad *n64_lobby_head_pad(OSContPad *own);
void n64_lobby_return_to_menus(void);
void n64_lobby_file_select_start(void);
void n64_lobby_file_select_press(bool coinMode, s16 x, s16 y);
u8 n64_lobby_file_select_frame(f32 *cursor, s16 *x, s16 *y, bool canClick);
s16 n64_lobby_file_selected(s16 file);

#endif
