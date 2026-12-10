/* HORSE (n64/src/mods/horse.c): what the file select and the lobby ask of it. */
#pragma once
#include <stdbool.h>
#include "types.h"
#include "game/save_file.h"

/* The file the file select's HORSE button starts, as the lobby passes it on (n64/src/lobby.c): a HORSE game,
 * played in file A's place on a save of its own. */
#define N64_HORSE_FILE (NUM_SAVE_FILES + 1)

#define WORD_MAX 8

enum HorsePhase { PHASE_NONE, PHASE_PICK, PHASE_RUN, PHASE_OVER };
/* a run's: everyone out of its course (it loads fresh), everyone into it, its star's dance or the runner's
 * death, everyone out again */
enum HorseStage { STAGE_WAIT, STAGE_GO, STAGE_END, STAGE_LEAVE };

/* the game, the host's (its shared values) */
struct HorseShared {
    char word[WORD_MAX];       /* A to Z, not terminated at full length */
    u8 phase;
    u8 stage;                  /* a run's */
    u8 setup;                  /* the host's setup open, in its file select */
    u8 turn;                   /* new with each pick and run, so a message is for the one it was sent in */
    u8 in;                     /* the players in the game, a bit each by global index */
    u8 setter, runner, winner; /* global indices */
    u8 course, star;           /* the star: its course, and 0-5 an act's, 6 the 100 coins' */
    u8 act, setting;           /* the act the course loads as (1-6), and its setting (horse.c's sCourseSettings) */
    u8 pickCourse, pickStar, pickAct, pickSetting; /* the setter's choice so far, which every pick panel shows */
    u8 letters[MAX_PLAYERS];   /* by global index */
    u8 ran;                    /* the round's runners so far */
    u8 best;                   /* the round's fastest so far: the next setter */
    u8 results;                /* the runs over so far: a new one's message shows a while */
    u8 lastRunner, lastOk;     /* the last run, for its message */
    u8 runTiming;              /* the runner's run timed so far (runTime, sent every half second) */
    u16 runTime;
    u16 setTime, bestTime, lastTime; /* frames */
};

const struct HorseShared *n64_horse_shared(void);
/* in a HORSE game: its players' moves between courses aren't a player list's popups (network_player.c) */
bool n64_horse_playing(void);
/* this console's run's time so far, in frames, or -1 when it isn't timing one */
s32 n64_horse_run_time(void);

/* the host's word: A to Z, not terminated at its full length (8) */
const char *n64_horse_word(void);
bool n64_horse_button(void);
void n64_horse_setup(void);
void n64_horse_begin(void);
void n64_horse_end(void);
