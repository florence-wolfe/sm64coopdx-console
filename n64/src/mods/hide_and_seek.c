/* Hide & Seek, Hide & Seek DX v2.5's (mods.sm64coopdx.com/mods/hide-and-seek-dx.512, Lua), for a room's
 * players. The host starts a round on a stage: the whole game, one of its three regions (the first floor's
 * courses, the basement's, the upper floors'), or one level; or one at random, or one after another by
 * itself (Autohost). Everyone is put at the stage's start; the hiders have its Split Up Time to go and hide
 * while the starting seekers (one to three at random, or the host's own choice) are held in the air, then the
 * seekers have the stage's time to tag each hider, who seeks from then on (with Elimination, is out). Each tag
 * gives the seekers more time. The hiders win when the time's up (one left: that one; with Last Hider Wins, as
 * soon as one's left), the seekers once none is; ten seconds later everyone's back in the castle grounds, the
 * waiting room. A tag is a seeker's touch (Touch), its attack (Attack: the game's PvP), either but for a few
 * cases (Hybrid), or anyone's attack on anyone (Friendly Fire). Hiders may leave courses a few times, or a while
 * after a warp (Hider Exits); one who dies without an exit left seeks. Seekers are metal, and with Seeker Wing
 * Caps wear one; lives never run out, the vanish and metal caps don't work and the wing cap only with Wing Caps,
 * shells only with Shells, cannons with Cannons, backward long jumps with BLJs; a cannon fires by itself after
 * three seconds; a seeker standing still a minute (Inactivity Detection) sits out.
 * The game is the host's: its shared values (the Lua's gGlobalSyncTable and gPlayerSyncTable) have the round's
 * state, stage and timer, each player's role and the host's settings, and what everyone's told, in order, a few
 * at a time (its events: splashes, "X tagged Y!" lines, a respawn), as there are no messages from the host to a
 * player. A player's console tells the host what happened to its player (tagged, by whom; dead; stalling;
 * sitting out or back in), which the host checks against the round and the roles; a tag is judged on the
 * tagged player's console, as the Lua's. Start opens the mod's panel (the Lua's own menu): the host's setup in
 * the waiting room, a round's exits and the host's Force Seeker and Stop Round in a game, and the game's pause
 * panel. The vanilla pause menu isn't used, as in the Lua.
 * As the Lua's, the mod sets some of the game's settings while it's on: no bubbles on death, nametags or bouncy
 * level bounds, the star's collection nonstop, no intro, interactions by its tag type (none for Touch and
 * Hybrid, whose tags are its own; PvP for Friendly Fire), and the player list (L) only where it gives no one
 * away; those it set are the console's own again once it's off (and never what the host keeps or sends,
 * n64/src/host_settings.c). Its save is the Lua's (every door, cap switch and star: 120) but the console's own is
 * never touched: a save in memory, built the same on every console, in place while it's on, as HORSE's.
 * Not as the Lua's: a player sitting out (or out by Elimination) is hidden, as HORSE's watchers, where the Lua
 * puts it in a sleeping bubble (the console has no hook to change an action's); doors and HMC's elevator are
 * vanilla's, cannon lids and the castle grounds' grill too (the Cannons setting opens or closes the save's
 * cannons), and DDD's sub, the Big Boo's balcony and the star and Bowser cutscenes as well: the console's mods
 * have no behavior hooks; there are no romhacks' stages; and a starting seeker's screen is black from the start
 * (the Lua's fades to black over its first 4 seconds, the hiders seen going). With eight players at most, the
 * starting seekers are Custom, Scaled (the Lua's three above ten players never comes) and 1 to 7, not 15. */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include "sm64.h"
#include "course_table.h"
#include "level_table.h"
#include "object_constants.h"
#include "seq_ids.h"
#include "sounds.h"
#include "audio/external.h"
#include "engine/behavior_script.h"
#include "engine/math_util.h"
#include "game/area.h"
#include "game/camera.h"
#include "game/game_init.h"
#include "game/hardcoded.h"
#include "game/ingame_menu.h"
#include "game/interaction.h"
#include "game/level_info.h"
#include "game/level_update.h"
#include "game/mario.h"
#include "game/object_list_processor.h"
#include "game/rumble_init.h"
#include "game/save_file.h"
#include "game/sound_init.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_hud_utils.h"
#include "pc/djui/djui_panel.h"
#include "pc/djui/djui_panel_menu.h"
#include "pc/djui/djui_panel_pause.h"
#include "pc/djui/djui_popup.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/network_utils.h"
#include "pc/configfile.h"
#include "n64/src/host_settings.h"
#include "n64/src/lobby.h"
#include "n64/src/mods.h"
#include "horse.h"
#include "hide_and_seek.h"

#define SPLASH_FRAMES 90
#define TAG_COOLDOWN 30 /* a tagged hider's report again, until the host has it */

enum Message { MSG_TAGGED, MSG_DIED, MSG_STALL, MSG_SIT };

/* the host's settings, in its save (the Lua's mod storage), as data.lua's defaults */
static struct HideSeekSettings sStorage = {
    .autohost = AUTOHOST_OFF, .splitUpTime = 30 / 5, .roundTime = TIME_NORMAL, .exits = EXITS_1,
    .afkDetection = TRUE, .tagType = TAG_HYBRID, .seekerCaps = CAPS_NONE, .courseList = TRUE,
    .startingSeekers = STARTING_SCALED,
};
static struct HideSeekShared sShared; /* the host's, for everyone */

extern u8 *gOverrideEeprom;           /* the save in use when it isn't the console's own (n64/src/net.c) */
extern struct SaveBuffer gSaveBuffer; /* src/game/save_file.c */
void update_all_mario_stars(void);    /* n64/src/frame.c */

static u8 me(void) {
    return gNetworkPlayerLocal != NULL ? gNetworkPlayerLocal->globalIndex : 0;
}

static const char *name_of(u8 globalIndex) {
    struct NetworkPlayer *np = network_player_from_global_index(globalIndex);
    return np != NULL ? np->name : "?";
}

/* a player's name in its color, for a popup's line */
static const char *colored_name(u8 globalIndex) {
    static char sNames[2][48];
    static u8 sNext;
    struct NetworkPlayer *np = network_player_from_global_index(globalIndex);
    char *out = sNames[sNext++ % 2];
    snprintf(out, sizeof(sNames[0]), "%s%s", network_get_player_text_color_string(np != NULL ? np->localIndex : 0),
             name_of(globalIndex));
    return out;
}

static u8 role_of(u8 globalIndex) {
    return globalIndex < MAX_PLAYERS ? sShared.roles[globalIndex] : ROLE_IDLE;
}

/* a Mario's player's, by its local index */
static u8 role_of_local(u8 localIndex) {
    return role_of(gNetworkPlayers[localIndex].globalIndex);
}

static bool is_seeker(u8 role) {
    return role == ROLE_SEEKER || role == ROLE_WING_SEEKER;
}

/* out of the round: sitting out, or out by Elimination (hidden, as HORSE's watchers) */
static bool is_watcher(u8 role) {
    return role == ROLE_DEAD || role == ROLE_IDLE;
}

/* the players connected, a bit each by global index */
static u8 connected_mask(void) {
    u8 mask = 0;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        if (gNetworkPlayers[i].connected) { mask |= 1 << gNetworkPlayers[i].globalIndex; }
    }
    return mask;
}

/* ---- the stages (data.lua's, vanilla's): the full game, its regions, its levels ---- */

struct Entry {
    u8 level, area; /* area 0: any of the level's */
};
#define REGIONS 3
static const struct {
    const char *name, *shortName;
    u8 count;
    struct Entry entries[13]; /* the first, the region's start */
} sRegions[REGIONS] = {
    { "Region: First Floor Courses", "First Floor", 13,
      { { LEVEL_CASTLE_GROUNDS, 0 }, { LEVEL_CASTLE, 1 }, { LEVEL_BOB, 0 }, { LEVEL_WF, 0 }, { LEVEL_JRB, 0 },
        { LEVEL_CCM, 0 }, { LEVEL_BBH, 0 }, { LEVEL_CASTLE_COURTYARD, 0 }, { LEVEL_PSS, 0 }, { LEVEL_SA, 0 },
        { LEVEL_TOTWC, 0 }, { LEVEL_BITDW, 0 }, { LEVEL_BOWSER_1, 0 } } },
    { "Region: Basement Courses", "Basement", 8,
      { { LEVEL_CASTLE, 3 }, { LEVEL_HMC, 0 }, { LEVEL_LLL, 0 }, { LEVEL_SSL, 0 }, { LEVEL_DDD, 0 },
        { LEVEL_COTMC, 0 }, { LEVEL_BITFS, 0 }, { LEVEL_BOWSER_2, 0 } } },
    { "Region: Upper Floor Courses", "Upper Floor", 10,
      { { LEVEL_CASTLE, 2 }, { LEVEL_SL, 0 }, { LEVEL_WDW, 0 }, { LEVEL_TTM, 0 }, { LEVEL_THI, 0 }, { LEVEL_TTC, 0 },
        { LEVEL_RR, 0 }, { LEVEL_WMOTR, 0 }, { LEVEL_BITS, 0 }, { LEVEL_BOWSER_3, 0 } } },
};
/* a level's round time (seconds), and its name where the level's own isn't the one (the Lua's aliases) */
static const struct {
    u8 level, time;
    const char *shortName, *name;
} sLevels[] = {
    { LEVEL_CASTLE_GROUNDS, 120, "Castle Grounds", "Castle Grounds" }, { LEVEL_BOB, 120, "BOB", NULL },
    { LEVEL_WF, 90, "WF", NULL }, { LEVEL_JRB, 90, "JRB", NULL }, { LEVEL_CCM, 150, "CCM", NULL },
    { LEVEL_BBH, 150, "BBH", NULL }, { LEVEL_PSS, 90, "PSS", NULL }, { LEVEL_TOTWC, 90, "TOTWC", NULL },
    { LEVEL_BITDW, 90, "BITDW", NULL }, { LEVEL_BOWSER_1, 30, "Bowser 1", "Bowser Fight 1" },
    { LEVEL_CASTLE_COURTYARD, 30, "Courtyard", "Castle Courtyard" }, { LEVEL_HMC, 180, "HMC", NULL },
    { LEVEL_LLL, 120, "LLL", NULL }, { LEVEL_SSL, 150, "SSL", NULL }, { LEVEL_DDD, 120, "DDD", NULL },
    { LEVEL_VCUTM, 90, "VCUTM", NULL }, { LEVEL_COTMC, 30, "COTMC", NULL }, { LEVEL_BITFS, 150, "BITFS", NULL },
    { LEVEL_BOWSER_2, 30, "Bowser 2", "Bowser Fight 2" },
    { LEVEL_CASTLE, 120, "Castle", "Inside Peach's Castle" }, { LEVEL_SL, 120, "SL", NULL },
    { LEVEL_WDW, 150, "WDW", NULL }, { LEVEL_TTM, 180, "TTM", NULL }, { LEVEL_THI, 180, "THI", NULL },
    { LEVEL_TTC, 120, "TTC", NULL }, { LEVEL_RR, 150, "RR", NULL }, { LEVEL_WMOTR, 90, "WMOTR", NULL },
    { LEVEL_BITS, 150, "BITS", NULL }, { LEVEL_BOWSER_3, 30, "Bowser 3", "Bowser Fight 3" },
};
#define LEVELS (sizeof(sLevels) / sizeof(sLevels[0]))
#define STAGE_FULL_GAME 0
#define STAGE_REGION 1           /* the first region's */
#define STAGE_LEVEL (1 + REGIONS) /* the first level's */
#define STAGES (STAGE_LEVEL + LEVELS)

static bool is_region(u8 stage) {
    return stage >= STAGE_REGION && stage < STAGE_LEVEL;
}

static void stage_name(char *out, size_t size, u8 stage) {
    if (stage == STAGE_FULL_GAME) {
        snprintf(out, size, "Full Game");
    } else if (is_region(stage)) {
        snprintf(out, size, "%s", sRegions[stage - STAGE_REGION].name);
    } else if (stage < STAGES) {
        u8 level = sLevels[stage - STAGE_LEVEL].level;
        const char *name = sLevels[stage - STAGE_LEVEL].name;
        snprintf(out, size, "%s", name != NULL ? name : get_level_name(get_level_course_num(level), level, 1));
    } else {
        snprintf(out, size, "?");
    }
}

