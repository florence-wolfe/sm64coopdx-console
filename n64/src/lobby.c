/* The console's lobby: vanilla's title screen and file select (levels/entry.c), which a game's host uses as
 * it would alone and its players watch. The host sends its screen, its file select's cursor, and each press
 * the file select took (a click where the cursor was, or the score's coin mode), with the frames since the
 * one before; a player's menus follow: Start on the title once the host is in its file select, and each
 * press once as many frames have gone by since the one before, so that the buttons' animations, which take
 * a click only once they're done, are as far along as the host's were. The file the host picks comes with
 * the host's save, which the players start on, whatever their menus did. A player's own presses do nothing
 * there. One who joins a host already playing goes through its menus to the host's file; one joining a
 * host in its menus starts on the file select's first screen, with the host's cursor.
 * On the title, the host also sends its controller and the Mario head's hand's place each frame: a player's
 * head gets the host's controller, its hand put where the host's is, so everyone sees the host's hand
 * stretching Mario.
 * In the menus, a player's location is the "Main Menu" (src/game/level_info.c). */
#include <ultra64.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "level_table.h"
#include "course_table.h"
#include "dialog_ids.h"
#include "game/area.h"
#include "game/hardcoded.h"
#include "game/ingame_menu.h"
#include "game/level_update.h"
#include "game/save_file.h"
#include "goddard/gd_main.h"
#undef printf /* gd_main.h's: Goddard's own, which logs nothing */
#include "mods/horse.h"
#include "mods/hide_and_seek.h"
#include "pc/debuglog.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/packets/packet.h"
#include "lobby.h"

enum LobbyScreen { LOBBY_UNKNOWN, LOBBY_TITLE, LOBBY_FILE_SELECT, LOBBY_GAME };
enum LobbyMessage {
    MSG_ASK,    /* player to host, once joined: its screen */
    MSG_SCREEN, /* host to players: its screen, file and next press's number */
    MSG_CURSOR, /* host to players, each file select frame: its cursor */
    MSG_PRESS,  /* host to players: a press its file select took */
    MSG_HAND,   /* host to players, each title frame: its controller, and the Mario head's hand's place */
    MSG_RETURN, /* host to players: back to the menus, from a game */
};

struct Press {
    u16 seq;
    u16 wait; /* the host's frames since the press before, or since its file select started (first) */
    u8 type, first, valid;
    s16 x, y, file;
};

#define QUEUE 16
static u8 sScreen = LOBBY_GAME; /* this console's: a test build that skips the menus is in the game */

/* the host's */
static u16 sNextSeq;
static u16 sFramesSincePress;
static bool sFirstInSession;

/* a player's */
static bool sAsked;
static u8 sHostScreen;
static s16 sHostFile;
static u16 sExpectSeq;
static struct Press sQueue[QUEUE];
static u8 sStartSave[512];
static s16 sHostCursor[2];
static bool sHostCursorKnown;
static u16 sFramesSinceApplied;
static bool sAppliedInSession;
static s16 sStartFile;
static OSContPad sHostPad;
static s32 sHostHand[2];
static bool sHostHandKnown;

extern u8 *gOverrideEeprom;            /* a joined game's save, the host's (n64/src/net.c) */
static void return_to_menus(void);
extern s16 gChangeLevel;               /* src/game/level_update.c */
extern struct SaveBuffer gSaveBuffer;  /* src/game/save_file.c */

/* watching the host's menus: in someone else's game */
bool n64_lobby_watching(void) {
    return gNetworkType == NT_CLIENT;
}

bool n64_lobby_in_menus(void) {
    return sScreen != LOBBY_GAME;
}

/* a player's: the host in a game, as its last screen message had it */
bool n64_lobby_host_in_game(void) {
    return n64_lobby_watching() && sHostScreen == LOBBY_GAME;
}

bool n64_lobby_in_file_select(void) {
    return sScreen == LOBBY_FILE_SELECT;
}

static void send_screen(u8 localIndex) {
    struct Packet p = { 0 };
    u8 message = MSG_SCREEN;
    packet_init(&p, PACKET_N64_LOBBY, true, PLMT_NONE);
    packet_write(&p, &message, sizeof(u8));
    packet_write(&p, &sScreen, sizeof(u8));
    packet_write(&p, &gCurrSaveFileNum, sizeof(s16));
    packet_write(&p, &sNextSeq, sizeof(u16));
    if (localIndex == 0) {
        network_send(&p);
    } else {
        network_send_to(localIndex, &p);
    }
}

