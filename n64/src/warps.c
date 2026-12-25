/* A mod's warps, and its reading of levels (Lua's warp_to_level and the others, level_script_parse): coopdx's DynOS's
 * (data/dynos_warps.cpp, data/dynos_level.cpp), as it does them but for how the level is left. A warp is to a level's area
 * by its entry (a course's painting's warp node, the castle's stairs, where Mario starts in its grounds) or by a node, in
 * an act, past the act selector, from wherever the player is; or out of a level, to beside its painting. As coopdx's, one
 * asked for is taken up after the level script's next command (dynos_update_cmd). On PC that goes on with the next level's
 * script at once; here the frame being drawn still reads the level's data, so it ends as any level does (sLeave), and the
 * level table loads the next (levels/scripts.c), where lvl_set_current_level leaves alone what was set here. That takes
 * frames, in which a mod may ask for another: it's taken up once the player is there. */
#include <ultra64.h>
#include "sm64.h"
#include "level_commands.h"
#include "seq_ids.h"
#include "course_table.h"
#include "audio/external.h"
#include "engine/level_script.h"
#include "engine/math_util.h"
#include "engine/surface_collision.h"
#include "game/area.h"
#include "game/camera.h"
#include "game/hardcoded.h"
#include "game/ingame_menu.h"
#include "game/level_update.h"
#include "game/mario.h"
#include "game/object_list_processor.h"
#include "game/save_file.h"
#include "game/sound_init.h"
#include "levels/scripts.h"
#include "level_headers.h"
#include "data/dynos.c.h"
#include "pc/lua/smlua_hooks.h"
#include "pc/lua/utils/smlua_level_utils.h"
#include "n64/src/characters.h"
#include "n64/src/lobby.h"

#define ENTRY -1 /* for a node: the area's entry (coopdx's sDynosWarpNodeNum) */
struct LevelWarp {
    s16 level, area, act, node; /* level 0: none */
    bool out;                   /* out of a level, once the screen has gone dark: to beside the node */
};
static struct LevelWarp sAsked, sGoing; /* sGoing: under way, its level left */
static struct WarpDest sWarpBefore;     /* sWarpDest, as the level was left */

bool n64_warping(void) {
    return sGoing.level != 0;
}

/* the level's script, as any level's ends */
static const LevelScript sLeave[] = { CLEAR_LEVEL(), SLEEP_BEFORE_EXIT(/*frames*/ 1), EXIT() };

/* ---- the levels' scripts ---- */

#define STUB_LEVEL(_0, _1, _2, _3, _4, _5, _6, _7, _8)
#define DEFINE_LEVEL(_0, levelenum, _2, folder, _4, _5, _6, _7, _8, _9, _10) [levelenum] = level_ ## folder ## _entry,
static const LevelScript *const sScripts[LEVEL_COUNT] = {
#include "levels/level_defines.h"
};
#undef STUB_LEVEL
#undef DEFINE_LEVEL

/* A pack's level's is in the cartridge until it's loaded: only the one the player is in has one here */
static const LevelScript *script_of(s32 level) {
    if (level >= CUSTOM_LEVEL_NUM_START) { return level == gCurrLevelNum ? n64_custom_level_script() : NULL; }
    return level > 0 && level < LEVEL_COUNT ? sScripts[level] : NULL;
}
void *dynos_level_get_script(s32 level) {
    return level >= CUSTOM_LEVEL_NUM_START && n64_warping() ? NULL : (void *) script_of(level); /* (not there yet) */
}

s32 dynos_level_get_mod_index(s32 level) {
    struct CustomLevelInfo *info = level >= CUSTOM_LEVEL_NUM_START ? smlua_level_util_get_info(level) : NULL;
    return info != NULL ? info->modIndex : -1;
}

#define BYTE(offset) (*(const u8 *) (cmd + (offset)))
#define HALF(offset) (*(const s16 *) (cmd + (offset)))
#define POINTER(offset) (*(const void *const *) (cmd + (offset)))

/* A script gone through as DynOS does: to its EXIT, or until `take`, which is given each command, says 3; every IF taken,
 * and what's after it once that returns. (None of the levels' executes another.) */