/* a round's time on the stage, by the host's Round Time */
static u16 round_time(void) {
    u8 stage = sShared.stage;
    u16 time = stage == STAGE_FULL_GAME ? 180 : is_region(stage) ? 120 : sLevels[stage - STAGE_LEVEL].time;
    switch (sShared.settings.roundTime) {
        case TIME_LESS: return time * 2 / 3;
        case TIME_MORE: return time * 3 / 2;
        case TIME_UNLIMITED: return 1000;
        default: return time;
    }
}

/* ---- the save: the Lua's (save.lua), in memory, the console's own (or its host's) under it ---- */

static u8 sSave[sizeof(struct SaveBuffer)];
static u8 *sSaveBefore;                       /* the save in use before (NULL: the console's own) */
static u8 sSaveBeneath[sizeof(struct SaveBuffer)]; /* the host's, as it was: what a player joining gets */
static s8 sSaveCannons = -1;                  /* the save's cannons as the Cannons setting had them */

static s32 save_file_index(void) {
    s32 file = gCurrSaveFileNum - 1;
    return file >= 0 && file < NUM_SAVE_FILES ? file : 0;
}

/* a course's cannon is the next course's byte's top bit (save_file_is_cannon_unlocked): the castle grounds'
 * and the 15 courses', open or closed, in the save in memory (as HORSE's DATA) */
static void save_cannons(bool open) {
    for (u8 slot = 0; slot < 2; slot++) {
        struct SaveFile *f = &gSaveBuffer.files[save_file_index()][slot];
        for (u8 course = 0; course <= COURSE_STAGES_MAX; course++) {
            f->courseStars[course] = open ? f->courseStars[course] | 0x80 : f->courseStars[course] & ~0x80;
        }
    }
    sSaveCannons = open;
}

/* Built as its bytes, signed as the game signs a file (save_file.c's add_save_block_signature), the same on
 * every console: a player's own save (save_file_do_save) would go to the host. */
static void save_begin(void) {
    struct SaveBuffer *b = (struct SaveBuffer *) sSave;
    s32 file = save_file_index();
    STATIC_ASSERT(sizeof(gSaveBuffer) == sizeof(sSave), "the save is the EEPROM's 512 bytes");
    memcpy(sSaveBeneath, &gSaveBuffer, sizeof(sSaveBeneath));
    sSaveBefore = gOverrideEeprom;
    bzero(sSave, sizeof(sSave));
    memcpy(b->menuData, gSaveBuffer.menuData, sizeof(b->menuData)); /* its sound and scores */
    struct SaveFile *f = &b->files[file][0];
    f->flags = SAVE_FLAG_FILE_EXISTS | SAVE_FLAG_HAVE_WING_CAP | SAVE_FLAG_HAVE_METAL_CAP | SAVE_FLAG_HAVE_VANISH_CAP
               | SAVE_FLAG_UNLOCKED_BASEMENT_DOOR | SAVE_FLAG_UNLOCKED_UPSTAIRS_DOOR | SAVE_FLAG_DDD_MOVED_BACK
               | SAVE_FLAG_MOAT_DRAINED | SAVE_FLAG_UNLOCKED_PSS_DOOR | SAVE_FLAG_UNLOCKED_WF_DOOR
               | SAVE_FLAG_UNLOCKED_CCM_DOOR | SAVE_FLAG_UNLOCKED_JRB_DOOR | SAVE_FLAG_UNLOCKED_BITDW_DOOR
               | SAVE_FLAG_UNLOCKED_BITFS_DOOR | SAVE_FLAG_UNLOCKED_50_STAR_DOOR
               | STAR_FLAG_TO_SAVE_FLAG(0x1F); /* the castle's: Toad's three and MIPS's two */
    for (u8 course = COURSE_MIN; course <= COURSE_STAGES_MAX; course++) { f->courseStars[course - 1] |= 0x7F; }
    for (u8 course = COURSE_BITDW; course <= COURSE_SA; course++) { f->courseStars[course - 1] |= 0x01; }
    f->courseStars[COURSE_PSS - 1] |= 0x02; /* PSS's two: 120 */
    u16 sum = 0;
    f->signature.magic = 0x4441; /* save_file.c's SAVE_FILE_MAGIC */
    for (u32 i = 0; i < sizeof(*f) - 2; i++) { sum += ((u8 *) f)[i]; }
    f->signature.chksum = sum;
    b->files[file][1] = *f;
    gOverrideEeprom = sSave;
    save_file_load_all(TRUE);
    save_cannons(sShared.settings.cannons);
    update_all_mario_stars();
}

/* the save from before, unless something else has taken its place (a game left) */
static void save_end(void) {
    if (gOverrideEeprom == sSave) {
        gOverrideEeprom = sSaveBefore;
        save_file_load_all(TRUE);
        update_all_mario_stars();
    }
    sSaveCannons = -1;
}

/* The host's save as a player joining is to get it (src/pc/network/packets/packet_join.c): the one under the
 * mod's, which the player makes itself; NULL when it isn't in place. */
const void *n64_hide_and_seek_save_beneath(void) {
    return gOverrideEeprom == sSave ? sSaveBeneath : NULL;
}

/* ---- the game's settings the mod sets (enforcements.lua's): what they were, and what it set ---- */

#define FORCED_FIELDS(X) X(playerInteractions) X(bouncyLevelBounds) X(stayInLevelAfterStar) X(skipIntro) \
                         X(bubbleDeath) X(nametags)
struct Forced {
    u8 playerInteractions, bouncyLevelBounds, stayInLevelAfterStar, skipIntro, bubbleDeath, nametags;
};
static struct Forced sForced, sBeneath;
static bool sForcing;

/* Each frame it's on: one the game's settings have that isn't what the mod set is the console's own, or its
 * host's, changed since (its panels, or the host's sent): what's under the mod's from then on. Interactions by
 * the tag type (none for Touch and Hybrid, whose tags are the mod's own), once the host's is known. */
static void force_settings(void) {
    u8 tagType = sShared.settings.tagType;
    struct Forced now = {
        .playerInteractions = !sShared.valid ? gServerSettings.playerInteractions
                            : tagType == TAG_ATTACK ? PLAYER_INTERACTIONS_SOLID
                            : tagType == TAG_FRIENDLY_FIRE ? PLAYER_INTERACTIONS_PVP : PLAYER_INTERACTIONS_NONE,
        .bouncyLevelBounds = 0, /* off */
        .stayInLevelAfterStar = STAR_NON_STOP,
        .skipIntro = TRUE,
        .bubbleDeath = FALSE,
        .nametags = FALSE,
    };
#define FORCE(field)                                                                                  \
    if (!sForcing || gServerSettings.field != sForced.field) { sBeneath.field = gServerSettings.field; } \
    gServerSettings.field = sForced.field = now.field;
    FORCED_FIELDS(FORCE)
#undef FORCE
    sForcing = TRUE;
}

/* off: those the mod set as they were, but for one something else set since */
static void unforce_settings(void) {
    if (!sForcing) { return; }
#define UNFORCE(field) if (gServerSettings.field == sForced.field) { gServerSettings.field = sBeneath.field; }
    FORCED_FIELDS(UNFORCE)
#undef UNFORCE
    sForcing = FALSE;
}

void n64_hide_and_seek_settings_beneath(struct HostSettings *s) {
    if (!sForcing) { return; }
#define BENEATH(field) s->field = gServerSettings.field != sForced.field ? gServerSettings.field : sBeneath.field;
    FORCED_FIELDS(BENEATH)
#undef BENEATH
}

/* ---- the host's game (main.lua's) ---- */

static u8 sTimerFrames;  /* the Lua's frameTimer: a second's frames so far */
static u8 sCustomSeekers; /* the host's Custom starting seekers, a bit each by global index */
static bool sMenuOpen;
static void popup(const char *text, int lines);
static void menu_close(void);

static void advance_time(void) {
    if (++sTimerFrames >= 30 && sShared.timer > 0) {
        sShared.timer--;
        sTimerFrames = 0;
    }
}

static void event(u8 kind, u8 a, u8 b) {
    struct HideSeekEvent *e = &sShared.ring[sShared.events % HIDE_SEEK_EVENTS];
    e->kind = kind;
    e->a = a;
    e->b = b;
    sShared.events++;
}

static u8 count_role(u8 role, u8 connected) {
    u8 n = 0;
    for (u8 i = 0; i < MAX_PLAYERS; i++) { n += ((connected >> i) & 1) && sShared.roles[i] == role; }
    return n;
}

static u8 count_seekers(u8 connected) {
    return count_role(ROLE_SEEKER, connected) + count_role(ROLE_WING_SEEKER, connected);
}

/* A tag (or a death, a stall, the host's force) gives the seekers more time while hiders are left
 * (packets.lua's): the full game's 180 seconds, a region's 120, a level's time over the players less one. */
static void more_time(u8 players) {
    u16 time = sShared.stage == STAGE_FULL_GAME ? 180 : is_region(sShared.stage) ? 120 : 0;
    if (sShared.settings.roundTime == TIME_UNLIMITED) { return; }
    if (time == 0 && players > 1) { time = sLevels[sShared.stage - STAGE_LEVEL].time / (players - 1); }
    time = sShared.settings.roundTime == TIME_LESS ? time * 2 / 3 : sShared.settings.roundTime == TIME_MORE ? time * 3 / 2 : time;
    sShared.timer = sShared.stage >= STAGE_LEVEL ? sShared.timer + time : time;
}

/* the Lua's set_seeker: a hider seeks from now on (or is out), and everyone's told */
static void set_seeker(u8 globalIndex, u8 kind, u8 other) {
    u8 connected = connected_mask();
    u8 hiders = count_role(ROLE_HIDER, connected), players = hiders + count_seekers(connected);
    sShared.roles[globalIndex] = sShared.settings.elimination ? ROLE_DEAD
                               : sShared.settings.seekerCaps == CAPS_ALL ? ROLE_WING_SEEKER : ROLE_SEEKER;
    event(kind, kind == EVENT_TAGGED ? other : globalIndex, globalIndex);
    if (hiders > 1) { more_time(players); }
}

/* main.lua's assign_roles: everyone not sitting out hides, then the starting seekers seek */
static void assign_roles(void) {
    u8 connected = connected_mask(), players[MAX_PLAYERS], n = 0;
    u8 starter = sShared.settings.seekerCaps != CAPS_NONE ? ROLE_WING_SEEKER : ROLE_SEEKER;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        if (!((connected >> i) & 1) || sShared.roles[i] == ROLE_IDLE) { continue; }
        sShared.roles[i] = ROLE_HIDER;
        players[n++] = i;
    }
    if (sShared.settings.startingSeekers == 0) { /* Custom */
        for (u8 k = 0; k < n; k++) {
            if ((sCustomSeekers >> players[k]) & 1) { sShared.roles[players[k]] = starter; }
        }
        return;
    }
    for (u8 k = n; k > 1; k--) { /* shuffled */
        u8 j = random_u16() % k, t = players[k - 1];
        players[k - 1] = players[j];
        players[j] = t;
    }
    u8 count = sShared.settings.startingSeekers == STARTING_SCALED ? (n > 4 ? 2 : 1) : sShared.settings.startingSeekers;
    for (u8 k = 0; k < count && k + 1 < n; k++) { sShared.roles[players[k]] = starter; }
}

/* data.lua's start_match: false with fewer than two players */
static bool start_match(u8 stage) {
    u8 connected = connected_mask();
    if (count_role(ROLE_HIDER, connected) + count_seekers(connected) < 2) {
        popup("Need at least 2 Players!", 1);
        return false;
    }
    sShared.stage = stage < STAGES ? stage : random_u16() % STAGES;
    sShared.state = STATE_PREPARING;
    sShared.timer = 1;
    sShared.round++;
    sTimerFrames = 0;
    assign_roles();
    return true;
}

/* A round on a level's stage, now, on the host (tests': n64/src/autoplay.c's fps test) */
void n64_hide_and_seek_start_level(s16 level) {
    for (u8 i = 0; i < LEVELS; i++) {
        if (sLevels[i].level == level) { start_match(STAGE_LEVEL + i); }
    }
}

