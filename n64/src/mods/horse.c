/* HORSE, the basketball game with a star's time as the shot (sm64-splitscreen-online's, for a room's
 * players): the setter picks a star and gets it in a time, then each other player runs it in turn; one slower,
 * or who doesn't get it, earns a letter of the word, and the round's fastest sets the next star. The word's
 * letters (MARIO's five unless the host picks another word) put a player out; the last one in wins.
 * With the mod on, the file select's sound button is HORSE's, which takes the room into a game on a save of
 * its own, in file A's place in memory only (120 stars, every cap switch pressed, every door open: no course
 * intros nor most dialogs), dropped when the room is back in the menus. The game is the host's: it keeps the turns (its shared values), the setter's pick and
 * each run's result come to it as messages. A run goes straight into the star's act (no act selector) and
 * is timed from when the course has loaded to the star's grab, or to Mario's landing with it (the host's
 * setup's timer stop, Usamune ROM's: GrabX, Grab or XCam); another star, a death or leaving the course fails
 * it. A star can be picked with retries: a runner who misses it (fails, or is slower than the setter) runs it
 * again, that many times, before the letter; and with DATA, its course's cannons and the caps' switches set
 * for its runs. Everyone sees the setter's pick panel, and watches the runs: a run's course loads fresh for it (its
 * star a new one), so once it's empty everyone goes into it at once, the others hidden, out of the objects'
 * way, their cameras on the runner, and everyone comes out together once the star's dance (or the runner's
 * death) is over; between runs everyone's in the castle and its grounds. The players' letters are in the
 * player list's description column. So far the turn order is the players', the host first. */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include "sm64.h"
#include "course_table.h"
#include "level_table.h"
#include "engine/math_util.h"
#include "engine/surface_collision.h"
#include "game/area.h"
#include "game/camera.h"
#include "game/hardcoded.h"
#include "game/interaction.h"
#include "game/mario.h"
#include "game/moving_texture.h"
#include "engine/behavior_script.h"
#include "game/object_helpers.h"
#include "game/object_list_processor.h"
#include "game/level_info.h"
#include "game/level_update.h"
#include "game/ingame_menu.h"
#include "game/print.h"
#include "game/rumble_init.h"
#include "game/save_file.h"
#include "game/segment2.h"
#include "game/sound_init.h"
#include "menu/file_select.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_hud_utils.h"
#include "pc/djui/djui_panel.h"
#include "pc/djui/djui_panel_menu.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "n64/src/host_settings.h"
#include "n64/src/lobby.h"
#include "n64/src/mods.h"
#include "horse.h"

#define OVER_FRAMES 90      /* the winner's message (three seconds), before the room goes back to the menus */
#define MESSAGE_FRAMES 120  /* a run's result's message */

enum Message { MSG_CHOICE, MSG_PICK, MSG_RESULT, MSG_DONE, MSG_TIME, MSG_READY, MSG_AREA, MSG_VOTE, MSG_PAUSE,
               MSG_GRAB };
#define TIME_FRAMES 15 /* how often a runner sends its time, for the others' timers */
#define RETRIES_MAX 9

/* the host's setup, in its save: its word, and when a run's time stops (enum HorseTimerStop) */
static struct {
    char word[WORD_MAX];
    u8 timerStop;
} sStorage = { "MARIO", TIMER_GRABX };
static struct HorseShared sShared; /* the host's, for everyone */

extern u8 *gOverrideEeprom;           /* the save in use when it isn't the console's own (n64/src/net.c) */
extern struct SaveBuffer gSaveBuffer; /* src/game/save_file.c */
void set_room_override(s16 room);    /* src/game/object_helpers.c's, in no header */

static u8 me(void) {
    return gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
}

static const char *name_of(u8 globalIndex) {
    struct NetworkPlayer *np = network_player_from_global_index(globalIndex);
    return np != NULL ? np->name : "?";
}

static bool is_in(u8 globalIndex) {
    return (sShared.in >> globalIndex) & 1;
}

static u8 word_length(void) {
    u8 n = 0;
    while (n < WORD_MAX && sShared.word[n] != '\0') { n++; }
    return n;
}

/* a time in frames, in seconds */
static void format_time(char *out, size_t size, u16 frames) {
    u32 centis = (u32) frames * 100 / 30;
    snprintf(out, size, "%u.%02u", (unsigned) (centis / 100), (unsigned) (centis % 100));
}

/* a time in frames, as the game's timers show it: 0'12"34 */
static void format_hud_time(char *out, size_t size, u16 frames) {
    u32 centis = (u32) frames * 100 / 30;
    snprintf(out, size, "%u'%02u\"%02u", (unsigned) (centis / 6000), (unsigned) (centis / 100 % 60),
             (unsigned) (centis % 100));
}

/* A course's stars, as the pick panel offers them, by its kind (as sm64-splitscreen-online's): a main
 * course's six and its 100 coins; a Bowser course's red coins, or its route, to its pipe, without them;
 * PSS's box and its under-21-seconds star (gLevelValues.pssSlideStarIndex); a secret one's red coins. */
enum StarKind { KIND_MAIN, KIND_BOWSER, KIND_PSS, KIND_RED_COINS, KINDS };
static const struct {
    u8 count;
    u8 stars[7];
    char *names[7];
} sKinds[KINDS] = {
    { 7, { 0, 1, 2, 3, 4, 5, STAR_100_COINS }, { "1", "2", "3", "4", "5", "6", "100 Coins" } },
    { 2, { 0, STAR_ROUTE }, { "Red Coins", "Route" } },
    { 2, { 0, 1 }, { "Box", "Under 21 s" } },
    { 1, { 0 }, { "Red Coins" } },
};

/* the courses' short names, as speedrunners (and sm64-splitscreen-online) have them */
static char *sCourseShort[HORSE_COURSES] = {
    "BOB", "WF", "JRB", "CCM", "BBH", "HMC", "LLL", "SSL", "DDD", "SL", "WDW", "TTM", "THI", "TTC", "RR",
    "BITDW", "BITFS", "BITS", "PSS", "COTMC", "TOTWC", "VCUTM", "WMOTR", "SA",
};

static u8 course_kind(u8 course) {
    return course <= COURSE_STAGES_MAX ? KIND_MAIN
         : course <= COURSE_BITS       ? KIND_BOWSER
         : course == COURSE_PSS        ? KIND_PSS
                                       : KIND_RED_COINS;
}

/* the star's place in its course's kind's list, -1 if it hasn't it */
static s32 star_index(u8 course, u8 star) {
    u8 kind = course_kind(course);
    for (u8 i = 0; i < sKinds[kind].count; i++) {
        if (sKinds[kind].stars[i] == star) { return i; }
    }
    return -1;
}

/* a star's name: a main course's own; the others' their kind's (the course's first, but where the course is
 * shown already) */
static void format_star(char *out, size_t size, u8 course, u8 star, bool withCourse) {
    s32 i = star_index(course, star);
    const char *name = i >= 0 ? sKinds[course_kind(course)].names[i] : "?";
    if (course_kind(course) == KIND_MAIN && star < STAR_100_COINS) {
        snprintf(out, size, "%s", get_star_name(course, star + 1));
    } else if (withCourse) {
        snprintf(out, size, "%s: %s", sCourseShort[course - COURSE_MIN], name);
    } else {
        snprintf(out, size, "%s", name);
    }
}

/* What entering a course through its painting sets, which the setter sets instead (sm64-splitscreen-online's):
 * applied on every console before its warp into the run's course (apply_setting). */
struct CourseSetting {
    u8 course, count, initial;
    char *name;
    char *values[4];
};
static const struct CourseSetting sCourseSettings[] = {
    { COURSE_TTC, 4, 3, "Clock", { "Slow", "Fast", "Random", "Stopped" } }, /* gTTCSpeedSetting's values */
    { COURSE_WDW, 3, 0, "Water", { "Low", "Middle", "High" } },
    { COURSE_THI, 2, 0, "Island", { "Huge", "Tiny" } },
    { COURSE_DDD, 2, 0, "Sub", { "Yes", "No" } },
};
#define COURSE_SETTINGS (sizeof(sCourseSettings) / sizeof(sCourseSettings[0]))
#define THI_TINY 1   /* the tiny island's painting leads to area 2 */
#define DDD_NO_SUB 1
/* WDW's water: low below 1382.4, high from 1600 (moving_texture.c's geo_wdw_set_initial_water_level) */
static const f32 sWdwEntryHeights[] = { 0.0f, 1500.0f, 2000.0f };

static s32 course_setting(u8 course) {
    for (u32 i = 0; i < COURSE_SETTINGS; i++) {
        if (sCourseSettings[i].course == course) { return i; }
    }
    return -1;
}

/* the act a star loads its course as unless the setter changes it: its own (act 1 for the 100 coins) */
static u8 star_act(u8 star) {
    return star < 6 ? star + 1 : 1;
}

static u8 default_setting(u8 course) {
    s32 i = course_setting(course);
    return i >= 0 ? sCourseSettings[i].initial : 0;
}

/* The run's setting and its star's DATA, before a warp into its course: returns the area to go into. Bowser's
 * sub deletes itself once the save has the Fire Sea's key or the upstairs door (bhv_bowsers_sub_loop), which
 * HORSE's has. The DATA is set for each run, so what one run's runner opens or presses isn't the next's. */