static void go_through(const void *script, s32 (*take)(u8, void *), bool loaded) {
    const u8 *cmd = script, *stack[32];
    u32 top = 0;
#define PUSH(next) { if (top < ARRAY_COUNT(stack)) { stack[top++] = (next); } }
    while (cmd != NULL) {
        const u8 *next = cmd + BYTE(1);
        /* (what a level that isn't loaded points to in its own data isn't here) */
        if ((BYTE(0) != 0x39 || loaded) && take(BYTE(0), (void *) cmd) == 3) { return; }
        switch (BYTE(0)) {
            case 0x01: case 0x02: return; /* EXIT_AND_EXECUTE, EXIT */
            case 0x05: next = POINTER(4); break; /* JUMP */
            case 0x06: PUSH(next); next = POINTER(4); break; /* JUMP_LINK */
            case 0x07: next = top != 0 ? stack[--top] : NULL; break; /* RETURN */
            case 0x0C: case 0x0D: PUSH(next); next = POINTER(8); break; /* JUMP_IF, JUMP_LINK_IF */
            case 0x42: go_through(POINTER(8), take, loaded); break; /* JUMP_AREA_EXT */
        }
        cmd = next;
    }
#undef PUSH
}

void dynos_level_parse_script(const void *script, s32 (*take)(u8, void *)) {
    go_through(script, take, script == script_of(gCurrLevelNum) && !n64_warping());
}

/* What's at an offset of a command, as wide as the command has it there (a PC reads a word, and takes its first) */
u64 dynos_level_cmd_get(void *command, u64 offset) {
    const u8 *cmd = command;
    u8 type = BYTE(0);
    bool object = type == 0x24 || type == 0x3F || type == 0x40; /* (OBJECT_EXT_LUA_PARAMS', 0x43, are words after its flags) */
    if (offset == 2 && type == 0x43) { return (u16) HALF(2); }
    if (offset < 4) { return BYTE(offset); }
    if (object && offset < 16) { return HALF(offset); }
    return type == 0x39 ? (u32) segmented_to_virtual(POINTER(offset)) : (u32) POINTER(offset);
}

/* only the level's the player is in, as another's is in the cartridge */
Collision *dynos_level_get_collision(u32 level, u16 area) {
    return level == (u32) gCurrLevelNum && area < MAX_AREAS ? gAreas[area].terrainData : NULL;
}

/* ---- the levels' warp nodes, from their scripts ---- */

#define MARIO_POS_NODE -1 /* where the level has Mario start, as a warp node */

struct EntryNode {
    u8 spawn; /* a MARIO_SPAWN_* */
    s16 pos[3], angle;
    u8 level, area, node; /* where it goes to; level 0: nowhere */
};

static struct {
    s16 area, in; /* the node's; the one the script is in */
    s8 id;
    bool found;
    struct EntryNode *node;
} sFind;

static s32 find_take(u8 type, void *command) {
    extern const BehaviorScript *sWarpBhvSpawnTable[]; /* src/game/area.c */
    extern u8 sSpawnTypeFromWarpBhv[];
    const u8 *cmd = command;
    struct EntryNode *node = sFind.node;
    switch (type) {
        case 0x03: case 0x04: return 3; /* SLEEP, SLEEP_BEFORE_EXIT */
        case 0x1F: sFind.in = BYTE(2); break; /* AREA */
        case 0x24: /* OBJECT: the first of a warp's behavior */
            if (sFind.in != sFind.area || (s8) BYTE(17) != sFind.id || node->spawn != MARIO_SPAWN_NONE) { break; }
            for (u32 i = 0; i < 20; i++) {
                if (sWarpBhvSpawnTable[i] != POINTER(20)) { continue; }
                node->spawn = sSpawnTypeFromWarpBhv[i];
                node->pos[0] = HALF(4);
                node->pos[1] = HALF(6);
                node->pos[2] = HALF(8);
                node->angle = HALF(12) * 0x8000 / 180;
                sFind.found = true;
                break;
            }
            break;
        case 0x26: case 0x27: /* WARP_NODE, PAINTING_WARP_NODE */
            if (sFind.in != sFind.area || (s8) BYTE(2) != sFind.id) { break; }
            sFind.found = true;
            if (node->level == 0) {
                node->level = BYTE(3);
                node->area = BYTE(4);
                node->node = BYTE(5);
            }
            break;
        case 0x2B: /* MARIO_POS */
            if (sFind.id != MARIO_POS_NODE || BYTE(2) != sFind.area) { break; }
            *node = (struct EntryNode) { MARIO_SPAWN_IDLE, { HALF(6), HALF(8), HALF(10) }, HALF(4) * 0x8000 / 180 - 0x8000 };
            sFind.found = true;
            break;
    }
    return 0;
}