/* main.lua's auto_start: the next stage of the host's Autohost */
static void auto_start(void) {
    u8 stage = sShared.stage, next = STAGE_FULL_GAME;
    if (sShared.settings.autohost == AUTOHOST_REGIONS) {
        next = is_region(stage) && stage + 1 < STAGE_LEVEL ? stage + 1 : STAGE_REGION;
    } else if (sShared.settings.autohost == AUTOHOST_SINGLE_LEVEL) {
        next = stage >= STAGE_LEVEL && stage + 1 < STAGES ? stage + 1 : STAGE_LEVEL;
    } else if (sShared.settings.autohost == AUTOHOST_RANDOM) {
        next = random_u16() % STAGES;
    }
    start_match(next);
}

static void splash(u8 which, u8 player) {
    event(EVENT_SPLASH, which, player);
}

/* the last hider's win, or the hiders' */
static void hiders_win(u8 hiders, u8 connected) {
    for (u8 i = 0; hiders == 1 && i < MAX_PLAYERS; i++) {
        if (((connected >> i) & 1) && sShared.roles[i] == ROLE_HIDER) { splash(SPLASH_WINS, i); }
    }
    if (hiders != 1) { splash(SPLASH_HIDERS_WIN, 0); }
    sShared.state = STATE_RESULTS;
    sShared.timer = 10;
}

static void host_reset(void) {
    bzero(&sShared, sizeof(sShared));
    sShared.valid = TRUE;
    sShared.state = STATE_INACTIVE;
    sShared.timer = 10;
    sShared.settings = sStorage;
    sTimerFrames = 0;
}

static void host_update(void) {
    u8 connected = connected_mask();
    u8 hiders = count_role(ROLE_HIDER, connected), seekers = count_seekers(connected), players = hiders + seekers;
    sShared.settings = sStorage;
    if (sShared.state != STATE_INACTIVE && players < 2) { /* not enough players: back to the waiting room */
        sShared.state = STATE_INACTIVE;
        sShared.timer = 10;
        sTimerFrames = 0;
    }
    for (u8 i = 0; i < MAX_PLAYERS; i++) { /* one who left: one joining in its place seeks, in a round */
        if ((connected >> i) & 1) { continue; }
        bool round = sShared.state >= STATE_PREPARING && sShared.state <= STATE_ACTIVE;
        sShared.roles[i] = !round ? ROLE_HIDER : sShared.settings.elimination ? ROLE_DEAD
                         : sShared.settings.seekerCaps == CAPS_ALL ? ROLE_WING_SEEKER : ROLE_SEEKER;
    }
    if (sShared.state >= STATE_PREPARING && sShared.state <= STATE_ACTIVE && seekers < 1) {
        splash(SPLASH_FORFEIT, 0);
        sShared.state = STATE_RESULTS;
        sShared.timer = 10;
    }
    switch (sShared.state) {
        case STATE_INACTIVE:
            for (u8 i = 0; i < MAX_PLAYERS; i++) { /* everyone hides, but who sits out */
                if (sShared.roles[i] != ROLE_IDLE) { sShared.roles[i] = ROLE_HIDER; }
            }
            if (sShared.settings.autohost != AUTOHOST_OFF && players > 1 && !sMenuOpen) {
                advance_time();
                if (sShared.timer < 1) { auto_start(); }
            } else {
                sShared.timer = 10;
                sTimerFrames = 0;
            }
            break;
        case STATE_PREPARING:
            advance_time();
            if (sShared.timer < 1) {
                sShared.state = STATE_DISPERSE;
                sShared.timer = sShared.settings.splitUpTime * 5;
                splash(SPLASH_HIDE, 0);
            }
            break;
        case STATE_DISPERSE:
            advance_time();
            if (sShared.timer < 1) {
                sShared.state = STATE_ACTIVE;
                sShared.timer = round_time();
                splash(SPLASH_BEGIN, 0);
            }
            break;
        case STATE_ACTIVE:
            if (sShared.settings.roundTime != TIME_UNLIMITED) { advance_time(); }
            if (sShared.timer < 1) {
                hiders_win(hiders, connected);
            } else if (sShared.settings.lastHider && hiders == 1) {
                hiders_win(hiders, connected);
            } else if (hiders < 1) {
                splash(SPLASH_SEEKERS_WIN, 0);
                sShared.state = STATE_RESULTS;
                sShared.timer = 10;
            }
            break;
        case STATE_RESULTS:
            advance_time();
            if (sShared.timer < 1) {
                if (sShared.settings.autohost == AUTOHOST_OFF || players < 2) {
                    sShared.state = STATE_INACTIVE;
                    sShared.timer = 10;
                    if (sMenuOpen) { menu_close(); }
                } else {
                    auto_start();
                }
            }
            break;
    }
}

/* A player's report about its own player, for the round it was sent in: tagged (by a seeker), dead without an
 * exit left, stalling; or its sitting out, or back in, any time. */
static void on_message(u8 fromGlobalIndex, const u8 *data, u16 length) {
    if (!sShared.valid || length < 2 || fromGlobalIndex >= MAX_PLAYERS) { return; }
    u8 role = sShared.roles[fromGlobalIndex];
    bool hider = sShared.state == STATE_ACTIVE && data[1] == sShared.round && role == ROLE_HIDER;
    if (data[0] == MSG_SIT && length == 3) {
        if (data[2] && role != ROLE_IDLE) {
            sShared.roles[fromGlobalIndex] = ROLE_IDLE;
        } else if (!data[2] && role == ROLE_IDLE) { /* main.lua's Join Back In: seeking (or out) until the next round */
            sShared.roles[fromGlobalIndex] = sShared.settings.elimination ? ROLE_DEAD
                                           : sShared.settings.seekerCaps == CAPS_ALL ? ROLE_WING_SEEKER : ROLE_SEEKER;
        }
    } else if (data[0] == MSG_TAGGED && length == 3 && hider && is_seeker(role_of(data[2]))) {
        set_seeker(fromGlobalIndex, EVENT_TAGGED, data[2]);
    } else if (data[0] == MSG_DIED && length == 2 && hider) {
        set_seeker(fromGlobalIndex, EVENT_DIED, 0);
    } else if (data[0] == MSG_STALL && length == 3 && hider
               && (data[2] == EVENT_STALL_INVINCIBILITY || data[2] == EVENT_STALL_WARPS)) {
        set_seeker(fromGlobalIndex, data[2], 0);
    }
}

/* ---- each console's part ---- */

static bool sActive;      /* on, in a game (not HORSE's): its save and settings in place */
static bool sEventsKnown; /* the host's events so far are known: only new ones are shown */
static u8 sEventsSeen;
static u8 sSplashFrames, sSplash, sSplashPlayer;
static u8 sExits;          /* the Lua's exits: a hider's left */
static u16 sExitCooldown, sWarpCooldown, sDeathCooldown, sAfkFrames, sCannonFrames;
static u16 sInvincibleFrames;
static u8 sTagCooldown;
static s16 sStartRound = -1; /* the round this console went to the stage's start for */
static bool sWatching;       /* this console's Mario hidden, out of the round */

static void send(const u8 *data, u16 length) {
    n64_mod_send_to_host(&gModHideAndSeek, data, length);
}

/* the Lua's chat lines: popups, the console having no chat */
static void popup(const char *text, int lines) {
    djui_popup_create(text, lines);
}

bool n64_hide_and_seek_playing(void) {
    return sActive;
}

const struct HideSeekShared *n64_hide_and_seek_shared(void) {
    return &sShared;
}

static bool playing(void) {
    return sActive && sShared.valid;
}

static bool in_castle(void) {
    return gCurrLevelNum == LEVEL_CASTLE || gCurrLevelNum == LEVEL_CASTLE_GROUNDS
           || gCurrLevelNum == LEVEL_CASTLE_COURTYARD;
}

static bool can_warp(void) {
    struct MarioState *m = &gMarioStates[0];
    return sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive && m->marioObj != NULL
           && sWarpDest.type == WARP_TYPE_NOT_WARPING && sDelayedWarpOp == WARP_OP_NONE
           && ((m->action & ACT_GROUP_MASK) != ACT_GROUP_CUTSCENE /* a star's dance, a door, a death */
               || m->action == ACT_DISAPPEARED);                  /* but a watcher's */
}

static void warp(s16 level, s16 area, s16 node) {
    initiate_warp(level, area, node, 0);
    play_transition(WARP_TRANSITION_FADE_INTO_COLOR, 15, 0x00, 0x00, 0x00);
    level_set_transition(15, NULL);
    set_play_mode(sWarpDest.type == WARP_TYPE_CHANGE_LEVEL ? PLAY_MODE_CHANGE_LEVEL : PLAY_MODE_CHANGE_AREA);
}

/* A level's entry, as coopdx's warp_to_level (DynOS's) finds it: the castle grounds' is where Mario starts
 * (warp_to_start_level's), the castle's its areas' stairs, a course's its painting's. */
static void warp_to(s16 level, s16 area) {
    s16 node = level == LEVEL_CASTLE_GROUNDS ? 0x04 : level == LEVEL_CASTLE ? (area == 3 ? 0x00 : 0x01)
             : level == LEVEL_CASTLE_COURTYARD ? 0x01 : 0x0A;
    warp(level, level == LEVEL_CASTLE_GROUNDS ? 1 : area, node);
    gMarioStates[0].health = 0x880;
}

/* enforcements.lua's force_warp: into the level (and area) unless there */
static void force_warp(s16 level, s16 area) {
    if (gCurrLevelNum != level || (area > 0 && gCurrAreaIndex != area)) { warp_to(level, area > 0 ? area : 1); }
}

static bool in_region(u8 region) {
    for (u8 i = 0; i < sRegions[region].count; i++) {
        const struct Entry *e = &sRegions[region].entries[i];
        if (gCurrLevelNum == e->level && (e->area == 0 || gCurrAreaIndex == e->area)) { return true; }
    }
    return false;
}

/* Everyone where the round has them (enforcements.lua's): the waiting room between rounds; the stage's start
 * as a round starts, once; and its region or level after, the full game anywhere. */
static void enforce_warps(void) {
    u8 stage = sShared.stage;
    if (!can_warp() || stage >= STAGES) { return; }
    if (sShared.state == STATE_INACTIVE) {
        force_warp(LEVEL_CASTLE_GROUNDS, 1);
        return;
    }
    if (sShared.state <= STATE_DISPERSE && sStartRound != sShared.round) {
        sStartRound = sShared.round;
        const struct Entry *e = is_region(stage) ? &sRegions[stage - STAGE_REGION].entries[0] : NULL;
        if (stage == STAGE_FULL_GAME) {
            warp_to(LEVEL_CASTLE_GROUNDS, 1);
        } else if (e != NULL) {
            warp_to(e->level, e->area != 0 ? e->area : 1);
        } else {
            warp_to(sLevels[stage - STAGE_LEVEL].level, 1);
        }
        return;
    }
    if (sShared.state == STATE_PREPARING || stage == STAGE_FULL_GAME) { return; }
    if (is_region(stage)) {
        const struct Entry *e = &sRegions[stage - STAGE_REGION].entries[0];
        if (!in_region(stage - STAGE_REGION)) { force_warp(e->level, e->area); }
    } else {
        force_warp(sLevels[stage - STAGE_LEVEL].level, 0);
    }
}

/* a splash, its sound or music (packets.lua's) */
static void show_splash(u8 which, u8 player) {
    sSplash = which;
    sSplashPlayer = player;
    sSplashFrames = SPLASH_FRAMES;
    switch (which) {
        case SPLASH_HIDE: break;
        case SPLASH_BEGIN: play_sound(SOUND_GENERAL_RACE_GUN_SHOT, gGlobalSoundSource); break;
        case SPLASH_HIDERS_WIN: play_music(0, SEQ_EVENT_CUTSCENE_COLLECT_STAR, 0); break;
        case SPLASH_SEEKERS_WIN: play_music(0, SEQ_EVENT_KOOPA_MESSAGE, 0); break;
        case SPLASH_FORFEIT:
            play_sound(SOUND_MENU_CAMERA_BUZZ, gGlobalSoundSource);
            play_music(0, 0, 0);
            break;
        default: play_music(0, SEQ_EVENT_CUTSCENE_COLLECT_KEY, 0); break;
    }
}

