/* HORSE, the basketball game with a star's time as the shot (sm64-splitscreen-online's, for a room's
 * players): the setter picks a star and gets it in a time, then each other player runs it in turn; one slower,
 * or who doesn't get it, earns a letter of the word, and the round's fastest sets the next star. The word's
 * letters (MARIO's five unless the host picks another word) put a player out; the last one in wins.
 * With the mod on, the file select's sound button is HORSE's, which takes the room into a game on a save of
 * its own, in file A's place in memory only (no stars, every cap switch pressed), dropped when the room is
 * back in the menus. The game is the host's: it keeps the turns (its shared values), the setter's pick and
 * each run's result come to it as messages. A run goes straight into the star's act (no act selector) and
 * is timed from when the course has loaded to the star's grab; another star, a death or leaving the course
 * fails it. Everyone sees the setter's pick panel, and watches the runs: a run's course loads fresh for it (its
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
#include "game/interaction.h"
#include "game/mario.h"
#include "game/object_helpers.h"
#include "game/level_info.h"
#include "game/level_update.h"
#include "game/ingame_menu.h"
#include "game/print.h"
#include "game/save_file.h"
#include "game/segment2.h"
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

#define OVER_FRAMES 150     /* the winner's message, before the room goes back to the menus */
#define MESSAGE_FRAMES 120  /* a run's result's message */

enum Message { MSG_CHOICE, MSG_PICK, MSG_RESULT, MSG_DONE, MSG_TIME };
#define TIME_FRAMES 15 /* how often a runner sends its time, for the others' timers */

static char sStorage[WORD_MAX] = "MARIO"; /* the host's word, on its EEPROM */
static struct HorseShared sShared;        /* the host's, for everyone */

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

static void format_star(char *out, size_t size, u8 course, u8 star) {
    if (star == 6) {
        snprintf(out, size, "%s: 100 Coins", get_level_name(course, get_level_num_from_course_num(course), 1));
    } else {
        snprintf(out, size, "%s", get_star_name(course, star + 1));
    }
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
    sShared.turn++;
}

static void start_run(u8 runner) {
    sShared.phase = PHASE_RUN;
    sShared.stage = STAGE_WAIT;
    sShared.runner = runner;
    sShared.runTiming = FALSE;
    sShared.runTime = 0;
    sShared.turn++;
}

static void game_over(void) {
    sShared.winner = next_in(MAX_PLAYERS - 1); /* the one left */
    sShared.phase = PHASE_OVER;
    sShared.turn++;
    sOverFrames = 0;
    sReturning = FALSE;
}

/* A run's result, as its runner gets the star or fails: the letters and the round's best now, for its
 * message; the next turn once everyone's out of the course (host_next). */
