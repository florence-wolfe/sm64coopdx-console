/* HORSE, the basketball game with a star's time as the shot (sm64-splitscreen-online's, for a room's
 * players): the setter picks a star and gets it in a time, then each other player runs it in turn; one slower,
 * or who doesn't get it, earns a letter of the word, and the round's fastest sets the next star. The word's
 * letters (MARIO's five unless the host picks another word) put a player out; the last one in wins.
 * With the mod on, the file select's sound button is HORSE's, which takes the room into a game on a save of
 * its own, in file A's place in memory only (120 stars, every cap switch pressed, every door open: no course
 * intros nor most dialogs), dropped when the room is back in the menus. The game is the host's: it keeps the turns (its shared values), the setter's pick and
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
#include "game/moving_texture.h"
#include "game/object_helpers.h"
#include "game/object_list_processor.h"
#include "game/level_info.h"
#include "game/level_update.h"
#include "game/ingame_menu.h"
#include "game/print.h"
#include "game/save_file.h"
#include "game/segment2.h"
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

/* The run's setting, before a warp into its course: returns the area to go into. Bowser's sub deletes itself
 * once the save has the Fire Sea's key or the upstairs door (bhv_bowsers_sub_loop), which HORSE's has. */
static s16 apply_setting(void) {
    extern struct SaveBuffer gSaveBuffer; /* src/game/save_file.c */
    u8 course = sShared.course, setting = sShared.setting;
    if (course == COURSE_TTC) { gTTCSpeedSetting = setting; }
    if (course == COURSE_WDW) { gPaintingMarioYEntry = sWdwEntryHeights[setting]; }
    if (course == COURSE_DDD) {
        u32 sub = SAVE_FLAG_HAVE_KEY_2 | SAVE_FLAG_UNLOCKED_UPSTAIRS_DOOR;
        for (u8 slot = 0; slot < 2; slot++) {
            u32 *flags = &gSaveBuffer.files[gCurrSaveFileNum - 1][slot].flags;
            *flags = setting == DDD_NO_SUB ? *flags | sub : *flags & ~sub;
        }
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
    s32 settingIndex = length == 6 ? course_setting(data[2]) : -1;
    bool star = length == 6 && data[2] >= COURSE_MIN && data[2] <= COURSE_STAGES_MAX && data[3] <= 6
                && data[4] >= 1 && data[4] <= 6
                && (settingIndex >= 0 ? data[5] < sCourseSettings[settingIndex].count : data[5] == 0);
    bool setter = sShared.phase == PHASE_PICK && fromGlobalIndex == sShared.setter;
    bool runner = sShared.phase == PHASE_RUN && fromGlobalIndex == sShared.runner;
    if (data[0] == MSG_CHOICE && setter && star) {
        sShared.pickCourse = data[2];
        sShared.pickStar = data[3];
        sShared.pickAct = data[4];
        sShared.pickSetting = data[5];
    } else if (data[0] == MSG_PICK && setter && star) {
        sShared.course = sShared.pickCourse = data[2];
        sShared.star = sShared.pickStar = data[3];
        sShared.act = sShared.pickAct = data[4];
        sShared.setting = sShared.pickSetting = data[5];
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

static void warp(s16 level, s16 area, s16 node) {
    initiate_warp(level, area, node, 0);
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

/* The pick panel, everyone's: the setter's to choose with, the others' showing its choice as it goes. The
 * course, the star, the act it loads as (the star's own unless changed), and the course's setting if it has
 * one (its box only shown for it). Closed (B), it stays closed a while: time to pause. */
#define PICK_CLOSED_FRAMES 90
static unsigned int sPickCourse, sPickStar, sPickAct, sPickSettings[COURSE_SETTINGS];
static bool sPickOpen, sPickSetter, sPicked;
static u8 sPickClosedFrames;
static struct DjuiText *sPickName;
static struct DjuiSelectionbox *sPickCourseBox, *sPickStarBox, *sPickActBox, *sPickSettingBoxes[COURSE_SETTINGS];

/* the choice as the setter's message has it: course, star, act (1-6) and setting */
static void pick_choice(u8 *data) {
    s32 i = course_setting(sPickCourse + COURSE_MIN);
    data[0] = sPickCourse + COURSE_MIN;
    data[1] = sPickStar;
    data[2] = sPickAct + 1;
    data[3] = i >= 0 ? sPickSettings[i] : 0;
}

/* the star's name, and the one the course loads as if it isn't its own */
static void pick_show(void) {
    char name[64], act[64], text[140];
    u8 course = sPickCourse + COURSE_MIN;
    format_star(name, sizeof(name), course, sPickStar);
    if (sPickAct + 1 == star_act(sPickStar)) {
        snprintf(text, sizeof(text), "%s", name);
    } else {
        format_star(act, sizeof(act), course, sPickAct);
        snprintf(text, sizeof(text), "%s\nas %s", name, act);
    }
    djui_text_set_text(sPickName, text);
    for (u32 i = 0; i < COURSE_SETTINGS; i++) {
        djui_base_set_visible(&sPickSettingBoxes[i]->base, sCourseSettings[i].course == course);
    }
}

static void pick_changed(UNUSED struct DjuiBase *caller) {
    u8 data[6] = { MSG_CHOICE, sShared.turn };
    pick_choice(data + 2);
    send(data, sizeof(data));
    pick_show();
}

/* a new course or star: its own act, and the course's usual setting */
static void pick_star_changed(struct DjuiBase *caller) {
    sPickAct = star_act(sPickStar) - 1;
    djui_selectionbox_update_value(&sPickActBox->base);
    for (u32 i = 0; i < COURSE_SETTINGS; i++) {
        sPickSettings[i] = sCourseSettings[i].initial;
        djui_selectionbox_update_value(&sPickSettingBoxes[i]->base);
    }
    pick_changed(caller);
}

static void pick_go(UNUSED struct DjuiBase *caller) {
    u8 data[6] = { MSG_PICK, sShared.turn };
    pick_choice(data + 2);
    send(data, sizeof(data));
    sPicked = TRUE;
    djui_panel_shutdown();
}

static void pick_destroy(UNUSED struct DjuiBase *caller) {
    if (!sPicked) { sPickClosedFrames = PICK_CLOSED_FRAMES; }
    sPickOpen = sPicked = FALSE;
}

/* the panel's values: the setter's choice so far, as the host has it */
static void pick_from_shared(void) {
    s32 i = course_setting(sShared.pickCourse);
    sPickCourse = sShared.pickCourse - COURSE_MIN;
    sPickStar = sShared.pickStar;
    sPickAct = sShared.pickAct - 1;
    for (u32 j = 0; j < COURSE_SETTINGS; j++) {
        sPickSettings[j] = (s32) j == i ? sShared.pickSetting : sCourseSettings[j].initial;
    }
}

static void pick_panel_create(bool setter) {
    static char sCourseNames[COURSE_STAGES_COUNT][32];
    static char *sCourseChoices[COURSE_STAGES_COUNT];
    static char *sStarChoices[7] = { "1", "2", "3", "4", "5", "6", "100 Coins" };
    static char *sActChoices[6] = { "Star 1", "Star 2", "Star 3", "Star 4", "Star 5", "Star 6" };
    for (u8 i = 0; i < COURSE_STAGES_COUNT; i++) {
        snprintf(sCourseNames[i], sizeof(sCourseNames[i]), "%s",
                 get_level_name(i + COURSE_MIN, get_level_num_from_course_num(i + COURSE_MIN), 1));
        sCourseChoices[i] = sCourseNames[i];
    }
    static char sTitle[32];
    snprintf(sTitle, sizeof(sTitle), "%s PICKS", name_of(sShared.setter)); /* the others': who picks */
    for (char *c = sTitle; *c != '\0'; c++) { if (*c >= 'a' && *c <= 'z') { *c -= 'a' - 'A'; } }
    pick_from_shared();
    struct DjuiThreePanel *panel = djui_panel_menu_create(setter ? "PICK A STAR" : sTitle, false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    sPickCourseBox = djui_selectionbox_create(body, "Course", sCourseChoices, COURSE_STAGES_COUNT, &sPickCourse,
                                              setter ? pick_star_changed : NULL);
    sPickStarBox = djui_selectionbox_create(body, "Star", sStarChoices, 7, &sPickStar, setter ? pick_star_changed : NULL);
    sPickActBox = djui_selectionbox_create(body, "Stage as", sActChoices, 6, &sPickAct, setter ? pick_changed : NULL);
    for (u32 i = 0; i < COURSE_SETTINGS; i++) {
        sPickSettingBoxes[i] = djui_selectionbox_create(body, sCourseSettings[i].name, (char **) sCourseSettings[i].values,
                                                        sCourseSettings[i].count, &sPickSettings[i],
                                                        setter ? pick_changed : NULL);
    }
    sPickName = djui_text_create(body, "");
    djui_base_set_size_type(&sPickName->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&sPickName->base, 1.0f, 64);
    djui_base_set_color(&sPickName->base, 220, 220, 220, 255);
    djui_text_set_alignment(sPickName, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
    struct DjuiButton *go = djui_button_create(body, "Go", DJUI_BUTTON_STYLE_NORMAL, pick_go);
    if (!setter) {
        djui_base_set_enabled(&sPickCourseBox->base, false);
        djui_base_set_enabled(&sPickStarBox->base, false);
        djui_base_set_enabled(&sPickActBox->base, false);
        for (u32 i = 0; i < COURSE_SETTINGS; i++) { djui_base_set_enabled(&sPickSettingBoxes[i]->base, false); }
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
    unsigned int course = sPickCourse, star = sPickStar, act = sPickAct, settings[COURSE_SETTINGS];
    memcpy(settings, sPickSettings, sizeof(settings));
    pick_from_shared();
    if (course == sPickCourse && star == sPickStar && act == sPickAct
        && memcmp(settings, sPickSettings, sizeof(settings)) == 0) {
        return;
    }
    djui_selectionbox_update_value(&sPickCourseBox->base);
    djui_selectionbox_update_value(&sPickStarBox->base);
    djui_selectionbox_update_value(&sPickActBox->base);
    for (u32 i = 0; i < COURSE_SETTINGS; i++) { djui_selectionbox_update_value(&sPickSettingBoxes[i]->base); }
    pick_show();
}

static void player_update(void) {
    struct MarioState *m = &gMarioStates[0];
    static u16 sPickButtons;
    bool picking = sShared.phase == PHASE_PICK;
    bool setting = picking && sShared.setter == me();
    if (sPickOpen && (!picking || sPickSetter != setting)) { djui_panel_shutdown(); }
    if (sPickOpen && (gInteractablePad.button & B_BUTTON) && !(sPickButtons & B_BUTTON)) {
        djui_panel_shutdown(); /* B: a root panel's back only closes the pause panel (djui_panel_back) */
    }
    sPickButtons = gInteractablePad.button;
    if (sPickClosedFrames != 0) { sPickClosedFrames--; }
    if (picking && !sPickOpen && sPickClosedFrames == 0 && in_hub() && can_warp() && !djui_panel_is_active()) {
        pick_panel_create(setting); /* not while paused (can_warp) */
    }
    if (sPickOpen && !sPickSetter) { pick_follow(); }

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
        warp(LEVEL_CASTLE_GROUNDS, 1, 0x04);
    }
}

/* ---- the hooks ---- */

static void setup_update(void);

static bool update(void) {
    if (gNetworkType != NT_CLIENT) {
        memcpy(sShared.word, sStorage, WORD_MAX);
        host_update();
    }
    setup_update();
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

/* ---- the setup, which the file select's HORSE button opens (n64/src/menu/file_select.c): the host's to
 * change, the others' showing it as it goes; its Start starts the game for everyone, B goes back to the file
 * select. A letter each for the word. ---- */

static unsigned int sLetters[WORD_MAX]; /* 0 none, else 1 + the letter's place in A to Z */
static struct DjuiSelectionbox *sLetterBoxes[WORD_MAX];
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
    if (n != 0) { memcpy(sStorage, word, WORD_MAX); }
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
    const char *word = host ? sStorage : sShared.word;
    struct DjuiThreePanel *panel = djui_panel_menu_create("HORSE", false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4); /* room for the letters and Start */
    for (u8 i = 0; i < WORD_MAX; i++) {
        char label[16];
        snprintf(label, sizeof(label), "Letter %u", i + 1);
        sLetters[i] = letter_choice(word[i]);
        sLetterBoxes[i] = djui_selectionbox_create(body, label, sChoices, 27, &sLetters[i], host ? word_changed : NULL);
        if (!host) { djui_base_set_enabled(&sLetterBoxes[i]->base, false); }
    }
    struct DjuiButton *start = djui_button_create(body, "Start", DJUI_BUTTON_STYLE_NORMAL, setup_start);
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

/* Each frame: the host's setup open for everyone, its word as it goes; B closes the host's (a root panel's
 * back only closes the pause panel, djui_panel_back). */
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
};