const char *n64_hide_and_seek_splash(void) {
    static char sText[48];
    static const char *sSplashes[] = { "Hide!", "Begin!", "Hiders Win!", "Seekers Win!", "Forfeit..." };
    if (sSplashFrames == 0) { return NULL; }
    if (sSplash == SPLASH_WINS) {
        snprintf(sText, sizeof(sText), "%s Wins!", name_of(sSplashPlayer));
        return sText;
    }
    return sSplash < SPLASH_WINS ? sSplashes[sSplash] : "?";
}

/* the host's events this console hasn't shown */
static void events_update(void) {
    if (!sEventsKnown) {
        sEventsSeen = sShared.events;
        sEventsKnown = TRUE;
    }
    if ((u8) (sShared.events - sEventsSeen) > HIDE_SEEK_EVENTS) { sEventsSeen = sShared.events - HIDE_SEEK_EVENTS; }
    for (; sEventsSeen != sShared.events; sEventsSeen++) {
        const struct HideSeekEvent *e = &sShared.ring[sEventsSeen % HIDE_SEEK_EVENTS];
        char line[160];
        line[0] = '\0';
        switch (e->kind) {
            case EVENT_SPLASH: show_splash(e->a, e->b); break;
            case EVENT_RESPAWN:
                if (e->a == me()) {
                    gMarioStates[0].health = 0x880;
                    if (can_warp()) { warp_to(LEVEL_CASTLE_GROUNDS, 1); }
                }
                break;
            case EVENT_TAGGED:
                snprintf(line, sizeof(line), "%s \\#ffb0ff\\tagged %s\\#ffb0ff\\!", colored_name(e->a), colored_name(e->b));
                break;
            case EVENT_DIED: snprintf(line, sizeof(line), "%s \\#ffb0ff\\died!", colored_name(e->a)); break;
            case EVENT_STALL_INVINCIBILITY:
                snprintf(line, sizeof(line), "%s \\#ffb0ff\\tried to stall the game with invincibility!", colored_name(e->a));
                break;
            case EVENT_STALL_WARPS:
                snprintf(line, sizeof(line), "%s \\#ffb0ff\\tried to stall the game with warps!", colored_name(e->a));
                break;
            case EVENT_FORCED:
                snprintf(line, sizeof(line), "\\#ffb0ff\\The host has forced %s \\#ffb0ff\\into a seeker!", colored_name(e->a));
                break;
            case EVENT_STOPPED: snprintf(line, sizeof(line), "\\#ffb0ff\\The host has stopped the game."); break;
        }
        if (line[0] != '\0') {
            printf("hide and seek: %s\n", line);
            popup(line, 2);
            play_sound(SOUND_GENERAL2_BOBOMB_EXPLOSION, gGlobalSoundSource);
        }
    }
}

/* the players' roles in the player list's description column (main.lua's) */
static void descriptions_update(void) {
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (!np->connected) { continue; }
        u8 role = role_of(np->globalIndex);
        if (role == ROLE_IDLE) {
            network_player_set_description(np, "Idle", 128, 128, 128, 255);
        } else if (role == ROLE_DEAD) {
            network_player_set_description(np, "Dead", 128, 128, 128, 255);
        } else if (role == ROLE_HIDER) {
            network_player_set_description(np, "Hider", 128, 128, 255, 255);
        } else {
            network_player_set_description(np, "Seeker", 255, 128, 128, 255);
        }
    }
}

/* the round's timers and this player's exits, and stopping a seeker who doesn't play (control.lua's, its
 * inactivity) */
static void player_timers(void) {
    u8 role = role_of(me());
    if (sDeathCooldown > 0) { sDeathCooldown--; }
    if (sWarpCooldown > 0) { sWarpCooldown--; }
    if (sExitCooldown > 0) { sExitCooldown--; }
    if (sTagCooldown > 0) { sTagCooldown--; }
    if (sShared.state < STATE_ACTIVE && role == ROLE_HIDER && sShared.settings.exits < EXITS_30_S) {
        sExits = sShared.settings.exits;
    }
    if (sShared.state <= STATE_PREPARING) { sWarpCooldown = 0; }
}

static void afk_update(struct MarioState *m) {
    u8 role = role_of(me());
    if (role == ROLE_IDLE || djui_panel_is_active() || m->controller->buttonDown != 0 || m->controller->rawStickX != 0
        || m->controller->rawStickY != 0) {
        sAfkFrames = 0;
        return;
    }
    if (sShared.settings.afkDetection && is_seeker(role) && sShared.state >= STATE_ACTIVE) { sAfkFrames++; }
    if (sAfkFrames > 30 * 60) {
        u8 data[3] = { MSG_SIT, sShared.round, TRUE };
        send(data, sizeof(data));
        popup("\\#00ffff\\You are now sitting out due to inactivity.", 2);
        sAfkFrames = 0;
    } else if (sAfkFrames == 30 * 45) {
        popup("\\#00ffff\\Inactivity Detected. You will sit out if you don't play.", 2);
    }
}

/* ---- the mod's panel (the Lua's menu), opened by Start: its setup for the host in the waiting room, a round's
 * exits and the host's commands in a game; and the game's own pause panel (coopdx's, the Lua's R) ---- */

static bool sMenuSetup;      /* the panel's the host's setup */
static u8 sMenuDepth;        /* its panels open: B on the first closes them, on another goes back */
static u8 sMultiPress;       /* main.lua's: three presses to force a seeker or stop the round */
static u16 sMenuButtons;
static struct DjuiButton *sExitCourse, *sExitCastle, *sSitButton;
static unsigned int sStageChoice = 1;
static struct DjuiText *sStageName;

/* What each option does: C-Left on the panels shows it in a box at the screen's bottom, for whichever is
 * selected, until C-Left again or the panels close. Each panel's options are registered as it's made, and
 * forgotten as it goes (the deepest panel's are the last). */
#define HELP_MAX 24
static struct {
    struct DjuiBase *base;
    const char *text;
    u8 depth; /* its panel's */
} sHelp[HELP_MAX];
static u8 sHelpCount;
static bool sHelpOn;
static const char *sHelpShown;
static struct DjuiRect *sHelpBox;

static void help(struct DjuiBase *base, const char *text) {
    if (sHelpCount == HELP_MAX) { return; }
    sHelp[sHelpCount].base = base;
    sHelp[sHelpCount].text = text;
    sHelp[sHelpCount].depth = sMenuDepth + 1; /* the panel being made, not yet added */
    sHelpCount++;
}

static const char *help_text(struct DjuiBase *base) {
    for (u8 i = 0; base != NULL && i < sHelpCount; i++) {
        if (sHelp[i].base == base) { return sHelp[i].text; }
    }
    return NULL;
}