/* A warp node of a level's area, as DynOS has it (its DynOS_Level_PreprocessScript). One with no object is at 0, 0, 0, as
 * DynOS has it. */
static bool find_node(const LevelScript *script, s16 area, s8 id, struct EntryNode *node) {
    *node = (struct EntryNode) { .spawn = MARIO_SPAWN_NONE };
    sFind.area = area;
    sFind.in = 0;
    sFind.id = id;
    sFind.found = false;
    sFind.node = node;
    go_through(script, find_take, false);
    return sFind.found;
}

/* the one a warp to a level's area comes in by (DynOS_Level_GetWarpEntry) */
static bool find_entry(const LevelScript *script, s16 level, s16 area, struct EntryNode *node) {
    s8 id = 0x0A;
    if (level == LEVEL_CASTLE) { id = area == 3 ? 0x00 : 0x01; }
    if (level == LEVEL_CASTLE_COURTYARD) { id = 0x01; }
    if (level == LEVEL_CASTLE_GROUNDS) { id = MARIO_POS_NODE; }
    return find_node(script, area, id, node);
}

/* where a level's area is left by dying (DynOS_Level_GetWarpDeath): each course has one */
static bool find_death(s32 level, s16 area, struct EntryNode *node) {
    const LevelScript *script = script_of(level);
    return script != NULL && (find_node(script, area, (s8) 0xF1, node) || find_node(script, area, (s8) 0xF3, node));
}

/* ---- the warp ---- */

/* A pack's level's script is in the cartridge until it's loaded: whether it has the area or the node isn't known here (its
 * Mario starts where he does then), only that there's the level. */
static bool ask(s32 level, s32 area, s32 act, s8 id) {
    struct EntryNode node;
    if (n64_lobby_in_menus()) { return false; } /* (a message of the host's mod's to a player who isn't in the game yet) */
    if (level >= CUSTOM_LEVEL_NUM_START) {
        if (n64_level_asset(level) == NULL) { return false; }
    } else {
        const LevelScript *script = script_of(level);
        if (script == NULL || !(id == ENTRY ? find_entry(script, level, area, &node) : find_node(script, area, id, &node))) { return false; }
    }
    if (sGoing.level == level && sGoing.area == area && sGoing.act == act && sGoing.node == id && !sGoing.out) { return true; }
    if (id == ENTRY || level != gCurrLevelNum) { play_music(SEQ_PLAYER_LEVEL, 0, 0); } /* the level's stops */
    sAsked = (struct LevelWarp) { level, area, act, id, false };
    return true;
}

bool dynos_warp_to_level(s32 level, s32 area, s32 act) {
    return ask(level, area, act, ENTRY);
}

bool dynos_warp_to_warpnode(s32 level, s32 area, s32 act, s32 id) {
    return ask(level, area, act, id);
}

bool dynos_warp_restart_level(void) {
    return ask(gCurrLevelNum, 1, gCurrActNum, ENTRY);
}

/* the pause menu closed, every music stopped */
static void hush(void) {
    level_set_transition(0, NULL);
    gDialogBoxState = 0;
    gMenuMode = -1;
    for (u16 id = 0; id != SEQ_COUNT; id++) { stop_background_music(id); }
    play_shell_music();
    stop_shell_music();
    stop_cap_music();
    stop_secondary_music(0);
    fadeout_music(0);
    fadeout_level_music(0);
}

/* Out of a level, whether the player's in it or not: to where its death warp goes, a Bowser's level's its course's */
static bool ask_out(s32 level, s32 area) {
    struct EntryNode death;
    if (n64_lobby_in_menus() || get_level_course_num(level) == COURSE_NONE || !find_death(level, area, &death)) { return false; }
    s32 course = level == LEVEL_BOWSER_1 ? LEVEL_BITDW : level == LEVEL_BOWSER_2 ? LEVEL_BITFS : level == LEVEL_BOWSER_3 ? LEVEL_BITS : level;
    if ((course != level && !find_death(course, area, &death)) || death.level == 0) { return false; }
    hush();
    set_play_mode(PLAY_MODE_NORMAL); /* not stuck in the pause menu */
    sAsked = (struct LevelWarp) { death.level, death.area, gCurrActNum, death.node, true };
    return true;
}

bool dynos_warp_exit_level(s32 delay) {
    if (!ask_out(gCurrLevelNum, gCurrAreaIndex)) { return false; }
    gMarioState->invincTimer = -1;
    play_transition(WARP_TRANSITION_FADE_INTO_COLOR, MAX(1, delay), 0x00, 0x00, 0x00);
    return true;
}