static s16 apply_setting(void) {
    extern struct SaveBuffer gSaveBuffer; /* src/game/save_file.c */
    u8 course = sShared.course, setting = sShared.setting;
    u32 caps = SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP | SAVE_FLAG_HAVE_VANISH_CAP;
    bool cannon = sShared.cannon == CANNON_OPEN || (sShared.cannon == CANNON_NORMAL && course <= COURSE_STAGES_MAX);
    if (course == COURSE_TTC) { gTTCSpeedSetting = setting; }
    if (course == COURSE_WDW) { gPaintingMarioYEntry = sWdwEntryHeights[setting]; }
    for (u8 slot = 0; slot < 2; slot++) {
        struct SaveFile *file = &gSaveBuffer.files[gCurrSaveFileNum - 1][slot];
        if (course == COURSE_DDD) {
            u32 sub = SAVE_FLAG_HAVE_KEY_2 | SAVE_FLAG_UNLOCKED_UPSTAIRS_DOOR;
            file->flags = setting == DDD_NO_SUB ? file->flags | sub : file->flags & ~sub;
        }
        /* a course's cannon: the next byte's top bit (save_file_is_cannon_unlocked) */
        file->courseStars[course] = cannon ? file->courseStars[course] | 0x80 : file->courseStars[course] & ~0x80;
        file->flags = sShared.cap == CAP_OFF ? file->flags & ~caps : file->flags | caps;
    }
    return course == COURSE_THI && setting == THI_TINY ? 2 : 1;
}

const char *n64_horse_word(void) {
    return sShared.word;
}

const struct HorseShared *n64_horse_shared(void) {
    return &sShared;
}

/* ---- the host's game ---- */

static u8 sOverFrames;
static bool sReturning; /* the game's over and the room's on its way back to the menus */
static bool can_warp(void);

static u8 count_in(void) {
    u8 n = 0;
    for (u8 i = 0; i < MAX_PLAYERS; i++) { n += is_in(i); }
    return n;
}

/* the next player in after this one, in the turns' order */
static u8 next_in(u8 globalIndex) {
    for (u8 k = 1; k <= MAX_PLAYERS; k++) {
        u8 i = (globalIndex + k) % MAX_PLAYERS;
        if (is_in(i)) { return i; }
    }
    return globalIndex;
}

static void start_pick(u8 setter) {
    sShared.phase = PHASE_PICK;
    sShared.setter = is_in(setter) ? setter : next_in(setter);
    sShared.pickRetries = 0; /* each pick's own, unlike the course and star, which stay where the last was */
    sShared.pickCannon = CANNON_NORMAL;
    sShared.pickCap = CAP_NORMAL;
    sShared.turn++;
}

static void start_run(u8 runner) {
    sShared.phase = PHASE_RUN;
    sShared.stage = STAGE_WAIT;
    sShared.runner = runner;
    sShared.retriesLeft = sShared.retries;
    sShared.runTiming = FALSE;
    sShared.runStopped = FALSE;
    sShared.runTime = 0;
    sShared.runArea = sShared.runNode = 0;
    sShared.runPaused = FALSE;
    sShared.turn++;
}

static u8 count_bits(u8 bits) {
    u8 n = 0;
    for (; bits != 0; bits &= bits - 1) { n++; }
    return n;
}

/* The warm-up's star (sm64-splitscreen-online's): one of the 15 courses' six act stars at random, as its act
 * loads and with the course's usual setting, but not the one just vetoed; everyone in votes on it. */
static void start_vote(void) {
    u8 course, star;
    do {
        course = COURSE_MIN + random_u16() % COURSE_STAGES_MAX;
        star = random_u16() % 6;
    } while (sShared.phase == PHASE_VOTE && course == sShared.course && star == sShared.star);
    sShared.phase = PHASE_VOTE;
    sShared.warmup = TRUE;
    sShared.course = course;
    sShared.star = star;
    sShared.act = star_act(star);
    sShared.setting = default_setting(course);
    sShared.then = 0;
    sShared.retries = 0;
    sShared.cannon = CANNON_NORMAL;
    sShared.cap = CAP_NORMAL;
    sShared.accepts = sShared.vetoes = 0;
    sShared.turn++;
}

/* the warm-up's fastest in (a tie, or no one getting it: one of them at random), who sets the first star */
static u8 warm_fastest(void) {
    u8 tied[MAX_PLAYERS], n = 0;
    u16 best = WARM_NONE;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        if (!is_in(i)) { continue; }
        if (sShared.warmTimes[i] < best) {
            best = sShared.warmTimes[i];
            n = 0;
        }
        if (sShared.warmTimes[i] == best) { tied[n++] = i; }
    }
    return n != 0 ? tied[random_u16() % n] : next_in(MAX_PLAYERS - 1);
}

static void game_over(void) {
    sShared.winner = next_in(MAX_PLAYERS - 1); /* the one left */
    sShared.phase = PHASE_OVER;
    sShared.turn++;
    sOverFrames = 0;
    sReturning = FALSE;
}

/* A run of a course's first star by the host, now, its setter (tests': n64/src/autoplay.c's fps test): from its
 * ready panel, as any run, once its course is empty. */
void n64_horse_test_run(u8 course) {
    if (gNetworkType == NT_CLIENT || sShared.phase == PHASE_NONE || course < COURSE_MIN || course > HORSE_COURSES) {
        return;
    }
    sShared.warmup = FALSE;
    sShared.course = course;
    sShared.star = 0;
    sShared.act = star_act(0);
    sShared.setting = default_setting(course);
    sShared.then = sShared.retries = 0;
    sShared.cannon = CANNON_NORMAL;
    sShared.cap = CAP_NORMAL;
    sShared.setter = 0;
    start_run(0);
}

void n64_horse_test_stale(void) {
    if (gNetworkType == NT_CLIENT && sShared.phase == PHASE_RUN) { sShared.stage = STAGE_READY; }
}

/* A run's result, as its runner gets the star or fails: the letters and the round's best now, for its
 * message; the next turn once everyone's out of the course (host_next). A run missed (the star not got, or
 * slower than the setter's) with a retry left is run again instead: no letter, nor a time for the round. */
static void host_result(bool ok, u16 time) {
    u8 r = sShared.runner;
    bool missed = !ok || (!sShared.warmup && r != sShared.setter && time > sShared.setTime);
    sShared.results++;
    sShared.lastRunner = r;
    sShared.lastOk = ok;
    sShared.lastTime = time;
    sShared.lastRetry = 0;
    sShared.runTiming = FALSE;
    sShared.runPaused = FALSE;
    sShared.runTime = time;
    if (missed && sShared.retriesLeft != 0 && is_in(r)) { /* in: not one who left */
        sShared.retriesLeft--;
        sShared.lastRetry = sShared.retries - sShared.retriesLeft;
    } else if (sShared.warmup) { /* no letters: its time, for who sets first */
        sShared.warmTimes[r] = ok ? time : WARM_NONE;
        sShared.ran |= 1 << r;
    } else if (r == sShared.setter) {
        if (ok) {
            sShared.setTime = sShared.bestTime = time;
            sShared.best = r;
            sShared.ran = 1 << r;
        }
    } else {
        sShared.ran |= 1 << r;
        if (!ok || time > sShared.setTime) {
            if (++sShared.letters[r] >= word_length()) { sShared.in &= ~(1 << r); }
        } else if (time < sShared.bestTime) {
            sShared.best = r;
            sShared.bestTime = time;
        }
    }
    sShared.stage = STAGE_END;
}

/* the run over and its course empty: the next turn */
static void host_next(void) {
    u8 r = sShared.runner;
    if (count_in() <= 1) {
        game_over();
        return;
    }
    if (sShared.lastRetry != 0 && is_in(r)) { /* its retry: the run again, with the retries it has left */
        u8 left = sShared.retriesLeft;
        start_run(r);
        sShared.retriesLeft = left;
        return;
    }
    if (sShared.warmup) { /* the warm-up's runs, in the players' order; then the fastest sets the first star */
        for (u8 i = 0; i < MAX_PLAYERS; i++) {
            if (is_in(i) && !((sShared.ran >> i) & 1)) {
                start_run(i);
                return;
            }
        }
        sShared.warmup = FALSE;
        start_pick(warm_fastest());
        return;
    }
    if (r == sShared.setter && !sShared.lastOk) { /* no star set: the next player sets one */
        start_pick(next_in(r));
        return;
    }
    for (u8 k = 1; k < MAX_PLAYERS; k++) { /* the next who hasn't run this star */
        u8 i = (sShared.setter + k) % MAX_PLAYERS;
        if (is_in(i) && !((sShared.ran >> i) & 1)) {
            start_run(i);
            return;
        }
    }
    start_pick(sShared.best); /* the round's fastest sets the next */
}

static bool runner_connected(void) {
    struct NetworkPlayer *np = network_player_from_global_index(sShared.runner);
    return np != NULL && np->connected;
}

static void host_update(void) {
    if (sShared.phase == PHASE_NONE) { return; }
    u8 connected = 0;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected) { connected |= 1 << gNetworkPlayers[i].globalIndex; }
    }
    sShared.in &= connected; /* one who left is out */
    if (sShared.phase == PHASE_OVER) { /* the winner's message, then the menus, once the host's free to go */
        if (sOverFrames < OVER_FRAMES) {
            sOverFrames++;
        } else if (!sReturning && can_warp()) {
            sReturning = TRUE;
            n64_lobby_return_to_menus();
        }
        return;
    }
    if (sShared.phase == PHASE_VOTE) { /* a majority of those in accepts the star; half or more vetoing, another */
        u8 n = count_in(), accepts = count_bits(sShared.accepts & sShared.in);
        if (n <= 1) {
            game_over();
        } else if (accepts * 2 > n) {
            sShared.ran = 0;
            for (u8 i = 0; i < MAX_PLAYERS; i++) { sShared.warmTimes[i] = WARM_NONE; }
            start_run(next_in(MAX_PLAYERS - 1));
        } else if (count_bits(sShared.vetoes & sShared.in) * 2 >= n) {
            start_vote();
        }
        return;
    }
    if (sShared.phase == PHASE_PICK) {
        if (count_in() <= 1) {
            game_over();
        } else if (!is_in(sShared.setter)) {
            start_pick(next_in(sShared.setter));
        }
        return;
    }
    /* a run: everyone into its course together once it's empty (it loads fresh), and out together after */
    s16 level = get_level_num_from_course_num(sShared.course);
    bool anyoneIn = false;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        anyoneIn |= gNetworkPlayers[i].connected && gNetworkPlayers[i].currLevelNum == level;
    }
    switch (sShared.stage) {
        case STAGE_WAIT:
            if (!runner_connected()) {
                host_result(false, 0);
            } else if (!anyoneIn) {
                sShared.stage = STAGE_READY;
            }
            break;
        case STAGE_READY: /* the runner's Start (MSG_READY), or gone */
        case STAGE_GO:
            if (!runner_connected()) { host_result(false, 0); }
            break;
        case STAGE_END: /* the runner's done (MSG_DONE), or gone */
            if (!runner_connected()) { sShared.stage = STAGE_LEAVE; }
            break;
        case STAGE_LEAVE:
            if (!anyoneIn) { host_next(); }
            break;
    }
}

