/* Hide & Seek (n64/src/mods/hide_and_seek.c): what the game, the lobby and the tests ask of it. */
#pragma once
#include <stdbool.h>
#include "types.h"

/* the round's (the Lua's gameState): the waiting room, everyone to the stage, the hiders off (the starting
 * seekers held), the round, its result */
enum HideSeekState { STATE_INACTIVE, STATE_PREPARING, STATE_DISPERSE, STATE_ACTIVE, STATE_RESULTS };
/* a player's (the Lua's role, 1, 2, 3, 0 and -1): a zeroed table is everyone hiding, as the Lua starts */
enum HideSeekRole { ROLE_HIDER, ROLE_SEEKER, ROLE_WING_SEEKER /* a seeker with a wing cap */, ROLE_DEAD /* out:
                    elimination */, ROLE_IDLE /* sitting out */ };

/* the host's settings, each a choice's place in its list (hide_and_seek.c's panels), kept in its save */
enum HideSeekAutohost { AUTOHOST_OFF, AUTOHOST_FULL_GAME, AUTOHOST_REGIONS, AUTOHOST_SINGLE_LEVEL, AUTOHOST_RANDOM };
enum HideSeekRoundTime { TIME_LESS, TIME_NORMAL, TIME_MORE, TIME_UNLIMITED };
enum HideSeekExits { EXITS_NONE, EXITS_1, EXITS_2, EXITS_3, EXITS_30_S, EXITS_60_S, EXITS_120_S };
enum HideSeekTagType { TAG_ATTACK, TAG_TOUCH, TAG_HYBRID, TAG_FRIENDLY_FIRE };
enum HideSeekSeekerCaps { CAPS_NONE, CAPS_STARTERS, CAPS_ALL };
struct HideSeekSettings {
    u8 autohost;
    u8 elimination, lastHider;
    u8 splitUpTime;     /* in 5 seconds (0 to 300 s) */
    u8 roundTime, exits;
    u8 playerList, wingCaps, shells, cannons, bljs, afkDetection;
    u8 tagType, seekerCaps, courseList;
    u8 startingSeekers; /* 0: the host's own choice of each (Custom), STARTING_SCALED, else that many at random */
};
#define STARTING_SCALED 8 /* the Lua's Scaled: one starting seeker, two with more than four players */

/* what the host tells everyone, in order: a splash (a), or a line about players (a, b: global indices) */
enum HideSeekEventKind { EVENT_SPLASH, EVENT_TAGGED, EVENT_DIED, EVENT_STALL_INVINCIBILITY, EVENT_STALL_WARPS,
                         EVENT_FORCED, EVENT_STOPPED, EVENT_RESPAWN /* a's console back to the start */ };
enum HideSeekSplash { SPLASH_HIDE, SPLASH_BEGIN, SPLASH_HIDERS_WIN, SPLASH_SEEKERS_WIN, SPLASH_FORFEIT,
                      SPLASH_WINS /* b's name: the last hider */ };
struct HideSeekEvent {
    u8 kind, a, b;
};
#define HIDE_SEEK_EVENTS 8 /* a power of two: the ring's place for each is its number's remainder, wrapping */

/* the game, the host's (its shared values: the Lua's gGlobalSyncTable and gPlayerSyncTable) */
struct HideSeekShared {
    u8 valid;                   /* the host's: a player's copy is its once one has come */
    u8 state;                   /* enum HideSeekState */
    u16 timer;                  /* seconds */
    u8 stage;                   /* hide_and_seek.c's sStages */
    u8 round;                   /* new with each start: a player's message is for the round it was sent in */
    u8 roles[MAX_PLAYERS];      /* by global index (enum HideSeekRole) */
    struct HideSeekSettings settings;
    u8 events;                  /* how many there have been, wrapping */
    struct HideSeekEvent ring[HIDE_SEEK_EVENTS];
};

const struct HideSeekShared *n64_hide_and_seek_shared(void);
/* in a Hide & Seek game: players going in and out of courses aren't a player list's popups (network_player.c),
 * which would give hiders away */
bool n64_hide_and_seek_playing(void);
/* the splash shown now (tests'), or NULL */
const char *n64_hide_and_seek_splash(void);
/* the game's start (n64/src/lobby.c), before the castle's load reads the save and the settings */
void n64_hide_and_seek_game_begin(void);
/* a round on a level's stage, now, on the host (tests') */
void n64_hide_and_seek_start_level(s16 level);
/* whether the save in use is the mod's, in memory: what a player who joins gets is the one under it (n64/src/hack_save.c) */
bool n64_hide_and_seek_save(void);
/* the settings the mod sets over the game's while it's on, as they'd be without it (n64/src/host_settings.c) */
struct HostSettings;
void n64_hide_and_seek_settings_beneath(struct HostSettings *s);