/* the box, made again for each text: over the panels, made before it */
static void help_box(const char *text) {
    if (text == sHelpShown) { return; }
    if (sHelpBox != NULL) { djui_base_destroy(&sHelpBox->base); }
    sHelpBox = NULL;
    sHelpShown = text;
    if (text == NULL) { return; }
    struct DjuiBase *box = &(sHelpBox = djui_rect_create(&gDjuiRoot->base))->base;
    djui_base_set_size_type(box, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(box, 0.94f, (1 + strlen(text) / 44) * 32 + 20); /* some 50 letters a line */
    djui_base_set_alignment(box, DJUI_HALIGN_CENTER, DJUI_VALIGN_BOTTOM);
    djui_base_set_location(box, 0, 8);
    djui_base_set_color(box, 0, 0, 0, 235);
    djui_base_set_border_width(box, 2);
    djui_base_set_border_color(box, 173, 173, 173, 255);
    djui_base_set_padding(box, 6, 10, 6, 10);
    struct DjuiText *t = djui_text_create(box, text);
    djui_base_set_size_type(&t->base, DJUI_SVT_RELATIVE, DJUI_SVT_RELATIVE);
    djui_base_set_size(&t->base, 1.0f, 1.0f);
    djui_base_set_color(&t->base, 220, 220, 220, 255);
    djui_text_set_alignment(t, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
}

/* a panel's last line: how to get the help */
static void help_hint(struct DjuiBase *body) {
    struct DjuiText *t = djui_text_create(body, "C-Left: what the selected option does");
    djui_base_set_size_type(&t->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&t->base, 1.0f, 32);
    djui_base_set_color(&t->base, 150, 150, 150, 255);
    djui_text_set_alignment(t, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
}

static void child_destroy(UNUSED struct DjuiBase *caller) {
    if (sMenuDepth > 1) { sMenuDepth--; }
    while (sHelpCount > 0 && sHelp[sHelpCount - 1].depth > sMenuDepth) { sHelpCount--; }
}

static struct DjuiThreePanel *child_panel(const char *title) {
    return djui_panel_menu_create((char *) title, false);
}

static void child_add(struct DjuiBase *caller, struct DjuiThreePanel *panel) {
    struct DjuiPanel *p = djui_panel_add(caller, panel, NULL);
    if (p) {
        p->on_panel_destroy = child_destroy;
        sMenuDepth++;
    }
}

static struct DjuiButton *button(struct DjuiBase *body, const char *text, void (*on_click)(struct DjuiBase *),
                                 const char *about) {
    struct DjuiButton *b = djui_button_create(body, text, DJUI_BUTTON_STYLE_NORMAL, on_click);
    djui_base_set_size(&b->base, 1.0f, 32);
    help(&b->base, about);
    return b;
}

static void selectionbox(struct DjuiBase *body, const char *name, char **choices, u8 count, unsigned int *value,
                         void (*on_change)(struct DjuiBase *), const char *about) {
    help(&djui_selectionbox_create(body, name, choices, count, value, on_change)->base, about);
}

static void checkbox(struct DjuiBase *body, const char *name, bool *value, void (*on_change)(struct DjuiBase *),
                     const char *about) {
    help(&djui_checkbox_create(body, name, value, on_change)->base, about);
}

static void menu_close(void) {
    djui_panel_shutdown();
}

static void menu_resume(UNUSED struct DjuiBase *caller) {
    menu_close();
}

/* the stage panel: a stage (or Random), and Start */
static void stage_changed(UNUSED struct DjuiBase *caller) {
    char name[48];
    if (sStageChoice == 0) {
        snprintf(name, sizeof(name), "a stage at random");
    } else {
        stage_name(name, sizeof(name), sStageChoice - 1);
    }
    djui_text_set_text(sStageName, name);
}

static void stage_start(UNUSED struct DjuiBase *caller) {
    if (start_match(sStageChoice == 0 ? STAGES : sStageChoice - 1)) { menu_close(); }
}

static void stage_panel_create(struct DjuiBase *caller) {
    static char *sChoices[1 + STAGES];
    sChoices[0] = "Random";
    sChoices[1 + STAGE_FULL_GAME] = "Full Game";
    for (u8 i = 0; i < REGIONS; i++) { sChoices[1 + STAGE_REGION + i] = (char *) sRegions[i].shortName; }
    for (u8 i = 0; i < LEVELS; i++) { sChoices[1 + STAGE_LEVEL + i] = (char *) sLevels[i].shortName; }
    struct DjuiThreePanel *panel = child_panel("START GAME");
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    selectionbox(body, "Stage", sChoices, 1 + STAGES, &sStageChoice, stage_changed,
                 "Where the round is: the Full Game (anywhere), a Region (a castle floor and its courses), or one "
                 "level. Random picks one.");
    sStageName = djui_text_create(body, "");
    djui_base_set_size_type(&sStageName->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&sStageName->base, 1.0f, 64);
    djui_base_set_color(&sStageName->base, 220, 220, 220, 255);
    djui_text_set_alignment(sStageName, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
    button(body, "Start", stage_start, "Start the round: everyone goes to the stage's start.");
    help_hint(body);
    child_add(caller, panel);
    stage_changed(NULL);
}

/* the settings panels: each choice's place in its list, the storage's */
static struct {
    unsigned int autohost, splitUpTime, roundTime, exits, tagType, seekerCaps, startingSeekers, custom[MAX_PLAYERS];
    bool elimination, lastHider, playerList, wingCaps, shells, cannons, bljs, afkDetection, courseList;
} sBoxes;
static struct DjuiSelectionbox *sCustomBoxes[MAX_PLAYERS];
static struct DjuiButton *sForceButtons[MAX_PLAYERS];
static u8 sPlayerOf[MAX_PLAYERS]; /* each custom box's player, or each force button's (one panel's open at a time) */

static void settings_to_boxes(void) {
    struct HideSeekSettings *s = &sStorage;
    sBoxes.autohost = s->autohost;
    sBoxes.splitUpTime = s->splitUpTime;
    sBoxes.roundTime = s->roundTime;
    sBoxes.exits = s->exits;
    sBoxes.tagType = s->tagType;
    sBoxes.seekerCaps = s->seekerCaps;
    sBoxes.startingSeekers = s->startingSeekers == STARTING_SCALED ? 1 /* its place in the list */
                             : s->startingSeekers == 0 ? 0 : s->startingSeekers + 1;
    sBoxes.elimination = s->elimination;
    sBoxes.lastHider = s->lastHider;
    sBoxes.playerList = s->playerList;
    sBoxes.wingCaps = s->wingCaps;
    sBoxes.shells = s->shells;
    sBoxes.cannons = s->cannons;
    sBoxes.bljs = s->bljs;
    sBoxes.afkDetection = s->afkDetection;
    sBoxes.courseList = s->courseList;
}

static void custom_show(void) {
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        if (sCustomBoxes[i] != NULL) { djui_base_set_visible(&sCustomBoxes[i]->base, sBoxes.startingSeekers == 0); }
    }
}

static void settings_changed(UNUSED struct DjuiBase *caller) {
    struct HideSeekSettings *s = &sStorage;
    s->autohost = sBoxes.autohost;
    s->splitUpTime = sBoxes.splitUpTime;
    s->roundTime = sBoxes.roundTime;
    s->exits = sBoxes.exits;
    s->tagType = sBoxes.tagType;
    s->seekerCaps = sBoxes.seekerCaps;
    s->startingSeekers = sBoxes.startingSeekers == 1 ? STARTING_SCALED
                         : sBoxes.startingSeekers == 0 ? 0 : sBoxes.startingSeekers - 1;
    s->elimination = sBoxes.elimination;
    s->lastHider = sBoxes.lastHider;
    s->playerList = sBoxes.playerList;
    s->wingCaps = sBoxes.wingCaps;
    s->shells = sBoxes.shells;
    s->cannons = sBoxes.cannons;
    s->bljs = sBoxes.bljs;
    s->afkDetection = sBoxes.afkDetection;
    s->courseList = sBoxes.courseList;
    sCustomSeekers = 0;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        if (sCustomBoxes[i] != NULL && sBoxes.custom[i]) { sCustomSeekers |= 1 << sPlayerOf[i]; }
    }
    custom_show();
}

/* the Lua's Game Settings page, in two panels of six: the console's 480 lines don't fit its twelve */
static void more_settings_create(struct DjuiBase *caller) {
    settings_to_boxes();
    struct DjuiThreePanel *panel = child_panel("MORE SETTINGS");
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    checkbox(body, "Player List", &sBoxes.playerList, settings_changed,
             "Shows the player list (L) in Full Game and Region rounds too, where it tells everyone where the "
             "hiders are. Single levels and the waiting room always have it.");
    checkbox(body, "Wing Caps", &sBoxes.wingCaps, settings_changed,
             "Wing caps work (with Seeker Wing Caps, seekers have one anyway).");
    checkbox(body, "Shells", &sBoxes.shells, settings_changed, "Koopa shells can be ridden.");
    checkbox(body, "Cannons", &sBoxes.cannons, settings_changed,
             "The courses' cannons are open, from the next time a level loads.");
    checkbox(body, "BLJs", &sBoxes.bljs, settings_changed,
             "Backward long jumps build up speed; off, they're held to a normal long jump's.");
    checkbox(body, "Inactivity Detection", &sBoxes.afkDetection, settings_changed,
             "A seeker who doesn't touch the controller for a minute in a round sits out (warned at 45 seconds).");
    help_hint(body);
    child_add(caller, panel);
}

static void game_settings_create(struct DjuiBase *caller) {
    static char *sAutohost[5] = { "Disabled", "Full Game", "Regions", "Single Level", "Random" };
    static char *sTimes[4] = { "Less", "Normal", "More", "Unlimited" };
    static char *sExitChoices[7] = { "Disabled", "1", "2", "3", "30 Seconds", "60 Seconds", "120 Seconds" };
    static char sSplitText[61][4], *sSplit[61];
    for (u8 i = 0; i < 61; i++) {
        snprintf(sSplitText[i], sizeof(sSplitText[i]), "%u", i * 5);
        sSplit[i] = sSplitText[i];
    }
    settings_to_boxes();
    struct DjuiThreePanel *panel = child_panel("GAME SETTINGS");
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    selectionbox(body, "Autohost", sAutohost, 5, &sBoxes.autohost, settings_changed,
                 "Starts rounds by itself, 10 seconds after each: the Full Game, the Regions in turn, the Single "
                 "Levels in turn, or Random stages. Disabled: the host starts each.");
    checkbox(body, "Elimination", &sBoxes.elimination, settings_changed,
             "A tagged hider is out for the rest of the round (watching, hidden) instead of seeking.");
    checkbox(body, "Last Hider Wins", &sBoxes.lastHider, settings_changed,
             "The round ends as soon as one hider is left, who wins.");
    selectionbox(body, "Split Up Time", sSplit, 61, &sBoxes.splitUpTime, settings_changed,
                 "Seconds the hiders have to hide as a round starts, the starting seekers held in the air.");
    selectionbox(body, "Round Time", sTimes, 4, &sBoxes.roundTime, settings_changed,
                 "The seekers' time: the stage's (Normal), two thirds of it, half again, or no limit. Each tag "
                 "adds time.");
    selectionbox(body, "Hider Exits", sExitChoices, 7, &sBoxes.exits, settings_changed,
                 "How a hider may leave a course: that many times (a death uses one; dying with none left makes you "
                 "seek), or once 30, 60 or 120 seconds have passed since its last warp.");
    button(body, "More Settings", more_settings_create, "Player list, wing caps, shells, cannons, BLJs, inactivity.");
    help_hint(body);
    child_add(caller, panel);
}

static void seeker_settings_create(struct DjuiBase *caller) {
    static char *sTags[4] = { "Attack", "Touch", "Hybrid", "Friendly Fire" };
    static char *sCaps[3] = { "Disabled", "Starters Only", "All Seekers" };
    static char *sStarting[9] = { "Custom", "Scaled", "1", "2", "3", "4", "5", "6", "7" };
    static char *sCustom[2] = { "Hider", "Seeker" };
    settings_to_boxes();
    struct DjuiThreePanel *panel = child_panel("SEEKER SETTINGS");
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    selectionbox(body, "Tag Type", sTags, 4, &sBoxes.tagType, settings_changed,
                 "Attack: a seeker's hit tags. Touch: any touch. Hybrid: a hit, or a touch while the hider spins in "
                 "wind or twirls, or both swim or are on a pole. Friendly Fire: anyone's hits hurt; a seeker's tag.");
    selectionbox(body, "Seeker Wing Caps", sCaps, 3, &sBoxes.seekerCaps, settings_changed,
                 "Seekers wear a wing cap: none, the starting seekers only, or every seeker.");
    checkbox(body, "Course List", &sBoxes.courseList, settings_changed,
             "Seekers see the places hiders are, in Full Game and Region rounds.");
    selectionbox(body, "Starting Seekers", sStarting, 9, &sBoxes.startingSeekers, settings_changed,
                 "How many start seeking, picked at random (always one hider left). Scaled: one, two with more "
                 "than four players. Custom: the host picks each player below.");
    for (u8 i = 0; i < MAX_PLAYERS; i++) { /* Custom: each player's, as the host has it */
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        sCustomBoxes[i] = NULL;
        if (!np->connected) { continue; }
        sPlayerOf[i] = np->globalIndex;
        sBoxes.custom[i] = (sCustomSeekers >> np->globalIndex) & 1;
        sCustomBoxes[i] = djui_selectionbox_create(body, np->name, sCustom, 2, &sBoxes.custom[i], settings_changed);
        help(&sCustomBoxes[i]->base, "Custom starting seekers: whether this player starts seeking.");
    }
    custom_show();
    help_hint(body);
    child_add(caller, panel);
}

/* data.lua's presets (the Lua's "Default" isn't its first start's: wing caps and cannons on) */
static void preset(u8 which) {
    static const struct HideSeekSettings sPresets[3] = {
        { .autohost = AUTOHOST_OFF, .splitUpTime = 30 / 5, .roundTime = TIME_NORMAL, .exits = EXITS_1, .wingCaps = TRUE,
          .cannons = TRUE, .afkDetection = TRUE, .tagType = TAG_HYBRID, .seekerCaps = CAPS_NONE, .courseList = TRUE,
          .startingSeekers = STARTING_SCALED },
        { .autohost = AUTOHOST_FULL_GAME, .splitUpTime = 30 / 5, .roundTime = TIME_NORMAL, .exits = EXITS_30_S,
          .playerList = TRUE, .wingCaps = TRUE, .cannons = TRUE, .tagType = TAG_ATTACK, .seekerCaps = CAPS_NONE,
          .startingSeekers = 1 },
        { .autohost = AUTOHOST_OFF, .elimination = TRUE, .lastHider = TRUE, .splitUpTime = 180 / 5,
          .roundTime = TIME_UNLIMITED, .exits = EXITS_120_S, .wingCaps = TRUE, .cannons = TRUE,
          .tagType = TAG_FRIENDLY_FIRE, .seekerCaps = CAPS_NONE, .startingSeekers = 0 },
    };
    sStorage = sPresets[which];
    popup("\\#ffb0ff\\Preset set.", 1);
}

static void preset_default(UNUSED struct DjuiBase *caller) { preset(0); }
static void preset_classic(UNUSED struct DjuiBase *caller) { preset(1); }
static void preset_contest(UNUSED struct DjuiBase *caller) { preset(2); }

static void presets_create(struct DjuiBase *caller) {
    struct DjuiThreePanel *panel = child_panel("PRESETS");
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    button(body, "Use Default Preset", preset_default,
           "Hybrid tags, 30 seconds to split up, one exit each, wing caps, cannons, the course list, inactivity "
           "detection.");
    button(body, "Use Classic Preset", preset_classic,
           "Autohost the Full Game, Attack tags, exits 30 seconds after a warp, the player list, wing caps and "
           "cannons.");
    button(body, "Use Contest Preset", preset_contest,
           "Elimination, Last Hider Wins, 3 minutes to split up, no time limit, exits 2 minutes after a warp, "
           "Friendly Fire, the host's starting seekers.");
    help_hint(body);
    child_add(caller, panel);
}

/* main.lua's three presses: true on the third */
static bool confirmed(void) {
    if (++sMultiPress >= 3) { return true; }
    popup(sMultiPress == 1 ? "\\#ffb0ff\\Press the button 2 more times to confirm"
                           : "\\#ffb0ff\\Press the button 1 more time to confirm", 1);
    return false;
}

static void force_player(struct DjuiBase *caller) {
    u8 i = 0;
    while (i < MAX_PLAYERS && (sForceButtons[i] == NULL || caller != &sForceButtons[i]->base)) { i++; }
    if (i == MAX_PLAYERS) { return; }
    u8 g = sPlayerOf[i], connected = connected_mask();
    u8 hiders = count_role(ROLE_HIDER, connected), players = hiders + count_seekers(connected);
    if (sShared.roles[g] == ROLE_DEAD) { event(EVENT_RESPAWN, g, 0); }
    sShared.roles[g] = sShared.settings.seekerCaps == CAPS_ALL ? ROLE_WING_SEEKER : ROLE_SEEKER;
    event(EVENT_FORCED, g, 0);
    if (hiders > 1) { more_time(players); }
}

/* the Force Seeker panel: a button each player */
static void force_create(struct DjuiBase *caller) {
    if (!confirmed()) { return; }
    sMultiPress = 0;
    struct DjuiThreePanel *panel = child_panel("FORCE SEEKER");
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        sForceButtons[i] = NULL;
        if (!np->connected) { continue; }
        sPlayerOf[i] = np->globalIndex;
        sForceButtons[i] = button(body, np->name, force_player, "Make this player a seeker now.");
    }
    help_hint(body);
    child_add(caller, panel);
}

static void stop_round(UNUSED struct DjuiBase *caller) {
    if (sShared.state < STATE_RESULTS && !confirmed()) { return; }
    if (sShared.state < STATE_RESULTS) { event(EVENT_STOPPED, 0, 0); }
    sShared.state = STATE_INACTIVE;
    sShared.timer = 10;
    menu_close();
}

/* whether this player can leave the course (main.lua's): not in the castle, not out of the round, and a hider
 * with an exit left (or its warp's wait over) */
static bool can_exit(void) {
    u8 role = role_of(me());
    bool timed = sShared.settings.exits >= EXITS_30_S;
    return !in_castle() && !is_watcher(role)
           && !(role == ROLE_HIDER && ((!timed && sExits < 1) || (timed && sExitCooldown > 0)));
}

static void exit_course(UNUSED struct DjuiBase *caller) {
    if (!can_exit()) { return; }
    level_trigger_warp(&gMarioStates[0], WARP_OP_EXIT);
    if (sExits > 0) { sExits--; }
    menu_close();
}

static void exit_castle(UNUSED struct DjuiBase *caller) {
    if (!can_exit()) { return; }
    warp(gLevelValues.exitCastleLevel, gLevelValues.exitCastleArea, gLevelValues.exitCastleWarpNode);
    if (sExits > 0) { sExits--; }
    menu_close();
}

/* Sit Out, or Join Back In (to the waiting room's start, seeking until the next round) */
static void sit_toggle(UNUSED struct DjuiBase *caller) {
    bool out = role_of(me()) != ROLE_IDLE;
    u8 data[3] = { MSG_SIT, sShared.round, out };
    send(data, sizeof(data));
    if (!out && can_warp()) { warp_to(LEVEL_CASTLE_GROUNDS, 1); }
    menu_close();
}

static void pause_panel(UNUSED struct DjuiBase *caller) {
    menu_close();
    djui_panel_pause_create(NULL);
}

static void menu_destroy(UNUSED struct DjuiBase *caller) {
    sMenuOpen = FALSE;
    sMenuDepth = 0;
    sMultiPress = 0;
    sExitCourse = sExitCastle = sSitButton = NULL;
    for (u8 i = 0; i < MAX_PLAYERS; i++) { sCustomBoxes[i] = NULL; sForceButtons[i] = NULL; }
    sHelpCount = 0;
    sHelpOn = FALSE;
    help_box(NULL);
    if (gNetworkType != NT_CLIENT) { n64_mod_storage_save(&gModHideAndSeek); } /* control.lua's varSave */
}

static void menu_create(void) {
    static const char *sSitAbout = "Sit Out: watch, hidden, until you join back in. Join Back In: play again, as a "
                                   "seeker until the next round.";
    static const char *sExitAbout = "Leave the course, as the pause menu's would. A hider has a few exits, or waits a "
                                    "while after each warp (Hider Exits); greyed when you can't.";
    bool host = gNetworkType != NT_CLIENT;
    sMenuSetup = host && sShared.state == STATE_INACTIVE;
    sHelpCount = 0;
    struct DjuiThreePanel *panel = djui_panel_menu_create("HIDE & SEEK", false);
    struct DjuiBase *body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout *) body, 4);
    struct DjuiButton *resume = button(body, "Resume", menu_resume, "Close this menu.");
    sExitCourse = sExitCastle = sSitButton = NULL;
    if (sMenuSetup) {
        button(body, "Start Game", stage_panel_create, "Pick a stage and start a round.");
        button(body, "Game Settings", game_settings_create,
               "The rounds: Autohost, Elimination, Last Hider Wins, their times, the hiders' exits, and more.");
        button(body, "Seeker Settings", seeker_settings_create,
               "How seekers tag, their wing caps, the course list, and who starts seeking.");
        button(body, "Presets", presets_create, "The Lua's three sets of settings: Default, Classic and Contest.");
        sSitButton = button(body, role_of(me()) == ROLE_IDLE ? "Join Back In" : "Sit Out", sit_toggle, sSitAbout);
    } else {
        sExitCourse = button(body, "Exit Course", exit_course, sExitAbout);
        sExitCastle = button(body, "Exit to Castle", exit_castle, sExitAbout);
        sSitButton = button(body, "Join Back In", sit_toggle, sSitAbout);
        djui_base_set_visible(&sSitButton->base, role_of(me()) == ROLE_IDLE);
        if (host) {
            button(body, "Force Seeker", force_create,
                   "Make a player a seeker now (press three times, then pick the player).");
            button(body, "Stop Round", stop_round,
                   "End the round and go back to the waiting room (press three times).");
        }
    }
    button(body, "Pause Menu", pause_panel,
           "The game's pause panel: your player, the game's settings and mods, and the host's Return to Menu.");
    help_hint(body);
    struct DjuiPanel *p = djui_panel_add(NULL, panel, &resume->base);
    if (p) { p->on_panel_destroy = menu_destroy; }
    gInteractableOverridePad = true; /* the controller the panel's, as the pause panel has it */
    sMenuOpen = TRUE;
    sMenuDepth = 1;
    /* DJUI's copy of the controller from now: the mods' update comes before each frame's read
     * (src/game/game_init.c), and compared with the copy from the last time a panel was open, a Start still held
     * was a press, and closed it at once */
    gInteractablePad = gControllerPads[0];
    sMenuButtons = gInteractablePad.button;
    play_sound(SOUND_MENU_PAUSE, gGlobalSoundSource);
}