/* a vote on the warm-up's star, a setter's choice so far or its pick, a runner's Start, its warps, its result or
 * its being done */
static void on_message(u8 fromGlobalIndex, const u8 *data, u16 length) {
    if (length < 2 || data[1] != sShared.turn) { return; } /* for a turn that's over */
    /* a choice: course, star, act, setting and second star, each as its course has them; its retries and DATA */
    s32 settingIndex = length == 10 ? course_setting(data[2]) : -1;
    bool main = length == 10 && course_kind(data[2]) == KIND_MAIN;
    bool star = length == 10 && data[2] >= COURSE_MIN && data[2] <= HORSE_COURSES && star_index(data[2], data[3]) >= 0
                && (main ? data[4] >= 1 && data[4] <= 6 : data[4] == 1)
                && (settingIndex >= 0 ? data[5] < sCourseSettings[settingIndex].count : data[5] == 0)
                && (main && data[3] == STAR_100_COINS ? data[6] <= 6 : data[6] == 0)
                && data[7] <= RETRIES_MAX && data[8] <= CANNON_OPEN && data[9] <= CAP_OFF;
    bool setter = sShared.phase == PHASE_PICK && fromGlobalIndex == sShared.setter;
    bool runner = sShared.phase == PHASE_RUN && fromGlobalIndex == sShared.runner;
    if (data[0] == MSG_VOTE && length == 3 && sShared.phase == PHASE_VOTE && is_in(fromGlobalIndex)) {
        u8 bit = 1 << fromGlobalIndex; /* a player's last vote counts */
        sShared.accepts = data[2] ? sShared.accepts | bit : sShared.accepts & ~bit;
        sShared.vetoes = data[2] ? sShared.vetoes & ~bit : sShared.vetoes | bit;
    } else if (data[0] == MSG_CHOICE && setter && star) {
        sShared.pickCourse = data[2];
        sShared.pickStar = data[3];
        sShared.pickAct = data[4];
        sShared.pickSetting = data[5];
        sShared.pickThen = data[6];
        sShared.pickRetries = data[7];
        sShared.pickCannon = data[8];
        sShared.pickCap = data[9];
    } else if (data[0] == MSG_PICK && setter && star) {
        sShared.course = sShared.pickCourse = data[2];
        sShared.star = sShared.pickStar = data[3];
        sShared.act = sShared.pickAct = data[4];
        sShared.setting = sShared.pickSetting = data[5];
        sShared.then = sShared.pickThen = data[6];
        sShared.retries = sShared.pickRetries = data[7];
        sShared.cannon = sShared.pickCannon = data[8];
        sShared.cap = sShared.pickCap = data[9];
        start_run(fromGlobalIndex);
    } else if (data[0] == MSG_READY && length == 2 && runner && sShared.stage == STAGE_READY) {
        sShared.stage = STAGE_GO;
    } else if (data[0] == MSG_RESULT && length == 5 && runner && sShared.stage == STAGE_GO) {
        host_result(data[2], data[3] << 8 | data[4]);
    } else if (data[0] == MSG_DONE && length == 2 && runner && sShared.stage == STAGE_END) {
        sShared.stage = STAGE_LEAVE;
    } else if (data[0] == MSG_AREA && length == 4 && runner && sShared.stage == STAGE_GO && data[2] >= 1
               && data[2] < MAX_AREAS) {
        sShared.runArea = data[2];
        sShared.runNode = data[3];
    } else if (data[0] == MSG_PAUSE && length == 3 && runner && sShared.stage == STAGE_GO) {
        sShared.runPaused = data[2] != 0;
    } else if (data[0] == MSG_TIME && length == 4 && runner && sShared.stage == STAGE_GO) {
        sShared.runTiming = TRUE;
        sShared.runTime = data[2] << 8 | data[3];
    } else if (data[0] == MSG_GRAB && length == 4 && runner && sShared.stage == STAGE_GO) {
        sShared.runStopped = TRUE;
        sShared.runTime = data[2] << 8 | data[3];
    }
}

/* ---- each console's part: the pick panel, the runs ---- */

static bool sPlaying;
static s16 sEnterTurn = -1; /* the run this console went into the course for */
static bool sWatching;      /* in the run's course, watching it */
static Vec3f sRunnerWas;    /* the runner's place, the last frame the watcher's camera was on it */
static bool sRunnerSeen;
static u8 sFollowFrames;    /* after following the runner into another area, the camera to be put on it */
static bool sTiming, sReported, sDone;
static bool sGot100; /* the run's 100 coins' star, before its second */
static bool sSentPaused; /* the run paused, as this console's runner last told the host */
static u16 sTime;
static bool sGrabbed;  /* the run's star grabbed in the air (GrabX, XCam): the run's over as Mario lands */
static u16 sGrabTime;
static u8 sMessageFrames, sResults;
static void shown_time_update(void);

s32 n64_horse_run_time(void) {
    return sTiming ? sTime : -1;
}

bool n64_horse_can_retry(void) {
    return sPlaying && sTiming && sShared.retriesLeft != 0;
}

/* GrabX, between the grab and the landing: the time shown is the grab's */
static bool grab_shown(void) {
    return sGrabbed && sShared.timerStop == TIMER_GRABX;
}

bool n64_horse_playing(void) {
    return sPlaying;
}

static void send(const u8 *data, u16 length) {
    n64_mod_send_to_host(&gModHorse, data, length);
}

static bool in_hub(void) {
    return gCurrLevelNum == LEVEL_CASTLE_GROUNDS || gCurrLevelNum == LEVEL_CASTLE
           || gCurrLevelNum == LEVEL_CASTLE_COURTYARD;
}

static bool can_warp(void) {
    struct MarioState *m = &gMarioStates[0];
    return sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive && m->marioObj != NULL
           && ((m->action & ACT_GROUP_MASK) != ACT_GROUP_CUTSCENE  /* a star's dance, a door, a death */
               || m->action == ACT_DISAPPEARED);                   /* but a watcher's */
}

static void warp(s16 level, s16 area, s16 node) {
    initiate_warp(level, area, node, 0);
    play_transition(WARP_TRANSITION_FADE_INTO_COLOR, 30, 0xFF, 0xFF, 0xFF);
    level_set_transition(30, NULL);
    set_play_mode(sWarpDest.type == WARP_TYPE_CHANGE_LEVEL ? PLAY_MODE_CHANGE_LEVEL : PLAY_MODE_CHANGE_AREA);
}

static void report(bool ok) {
    u8 data[5] = { MSG_RESULT, sShared.turn, ok, sTime >> 8, sTime & 0xFF };
    sReported = TRUE;
    sTiming = sGrabbed = FALSE;
    send(data, sizeof(data));
}

/* the runner's time so far, for the others' timers */
static void send_time(void) {
    u8 data[4] = { MSG_TIME, sShared.turn, sTime >> 8, sTime & 0xFF };
    send(data, sizeof(data));
}

/* the runner's star's dance over, or its death's warp out of the course: everyone out */
static void done(void) {
    u8 data[2] = { MSG_DONE, sShared.turn };
    sDone = TRUE;
    send(data, sizeof(data));
}

/* The pick panel, everyone's: the setter's to choose with, the others' showing its choice as it goes. The
 * course; its star, from its kind's list (a box each kind, the course's shown); for the 100 coins, another
 * star to get after it (or none); for a main course the act it loads as (the star's own unless changed);
 * the course's setting if it has one; the retries each runner has; and its DATA, on a panel of its own, which
 * the Data button opens (the button shows what isn't Normal). Start on it pauses the game (player_update). */
static unsigned int sPickCourse, sPickStars[KINDS], sPickThen, sPickAct, sPickSettings[COURSE_SETTINGS];
static unsigned int sPickRetries, sPickCannon, sPickCap;
static bool sPickOpen, sPickSetter;
static struct DjuiText *sPickName;
static struct DjuiSelectionbox *sPickCourseBox, *sPickStarBoxes[KINDS], *sPickThenBox, *sPickActBox,
                               *sPickSettingBoxes[COURSE_SETTINGS], *sPickRetriesBox;
static struct DjuiButton *sPickDataButton;
static char *sCannonChoices[3] = { "Normal", "Close", "Open" }, *sCapChoices[3] = { "Normal", "On", "Off" };

static u8 pick_course(void) {
    return sPickCourse + COURSE_MIN;
}

static u8 pick_star(void) {
    u8 kind = course_kind(pick_course());
    return sKinds[kind].stars[sPickStars[kind]];
}

/* the choice as the setter's messages have it: course, star, act (1-6), setting, second star, retries, and the
 * DATA's cannon and cap */