static void set_screen(u8 screen) {
    if (sScreen == screen) { return; }
    if (sScreen == LOBBY_GAME) { n64_horse_end(); } /* a HORSE game's save goes with it */
    sScreen = screen;
    if (gNetworkType == NT_SERVER && network_player_any_connected()) { send_screen(0); }
}

static void send_press(u8 type, s16 x, s16 y, s16 file) {
    if (gNetworkType != NT_SERVER || !network_player_any_connected()) {
        sFramesSincePress = 0;
        sFirstInSession = FALSE;
        return;
    }
    struct Packet p = { 0 };
    u8 message = MSG_PRESS;
    u8 first = sFirstInSession;
    packet_init(&p, PACKET_N64_LOBBY, true, PLMT_NONE);
    packet_write(&p, &message, sizeof(u8));
    packet_write(&p, &sNextSeq, sizeof(u16));
    packet_write(&p, &sFramesSincePress, sizeof(u16));
    packet_write(&p, &type, sizeof(u8));
    packet_write(&p, &first, sizeof(u8));
    packet_write(&p, &x, sizeof(s16));
    packet_write(&p, &y, sizeof(s16));
    packet_write(&p, &file, sizeof(s16));
    if (type == LOBBY_PRESS_START) {
        /* the save the players start on: the host's, as its file select left it (copied, erased) */
        u8 *save = (u8 *) &gSaveBuffer;
        STATIC_ASSERT(sizeof(gSaveBuffer) == sizeof(sStartSave), "the save is the EEPROM's 512 bytes");
        packet_write(&p, save, sizeof(sStartSave));
    }
    network_send(&p);
    sNextSeq++;
    sFramesSincePress = 0;
    sFirstInSession = FALSE;
}

void network_receive_n64_lobby(struct Packet *p) {
    u8 message;
    packet_read(p, &message, sizeof(u8));
    if (message == MSG_ASK) {
        if (gNetworkType == NT_SERVER) { send_screen(p->localIndex); }
        return;
    }
    if (gNetworkType != NT_CLIENT) { return; }
    if (message == MSG_SCREEN) {
        u8 screen;
        u16 nextSeq;
        packet_read(p, &screen, sizeof(u8));
        packet_read(p, &sHostFile, sizeof(s16));
        packet_read(p, &nextSeq, sizeof(u16));
        if (sHostScreen == LOBBY_UNKNOWN) { sExpectSeq = nextSeq; } /* the presses before it aren't for it */
        /* a host's start in its file select is a press, in order with the others, not this */
        if (screen != LOBBY_GAME || sHostScreen == LOBBY_UNKNOWN) { sHostScreen = screen; }
    } else if (message == MSG_CURSOR) {
        packet_read(p, &sHostCursor[0], sizeof(s16));
        packet_read(p, &sHostCursor[1], sizeof(s16));
        sHostCursorKnown = TRUE;
    } else if (message == MSG_RETURN) {
        /* the host's on its way to the title: a player's title waits there for its next screen, even if it
         * gets there before the host's word that it has */
        sHostScreen = LOBBY_TITLE;
        printf("lobby: the host's Return to Menu%s\n", sScreen == LOBBY_GAME ? "" : ", not in a game");
        if (sScreen == LOBBY_GAME) { return_to_menus(); }
    } else if (message == MSG_HAND) {
        packet_read(p, &sHostPad.button, sizeof(u16));
        packet_read(p, &sHostPad.stick_x, sizeof(s8));
        packet_read(p, &sHostPad.stick_y, sizeof(s8));
        packet_read(p, &sHostHand[0], sizeof(s32));
        packet_read(p, &sHostHand[1], sizeof(s32));
        sHostHandKnown = TRUE;
    } else if (message == MSG_PRESS) {
        struct Press press = { 0 };
        packet_read(p, &press.seq, sizeof(u16));
        packet_read(p, &press.wait, sizeof(u16));
        packet_read(p, &press.type, sizeof(u8));
        packet_read(p, &press.first, sizeof(u8));
        packet_read(p, &press.x, sizeof(s16));
        packet_read(p, &press.y, sizeof(s16));
        packet_read(p, &press.file, sizeof(s16));
        if (press.type == LOBBY_PRESS_START) { packet_read(p, sStartSave, 512); }
        if (sHostScreen == LOBBY_UNKNOWN) { return; } /* before its answer: it'll say where it is */
        s16 ahead = (s16) (press.seq - sExpectSeq);
        if (ahead < 0 || ahead >= QUEUE) { return; }
        press.valid = TRUE;
        sQueue[press.seq % QUEUE] = press;
        if (sHostScreen == LOBBY_TITLE) { sHostScreen = LOBBY_FILE_SELECT; }
    }
}