/* Each frame it's open: Start closes it, as B does its first panel (a first panel's back only closes the
 * pause panel, djui_panel_back); C-Left the help; the exits as they're allowed; and its kind, the host's setup
 * or a game's, the round's. */
static void menu_update(void) {
    if (!sMenuOpen) { return; }
    u16 pressed = gInteractablePad.button & ~sMenuButtons;
    sMenuButtons = gInteractablePad.button;
    bool setup = gNetworkType != NT_CLIENT && sShared.state == STATE_INACTIVE;
    if ((pressed & START_BUTTON) || ((pressed & B_BUTTON) && sMenuDepth == 1) || setup != sMenuSetup) {
        menu_close();
        return;
    }
    if (pressed & L_CBUTTONS) { sHelpOn = !sHelpOn; }
    help_box(sHelpOn ? help_text(gDjuiHovered) : NULL);
    if (sExitCourse != NULL) { /* greyed when they can't be taken, as the Lua's */
        bool exit = can_exit();
        struct DjuiColor c = gDjuiThemes[configDjuiTheme]->interactables.textColor;
        c = exit ? c : djui_theme_shade_color(c, 0.4f);
        djui_base_set_enabled(&sExitCourse->base, exit);
        djui_base_set_enabled(&sExitCastle->base, exit);
        djui_base_set_color(&sExitCourse->text->base, c.r, c.g, c.b, c.a);
        djui_base_set_color(&sExitCastle->text->base, c.r, c.g, c.b, c.a);
        djui_base_set_visible(&sSitButton->base, role_of(me()) == ROLE_IDLE);
    }
}

/* ---- the hooks ---- */

/* each frame, on or off: its save and the settings it sets in place while it's on in a game (not HORSE's),
 * and gone once it isn't; and, as this console hosts or joins a game, the game's values its own or none yet */
static void begin(void);
static void end(void);
static void keep(void) {
    static s8 sNetworkType = -1;
    if (gNetworkType != sNetworkType) {
        sNetworkType = gNetworkType;
        if (gNetworkType == NT_CLIENT) {
            bzero(&sShared, sizeof(sShared)); /* the host's, once it comes */
        } else {
            host_reset();
        }
        sEventsKnown = FALSE;
        sStartRound = -1;
    }
    bool on = n64_mod_enabled(&gModHideAndSeek) && !n64_lobby_in_menus() && !n64_horse_playing();
    if (on && !sActive) {
        begin();
    } else if (!on && sActive) {
        end();
    }
}

static void begin(void) {
    if (gNetworkType != NT_CLIENT) { host_reset(); }
    sActive = TRUE;
    sEventsKnown = FALSE;
    sStartRound = -1;
    sSplashFrames = 0;
    sWatching = FALSE;
    save_begin();
    force_settings();
}

static void end(void) {
    sActive = FALSE;
    if (sMenuOpen) { menu_close(); }
    save_end();
    unforce_settings();
    gServerSettings.enablePlayerList = TRUE;
    if (gHudDisplay.flags & HUD_DISPLAY_FLAG_CAMERA_AND_POWER) {
        gHudDisplay.flags |= HUD_DISPLAY_FLAG_LIVES | HUD_DISPLAY_FLAG_COIN_COUNT | HUD_DISPLAY_FLAG_STAR_COUNT;
    }
    if (sWatching && gMarioStates[0].action == ACT_DISAPPEARED) { set_mario_action(&gMarioStates[0], ACT_FREEFALL, 0); }
    sWatching = FALSE;
    for (u8 i = 0; i < MAX_PLAYERS; i++) { network_player_set_description(&gNetworkPlayers[i], NULL, 0, 0, 0, 0); }
}

void n64_hide_and_seek_game_begin(void) {
    keep();
}

static bool update(void) {
    if (!sActive) { return false; }
    force_settings();
    if (gNetworkType != NT_CLIENT) { host_update(); }
    if (!sShared.valid) { return false; } /* the host's, not come yet */
    events_update();
    descriptions_update();
    player_timers();
    /* the player list where it gives no one away: in a level's round, or between rounds (enforcements.lua's) */
    gServerSettings.enablePlayerList = sShared.settings.playerList || sShared.stage >= STAGE_LEVEL
                                       || sShared.state == STATE_INACTIVE;
    gTTCSpeedSetting = TTC_SPEED_STOPPED;
    gHudDisplay.flags &= ~(HUD_DISPLAY_FLAG_LIVES | HUD_DISPLAY_FLAG_COIN_COUNT | HUD_DISPLAY_FLAG_STAR_COUNT);
    if (sSaveCannons != sShared.settings.cannons) { save_cannons(sShared.settings.cannons); }
    if (sSplashFrames > 0) { sSplashFrames--; }
    static u16 sTimerWas;
    if (sShared.timer != sTimerWas && sShared.timer >= 1 && sShared.timer <= 5) { /* hud.lua's countdown */
        play_sound_with_freq_scale(SOUND_GENERAL_COIN_DROP, gGlobalSoundSource, 0.25f);
    }
    sTimerWas = sShared.timer;
    enforce_warps();
    menu_update();
    return false;
}

/* This console's Mario: its cap on its head; frozen while a panel is open (the controller the panel's, a
 * button held as one closes not pressed after it); Start opens the mod's panel, the game's pause not. Out of the
 * round, a player is unseen by objects, on every console. */
static bool before_mario_update(struct MarioState *m) {
    static bool sPanelWas;
    if (!playing()) { return false; }
    if (is_watcher(role_of_local(m->playerIndex))) { m->visibleToObjects = FALSE; }
    if (m->playerIndex != 0) { return false; }
    m->flags |= MARIO_CAP_ON_HEAD;
    afk_update(m);
    bool panel = djui_panel_is_active();
    if (panel || sPanelWas) {
        m->controller->buttonPressed = 0;
        if (panel) {
            if (m->freeze < 3) { m->freeze = 3; }
            m->controller->buttonDown = 0;
            m->controller->stickX = m->controller->stickY = m->controller->stickMag = 0;
        } else {
            m->controller->buttonDown = gInteractablePad.button; /* the panel's, held: not pressed next frame */
        }
    } else if ((m->controller->buttonPressed & START_BUTTON) && sCurrPlayMode == PLAY_MODE_NORMAL
               && get_dialog_id() == DIALOG_NONE) {
        m->controller->buttonPressed &= ~START_BUTTON;
        menu_create();
        panel = TRUE;
    }
    sPanelWas = panel;
    return false;
}

/* enforcements.lua's mario_update. Every console: a player out of the round hidden, a seeker metal. This
 * console's: out of the round, Mario gone (ACT_DISAPPEARED, as HORSE's watchers); a starting seeker held in the
 * air while the hiders split up; stalling with invincibility caught; lives; the caps; backward long jumps
 * stopped; no sleeping; a death's exit, a level's spawn, quicker; a cannon fired after three seconds. */