static void host_result(bool ok, u16 time) {
    u8 r = sShared.runner;
    sShared.results++;
    sShared.lastRunner = r;
    sShared.lastOk = ok;
    sShared.lastTime = time;
    sShared.runTiming = FALSE;
    sShared.runTime = time;
    if (r == sShared.setter) {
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
                sShared.stage = STAGE_GO;
            }
            break;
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

/* a setter's choice so far or its pick, a runner's result or its being done */
static void on_message(u8 fromGlobalIndex, const u8 *data, u16 length) {
    if (length < 2 || data[1] != sShared.turn) { return; } /* for a turn that's over */
    bool star = length == 4 && data[2] >= COURSE_MIN && data[2] <= COURSE_STAGES_MAX && data[3] <= 6;
    bool setter = sShared.phase == PHASE_PICK && fromGlobalIndex == sShared.setter;
    bool runner = sShared.phase == PHASE_RUN && fromGlobalIndex == sShared.runner;
    if (data[0] == MSG_CHOICE && setter && star) {
        sShared.pickCourse = data[2];
        sShared.pickStar = data[3];
    } else if (data[0] == MSG_PICK && setter && star) {
        sShared.course = sShared.pickCourse = data[2];
        sShared.star = sShared.pickStar = data[3];
        start_run(fromGlobalIndex);
    } else if (data[0] == MSG_RESULT && length == 5 && runner && sShared.stage == STAGE_GO) {
        host_result(data[2], data[3] << 8 | data[4]);
    } else if (data[0] == MSG_DONE && length == 2 && runner && sShared.stage == STAGE_END) {
        sShared.stage = STAGE_LEAVE;
    } else if (data[0] == MSG_TIME && length == 4 && runner && sShared.stage == STAGE_GO) {
        sShared.runTiming = TRUE;
        sShared.runTime = data[2] << 8 | data[3];
    }
}

/* ---- each console's part: the pick panel, the runs ---- */

static bool sPlaying;
static s16 sEnterTurn = -1; /* the run this console went into the course for */
static bool sWatching;      /* in the run's course, watching it */
static bool sTiming, sReported, sDone;
static u16 sTime;
static u8 sMessageFrames, sResults;
static void shown_time_update(void);

s32 n64_horse_run_time(void) {
    return sTiming ? sTime : -1;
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

static void warp(s16 level, s16 node) {
    initiate_warp(level, 1, node, 0);
    play_transition(WARP_TRANSITION_FADE_INTO_COLOR, 30, 0xFF, 0xFF, 0xFF);
    level_set_transition(30, NULL);
    set_play_mode(sWarpDest.type == WARP_TYPE_CHANGE_LEVEL ? PLAY_MODE_CHANGE_LEVEL : PLAY_MODE_CHANGE_AREA);
}

static void report(bool ok) {
    u8 data[5] = { MSG_RESULT, sShared.turn, ok, sTime >> 8, sTime & 0xFF };
    sReported = TRUE;
    sTiming = FALSE;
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

/* The pick panel, everyone's: the setter's to choose with, the others' showing its choice as it goes.
 * Closed (B), it stays closed a while: time to pause. */
#define PICK_CLOSED_FRAMES 90
static unsigned int sPickCourse, sPickStar;
static bool sPickOpen, sPickSetting, sPicked;
static u8 sPickClosedFrames;
static struct DjuiText *sPickName;
static struct DjuiSelectionbox *sPickCourseBox, *sPickStarBox;

static void pick_name(void) {
    char name[64];
    format_star(name, sizeof(name), sPickCourse + COURSE_MIN, sPickStar);
    djui_text_set_text(sPickName, name);
}

static void pick_changed(UNUSED struct DjuiBase *caller) {
    u8 data[4] = { MSG_CHOICE, sShared.turn, sPickCourse + COURSE_MIN, sPickStar };
    send(data, sizeof(data));
    pick_name();
}

static void pick_go(UNUSED struct DjuiBase *caller) {
    u8 data[4] = { MSG_PICK, sShared.turn, sPickCourse + COURSE_MIN, sPickStar };
    send(data, sizeof(data));
    sPicked = TRUE;
    djui_panel_shutdown();
}

static void pick_destroy(UNUSED struct DjuiBase *caller) {
    if (!sPicked) { sPickClosedFrames = PICK_CLOSED_FRAMES; }
    sPickOpen = sPicked = FALSE;
}

static void pick_panel_create(bool setting) {
    static char sCourseNames[COURSE_STAGES_COUNT][32];
    static char *sCourseChoices[COURSE_STAGES_COUNT];
    static char *sStarChoices[7] = { "1", "2", "3", "4", "5", "6", "100 Coins" };
    for (u8 i = 0; i < COURSE_STAGES_COUNT; i++) {
        snprintf(sCourseNames[i], sizeof(sCourseNames[i]), "%s",
                 get_level_name(i + COURSE_MIN, get_level_num_from_course_num(i + COURSE_MIN), 1));
        sCourseChoices[i] = sCourseNames[i];
    }
    static char sTitle[32];
    snprintf(sTitle, sizeof(sTitle), "%s PICKS", name_of(sShared.setter)); /* the others': who picks */
    for (char *c = sTitle; *c != '\0'; c++) { if (*c >= 'a' && *c <= 'z') { *c -= 'a' - 'A'; } }
    sPickCourse = sShared.pickCourse - COURSE_MIN;
    sPickStar = sShared.pickStar;
    struct DjuiThreePanel *panel = djui_panel_menu_create(setting ? "PICK A STAR" : sTitle, false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    void (*changed)(struct DjuiBase *) = setting ? pick_changed : NULL;
    sPickCourseBox = djui_selectionbox_create(body, "Course", sCourseChoices, COURSE_STAGES_COUNT, &sPickCourse, changed);
    sPickStarBox = djui_selectionbox_create(body, "Star", sStarChoices, 7, &sPickStar, changed);
    sPickName = djui_text_create(body, "");
    djui_base_set_size_type(&sPickName->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&sPickName->base, 1.0f, 64);
    djui_base_set_color(&sPickName->base, 220, 220, 220, 255);
    djui_text_set_alignment(sPickName, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
    struct DjuiButton *go = djui_button_create(body, "Go", DJUI_BUTTON_STYLE_NORMAL, pick_go);
    if (!setting) {
        djui_base_set_enabled(&sPickCourseBox->base, false);
        djui_base_set_enabled(&sPickStarBox->base, false);
        djui_base_set_enabled(&go->base, false);
    }
    struct DjuiPanel *p = djui_panel_add(NULL, panel, NULL);
    if (p) { p->on_panel_destroy = pick_destroy; }
    gInteractableOverridePad = true; /* the controller the panel's, not Mario's, as the pause panel has it */
    sPickOpen = TRUE;
    sPickSetting = setting;
    pick_name();
}

/* the others' panels: the setter's choice, as it changes */
static void pick_follow(void) {
    unsigned int course = sShared.pickCourse - COURSE_MIN, star = sShared.pickStar;
    if (course == sPickCourse && star == sPickStar) { return; }
    sPickCourse = course;
    sPickStar = star;
    djui_selectionbox_update_value(&sPickCourseBox->base);
    djui_selectionbox_update_value(&sPickStarBox->base);
    pick_name();
}

static void player_update(void) {
    struct MarioState *m = &gMarioStates[0];
    static u16 sPickButtons;
    bool picking = sShared.phase == PHASE_PICK;
    bool setting = picking && sShared.setter == me();
    if (sPickOpen && (!picking || sPickSetting != setting)) { djui_panel_shutdown(); }
    if (sPickOpen && (gInteractablePad.button & B_BUTTON) && !(sPickButtons & B_BUTTON)) {
        djui_panel_shutdown(); /* B: a root panel's back only closes the pause panel (djui_panel_back) */
    }
    sPickButtons = gInteractablePad.button;
    if (sPickClosedFrames != 0) { sPickClosedFrames--; }
    if (picking && !sPickOpen && sPickClosedFrames == 0 && in_hub() && can_warp() && !djui_panel_is_active()) {
        pick_panel_create(setting); /* not while paused (can_warp) */
    }
    if (sPickOpen && !sPickSetting) { pick_follow(); }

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
                sTiming = sReported = sDone = FALSE;
                gCurrActNum = sShared.star < 6 ? sShared.star + 1 : 1;
                warp(level, 0x0A);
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
                } else if (sTiming && sTime != 0xFFFF) {
                    sTime++;
                    if (sTime % TIME_FRAMES == 0) { send_time(); }
                }
                if (sReported && !sDone && can_warp()) { done(); } /* its star's dance over */
            } else {
                sWatching = TRUE; /* hidden, the camera on the runner (mario_update) */
                if (m->action != ACT_DISAPPEARED && sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive) {
                    set_mario_action(m, ACT_DISAPPEARED, 0);
                }
            }
            return;
        }
        if (running && sTiming) { report(FALSE); } /* left the course */
        if (running && sReported && !sDone) { done(); } /* out of it: a death's warp, or an exit */
    }
    if (sShared.phase != PHASE_OVER && !in_hub() && can_warp()) { /* back from a run (the game's start) */
        warp(LEVEL_CASTLE_GROUNDS, 0x04);
    }
}

/* ---- the hooks ---- */

static bool update(void) {
    if (gNetworkType != NT_CLIENT) {
        memcpy(sShared.word, sStorage, WORD_MAX);
        host_update();
    }
    if (sPlaying && n64_lobby_in_menus() == FALSE) { player_update(); }
    if (sPlaying) {
        shown_time_update();
        if (!sWatching) { set_room_override(-1); }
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

/* A run's star doesn't take its runner out of the course (nor to the save's dialog, a save HORSE drops): the
 * run's over as it's grabbed, and after the dance the runner goes back to the castle grounds. */
static bool allow_interact(struct MarioState *m, struct Object *obj, u32 interactType, UNUSED bool *allowInteract) {
    if (sTiming && m->playerIndex == 0 && interactType == INTERACT_STAR_OR_KEY) {
        obj->oInteractionSubtype |= INT_SUBTYPE_NO_EXIT;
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
 * order. */
static bool mario_update(struct MarioState *m) {
    if (in_run() && m->marioObj != NULL && gNetworkPlayers[m->playerIndex].globalIndex != sShared.runner) {
        m->marioObj->header.gfx.node.flags |= GRAPH_RENDER_INVISIBLE;
    }
    if (!sWatching || (m->playerIndex != 0 && gNetworkPlayers[m->playerIndex].globalIndex != sShared.runner)) {
        return false;
    }
    struct MarioState *runner = NULL;
    for (u8 i = 1; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected && gNetworkPlayers[i].globalIndex == sShared.runner) { runner = &gMarioStates[i]; }
    }
    if (runner == NULL) { return false; }
    struct PlayerCameraState *cam = &gPlayerCameraState[0];
    vec3f_copy(cam->pos, runner->pos);
    vec3s_copy(cam->faceAngle, runner->faceAngle);
    cam->action = runner->action;
    struct Surface *floor;
    find_floor(runner->pos[0], runner->pos[1], runner->pos[2], &floor);
    set_room_override(floor != NULL && floor->room > 0 ? floor->room : -1);
    return false;
}

/* this console's runner's star: the one picked, or a fail */
static bool on_interact(struct MarioState *m, struct Object *obj, u32 interactType, bool interacted) {
    if (sTiming && m->playerIndex == 0 && interactType == INTERACT_STAR_OR_KEY && interacted) {
        report(gCurrCourseNum == sShared.course && ((obj->oBehParams >> 24) & 0x1F) == sShared.star);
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
    if (!sShared.runTiming) {
        sShownTime = sShared.runTime; /* the run's final, or none yet */
    } else if (!sWasTiming || sShared.runTime != sSent) {
        sShownTime = sSent = sShared.runTime;
    } else if (sShownTime != 0xFFFF) {
        sShownTime++;
    }
    sWasTiming = sShared.runTiming;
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
    char line[HUD_LINE_CHARS], time[16];
    bool run = sShared.phase == PHASE_RUN;
    if (sShared.phase == PHASE_OVER) {
        snprintf(line, sizeof(line), "%s wins!", name_of(sShared.winner));
        hud_message(line);
    } else if (sMessageFrames != 0) {
        format_time(time, sizeof(time), sShared.lastTime);
        snprintf(line, sizeof(line), sShared.lastOk ? "%s got it in %s" : "%s didn't get it",
                 name_of(sShared.lastRunner), time);
        hud_message(line);
    }
    if (run && sShared.runner != sShared.setter) { hud_to_beat(); }

    /* the HUD font's labels, drawn now (render_text_labels: the game's own for this frame are drawn) */
    bool running = run && sShared.runner == me() && sTiming;
    if (running || (run && (sShared.runTiming || sShared.stage == STAGE_END))) {
        format_hud_time(time, sizeof(time), running ? sTime : sShownTime);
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

/* ---- the word's panel, from the Mods panel: a letter each, the host's to change ---- */

static unsigned int sLetters[WORD_MAX]; /* 0 none, else 1 + the letter's place in A to Z */

/* the letters chosen, the gaps closed up; a word has one at least */
static void word_changed(UNUSED struct DjuiBase *caller) {
    char word[WORD_MAX] = { 0 };
    u8 n = 0;
    for (u8 i = 0; i < WORD_MAX; i++) {
        if (sLetters[i] != 0) { word[n++] = 'A' + sLetters[i] - 1; }
    }
    if (n != 0) { memcpy(sStorage, word, WORD_MAX); }
}

static void word_panel_destroy(UNUSED struct DjuiBase *caller) {
    if (gNetworkType != NT_CLIENT) { n64_mod_storage_save(&gModHorse); }
}

static void word_panel_create(struct DjuiBase *caller) {
    static char *sChoices[27] = { "-", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                  "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z" };
    const char *word = gNetworkType != NT_CLIENT ? sStorage : sShared.word;
    struct DjuiThreePanel *panel = djui_panel_menu_create("HORSE", false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4); /* room for the letters and Back */
    for (u8 i = 0; i < WORD_MAX; i++) {
        char label[16];
        snprintf(label, sizeof(label), "Letter %u", i + 1);
        sLetters[i] = word[i] >= 'A' && word[i] <= 'Z' ? word[i] - 'A' + 1 : 0;
        struct DjuiSelectionbox *box = djui_selectionbox_create(body, label, sChoices, 27, &sLetters[i], word_changed);
        if (!n64_host_settings_editable()) { djui_base_set_enabled(&box->base, false); }
    }
    djui_button_create(body, DLANG(MENU, BACK), DJUI_BUTTON_STYLE_BACK, djui_panel_menu_back);

    struct DjuiPanel *p = djui_panel_add(caller, panel, NULL);
    if (p) { p->on_panel_destroy = word_panel_destroy; }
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
        gSaveBuffer.files[0][0].flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP
                                        | SAVE_FLAG_HAVE_VANISH_CAP;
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
        start_pick(me());
    } else if (gOverrideEeprom != NULL) {
        memcpy(sHostSave, gOverrideEeprom, sizeof(sHostSave));
    }
    sEnterTurn = -1;
    sTiming = sReported = sDone = sWatching = FALSE;
    sMessageFrames = 0;
    sResults = sShared.results;
    sPlaying = TRUE;
}

/* Back in the menus (n64/src/lobby.c): the save from before the game */
void n64_horse_end(void) {
    if (!sPlaying) { return; }
    sPlaying = FALSE;
    if (sPickOpen) { djui_panel_shutdown(); }
    if (gNetworkType != NT_CLIENT) { sShared.phase = PHASE_NONE; }
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        network_player_set_description(&gNetworkPlayers[i], NULL, 0, 0, 0, 0);
    }
    sWatching = FALSE;
    set_room_override(-1);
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
    .hooks = { .HOOK_UPDATE = update, .HOOK_BEFORE_MARIO_UPDATE = before_mario_update,
               .HOOK_MARIO_UPDATE = mario_update, .HOOK_ALLOW_INTERACT = allow_interact,
               .HOOK_ON_INTERACT = on_interact,
               .HOOK_ON_DEATH = on_death,
               .HOOK_USE_ACT_SELECT = use_act_select, .HOOK_ON_HUD_RENDER = hud_render },
    .shared = &sShared,
    .sharedSize = sizeof(sShared),
    .storage = sStorage,
    .storageSize = sizeof(sStorage),
    .on_message = on_message,
    .panelName = "HORSE Word",
    .panel = word_panel_create,
};