static void pick_choice(u8 *data) {
    u8 course = pick_course();
    s32 i = course_setting(course);
    bool main = course_kind(course) == KIND_MAIN;
    data[0] = course;
    data[1] = pick_star();
    data[2] = main ? sPickAct + 1 : 1;
    data[3] = i >= 0 ? sPickSettings[i] : 0;
    data[4] = main && data[1] == STAR_100_COINS ? sPickThen : 0;
    data[5] = sPickRetries;
    data[6] = sPickCannon;
    data[7] = sPickCap;
}

/* a star's DATA that isn't Normal ("Cannon Close, Cap Off"), or nothing */
static void data_text(char *text, size_t size, u8 cannon, u8 cap) {
    s32 n = cannon != CANNON_NORMAL ? snprintf(text, size, "Cannon %s", sCannonChoices[cannon]) : 0;
    text[n] = '\0';
    if (cap != CAP_NORMAL) { snprintf(text + n, size - n, "%sCap %s", n != 0 ? ", " : "", sCapChoices[cap]); }
}

/* a star's name, and the act its course loads as (1-6) if it isn't the star's, or its second star */
static void star_text(char *text, size_t size, u8 course, u8 star, u8 act, u8 then, bool withCourse) {
    char name[64], second[64];
    bool main = course_kind(course) == KIND_MAIN;
    format_star(name, sizeof(name), course, star, withCourse);
    if (main && star == STAR_100_COINS && then != 0) {
        format_star(second, sizeof(second), course, then - 1, withCourse);
        snprintf(text, size, "%s\nthen %s", name, second);
    } else if (main && act != star_act(star)) {
        format_star(second, sizeof(second), course, act - 1, withCourse);
        snprintf(text, size, "%s\nas %s", name, second);
    } else {
        snprintf(text, size, "%s", name);
    }
}

/* the boxes the course has shown, the star's text, and the Data button's */
static void pick_show(void) {
    char text[140], data[32], label[40];
    u8 course = pick_course(), star = pick_star(), kind = course_kind(course);
    for (u8 k = 0; k < KINDS; k++) { djui_base_set_visible(&sPickStarBoxes[k]->base, k == kind); }
    djui_base_set_visible(&sPickThenBox->base, kind == KIND_MAIN && star == STAR_100_COINS);
    djui_base_set_visible(&sPickActBox->base, kind == KIND_MAIN);
    for (u32 i = 0; i < COURSE_SETTINGS; i++) {
        djui_base_set_visible(&sPickSettingBoxes[i]->base, sCourseSettings[i].course == course);
    }
    star_text(text, sizeof(text), course, star, sPickAct + 1, sPickThen, FALSE); /* the Course box shows its course */
    djui_text_set_text(sPickName, text);
    data_text(data, sizeof(data), sPickCannon, sPickCap);
    snprintf(label, sizeof(label), "Data%s%s", data[0] != '\0' ? ": " : "", data);
    djui_text_set_text(sPickDataButton->text, label);
}

static void pick_changed(UNUSED struct DjuiBase *caller) {
    u8 data[10] = { MSG_CHOICE, sShared.turn };
    pick_choice(data + 2);
    send(data, sizeof(data));
    pick_show();
}

/* a new course or star: its own act, no second star, and the course's usual setting */
static void pick_star_changed(struct DjuiBase *caller) {
    sPickAct = star_act(pick_star()) - 1;
    sPickThen = 0;
    djui_selectionbox_update_value(&sPickActBox->base);
    djui_selectionbox_update_value(&sPickThenBox->base);
    for (u32 i = 0; i < COURSE_SETTINGS; i++) {
        sPickSettings[i] = sCourseSettings[i].initial;
        djui_selectionbox_update_value(&sPickSettingBoxes[i]->base);
    }
    pick_changed(caller);
}

/* The DATA panel, the setter's, over its pick panel (B or Back goes back to it): the star's course's cannons,
 * and the caps' switches (apply_setting). */
static void data_panel_create(struct DjuiBase *caller) {
    struct DjuiThreePanel *panel = djui_panel_menu_create("DATA", false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_selectionbox_create(body, "Cannon", sCannonChoices, 3, &sPickCannon, pick_changed);
    djui_selectionbox_create(body, "Cap", sCapChoices, 3, &sPickCap, pick_changed);
    djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back);
    djui_panel_add(caller, panel, NULL);
}

static void pick_go(UNUSED struct DjuiBase *caller) {
    u8 data[10] = { MSG_PICK, sShared.turn };
    pick_choice(data + 2);
    send(data, sizeof(data));
    djui_panel_shutdown();
}

static void pick_destroy(UNUSED struct DjuiBase *caller) {
    sPickOpen = FALSE;
}

/* the panel's values: the setter's choice so far, as the host has it */
static void pick_from_shared(void) {
    u8 course = sShared.pickCourse;
    s32 star = star_index(course, sShared.pickStar), setting = course_setting(course);
    sPickCourse = course - COURSE_MIN;
    for (u8 k = 0; k < KINDS; k++) { sPickStars[k] = k == course_kind(course) && star >= 0 ? star : 0; }
    sPickThen = sShared.pickThen;
    sPickAct = sShared.pickAct - 1;
    for (u32 j = 0; j < COURSE_SETTINGS; j++) {
        sPickSettings[j] = (s32) j == setting ? sShared.pickSetting : sCourseSettings[j].initial;
    }
    sPickRetries = sShared.pickRetries;
    sPickCannon = sShared.pickCannon;
    sPickCap = sShared.pickCap;
}

static void pick_panel_create(bool setter) {
    static char *sThenChoices[7] = { "None", "1", "2", "3", "4", "5", "6" };
    static char *sActChoices[6] = { "Star 1", "Star 2", "Star 3", "Star 4", "Star 5", "Star 6" };
    static char *sRetryChoices[RETRIES_MAX + 1] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };
    static char sTitle[32];
    snprintf(sTitle, sizeof(sTitle), "%s PICKS", name_of(sShared.setter)); /* the others': who picks */
    for (char *c = sTitle; *c != '\0'; c++) { if (*c >= 'a' && *c <= 'z') { *c -= 'a' - 'A'; } }
    pick_from_shared();
    struct DjuiThreePanel *panel = djui_panel_menu_create(setter ? "PICK A STAR" : sTitle, false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    /* room for the most a course shows (a course with a setting, its 100 coins' star): nine rows, its buttons a
     * box's height */
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 2);
    void (*starChanged)(struct DjuiBase *) = setter ? pick_star_changed : NULL;
    void (*changed)(struct DjuiBase *) = setter ? pick_changed : NULL;
    sPickCourseBox = djui_selectionbox_create(body, "Course", sCourseShort, HORSE_COURSES, &sPickCourse, starChanged);
    for (u8 k = 0; k < KINDS; k++) {
        sPickStarBoxes[k] = djui_selectionbox_create(body, "Star", (char **) sKinds[k].names, sKinds[k].count,
                                                     &sPickStars[k], starChanged);
    }
    sPickThenBox = djui_selectionbox_create(body, "Then star", sThenChoices, 7, &sPickThen, changed);
    sPickActBox = djui_selectionbox_create(body, "Stage as", sActChoices, 6, &sPickAct, changed);
    for (u32 i = 0; i < COURSE_SETTINGS; i++) {
        sPickSettingBoxes[i] = djui_selectionbox_create(body, sCourseSettings[i].name, (char **) sCourseSettings[i].values,
                                                        sCourseSettings[i].count, &sPickSettings[i], changed);
    }
    sPickRetriesBox = djui_selectionbox_create(body, "Retries", sRetryChoices, RETRIES_MAX + 1, &sPickRetries, changed);
    sPickDataButton = djui_button_create(body, "Data", DJUI_BUTTON_STYLE_NORMAL, data_panel_create);
    djui_base_set_size(&sPickDataButton->base, 1.0f, 32);
    sPickName = djui_text_create(body, "");
    djui_base_set_size_type(&sPickName->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&sPickName->base, 1.0f, 56);
    djui_base_set_color(&sPickName->base, 220, 220, 220, 255);
    djui_text_set_alignment(sPickName, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
    struct DjuiButton *go = djui_button_create(body, "Go", DJUI_BUTTON_STYLE_NORMAL, pick_go);
    djui_base_set_size(&go->base, 1.0f, 32);
    if (!setter) {
        djui_base_set_enabled(&sPickCourseBox->base, false);
        for (u8 k = 0; k < KINDS; k++) { djui_base_set_enabled(&sPickStarBoxes[k]->base, false); }
        djui_base_set_enabled(&sPickThenBox->base, false);
        djui_base_set_enabled(&sPickActBox->base, false);
        for (u32 i = 0; i < COURSE_SETTINGS; i++) { djui_base_set_enabled(&sPickSettingBoxes[i]->base, false); }
        djui_base_set_enabled(&sPickRetriesBox->base, false);
        djui_base_set_enabled(&sPickDataButton->base, false);
        djui_base_set_enabled(&go->base, false);
    }
    struct DjuiPanel *p = djui_panel_add(NULL, panel, NULL);
    if (p) { p->on_panel_destroy = pick_destroy; }
    gInteractableOverridePad = true; /* the controller the panel's, not Mario's, as the pause panel has it */
    sPickOpen = TRUE;
    sPickSetter = setter;
    pick_show();
}

/* the others' panels: the setter's choice, as it changes */
static void pick_follow(void) {
    u8 before[8], after[8];
    pick_choice(before);
    pick_from_shared();
    pick_choice(after);
    if (memcmp(before, after, sizeof(before)) == 0) { return; }
    djui_selectionbox_update_value(&sPickCourseBox->base);
    for (u8 k = 0; k < KINDS; k++) { djui_selectionbox_update_value(&sPickStarBoxes[k]->base); }
    djui_selectionbox_update_value(&sPickThenBox->base);
    djui_selectionbox_update_value(&sPickActBox->base);
    for (u32 i = 0; i < COURSE_SETTINGS; i++) { djui_selectionbox_update_value(&sPickSettingBoxes[i]->base); }
    djui_selectionbox_update_value(&sPickRetriesBox->base);
    pick_show();
}