static bool mario_update(struct MarioState *m) {
    if (!playing()) { return false; }
    u8 role = role_of_local(m->playerIndex);
    if (is_watcher(role) && m->marioObj != NULL) {
        m->marioObj->header.gfx.node.flags |= GRAPH_RENDER_INVISIBLE;
        m->health = 0x880;
    }
    if (gNetworkPlayers[m->playerIndex].connected && is_seeker(role)) {
        m->marioBodyState->modelState |= MODEL_STATE_METAL;
    }
    if (m->playerIndex != 0) { return false; }

    if (is_watcher(role)) {
        if (m->action != ACT_DISAPPEARED && sCurrPlayMode == PLAY_MODE_NORMAL && !gWarpTransition.isActive) {
            set_mario_action(m, ACT_DISAPPEARED, 0);
        }
        sWatching = TRUE;
        return false;
    }
    if (sWatching) { /* back in */
        sWatching = FALSE;
        if (m->action == ACT_DISAPPEARED) { set_mario_action(m, ACT_FREEFALL, 0); }
    }

    if (sShared.state == STATE_DISPERSE && is_seeker(role)) { /* held */
        if (m->action & ACT_FLAG_AIR) {
            m->action = (m->flags & MARIO_WING_CAP) ? ACT_FLYING : ACT_SPAWN_NO_SPIN_AIRBORNE;
        } else if (!(m->action & ACT_FLAG_SWIMMING)) {
            m->action = ACT_SPAWN_NO_SPIN_AIRBORNE;
            m->pos[1] += 500.0f;
        }
        vec3f_set(m->vel, 0.0f, 0.0f, 0.0f);
        m->forwardVel = 0.0f;
    }

    if (m->invincTimer > 0) {
        bool attacks = sShared.settings.tagType == TAG_ATTACK || sShared.settings.tagType == TAG_FRIENDLY_FIRE;
        if (sShared.state == STATE_ACTIVE && role == ROLE_HIDER && sInvincibleFrames >= 300 && attacks) {
            u8 data[3] = { MSG_STALL, sShared.round, EVENT_STALL_INVINCIBILITY };
            send(data, sizeof(data));
            sInvincibleFrames = 0;
        } else {
            sInvincibleFrames++;
        }
    } else {
        sInvincibleFrames = 0;
    }

    m->numLives = 67;
    if (m->flags & (MARIO_VANISH_CAP | MARIO_METAL_CAP)) {
        m->flags &= ~(MARIO_VANISH_CAP | MARIO_METAL_CAP);
        stop_cap_music();
    }
    if ((m->flags & MARIO_WING_CAP) && !sShared.settings.wingCaps && role != ROLE_WING_SEEKER) {
        m->flags &= ~MARIO_WING_CAP;
        stop_cap_music();
    }
    if (role == ROLE_WING_SEEKER) {
        m->flags |= MARIO_WING_CAP;
        m->capTimer = 2;
    }

    if (m->forwardVel <= -55.0f && !sShared.settings.bljs && (m->action == ACT_LONG_JUMP || m->action == ACT_LONG_JUMP_LAND)) {
        m->forwardVel = -55.0f;
    }
    if (m->action == ACT_START_SLEEPING || m->action == ACT_SHIVERING) { m->action = ACT_IDLE; }
    if (m->action == ACT_DEATH_EXIT_LAND) { m->action = ACT_FREEFALL; }
    if ((m->action == ACT_SPAWN_NO_SPIN_AIRBORNE || m->action == ACT_SPAWN_NO_SPIN_LANDING
         || m->action == ACT_SPAWN_SPIN_AIRBORNE || m->action == ACT_SPAWN_SPIN_LANDING)
        && m->pos[1] < m->floorHeight + 10.0f) {
        set_mario_action(m, ACT_FREEFALL, 0);
    }

    if (m->action == ACT_IN_CANNON && m->actionState == 2) {
        if (++sCannonFrames >= 90) {
            m->forwardVel = 100.0f * coss(m->faceAngle[0]);
            m->vel[1] = 100.0f * sins(m->faceAngle[0]);
            m->pos[0] += 120.0f * coss(m->faceAngle[0]) * sins(m->faceAngle[1]);
            m->pos[1] += 120.0f * sins(m->faceAngle[0]);
            m->pos[2] += 120.0f * coss(m->faceAngle[0]) * coss(m->faceAngle[1]);
            play_sound(SOUND_ACTION_FLYING_FAST, m->marioObj->header.gfx.cameraToObject);
            play_sound(SOUND_OBJ_POUNDING_CANNON, m->marioObj->header.gfx.cameraToObject);
            m->marioObj->header.gfx.node.flags |= GRAPH_RENDER_ACTIVE;
            if (m->area != NULL && m->area->camera != NULL) { set_camera_mode(m->area->camera, m->area->camera->defMode, 1); }
            set_mario_action(m, ACT_SHOT_FROM_CANNON, 0);
            queue_rumble_data_mario(m, 60, 70);
            if (m->usedObj != NULL) { m->usedObj->oAction = 2; }
            sCannonFrames = 0;
        }
    } else {
        sCannonFrames = 0;
    }
    return false;
}

/* no dialogs for this console's Mario, nor the save's after a star (enforcements.lua's) */
static bool before_set_mario_action(struct MarioState *m, u32 action, UNUSED u32 actionArg, u32 *actionOverride) {
    if (!playing() || m->playerIndex != 0) { return false; }
    if (action == ACT_WAITING_FOR_DIALOG || action == ACT_READING_SIGN || action == ACT_READING_NPC_DIALOG
        || action == ACT_JUMBO_STAR_CUTSCENE || action == ACT_READING_AUTOMATIC_DIALOG) {
        *actionOverride = 1; /* not set */
    } else if (action == ACT_EXIT_LAND_SAVE_DIALOG) {
        if (m->area != NULL && m->area->camera != NULL) { set_camera_mode(m->area->camera, m->area->camera->defMode, 1); }
        *actionOverride = ACT_IDLE;
    }
    return false;
}

/* this console's hider tagged: the host's to judge, once in a while until it has */
static void report_tag(u8 tagger) {
    if (sTagCooldown > 0) { return; }
    u8 data[3] = { MSG_TAGGED, sShared.round, tagger };
    send(data, sizeof(data));
    sTagCooldown = TAG_COOLDOWN;
}

/* Touch and Hybrid's tags (enforcements.lua's on_interact), judged on the tagged player's console: another
 * player's Mario, a seeker's, touching this console's hider (in Hybrid, attacking it, or the hider spinning in
 * the wind or twirling, or both swimming or on a pole); not as it comes out of a warp or a pipe, lands from a
 * fall, is in a cannon, or out of sight. */
static bool on_interact(struct MarioState *m, struct Object *obj, u32 interactType, UNUSED bool interacted) {
    struct MarioState *v = &gMarioStates[0];
    u8 tagType = sShared.settings.tagType;
    if (!playing() || sShared.state != STATE_ACTIVE || (tagType != TAG_TOUCH && tagType != TAG_HYBRID)
        || interactType != INTERACT_PLAYER || m->playerIndex == 0 || obj != v->marioObj) {
        return false;
    }
    u8 tagger = gNetworkPlayers[m->playerIndex].globalIndex;
    if (!is_seeker(role_of(tagger)) || role_of(me()) != ROLE_HIDER || !gNetworkPlayers[0].currAreaSyncValid) {
        return false;
    }
    if (v->action == ACT_TELEPORT_FADE_IN || v->action == ACT_TELEPORT_FADE_OUT || v->action == ACT_IN_CANNON
        || v->action == ACT_DISAPPEARED || v->action == ACT_FREEFALL_LAND_STOP || v->action == ACT_FREEFALL_LAND
        || v->action == ACT_EMERGE_FROM_PIPE) {
        return false;
    }
    if (tagType == TAG_TOUCH || (m->action & ACT_FLAG_ATTACKING) || v->action == ACT_VERTICAL_WIND
        || v->action == ACT_TWIRLING || ((v->action & ACT_FLAG_SWIMMING) && (m->action & ACT_FLAG_SWIMMING))
        || ((v->action & ACT_FLAG_ON_POLE) && (m->action & ACT_FLAG_ON_POLE))) {
        report_tag(tagger);
    }
    return false;
}

/* Attack's and Friendly Fire's tags (enforcements.lua's allow_pvp): outside a round, or between players of the
 * same role, no attacks but Friendly Fire's; a seeker's attack on this console's hider tags it. */
static bool allow_pvp_attack(struct MarioState *attacker, struct MarioState *victim, UNUSED u32 interaction,
                             bool *allowAttack) {
    if (!playing()) { return false; }
    u8 a = role_of_local(attacker->playerIndex), v = role_of_local(victim->playerIndex);
    if (sShared.state != STATE_ACTIVE || a == v) {
        *allowAttack = sShared.settings.tagType == TAG_FRIENDLY_FIRE;
        return false;
    }
    if (victim->playerIndex == 0 && is_seeker(a) && v == ROLE_HIDER) {
        report_tag(gNetworkPlayers[attacker->playerIndex].globalIndex);
    }
    return false;
}

/* shells only with Shells */
static bool allow_interact(UNUSED struct MarioState *m, UNUSED struct Object *obj, u32 interactType, bool *allowInteract) {
    if (playing() && interactType == INTERACT_KOOPA_SHELL && !sShared.settings.shells) { *allowInteract = false; }
    return false;
}

/* A hider's death in a round (enforcements.lua's on_death): one of its exits, if it has one left, or it seeks
 * (timed exits: neither); one out of the round can't die. */
static bool on_death(struct MarioState *m, bool *allowDeath) {
    if (!playing() || m->playerIndex != 0) { return false; }
    u8 role = role_of(me());
    if (role == ROLE_DEAD) {
        *allowDeath = false;
        return false;
    }
    if (role == ROLE_HIDER && sShared.state == STATE_ACTIVE && sDeathCooldown == 0) {
        sDeathCooldown = 90;
        if (sShared.settings.exits >= EXITS_30_S) {
            /* timed exits: nothing */
        } else if (sExits > 0) {
            sExits--;
        } else {
            u8 data[2] = { MSG_DIED, sShared.round };
            send(data, sizeof(data));
        }
    }
    return false;
}

/* A warp (enforcements.lua's on_warp): timed exits' wait; and a hider who keeps warping (in Attack or Friendly
 * Fire) is stalling, and seeks. */
static bool on_warp(UNUSED u8 warpType, UNUSED s16 levelNum, UNUSED u8 areaIdx, UNUSED u8 nodeId, UNUSED u32 warpArg) {
    if (!playing()) { return false; }
    u8 exits = sShared.settings.exits;
    if (exits >= EXITS_30_S) { sExitCooldown = 30 * (exits == EXITS_30_S ? 30 : exits == EXITS_60_S ? 60 : 120) - 1; }
    sWarpCooldown += 250;
    bool attacks = sShared.settings.tagType == TAG_ATTACK || sShared.settings.tagType == TAG_FRIENDLY_FIRE;
    if (sShared.state == STATE_ACTIVE && sWarpCooldown > 1000 && role_of(me()) == ROLE_HIDER && attacks) {
        u8 data[3] = { MSG_STALL, sShared.round, EVENT_STALL_WARPS };
        send(data, sizeof(data));
    }
    return false;
}

/* No act selector (the Lua's gLevelValues.disableActs): a course loads as warp_to_level's, a main course as its
 * first act. */
static bool use_act_select(UNUSED s32 levelNum, bool *useActSelect) {
    if (!sActive) { return false; }
    *useActSelect = false;
    if (gCurrCourseNum != COURSE_NONE) { gCurrActNum = gCurrCourseNum <= COURSE_STAGES_MAX ? 1 : 0; }
    return true;
}

/* the game muted while everyone goes to the stage */
static bool on_play_sound(UNUSED s32 soundBits, UNUSED Vec3f pos, s32 *soundBitsOverride) {
    if (!playing() || sShared.state != STATE_PREPARING) { return false; }
    *soundBitsOverride = 0;
    return true;
}

/* ---- the HUD (hud.lua's), in DJUI's units (640 by 480 on the console): its font at a whole scale, 1 (2 for
 * what the Lua shows big), where the font's pixels are the screen's; at 0.75 or 1.5 its glyphs blur ---- */

#define HUD_LINE 32   /* DJUI's normal font, a line at scale 1 */
#define HUD_MARGIN 16 /* off the screen's edge, which a TV doesn't all show */
#define HUD_TOP 4

static f32 text_width(const char *text, f32 scale) {
    f32 width, height;
    djui_hud_measure_text(text, &width, &height);
    return width * scale;
}

/* hud.lua's hud_print: its shadow, then it; on a box of its own, no shadow (each glyph is a texture's load and
 * a quad on the console) */