/* Each frame, before the game's (n64/src/net.c): a player's question once joined, and, in the menus, the
 * menus' location. */
void n64_lobby_update(void) {
    if (gNetworkType != NT_CLIENT) {
        sAsked = FALSE;
        sHostScreen = LOBBY_UNKNOWN;
        sHostCursorKnown = FALSE;
        sHostHandKnown = FALSE;
        memset(sQueue, 0, sizeof(sQueue));
    } else if (!sAsked && gNetworkPlayerLocal != NULL && gNetworkPlayerServer != NULL) {
        struct Packet p = { 0 };
        u8 message = MSG_ASK;
        packet_init(&p, PACKET_N64_LOBBY, true, PLMT_NONE);
        packet_write(&p, &message, sizeof(u8));
        network_send_to(gNetworkPlayerServer->localIndex, &p);
        sAsked = TRUE;
    }
    if (sScreen != LOBBY_GAME && gNetworkPlayerLocal != NULL && gNetworkPlayerLocal->currLevelNum != LEVEL_NONE) {
        network_player_update_course_level(gNetworkPlayerLocal, COURSE_NONE, 0, LEVEL_NONE, 0);
    }
}

/* The boot's choice of the menus (n64/src/n64_main.c): in them from the start, before the splash's first
 * update. */
void n64_lobby_menus_begin(void) {
    set_screen(LOBBY_TITLE);
}

/* The title screen's update (src/menu/level_select_menu.c), each frame: a player's goes on to the file
 * select once the host's is there (its own Start does nothing). */
s32 n64_lobby_title(s32 ret) {
    if (!n64_lobby_watching()) {
        /* leaving for the file select: its players' transitions start with its own */
        set_screen(ret == 100 ? LOBBY_FILE_SELECT : LOBBY_TITLE);
        return ret;
    }
    set_screen(LOBBY_TITLE);
    return sHostScreen == LOBBY_FILE_SELECT || sHostScreen == LOBBY_GAME ? 100 : 0;
}

/* From a game back to the title (levels/scripts.c's -2: the Mario head, as a game over's): the game's pause
 * menu closed as when it leaves a course (src/game/ingame_menu.c), a dialog too. */
static void return_to_menus(void) {
    extern s32 gDialogID; /* src/game/ingame_menu.c */
    level_set_transition(0, NULL);
    gDialogBoxState = 0; /* ingame_menu.c's DIALOG_STATE_OPENING */
    gMenuMode = -1;
    gDialogID = DIALOG_NONE;
    fade_into_special_warp(SPECIAL_WARP_GODDARD, 0);
}

/* The host's pause menu's "Return to Menu" (n64/src/djui_panels.c): the room back to the menus, its players
 * following. */
void n64_lobby_return_to_menus(void) {
    if (n64_lobby_watching() || sScreen != LOBBY_GAME) { return; }
    if (gNetworkType == NT_SERVER && network_player_any_connected()) {
        struct Packet p = { 0 };
        u8 message = MSG_RETURN;
        packet_init(&p, PACKET_N64_LOBBY, true, PLMT_NONE);
        packet_write(&p, &message, sizeof(u8));
        network_send(&p);
    }
    return_to_menus();
}

/* The Mario head's controller, each title frame (src/game/mario_misc.c): the host's own, which it sends with
 * its hand's place; a player's, the host's, its hand put where the host's is (it moves on from there with the
 * host's stick, so it never strays further than a frame's). */
OSContPad *n64_lobby_head_pad(OSContPad *own) {
    if (!n64_lobby_watching()) {
        if (gNetworkType == NT_SERVER && network_player_any_connected()) {
            struct Packet p = { 0 };
            u8 message = MSG_HAND;
            packet_init(&p, PACKET_N64_LOBBY, false, PLMT_NONE);
            packet_write(&p, &message, sizeof(u8));
            packet_write(&p, &own->button, sizeof(u16));
            packet_write(&p, &own->stick_x, sizeof(s8));
            packet_write(&p, &own->stick_y, sizeof(s8));
            packet_write(&p, &gGdCtrl.csrX, sizeof(s32));
            packet_write(&p, &gGdCtrl.csrY, sizeof(s32));
            network_send(&p);
        }
        return own;
    }
    if (!sHostHandKnown) {
        static OSContPad sNone;
        return &sNone;
    }
    gGdCtrl.csrX = sHostHand[0];
    gGdCtrl.csrY = sHostHand[1];
    return &sHostPad;
}