/* The ready panel, everyone's while a run's runner gets ready, everyone in the castle: the star, and the
 * time to beat. The runner's Start takes everyone into the course together; the others' only shows whose
 * run's next. Start on it pauses the game, as on the pick panel. */
static bool sReadyOpen, sReadyRunner;
static s16 sReadyTurn = -1; /* the turn this console's runner started, its panel not to open again */

static void ready_start(UNUSED struct DjuiBase *caller) {
    u8 data[2] = { MSG_READY, sShared.turn };
    send(data, sizeof(data));
    sReadyTurn = sShared.turn;
    djui_panel_shutdown();
}

static void ready_destroy(UNUSED struct DjuiBase *caller) {
    sReadyOpen = FALSE;
}

static void ready_panel_create(bool runner) {
    static char sTitle[32], sText[220];
    char star[140], time[16], data[32], extra[64];
    s32 n = 0;
    if (runner) {
        snprintf(sTitle, sizeof(sTitle), "YOUR RUN");
    } else {
        snprintf(sTitle, sizeof(sTitle), "%s GETS READY", name_of(sShared.runner));
        for (char *c = sTitle; *c != '\0'; c++) { if (*c >= 'a' && *c <= 'z') { *c -= 'a' - 'A'; } }
    }
    star_text(star, sizeof(star), sShared.course, sShared.star, sShared.act, sShared.then, TRUE);
    extra[0] = '\0'; /* the star's retries (or which this run is), and its DATA: a line each, where it has them */
    if (sShared.retriesLeft != sShared.retries) {
        n = snprintf(extra, sizeof(extra), "\nretry %u of %u", sShared.retries - sShared.retriesLeft, sShared.retries);
    } else if (sShared.retries != 0) {
        n = snprintf(extra, sizeof(extra), "\nretries: %u", sShared.retries);
    }
    data_text(data, sizeof(data), sShared.cannon, sShared.cap);
    if (data[0] != '\0') { snprintf(extra + n, sizeof(extra) - n, "\n%s", data); }
    if (sShared.warmup) {
        snprintf(sText, sizeof(sText), "%s: %s\n\nthe warm-up", sCourseShort[sShared.course - COURSE_MIN], star);
    } else if (sShared.runner != sShared.setter) {
        format_hud_time(time, sizeof(time), sShared.setTime);
        snprintf(sText, sizeof(sText), "%s\n\nto beat %s%s", star, time, extra);
    } else {
        snprintf(sText, sizeof(sText), "%s%s%s", star, extra[0] != '\0' ? "\n" : "", extra);
    }
    struct DjuiThreePanel *panel = djui_panel_menu_create(sTitle, false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    struct DjuiText *text = djui_text_create(body, sText);
    djui_base_set_size_type(&text->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&text->base, 1.0f, 192); /* six lines, at the most */
    djui_base_set_color(&text->base, 220, 220, 220, 255);
    djui_text_set_alignment(text, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
    struct DjuiButton *start = djui_button_create(body, "Start", DJUI_BUTTON_STYLE_NORMAL, ready_start);
    djui_base_set_enabled(&start->base, runner);
    struct DjuiPanel *p = djui_panel_add(NULL, panel, runner ? &start->base : NULL);
    if (p) { p->on_panel_destroy = ready_destroy; }
    gInteractableOverridePad = true;
    sReadyOpen = TRUE;
    sReadyRunner = runner;
}

#define FOLLOW_FRAMES 30
/* The vote panel, everyone's while the warm-up's star is up: the star, the votes so far, and Accept and Veto
 * for those in (a player's last vote counts). Start on it pauses the game, as on the pick panel. */
static bool sVoteOpen, sVoteVoter;
static u32 sVoteShown; /* what its text shows: the star and the votes */
static struct DjuiText *sVoteText;
static bool sVoteRenew; /* another star up: the panel opened again, Accept selected as it opens */

static void vote(bool accept) {
    u8 data[3] = { MSG_VOTE, sShared.turn, accept };
    send(data, sizeof(data));
}

static void vote_accept(UNUSED struct DjuiBase *caller) {
    vote(TRUE);
}

static void vote_veto(UNUSED struct DjuiBase *caller) {
    vote(FALSE);
}

static void vote_destroy(UNUSED struct DjuiBase *caller) {
    sVoteOpen = sVoteRenew = FALSE;
}

static void vote_show(void) {
    u32 shown = sShared.course | sShared.star << 8 | (u32) sShared.accepts << 16 | (u32) sShared.vetoes << 24;
    if (shown == sVoteShown) { return; }
    /* another star: the panel again (player_update), its Accept selected as it opens, not the last vote's
     * button, which A held through the stars would press for each */
    if (sVoteShown != 0xFFFFFFFF && (shown & 0xFFFF) != (sVoteShown & 0xFFFF)) {
        sVoteRenew = TRUE;
        return;
    }
    sVoteShown = shown;
    char name[64], text[160];
    format_star(name, sizeof(name), sShared.course, sShared.star, FALSE);
    snprintf(text, sizeof(text), "%s: %s\n\naccepted by %u, vetoed by %u, of %u", sCourseShort[sShared.course - COURSE_MIN],
             name, count_bits(sShared.accepts & sShared.in), count_bits(sShared.vetoes & sShared.in), count_in());
    djui_text_set_text(sVoteText, text);
}

static void vote_panel_create(bool voter) {
    struct DjuiThreePanel *panel = djui_panel_menu_create("WARM-UP STAR", false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    sVoteText = djui_text_create(body, "");
    djui_base_set_size_type(&sVoteText->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&sVoteText->base, 1.0f, 128);
    djui_base_set_color(&sVoteText->base, 220, 220, 220, 255);
    djui_text_set_alignment(sVoteText, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
    struct DjuiButton *accept = djui_button_create(body, "Accept", DJUI_BUTTON_STYLE_NORMAL, vote_accept);
    struct DjuiButton *veto = djui_button_create(body, "Veto", DJUI_BUTTON_STYLE_NORMAL, vote_veto);
    djui_base_set_enabled(&accept->base, voter);
    djui_base_set_enabled(&veto->base, voter);
    struct DjuiPanel *p = djui_panel_add(NULL, panel, voter ? &accept->base : NULL);
    if (p) { p->on_panel_destroy = vote_destroy; }
    gInteractableOverridePad = true;
    sVoteOpen = TRUE;
    sVoteVoter = voter;
    sVoteShown = 0xFFFFFFFF;
    vote_show();
}

static void player_update(void) {
    struct MarioState *m = &gMarioStates[0];
    static u16 sPickButtons;
    bool picking = sShared.phase == PHASE_PICK;
    bool setting = picking && sShared.setter == me();
    bool readying = sShared.phase == PHASE_RUN && sShared.stage == STAGE_READY;
    bool myRun = readying && sShared.runner == me();
    bool voting = sShared.phase == PHASE_VOTE;
    if (sPickOpen && (!picking || sPickSetter != setting)) { djui_panel_shutdown(); }
    if (sReadyOpen && (!readying || sReadyRunner != myRun)) { djui_panel_shutdown(); }
    if (sVoteOpen && (!voting || sVoteVoter != is_in(me()) || sVoteRenew)) { djui_panel_shutdown(); }
    /* Start on one of the panels (B does nothing: a root panel's back only closes the pause panel,
     * djui_panel_back): the game paused as its own Start pauses it (play_mode_normal's, on pressed_pause's
     * conditions), which a panel's controller doesn't reach; the panel closed, and back once it's unpaused. */
    bool open = sPickOpen || sReadyOpen || sVoteOpen;
    if (open && (gInteractablePad.button & START_BUTTON) && !(sPickButtons & START_BUTTON) && can_warp()
        && get_dialog_id() == DIALOG_NONE && sDelayedWarpOp == WARP_OP_NONE) {
        djui_panel_shutdown();
        lower_background_noise(1);
        cancel_rumble();
        gCameraMovementFlags |= CAM_MOVE_PAUSE_SCREEN;
        set_play_mode(PLAY_MODE_PAUSED);
    }
    sPickButtons = open ? gInteractablePad.button : 0xFFFF; /* one held as a panel opens isn't pressed on it */
    if (picking && !sPickOpen && in_hub() && can_warp() && !djui_panel_is_active()) {
        pick_panel_create(setting); /* not while paused (can_warp) */
    }
    if (sPickOpen && !sPickSetter) { pick_follow(); }
    if (voting && !sVoteOpen && in_hub() && can_warp() && !djui_panel_is_active()) {
        vote_panel_create(is_in(me()));
    }
    if (sVoteOpen) { vote_show(); }
    if (readying && !sReadyOpen && sReadyTurn != sShared.turn && in_hub() && can_warp()
        && !djui_panel_is_active()) {
        ready_panel_create(myRun);
    }

    if (sShared.results != sResults) { /* a run's over: its message a while */
        sMessageFrames = MESSAGE_FRAMES;
        sResults = sShared.results;
    }
    if (sMessageFrames != 0) { sMessageFrames--; }

    s16 level = get_level_num_from_course_num(sShared.course);
    bool running = sShared.phase == PHASE_RUN && sShared.runner == me();
    sWatching = FALSE;
    if (sShared.phase == PHASE_RUN && (sShared.stage == STAGE_GO || sShared.stage == STAGE_END)) {
        if (sEnterTurn != sShared.turn) { /* into the course, everyone at once */
            if (sShared.stage == STAGE_GO && can_warp()) {
                sEnterTurn = sShared.turn;
                sTiming = sReported = sDone = sGot100 = sSentPaused = sGrabbed = FALSE;
                gCurrActNum = sShared.act;
                warp(level, apply_setting(), 0x0A);
            }
            return;
        }
        if (gCurrLevelNum == level) {
            if (running) {
                if (!sTiming && !sReported && sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive) {
                    sTiming = TRUE; /* timed from when the course has loaded */
                    sTime = 0;
                    m->health = 0x880;
                    send_time();
                } else if (sTiming && sTime != 0xFFFF && sCurrPlayMode != PLAY_MODE_PAUSED) {
                    sTime++; /* not while paused, as the game's own course timer: some tricks buffer inputs in a pause */
                    if (sTime % TIME_FRAMES == 0 && !grab_shown()) { send_time(); }
                }
                bool paused = sTiming && sCurrPlayMode == PLAY_MODE_PAUSED;
                if (paused != sSentPaused) { /* the others' notice that the run's paused */
                    u8 data[3] = { MSG_PAUSE, sShared.turn, paused };
                    send(data, sizeof(data));
                    sSentPaused = paused;
                }
                if (sReported && !sDone && can_warp()) { done(); } /* its star's dance over */
            } else {
                sWatching = TRUE; /* hidden, the camera on the runner (mario_update) */
                /* not while its warp's pending: the area changes on the frame after the fade, in normal play */
                if (sShared.runArea != 0 && gCurrAreaIndex != sShared.runArea && can_warp()
                    && sWarpDest.type == WARP_TYPE_NOT_WARPING) {
                    warp(level, sShared.runArea, sShared.runNode); /* after the runner, by its warp's node */
                    sFollowFrames = FOLLOW_FRAMES;
                } else if (m->action != ACT_DISAPPEARED && sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive) {
                    set_mario_action(m, ACT_DISAPPEARED, 0);
                }
            }
            return;
        }
        /* a watcher, or a runner not timed yet, in the castle during the run: its way into the course was lost (as
         * when the run's stage reached it out of order and took it out), so in again */
        if (sShared.stage == STAGE_GO && in_hub() && (!running || (!sTiming && !sReported)) && can_warp()
            && sWarpDest.type == WARP_TYPE_NOT_WARPING) {
            gCurrActNum = sShared.act;
            warp(level, apply_setting(), 0x0A);
            return;
        }
        if (running && sTiming) { report(FALSE); } /* left the course */
        if (running && sReported && !sDone) { done(); } /* out of it: a death's warp, or an exit */
    }
    if (sShared.phase != PHASE_OVER && !in_hub() && can_warp()) { /* back from a run (the game's start) */
        warp(LEVEL_CASTLE_GROUNDS, 1, 0x04);
    }
}

/* ---- the hooks ---- */

static void setup_update(void);

static bool update(void) {
    if (gNetworkType != NT_CLIENT) {
        memcpy(sShared.word, sStorage.word, WORD_MAX);
        sShared.timerStop = sStorage.timerStop;
        host_update();
    }
    setup_update();
    if (!sPlaying && gNetworkType == NT_CLIENT && sShared.phase != PHASE_NONE && !n64_lobby_in_menus()) {
        n64_horse_begin(); /* joined a game under way: watching it, out of its turns (in), until the next game's */
    }
    if (sPlaying && n64_lobby_in_menus() == FALSE) { player_update(); }
    if (sPlaying) {
        shown_time_update();
        gBehaviorValues.ShowStarDialog = gLastCompletedStarNum == 7; /* a star's save dialog: the 100 coins' only */
        if (!sWatching) {
            set_room_override(-1);
            gViewPlayerIndex = 0;
            sRunnerSeen = FALSE;
        }
        for (u8 i = 0; i < MAX_PLAYERS; i++) { /* the letters, in the player list */
            struct NetworkPlayer *np = &gNetworkPlayers[i];
            if (!np->connected) { continue; }
            char text[16] = "-";
            u8 g = np->globalIndex;
            if (!is_in(g) && sShared.letters[g] == 0) {
                snprintf(text, sizeof(text), "watching");
            } else if (sShared.letters[g] != 0) {
                snprintf(text, sizeof(text), "%.*s", sShared.letters[g], sShared.word);
            }
            network_player_set_description(np, text, 255, 96, 64, 255);
        }
    }
    return false;
}

/* A run's star doesn't take its runner out of the course: the run's over as it's grabbed, and after the dance
 * the runner goes back to the castle grounds. Nor does it ask to save, a save HORSE drops, but the 100 coins',
 * as in the game (update's ShowStarDialog). A route's over
 * at its course's warp to Bowser (BITDW's and BITS's pipes, BITFS's warp), which takes its runner nowhere: it
 * stays, for everyone to leave together. */
static bool allow_interact(struct MarioState *m, struct Object *obj, u32 interactType, bool *allowInteract) {
    bool running = sShared.phase == PHASE_RUN && sShared.runner == me() && (sTiming || sReported);
    if (!running || m->playerIndex != 0) { return false; }
    if (sTiming && interactType == INTERACT_STAR_OR_KEY) { obj->oInteractionSubtype |= INT_SUBTYPE_NO_EXIT; }
    if (sShared.star == STAR_ROUTE && interactType == INTERACT_WARP) {
        struct ObjectWarpNode *node = area_get_warp_node_from_params(obj);
        u8 level = node != NULL ? node->node.destLevel & 0x7F : 0;
        if (level == LEVEL_BOWSER_1 || level == LEVEL_BOWSER_2 || level == LEVEL_BOWSER_3) {
            *allowInteract = false;
            if (sTiming) { report(TRUE); }
        }
    }
    return false;
}

/* everyone in a run's course (not before or after, in the castle) */
static bool in_run(void) {
    return sPlaying && sShared.phase == PHASE_RUN && (sShared.stage == STAGE_GO || sShared.stage == STAGE_END);
}

/* in a run, objects see only its runner (bhv_mario_update makes every Mario seen before its update) */
static bool before_mario_update(struct MarioState *m) {
    if (in_run()) {
        m->visibleToObjects = gNetworkPlayers[m->playerIndex].globalIndex == sShared.runner;
    }
    return false;
}

/* In a run, its watchers' Marios hidden on every console (an update shows a Mario, and fades in a player
 * arriving). A watcher's camera, and the room drawn, the runner's: after both its own Mario's update (whose
 * camera state it overwrites, update_mario_info_for_cam) and the runner's, whichever's last in the objects'
 * order. Its view the runner's too (gViewPlayerIndex): what's drawn by its distance from the player, and a
 * star's spawning's cutscene. */
#define CAMERA_WARP 1000.0f
static bool mario_update(struct MarioState *m) {
    /* this console's run's star, grabbed in the air (on_interact): the run's over as Mario lands, or falls into
     * water (act_fall_after_star_grab) */
    if (m->playerIndex == 0 && sGrabbed && m->action != ACT_FALL_AFTER_STAR_GRAB) { report(TRUE); }
    if (in_run() && m->marioObj != NULL && gNetworkPlayers[m->playerIndex].globalIndex != sShared.runner) {
        m->marioObj->header.gfx.node.flags |= GRAPH_RENDER_INVISIBLE;
    }
    if (!sWatching || (m->playerIndex != 0 && gNetworkPlayers[m->playerIndex].globalIndex != sShared.runner)) {
        return false;
    }
    struct MarioState *runner = NULL;
    gViewPlayerIndex = 0;
    for (u8 i = 1; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected && gNetworkPlayers[i].globalIndex == sShared.runner
            && gNetworkPlayers[i].currAreaIndex == gCurrAreaIndex) {
            runner = &gMarioStates[i];
            gViewPlayerIndex = i;
        }
    }
    if (runner == NULL) { return false; } /* not in this area: the camera where it was, until this console follows */
    /* The runner further than Mario goes in a frame (a warp): the camera moved with it, as the game moves the
     * runner's own (level_update.c's instant warps); approaching, its height would take seconds. After
     * following it into another area, the camera from where that area's warp put it onto the runner, its first
     * second (as the camera's set up), under the warp's fade in. */
    f32 dx = runner->pos[0] - sRunnerWas[0], dy = runner->pos[1] - sRunnerWas[1], dz = runner->pos[2] - sRunnerWas[2];
    if (sRunnerSeen && sqr(dx) + sqr(dy) + sqr(dz) > sqr(CAMERA_WARP)) { warp_camera(dx, dy, dz); }
    vec3f_copy(sRunnerWas, runner->pos);
    sRunnerSeen = TRUE;
    if (sFollowFrames != 0 && sCurrPlayMode == PLAY_MODE_NORMAL) {
        if (m->playerIndex == 0) { sFollowFrames--; }
        dx = runner->pos[0] - gLakituState.curFocus[0];
        dy = runner->pos[1] - gLakituState.curFocus[1];
        dz = runner->pos[2] - gLakituState.curFocus[2];
        if (sqr(dx) + sqr(dy) + sqr(dz) > sqr(CAMERA_WARP)) { warp_camera(dx, dy, dz); }
    }
    struct PlayerCameraState *cam = &gPlayerCameraState[0];
    vec3f_copy(cam->pos, runner->pos);
    vec3s_copy(cam->faceAngle, runner->faceAngle);
    cam->action = runner->action;
    struct Surface *floor;
    find_floor(runner->pos[0], runner->pos[1], runner->pos[2], &floor);
    set_room_override(floor != NULL && floor->room > 0 ? floor->room : -1);
    return false;
}

/* This console's runner's warps in its course (on arriving): where to, for its watchers to follow, their
 * cameras on the runner's coordinates, which are only its area's */
static bool on_warp(UNUSED u8 warpType, s16 levelNum, u8 areaIdx, u8 nodeId, UNUSED u32 warpArg) {
    if (sTiming && levelNum == get_level_num_from_course_num(sShared.course)) {
        u8 data[4] = { MSG_AREA, sShared.turn, areaIdx, nodeId };
        send(data, sizeof(data));
    }
    return false;
}

/* This console's runner's star: the one picked, or a fail (a route's has none). With a second star after
 * the 100 coins', the 100 coins' first, which goes on to the second. The star got in the air (the game's fall
 * after a grab, the interaction's action by now): but for the host's Grab, the run's over as Mario lands
 * (mario_update), its time the landing's; under GrabX the timers show the grab's until then. */
static bool on_interact(struct MarioState *m, struct Object *obj, u32 interactType, bool interacted) {
    if (!sTiming || m->playerIndex != 0 || interactType != INTERACT_STAR_OR_KEY || !interacted) { return false; }
    u8 star = (obj->oBehParams >> 24) & 0x1F;
    bool here = gCurrCourseNum == sShared.course;
    bool ok;
    if (sShared.star == STAR_ROUTE) {
        ok = FALSE;
    } else if (sShared.star == STAR_100_COINS && sShared.then != 0) {
        if (here && star == STAR_100_COINS && !sGot100) {
            sGot100 = TRUE;
            return false;
        }
        ok = here && sGot100 && star == sShared.then - 1;
    } else {
        ok = here && star == sShared.star;
    }
    if (!ok || sShared.timerStop == TIMER_GRAB || m->action != ACT_FALL_AFTER_STAR_GRAB) {
        report(ok);
    } else {
        sGrabbed = TRUE;
        sGrabTime = sTime;
        if (sShared.timerStop == TIMER_GRABX) {
            u8 data[4] = { MSG_GRAB, sShared.turn, sTime >> 8, sTime & 0xFF };
            send(data, sizeof(data));
        }
    }
    return false;
}

static bool on_death(struct MarioState *m, UNUSED bool *allowDeath) {
    if (sTiming && m->playerIndex == 0) { report(FALSE); }
    return false;
}

/* a run goes straight into its act */
static bool use_act_select(UNUSED s32 levelNum, bool *useActSelect) {
    if (!sPlaying) { return false; }
    *useActSelect = false;
    return true;
}

/* The HUD. In the game's fonts (as sm64-splitscreen-online's): a run's time at the bottom right, by the
 * camera's icon, for everyone (the runner's own; the others', the runner's last sent, counted on), this
 * player's letters at the bottom left (the player list has everyone's), and a few seconds of a run's result,
 * or the winner, on a translucent box at the top. The time to beat, the one line that stays, in DJUI's font
 * on its own box in the bottom left corner. */
#define HUD_LINE_CHARS 96
#define HUD_LINE_HEIGHT 16
#define HUD_TOP 8
#define HUD_TIME_Y 19    /* print_text's y for the camera icon's row (vanilla's render_hud_camera_status) */
#define HUD_LETTERS_Y 22 /* just above the time to beat's box */
#define HUD_BEAT_SCALE 0.5f

static u16 sShownTime; /* the others': the runner's time as last sent, counted on */

/* the shown time, each frame */
static void shown_time_update(void) {
    static u16 sSent;
    static bool sWasTiming;
    if (!sShared.runTiming || sShared.runStopped) {
        sShownTime = sShared.runTime; /* the run's final, or none yet; or GrabX's grab's, until the landing */
    } else if (!sWasTiming || sShared.runTime != sSent) {
        sShownTime = sSent = sShared.runTime;
    } else if (sShownTime != 0xFFFF && sShownTime < sSent + TIME_FRAMES) {
        sShownTime++; /* on, but not past the runner's next time: a paused runner's stops, and sends none */
    }
    sWasTiming = sShared.runTiming;
}

s32 n64_horse_shown_time(void) {
    return sShownTime;
}

/* a line of the game's text, centered on a translucent box at the top */
static void hud_message(const char *line) {
    s16 get_string_width(u8 *str); /* src/game/ingame_menu.c's, in no header */
    static u8 sText[HUD_LINE_CHARS + 1]; /* a byte a character (level_info.c), and the end's */
    convert_string_ascii_to_sm64(sText, line, false);
    s16 width = get_string_width(sText);
    djui_hud_set_resolution(RESOLUTION_N64);
    djui_hud_set_color(0, 0, 0, 128);
    djui_hud_render_rect(160 - width / 2 - 6, HUD_TOP, width + 12, HUD_LINE_HEIGHT + 6);
    create_dl_ortho_matrix();
    gSPDisplayList(gDisplayListHead++, dl_ia_text_begin);
    gDPSetEnvColor(gDisplayListHead++, 255, 255, 255, 255);
    /* the text's y is its baseline's, from the bottom */
    print_generic_string(get_str_x_pos_from_center(160, sText, 10.0f), SCREEN_HEIGHT - HUD_TOP - HUD_LINE_HEIGHT, sText);
    gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
}

/* the time to beat, in DJUI's font on its own box in the bottom left corner */
static void hud_to_beat(void) {
    char text[32], time[16];
    f32 width, height;
    format_hud_time(time, sizeof(time), sShared.setTime);
    snprintf(text, sizeof(text), "to beat %s", time);
    djui_hud_set_resolution(RESOLUTION_N64);
    djui_hud_set_font(FONT_NORMAL);
    djui_hud_measure_text(text, &width, &height);
    width *= HUD_BEAT_SCALE;
    height *= HUD_BEAT_SCALE;
    djui_hud_set_color(0, 0, 0, 128);
    djui_hud_render_rect(0, SCREEN_HEIGHT - height - 4, width + 8, height + 4);
    djui_hud_set_color(255, 255, 255, 255);
    djui_hud_set_text_color(255, 255, 255, 255);
    djui_hud_print_text(text, 4, SCREEN_HEIGHT - height - 2, HUD_BEAT_SCALE, HUD_BEAT_SCALE);
}

static bool hud_render(UNUSED void (*resetFunc)(void)) {
    if (!sPlaying || n64_lobby_in_menus()) { return false; }
    char line[HUD_LINE_CHARS], time[16], retry[24] = "";
    bool run = sShared.phase == PHASE_RUN;
    if (sShared.phase == PHASE_OVER) {
        snprintf(line, sizeof(line), "%s wins!", name_of(sShared.winner));
        hud_message(line);
    } else if (sMessageFrames != 0) {
        format_time(time, sizeof(time), sShared.lastTime);
        if (sShared.lastRetry != 0) { /* missed, with a retry left (slower than the setter's, when it got it) */
            snprintf(retry, sizeof(retry), ": retry %u of %u", sShared.lastRetry, sShared.retries);
        }
        if (sShared.lastOk) {
            snprintf(line, sizeof(line), "%s got it in %s%s", name_of(sShared.lastRunner), time, retry);
        } else {
            snprintf(line, sizeof(line), "%s didn't get it%s", name_of(sShared.lastRunner), retry);
        }
        hud_message(line);
    } else if (run && sShared.runPaused && sShared.runner != me()) { /* the runner's pause, which only it sees */
        snprintf(line, sizeof(line), "%s paused", name_of(sShared.runner));
        hud_message(line);
    }
    if (run && !sShared.warmup && sShared.runner != sShared.setter) { hud_to_beat(); }

    /* the HUD font's labels, drawn now (render_text_labels: the game's own for this frame are drawn) */
    bool running = run && sShared.runner == me() && sTiming;
    if (running || (run && (sShared.runTiming || sShared.stage == STAGE_END))) {
        format_hud_time(time, sizeof(time), running ? (grab_shown() ? sGrabTime : sTime) : sShownTime);
        print_text(266 - 12 * (s32) strlen(time) - 4, HUD_TIME_Y, time);
    }
    u8 length = word_length(), mine = sShared.letters[me()];
    if (is_in(me()) || mine != 0) {
        char letters[WORD_MAX + 1] = { 0 };
        for (u8 i = 0; i < length; i++) { letters[i] = i < mine ? sShared.word[i] : '@'; } /* '@': a dash */
        print_text(22, HUD_LETTERS_Y, letters);
    }
    render_text_labels();
    create_dl_ortho_matrix(); /* DJUI's, as its render had it */
    return false;
}

/* ---- the setup, which the file select's HORSE button opens (n64/src/menu/file_select.c): the host's to
 * change, the others' showing it as it goes; its Start starts the game for everyone, B goes back to the file
 * select. A letter each for the word, and when a run's time stops (enum HorseTimerStop). ---- */

static unsigned int sLetters[WORD_MAX]; /* 0 none, else 1 + the letter's place in A to Z */
static unsigned int sTimerStop;
static struct DjuiSelectionbox *sLetterBoxes[WORD_MAX], *sTimerStopBox;
static bool sSetupOpen, sSetupHost, sSetupStarting, sSetupPending;

static unsigned int letter_choice(char c) {
    return c >= 'A' && c <= 'Z' ? c - 'A' + 1 : 0;
}

/* the letters chosen, the gaps closed up; a word has one at least */
static void word_changed(UNUSED struct DjuiBase *caller) {
    char word[WORD_MAX] = { 0 };
    u8 n = 0;
    for (u8 i = 0; i < WORD_MAX; i++) {
        if (sLetters[i] != 0) { word[n++] = 'A' + sLetters[i] - 1; }
    }
    if (n != 0) { memcpy(sStorage.word, word, WORD_MAX); }
}

static void timer_stop_changed(UNUSED struct DjuiBase *caller) {
    sStorage.timerStop = sTimerStop;
}

static void setup_start(UNUSED struct DjuiBase *caller) {
    sSetupStarting = TRUE;
    djui_panel_shutdown();
}

static void setup_destroy(UNUSED struct DjuiBase *caller) {
    if (sSetupHost) {
        n64_mod_storage_save(&gModHorse);
        if (sSetupStarting) { n64_file_select_start(N64_HORSE_FILE); }
    }
    sSetupOpen = sSetupStarting = FALSE;
}

static void setup_panel_create(bool host) {
    static char *sChoices[27] = { "-", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                  "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z" };
    static char *sTimerChoices[3] = { "GrabX", "Grab", "XCam" };
    const char *word = host ? sStorage.word : sShared.word;
    struct DjuiThreePanel *panel = djui_panel_menu_create("HORSE", false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    /* room for its ten rows: a lower header, the rows closer together, Start a box's height */
    djui_three_panel_set_min_header_size(panel, 48);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 2);
    for (u8 i = 0; i < WORD_MAX; i++) {
        char label[16];
        snprintf(label, sizeof(label), "Letter %u", i + 1);
        sLetters[i] = letter_choice(word[i]);
        sLetterBoxes[i] = djui_selectionbox_create(body, label, sChoices, 27, &sLetters[i], host ? word_changed : NULL);
        if (!host) { djui_base_set_enabled(&sLetterBoxes[i]->base, false); }
    }
    sTimerStop = host ? sStorage.timerStop : sShared.timerStop;
    sTimerStopBox = djui_selectionbox_create(body, "Timer stop", sTimerChoices, 3, &sTimerStop,
                                             host ? timer_stop_changed : NULL);
    if (!host) { djui_base_set_enabled(&sTimerStopBox->base, false); }
    struct DjuiButton *start = djui_button_create(body, "Start", DJUI_BUTTON_STYLE_NORMAL, setup_start);
    djui_base_set_size(&start->base, 1.0f, 32);
    if (!host) { djui_base_set_enabled(&start->base, false); }
    struct DjuiPanel *p = djui_panel_add(NULL, panel, host ? &start->base : NULL); /* A starts it straight away */
    if (p) { p->on_panel_destroy = setup_destroy; }
    gInteractableOverridePad = true; /* the controller the panel's, as the pause panel has it */
    sSetupOpen = TRUE;
    sSetupHost = host;
}

/* The file select's HORSE button: the host's setup (a player's shows the host's, setup_update), once the
 * click's button is up, or its Start, focused, would take it. */
void n64_horse_setup(void) {
    if (n64_lobby_watching() || sSetupOpen || djui_panel_is_active()) { return; }
    sSetupPending = TRUE;
}

/* Each frame: the host's setup open for everyone, its word and timer as they go; B closes the host's (a root
 * panel's back only closes the pause panel, djui_panel_back). */
static void setup_update(void) {
    static u16 sButtons;
    bool fileSelect = n64_lobby_in_file_select();
    if (gNetworkType != NT_CLIENT) {
        if (sSetupPending && !(gPlayer1Controller->buttonDown & (A_BUTTON | B_BUTTON | START_BUTTON))) {
            sSetupPending = FALSE;
            if (fileSelect && !sSetupOpen && !djui_panel_is_active()) { setup_panel_create(true); }
        }
        if (sSetupOpen && (!fileSelect || ((gInteractablePad.button & B_BUTTON) && !(sButtons & B_BUTTON)))) {
            djui_panel_shutdown();
        }
        sShared.setup = sSetupOpen;
    } else if (!sSetupOpen && sShared.setup && fileSelect && !djui_panel_is_active()) {
        setup_panel_create(false);
    } else if (sSetupOpen && (!sShared.setup || !fileSelect)) {
        djui_panel_shutdown();
    } else if (sSetupOpen) {
        for (u8 i = 0; i < WORD_MAX; i++) {
            unsigned int letter = letter_choice(sShared.word[i]);
            if (letter == sLetters[i]) { continue; }
            sLetters[i] = letter;
            djui_selectionbox_update_value(&sLetterBoxes[i]->base);
        }
        if (sTimerStop != sShared.timerStop) {
            sTimerStop = sShared.timerStop;
            djui_selectionbox_update_value(&sTimerStopBox->base);
        }
    }
    sButtons = gInteractablePad.button;
}

/* ---- the game's start and end, and its save ---- */

static u8 sHorseSave[sizeof(struct SaveBuffer)]; /* the host's: HORSE's, which nothing writes to the cartridge */
static u8 sHostSave[sizeof(struct SaveBuffer)];  /* a player's: the host's save from before, back after */

bool n64_horse_button(void) {
    return n64_mod_enabled(&gModHorse);
}

/* The game's start on the HORSE button (n64/src/lobby.c), file A's: the host's save becomes HORSE's own,
 * before its players get it with the start, and its game starts with everyone in, the host setting; a
 * player keeps the host's save it had for after. */
void n64_horse_begin(void) {
    if (gNetworkType != NT_CLIENT) {
        bzero(sHorseSave, sizeof(sHorseSave));
        gOverrideEeprom = sHorseSave;
        save_file_load_all(TRUE);
        struct SaveFile *file = &gSaveBuffer.files[0][0]; /* a 120 stars' save: no course intros, nor most dialogs */
        file->flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP | SAVE_FLAG_HAVE_VANISH_CAP
                      | SAVE_FLAG_HAVE_KEY_1 | SAVE_FLAG_HAVE_KEY_2 | SAVE_FLAG_UNLOCKED_BASEMENT_DOOR
                      | SAVE_FLAG_UNLOCKED_UPSTAIRS_DOOR | SAVE_FLAG_DDD_MOVED_BACK | SAVE_FLAG_MOAT_DRAINED
                      | SAVE_FLAG_UNLOCKED_PSS_DOOR | SAVE_FLAG_UNLOCKED_WF_DOOR | SAVE_FLAG_UNLOCKED_CCM_DOOR
                      | SAVE_FLAG_UNLOCKED_JRB_DOOR | SAVE_FLAG_UNLOCKED_BITDW_DOOR | SAVE_FLAG_UNLOCKED_BITFS_DOOR
                      | SAVE_FLAG_UNLOCKED_50_STAR_DOOR | SAVE_FLAG_COLLECTED_TOAD_STAR_1 | SAVE_FLAG_COLLECTED_TOAD_STAR_2
                      | SAVE_FLAG_COLLECTED_TOAD_STAR_3 | SAVE_FLAG_COLLECTED_MIPS_STAR_1 | SAVE_FLAG_COLLECTED_MIPS_STAR_2;
        for (u8 course = COURSE_MIN; course <= COURSE_STAGES_MAX; course++) {
            file->courseStars[course - 1] |= 0x7F; /* a main course's seven */
            file->courseStars[course] |= 0x80;     /* its cannon open: the next byte's top bit */
        }
        for (u8 course = COURSE_BITDW; course <= COURSE_SA; course++) { file->courseStars[course - 1] |= 0x01; }
        file->courseStars[COURSE_PSS - 1] |= 0x02; /* PSS's two */
        gSaveFileModified = TRUE;
        save_file_do_save(0, TRUE);
        sShared.in = 0;
        for (u8 i = 0; i < MAX_PLAYERS; i++) {
            if (gNetworkPlayers[i].connected) { sShared.in |= 1 << gNetworkPlayers[i].globalIndex; }
        }
        bzero(sShared.letters, sizeof(sShared.letters));
        sShared.runner = MAX_PLAYERS;
        sShared.pickCourse = COURSE_MIN;
        sShared.pickStar = 0;
        sShared.pickAct = star_act(0);
        sShared.pickSetting = default_setting(COURSE_MIN);
        sShared.pickThen = 0;
        start_vote();
    } else if (gOverrideEeprom != NULL) {
        memcpy(sHostSave, gOverrideEeprom, sizeof(sHostSave));
    }
    sEnterTurn = sReadyTurn = -1;
    sTiming = sReported = sDone = sWatching = sGrabbed = FALSE;
    sMessageFrames = 0;
    sResults = sShared.results;
    sPlaying = TRUE;
}

/* Back in the menus (n64/src/lobby.c): the save from before the game */
void n64_horse_end(void) {
    if (!sPlaying) { return; }
    sPlaying = FALSE;
    if (sPickOpen || sReadyOpen || sVoteOpen) { djui_panel_shutdown(); }
    if (gNetworkType != NT_CLIENT) { sShared.phase = PHASE_NONE; }
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        network_player_set_description(&gNetworkPlayers[i], NULL, 0, 0, 0, 0);
    }
    sWatching = FALSE;
    set_room_override(-1);
    gViewPlayerIndex = 0;
    gBehaviorValues.ShowStarDialog = TRUE;
    if (gOverrideEeprom == sHorseSave) {
        gOverrideEeprom = NULL; /* the host's own */
    } else if (gOverrideEeprom != NULL) {
        memcpy(gOverrideEeprom, sHostSave, sizeof(sHostSave));
    }
    save_file_load_all(TRUE);
}

const struct BuiltinMod gModHorse = {
    .name = "HORSE",
    .description = "A star's time as the shot: match the setter's, or earn a letter of the word.",
    .incompatible = "gamemode romhack",
    .hooks = { .HOOK_UPDATE = update, .HOOK_BEFORE_MARIO_UPDATE = before_mario_update,
               .HOOK_MARIO_UPDATE = mario_update, .HOOK_ALLOW_INTERACT = allow_interact,
               .HOOK_ON_INTERACT = on_interact, .HOOK_ON_WARP = on_warp,
               .HOOK_ON_DEATH = on_death,
               .HOOK_USE_ACT_SELECT = use_act_select, .HOOK_ON_HUD_RENDER = hud_render },
    .shared = &sShared,
    .sharedSize = sizeof(sShared),
    .storage = &sStorage,
    .storageSize = sizeof(sStorage),
    .on_message = on_message,
};