bool dynos_warp_to_castle(s32 level) {
    return ask_out(level, 1);
}

/* The level left, and what the next will be set (DynOS_Warp_UpdateWarp's phase 1) */
static void leave(void) {
    sGoing = sAsked;
    sAsked.level = 0;

    hush();
    reset_volume(); /* the volume and the sounds as a level change has them (update_level) */
    enable_background_sound();

    gMarioState->healCounter = 0;
    gMarioState->hurtCounter = 0;
    gMarioState->numCoins = 0;
    gMarioState->input = 0;
    gMarioState->controller->buttonPressed = 0;
    gMarioState->controller->buttonReleased = 0;
    gHudDisplay.coins = 0;

    gCurrLevelNum = sGoing.level;
    gCurrCourseNum = get_level_course_num(gCurrLevelNum);
    gSavedCourseNum = gCurrCourseNum;
    if (!sGoing.out) {
        gCurrActNum = gCurrCourseNum <= COURSE_STAGES_MAX ? MAX(0, sGoing.act) : 0;
        gCurrActStarNum = sGoing.act;
    }
    gDialogCourseActNum = gCurrActNum;
    gCurrAreaIndex = sGoing.area;

    sWarpBefore = sWarpDest;
    sWarpDest = (struct WarpDest) { .areaIdx = gCurrAreaIndex };
}

void set_mario_initial_action(struct MarioState *m, u32 spawnType, u32 actionArg); /* src/game/level_update.c */

/* The place beside a painting, a course's way out, where the ground is safe (DynOS_Warp_FindExitPosition) */
static void step_back(struct EntryNode *node) {
    for (f32 dist = 500.0f; dist > 0.0f; dist -= 10.0f) {
        f32 x = node->pos[0] + dist * sins(node->angle + 0x8000), z = node->pos[2] + dist * coss(node->angle + 0x8000);
        for (f32 up = 0.0f; up <= 5000.0f; up += 100.0f) {
            struct Surface *floor;
            f32 y = find_floor(x, node->pos[1] + up, z, &floor);
            if (floor == NULL) { continue; }
            switch (floor->type) {
                case SURFACE_WARP: case SURFACE_BURNING: case SURFACE_DEATH_PLANE: case SURFACE_VERTICAL_WIND: case SURFACE_DEEP_QUICKSAND:
                case SURFACE_INSTANT_QUICKSAND: case SURFACE_INSTANT_MOVING_QUICKSAND: continue;
            }
            node->pos[0] = x;
            node->pos[1] = y;
            node->pos[2] = z;
            return;
        }
    }
}

/* Mario put where a way out of a level goes, if that's anywhere (DynOS_Warp_UpdateExit's phase 3) */
static void enter_out(void) {
    struct EntryNode node;
    if (find_node(script_of(gCurrLevelNum), gCurrAreaIndex, sGoing.node, &node)) {
        step_back(&node);
        vec3s_copy(gMarioSpawnInfo->startPos, node.pos);
        vec3s_set(gMarioSpawnInfo->startAngle, 0, node.angle, 0);
        gMarioSpawnInfo->areaIndex = gCurrAreaIndex;
        init_mario();
        set_mario_initial_action(gMarioState, MARIO_SPAWN_IDLE, 0);
        if (gCurrentArea != NULL) {
            reset_camera(gCurrentArea->camera);
            init_camera(gCurrentArea->camera);
        }
        sDelayedWarpOp = WARP_OP_NONE;
        play_transition(WARP_TRANSITION_FADE_FROM_STAR, 0x10, 0x00, 0x00, 0x00);
        play_sound(SOUND_MENU_MARIO_CASTLE_WARP, gGlobalSoundSource);
        if (gCurrentArea != NULL) { set_background_music(gCurrentArea->musicParam, gCurrentArea->musicParam2, 0); }
        smlua_call_event_hooks(HOOK_ON_WARP, sWarpBefore.type, -1, -1, -1, sWarpBefore.arg); /* (as coopdx has it) */
    }
    sGoing.level = 0;
}