/* The file select's start (src/menu/file_select.c). */
void n64_lobby_file_select_start(void) {
    set_screen(LOBBY_FILE_SELECT);
    sFramesSincePress = 0;
    sFirstInSession = TRUE;
    sFramesSinceApplied = 0;
    sAppliedInSession = FALSE;
    sStartFile = 0;
}

/* A press the host's file select took, where its cursor was (src/menu/file_select.c). */
void n64_lobby_file_select_press(bool coinMode, s16 x, s16 y) {
    send_press(coinMode ? LOBBY_PRESS_COIN_MODE : LOBBY_PRESS_CLICK, x, y, 0);
}

/* Each file select frame, with its cursor (src/menu/file_select.c): the host sends its cursor; a player
 * gets the host's, and the press due, if any (its type, or LOBBY_PRESS_NONE). */
u8 n64_lobby_file_select_frame(f32 *cursor, s16 *x, s16 *y, bool canClick) {
    if (!n64_lobby_watching()) {
        sFramesSincePress++;
        if (gNetworkType == NT_SERVER && network_player_any_connected()) {
            struct Packet p = { 0 };
            u8 message = MSG_CURSOR;
            packet_init(&p, PACKET_N64_LOBBY, false, PLMT_NONE);
            s16 x = cursor[0], y = cursor[1];
            packet_write(&p, &message, sizeof(u8));
            packet_write(&p, &x, sizeof(s16));
            packet_write(&p, &y, sizeof(s16));
            network_send(&p);
        }
        return LOBBY_PRESS_NONE;
    }
    sFramesSinceApplied++;
    if (sHostCursorKnown) {
        cursor[0] = sHostCursor[0];
        cursor[1] = sHostCursor[1];
    }
    struct Press *press = &sQueue[sExpectSeq % QUEUE];
    if (!press->valid || press->seq != sExpectSeq || sStartFile != 0) { return LOBBY_PRESS_NONE; }
    /* at the host's pace: after as many frames as the host had since the one before (or since its file
     * select started), if this one had it too; one just joined takes its first at once */
    bool paced = press->first || sAppliedInSession;
    if (paced && sFramesSinceApplied < press->wait) { return LOBBY_PRESS_NONE; }
    if (press->type != LOBBY_PRESS_START && !canClick) { return LOBBY_PRESS_NONE; }
    press->valid = FALSE;
    sExpectSeq++;
    sFramesSinceApplied = 0;
    sAppliedInSession = TRUE;
    *x = press->x;
    *y = press->y;
    if (press->type == LOBBY_PRESS_START) { sStartFile = press->file; }
    return press->type;
}

/* The file select's result (src/menu/file_select.c), each frame: on the host, the file it picked, sent with
 * its save; on a player, the host's pick, once its press is due (or the host's file, if it was playing
 * when this one joined), and the host's save with it. */
s16 n64_lobby_file_selected(s16 file) {
    if (!n64_lobby_watching()) {
        if (file == N64_HORSE_FILE) { n64_horse_begin(); } /* its save, the one the start sends */
        if (file != 0) { send_press(LOBBY_PRESS_START, 0, 0, file); }
        return file == N64_HORSE_FILE ? 1 : file;
    }
    if (sStartFile != 0) {
        file = sStartFile;
        if (file == N64_HORSE_FILE) { /* a HORSE game, in file A's place */
            n64_horse_begin();
            file = 1;
        }
        if (gOverrideEeprom != NULL) {
            memcpy(gOverrideEeprom, sStartSave, sizeof(sStartSave));
            save_file_load_all(TRUE);
        }
    } else if (sHostScreen == LOBBY_GAME) {
        file = sHostFile;
    } else {
        return 0;
    }
    sHostScreen = LOBBY_GAME;
    return file;
}

/* The game's start (levels/scripts.c's level_main_scripts_entry, before its models and Mario, set up in
 * the same frame): out of the menus, with no level change waiting (a join's): the game starts in the castle
 * grounds, where it would go, or where a mod's Lua has a game start (a ROM hack's hub), as a PC's host does; Hide &
 * Seek's save and settings in place before its load reads them (its intro). The script's register is the level to start. */
s32 lvl_n64_game_begin(UNUSED s16 arg, s32 level) {
    if (sScreen != LOBBY_GAME) {
        sScreen = LOBBY_GAME;
        gChangeLevel = -1;
    }
    n64_hide_and_seek_game_begin();
    return level == LEVEL_CASTLE_GROUNDS ? (s32) gLevelValues.entryLevel : level;
}
