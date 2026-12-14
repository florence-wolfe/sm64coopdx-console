/* HORSE (n64/src/mods/horse.c): what the file select and the lobby ask of it. */
#pragma once
#include <stdbool.h>
#include "types.h"
#include "course_table.h"
#include "game/save_file.h"

/* The file the file select's HORSE button starts, as the lobby passes it on (n64/src/lobby.c): a HORSE game,
 * played in file A's place on a save of its own. */
#define N64_HORSE_FILE (NUM_SAVE_FILES + 1)

#define WORD_MAX 8
#define HORSE_COURSES COURSE_SA /* the 15 courses, the Bowser courses and the secret ones */
#define STAR_100_COINS 6
#define STAR_ROUTE 7            /* a Bowser course's route: to its pipe, without the star */

enum HorsePhase { PHASE_NONE, PHASE_PICK, PHASE_RUN, PHASE_OVER, PHASE_VOTE /* on the warm-up's star */ };
/* a run's: everyone out of its course (it loads fresh), its runner getting ready (its Start), everyone into
 * it, its star's dance or the runner's death, everyone out again */
enum HorseStage { STAGE_WAIT, STAGE_READY, STAGE_GO, STAGE_END, STAGE_LEAVE };
/* When a run's time stops (Usamune ROM's): GrabX, at the star's grab, then the time's the landing's (the dance's
 * start, the camera's cut) once that comes; Grab, at the grab; XCam, at the landing. A star grabbed on the
 * ground or in water lands as it's grabbed. */
enum HorseTimerStop { TIMER_GRABX, TIMER_GRAB, TIMER_XCAM };
/* A star's DATA (Usamune ROM's), set on HORSE's save before each run of it: its course's cannons, and the caps'
 * switches. Normal is the save's own, as it's made (the 15 courses' cannons open, the switches pressed). */
enum HorseCannon { CANNON_NORMAL, CANNON_CLOSE, CANNON_OPEN };
enum HorseCap { CAP_NORMAL, CAP_ON, CAP_OFF };

/* the game, the host's (its shared values) */
struct HorseShared {
    char word[WORD_MAX];       /* A to Z, not terminated at full length */
    u8 phase;
    u8 stage;                  /* a run's */
    u8 setup;                  /* the host's setup open, in its file select */
    u8 turn;                   /* new with each pick and run, so a message is for the one it was sent in */
    u8 in;                     /* the players in the game, a bit each by global index */
    u8 setter, runner, winner; /* global indices */
    u8 course, star;           /* the star: its course, and its star's (STAR_ROUTE: to the pipe, no star) */
    u8 act, setting;           /* the act the course loads as (1-6), and its setting (horse.c's sCourseSettings) */
    u8 then;                   /* after the 100 coins' star, another (1 + its star), or none (0) */
    u8 retries;                /* the star's: the runs again each runner has, on missing it */
    u8 cannon, cap;            /* the star's DATA (enum HorseCannon, enum HorseCap) */
    u8 pickCourse, pickStar, pickAct, pickSetting, pickThen; /* the setter's choice so far, which every pick
                                                                  panel shows */
    u8 pickRetries, pickCannon, pickCap;
    u8 retriesLeft;            /* the runner's, on this star */
    u8 lastRetry;              /* the last run missed with a retry left: its runner's next run is that retry
                                  (the first is 1), and no letter; else 0 */
    u8 timerStop;              /* the host's setting (enum HorseTimerStop) */
    u8 letters[MAX_PLAYERS];   /* by global index */
    u8 ran;                    /* the round's runners so far */
    u8 best;                   /* the round's fastest so far: the next setter */
    u8 results;                /* the runs over so far: a new one's message shows a while */
    u8 lastRunner, lastOk;     /* the last run, for its message */
    u8 runTiming;              /* the runner's run timed so far (runTime, sent every half second) */
    u8 runPaused;              /* the runner's game paused (its clock stopped): the others' notice */
    u8 runStopped;             /* GrabX: the runner's star grabbed in the air, runTime the grab's until it lands */
    u8 runArea, runNode;       /* the runner's last warp in its course: its area and the node it came in by (0: none
                                  yet), for its watchers to follow */
    u16 runTime;
    u16 setTime, bestTime, lastTime; /* frames */
    u8 warmup;                 /* the warm-up: its star voted on (PHASE_VOTE), then everyone's run of it */
    u8 accepts, vetoes;        /* the votes on the warm-up's star, a bit each by global index */
    u16 warmTimes[MAX_PLAYERS]; /* the warm-up's runs' times (WARM_NONE: not got) */
};
#define WARM_NONE 0xFFFF

const struct HorseShared *n64_horse_shared(void);
/* in a HORSE game: its players' moves between courses aren't a player list's popups (network_player.c) */
bool n64_horse_playing(void);
/* this console's run's time so far, in frames, or -1 when it isn't timing one */
s32 n64_horse_run_time(void);
/* the run's time a console shows: the runner's last sent, counted on (frames; tests') */
s32 n64_horse_shown_time(void);
/* this console's run has a retry left: leaving its course is that retry (the pause menu's Exit Course, named so) */
bool n64_horse_can_retry(void);
/* a run of a course's first star by the host, now (tests') */
void n64_horse_test_run(u8 course);
/* a player's run back at its ready, as an older value of the host's would have it (tests') */
void n64_horse_test_stale(void);

/* the host's word: A to Z, not terminated at its full length (8) */
const char *n64_horse_word(void);
bool n64_horse_button(void);
void n64_horse_setup(void);
void n64_horse_begin(void);
void n64_horse_end(void);