/* Mario put at the level's entry or a node, once the level has him where he'd start (its phase 3) */
static void enter(void) {
    if (sGoing.out) {
        enter_out();
        return;
    }
    struct EntryNode node;
    const LevelScript *script = script_of(gCurrLevelNum);
    if (sGoing.node == ENTRY ? find_entry(script, gCurrLevelNum, gCurrAreaIndex, &node) : find_node(script, gCurrAreaIndex, sGoing.node, &node)) {
        f32 out = node.spawn == MARIO_SPAWN_DOOR_WARP ? 300.0f : 0.0f;
        gMarioSpawnInfo->startPos[0] = node.pos[0] + out * sins(node.angle);
        gMarioSpawnInfo->startPos[1] = node.pos[1];
        gMarioSpawnInfo->startPos[2] = node.pos[2] + out * coss(node.angle);
        gMarioSpawnInfo->startAngle[0] = 0;
        gMarioSpawnInfo->startAngle[1] = node.angle + (gCurrLevelNum == LEVEL_CASTLE_GROUNDS ? 0x8000 : 0);
        gMarioSpawnInfo->startAngle[2] = 0;
        gMarioSpawnInfo->areaIndex = gCurrAreaIndex;
        init_mario();
        set_mario_initial_action(gMarioState, node.spawn, 0);
    }
    if (gCurrentArea != NULL) {
        reset_camera(gCurrentArea->camera);
        init_camera(gCurrentArea->camera);
    }
    sDelayedWarpOp = WARP_OP_NONE;
    switch (node.spawn) {
        case MARIO_SPAWN_DOOR_WARP:
        case MARIO_SPAWN_SPIN_AIRBORNE_CIRCLE: play_transition(WARP_TRANSITION_FADE_FROM_CIRCLE, 0x10, 0x00, 0x00, 0x00); break;
        case MARIO_SPAWN_TELEPORT:             play_transition(WARP_TRANSITION_FADE_FROM_COLOR,  0x14, 0xFF, 0xFF, 0xFF); break;
        case MARIO_SPAWN_SPIN_AIRBORNE:        play_transition(WARP_TRANSITION_FADE_FROM_COLOR,  0x1A, 0xFF, 0xFF, 0xFF); break;
        case MARIO_SPAWN_FADE_FROM_BLACK:      play_transition(WARP_TRANSITION_FADE_FROM_COLOR,  0x10, 0x00, 0x00, 0x00); break;
        default:                               play_transition(WARP_TRANSITION_FADE_FROM_STAR,   0x10, 0x00, 0x00, 0x00); break;
    }
    if (gMarioState->flags & MARIO_METAL_CAP)  { play_cap_music(SEQUENCE_ARGS(4, gLevelValues.metalCapSequence)); }
    if (gMarioState->flags & MARIO_VANISH_CAP) { play_cap_music(SEQUENCE_ARGS(4, gLevelValues.vanishCapSequence)); }
    if (gMarioState->flags & MARIO_WING_CAP)   { play_cap_music(SEQUENCE_ARGS(4, gLevelValues.wingCapSequence)); }

    smlua_call_event_hooks(HOOK_ON_WARP, sWarpBefore.type, sGoing.level, sGoing.area, sGoing.node, sWarpBefore.arg);
    sGoing.level = 0;
}

/* A level with no death warp in an area takes a player who dies there to where a game starts (src/game/level_update.c) */
bool dynos_warp_to_start_level(void) {
    extern s16 gChangeLevel; /* src/game/level_update.c */
    gChangeLevel = gLevelValues.entryLevel;
    return true;
}

/* after each of the level script's commands (src/engine/level_script.c): what it goes on with, NULL as it was going to */
void *dynos_update_cmd(void *cmd) {
    if (sGoing.level != 0) {
        const u32 *word = cmd;
        if (*(u8 *) cmd == 0x2B && sGoing.area < MAX_AREAS && gAreas[sGoing.area].root != NULL) { /* MARIO_POS: its area */
            gMarioSpawnInfo->areaIndex = sGoing.area;
            gCurrAreaIndex = sGoing.area;
        } else if (word[0] == 0x11080000 && word[1] == (u32) lvl_init_or_update && gMarioObjects[0] != NULL) { /* CALL */
            enter();
        }
        return NULL;
    }
    if (sAsked.level == 0) { return NULL; }
    if (sCurrPlayMode == PLAY_MODE_CHANGE_LEVEL && sWarpDest.type == WARP_TYPE_NOT_WARPING) { /* on its way to the menus */
        sAsked.level = 0;
        return NULL;
    }
    if (sAsked.out && gWarpTransition.isActive) { return NULL; }
    leave();
    return (void *) sLeave;
}