static void print(const char *text, f32 x, f32 y, f32 scale, u8 r, u8 g, u8 b, bool shadow) {
    if (shadow) {
        djui_hud_set_color(0, 0, 0, 255);
        djui_hud_set_text_color(0, 0, 0, 255);
        djui_hud_print_text(text, x + 2 * scale, y + 2 * scale, scale, scale);
    }
    djui_hud_set_color(r, g, b, 255);
    djui_hud_set_text_color(r, g, b, 255);
    djui_hud_print_text(text, x, y, scale, scale);
}

static void print_centered(const char *text, f32 y, f32 scale, u8 r, u8 g, u8 b, bool shadow) {
    print(text, (djui_hud_get_screen_width() - text_width(text, scale)) / 2, y, scale, r, g, b, shadow);
}

/* big, but where a line doesn't fit the screen that way */
static f32 big_scale(const char *text) {
    return text_width(text, 2.0f) <= djui_hud_get_screen_width() - 2 * HUD_MARGIN ? 2.0f : 1.0f;
}

static void rect(f32 x, f32 y, f32 w, f32 h, u8 r, u8 g, u8 b, u8 a) {
    djui_hud_set_color(r, g, b, a);
    djui_hud_render_rect(x, y, w, h);
}

/* a name, no longer than 12 letters (hud.lua's shorten_name) */
static void short_name(char *out, size_t size, u8 globalIndex) {
    const char *name = name_of(globalIndex);
    snprintf(out, size, strlen(name) > 12 ? "%.12s..." : "%s", name);
}

/* the hiders and seekers, at the left under the top lines, each name in its player's color */
static f32 hud_players(f32 y, f32 *bottom) {
    char line[32];
    f32 width = 0;
    u8 connected = connected_mask(), hiders = count_role(ROLE_HIDER, connected), seekers = count_seekers(connected);
    for (u8 g = 0; g < MAX_PLAYERS; g++) {
        if (!((connected >> g) & 1)) { continue; }
        short_name(line, sizeof(line), g);
        if (text_width(line, 1.0f) > width) { width = text_width(line, 1.0f); }
    }
    if (text_width("Seekers: 0", 1.0f) > width) { width = text_width("Seekers: 0", 1.0f); }
    rect(HUD_MARGIN - 4, y - 4, width + 8, (hiders + seekers + 2) * HUD_LINE + 8, 0, 0, 0, 192);
    *bottom = y + 4 + (hiders + seekers + 2) * HUD_LINE;
    for (u8 seeking = 0; seeking < 2; seeking++) {
        snprintf(line, sizeof(line), "%s: %u", seeking ? "Seekers" : "Hiders", seeking ? seekers : hiders);
        print(line, HUD_MARGIN, y, 1.0f, 255, 255, 255, false);
        y += HUD_LINE;
        for (u8 g = 0; g < MAX_PLAYERS; g++) {
            struct NetworkPlayer *np = network_player_from_global_index(g);
            u8 role = sShared.roles[g];
            if (np == NULL || (seeking ? !is_seeker(role) : role != ROLE_HIDER)) { continue; }
            u8 *rgb = network_get_player_text_color(np->localIndex);
            short_name(line, sizeof(line), g);
            print(line, HUD_MARGIN, y, 1.0f, rgb[0], rgb[1], rgb[2], false);
            y += HUD_LINE;
        }
    }
    return HUD_MARGIN + width + 8;
}

/* a seeker's, in a region or the full game: where the hiders are, this player's place green (the box red when
 * no hider's in it) */
static void hud_course_list(f32 x, f32 y) {
    char places[MAX_PLAYERS][48], mine[48], place[48]; /* get_level_name's is one buffer */
    u8 n = 0;
    f32 width = 0;
    snprintf(mine, sizeof(mine), "%s", get_level_name(gCurrCourseNum, gCurrLevelNum, gCurrAreaIndex));
    bool here = false;
    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (!np->connected || role_of(np->globalIndex) != ROLE_HIDER) { continue; }
        snprintf(place, sizeof(place), "%s", get_level_name(np->currCourseNum, np->currLevelNum, np->currAreaIndex));
        bool dup = false;
        for (u8 k = 0; k < n; k++) { dup |= strcmp(places[k], place) == 0; }
        if (dup) { continue; }
        memcpy(places[n++], place, sizeof(place));
        here |= strcmp(place, mine) == 0;
        if (text_width(place, 1.0f) > width) { width = text_width(place, 1.0f); }
    }
    if (n == 0) { return; }
    rect(x, y - 4, width + 8, n * HUD_LINE + 8, here ? 0 : 64, 0, 0, 192);
    for (u8 k = 0; k < n; k++) {
        bool mineHere = strcmp(places[k], mine) == 0;
        print(places[k], x + 4, y + k * HUD_LINE, 1.0f, mineHere ? 128 : 255, 255, mineHere ? 128 : 255, false);
    }
}

static bool hud_render(UNUSED void (*resetFunc)(void)) {
    static u8 sBreathe;
    if (!playing()) { return false; }
    char text[96], stage[64];
    u8 role = role_of(me());
    djui_hud_set_resolution(RESOLUTION_DJUI);
    djui_hud_set_font(FONT_NORMAL);
    f32 w = djui_hud_get_screen_width(), h = djui_hud_get_screen_height();
    sBreathe = (sBreathe + 1) % 14; /* hud.lua's breathe: a period of 14 frames */
    u8 breathe = (u8) (128 + 96 * sins(sBreathe * 0x10000 / 14));

    /* out of the round, or a starting seeker held: the screen dark (a starting seeker's black, none of the hiders
     * seen splitting up: the Lua's fades to black over its first 4 seconds) */
    const char *dark[2] = { NULL, NULL };
    u8 grey = 255, darkness = 192;
    if (sShared.state == STATE_DISPERSE && is_seeker(role)) {
        dark[0] = "You are a Starting Seeker.";
        dark[1] = "Please wait to be released.";
        darkness = 255;
    } else if (sShared.state > STATE_DISPERSE && role == ROLE_DEAD) {
        dark[0] = "You are Eliminated";
    } else if (role == ROLE_IDLE) {
        dark[0] = "You are Sitting Out.";
        dark[1] = "You can join back in from the Start menu.";
        grey = 128;
    }
    if (dark[0] != NULL) { rect(0, 0, w, h, 0, 0, 0, darkness); } /* its lines last, over the rest */

    /* the stage, and a hider's exits, at the top; the round's state under it */
    stage_name(stage, sizeof(stage), sShared.stage);
    if (sShared.state == STATE_INACTIVE) { snprintf(stage, sizeof(stage), "Waiting Room"); }
    if (sShared.state != STATE_INACTIVE && role == ROLE_HIDER && !in_castle()) {
        size_t n = strlen(stage);
        if (sShared.settings.exits >= EXITS_30_S) {
            if (sExitCooldown > 0) {
                snprintf(stage + n, sizeof(stage) - n, " - Can Exit in %u", sExitCooldown / 30 + 1);
            } else {
                snprintf(stage + n, sizeof(stage) - n, " - Can Exit");
            }
        } else if (sExits > 0) {
            snprintf(stage + n, sizeof(stage) - n, " - %u Exit%s", sExits, sExits > 1 ? "s" : "");
        } else {
            snprintf(stage + n, sizeof(stage) - n, " - Cannot Exit");
        }
    }
    /* grey, the waiting room; cyan, the full game; green, a region; yellow, a level */
    bool waiting = sShared.state == STATE_INACTIVE;
    u8 r = waiting ? 192 : sShared.stage >= STAGE_LEVEL ? 255 : 64, g = waiting ? 192 : 255;
    u8 b = waiting ? 192 : sShared.stage == STAGE_FULL_GAME ? 255 : 64;
    f32 width = text_width(stage, 1.0f), y = HUD_TOP;
    rect((w - width) / 2 - 4, y - 4, width + 8, HUD_LINE + 6, 0, 0, 0, 192);
    print_centered(stage, y, 1.0f, r, g, b, false);
    y += HUD_LINE + 8;

    u8 pulse = 0;
    text[0] = '\0';
    switch (sShared.state) {
        case STATE_INACTIVE:
            if (sShared.timer < 10) {
                snprintf(text, sizeof(text), "Starting in %u", sShared.timer);
            } else {
                snprintf(text, sizeof(text), gNetworkType != NT_CLIENT ? "Press Start to Get Started" : "Please Wait...");
            }
            break;
        case STATE_PREPARING: snprintf(text, sizeof(text), "Starting Now"); break;
        case STATE_DISPERSE:
            snprintf(text, sizeof(text), "Releasing Seekers in %u", sShared.timer);
            pulse = sShared.timer <= 5 ? breathe : 0;
            break;
        case STATE_ACTIVE:
            if (sShared.timer <= 900) { snprintf(text, sizeof(text), "Time: %u", sShared.timer); }
            pulse = sShared.timer <= 30 ? breathe : 0;
            break;
        case STATE_RESULTS: snprintf(text, sizeof(text), "Returning in %u", sShared.timer); break;
    }
    if (text[0] != '\0') {
        width = text_width(text, 1.0f);
        rect((w - width) / 2 - 8, y - 4, width + 16, HUD_LINE + 6, pulse, 0, 0, 192);
        print_centered(text, y, 1.0f, 255, 255, 255, false);
    }
    y += HUD_LINE + 12;

    f32 listBottom;
    f32 right = hud_players(y, &listBottom);
    if (is_seeker(role) && sShared.settings.courseList && sShared.stage < STAGE_LEVEL && sShared.state != STATE_INACTIVE) {
        hud_course_list(right + 4, y);
    }

    /* the splash: a few seconds of what happened, its color breathing */
    const char *splash = n64_hide_and_seek_splash();
    if (splash != NULL) { /* magenta; the hiders' blue, the seekers' red, a forfeit's grey */
        f32 scale = big_scale(splash);
        u8 half = breathe / 2;
        width = text_width(splash, scale);
        r = sSplash == SPLASH_HIDERS_WIN ? 0 : sSplash == SPLASH_FORFEIT ? half : breathe;
        g = sSplash == SPLASH_FORFEIT ? half : 0;
        b = sSplash == SPLASH_SEEKERS_WIN ? 0 : sSplash == SPLASH_FORFEIT ? half : breathe;
        rect((w - width) / 2 - 12, h / 2 - 96, width + 24, HUD_LINE * scale + 24, r, g, b, 192);
        print_centered(splash, h / 2 - 84, scale, 255, 255, 255, false);
    }

    f32 darkTop = MAX(h / 2 + 52, listBottom + 16); /* under the player list, however long */
    for (u8 i = 0; i < 2 && dark[i] != NULL; i++) {
        print_centered(dark[i], darkTop + i * 80, big_scale(dark[i]), grey, role == ROLE_DEAD ? 128 : grey,
                       role == ROLE_DEAD ? 128 : grey, true);
    }

    if (gMarioStates[0].action == ACT_IN_CANNON && gMarioStates[0].actionState == 2) {
        snprintf(text, sizeof(text), "Shooting in %u", (90 - sCannonFrames) / 30 + 1);
        print_centered(text, h - 120, big_scale(text), 255, 255, 255, true);
    }
    return false;
}

const struct BuiltinMod gModHideAndSeek = {
    .name = "Hide & Seek",
    .description = "Hide from the seekers; tagged, you seek too.",
    .incompatible = "gamemode",
    .hooks = { .HOOK_UPDATE = update, .HOOK_BEFORE_MARIO_UPDATE = before_mario_update,
               .HOOK_MARIO_UPDATE = mario_update, .HOOK_BEFORE_SET_MARIO_ACTION = before_set_mario_action,
               .HOOK_ON_INTERACT = on_interact, .HOOK_ALLOW_PVP_ATTACK = allow_pvp_attack,
               .HOOK_ALLOW_INTERACT = allow_interact, .HOOK_ON_DEATH = on_death, .HOOK_ON_WARP = on_warp,
               .HOOK_USE_ACT_SELECT = use_act_select, .HOOK_ON_PLAY_SOUND = on_play_sound,
               .HOOK_ON_HUD_RENDER = hud_render },
    .shared = &sShared,
    .sharedSize = sizeof(sShared),
    .storage = &sStorage,
    .storageSize = sizeof(sStorage),
    .on_message = on_message,
    .keep = keep,
};
