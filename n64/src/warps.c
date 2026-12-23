/* A mod's warp to a level (Lua's warp_to_level): coopdx's DynOS's (data/dynos_warps.cpp, and data/dynos_level.cpp's reading
 * of the levels' scripts), as it does it but for how the level is left. It's to a level's area by its entry (a course's
 * painting's warp node, the castle's stairs, where Mario starts in its grounds), in an act, past the act selector, from
 * wherever the player is. As coopdx's, one asked for is taken up after the level script's next command
 * (dynos_update_cmd). On PC that goes on with the next level's script at once; here the frame being drawn still reads the
 * level's data, so it ends as any level does (sLeave), and the level table loads the next (levels/scripts.c), where
 * lvl_set_current_level leaves alone what was set here. That takes frames, in which a mod may ask for another: it's taken up
 * once the player is there. */
#include <ultra64.h>
#include "sm64.h"
#include "level_commands.h"
#include "seq_ids.h"
#include "course_table.h"
#include "audio/external.h"
#include "engine/level_script.h"
#include "engine/math_util.h"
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

struct LevelWarp {
    s16 level, area, act; /* level 0: none */
};
static struct LevelWarp sAsked, sGoing; /* sGoing: under way, its level left */
static struct WarpDest sWarpBefore;     /* sWarpDest, as the level was left */

/* the level's script, as any level's ends */
static const LevelScript sLeave[] = { CLEAR_LEVEL(), SLEEP_BEFORE_EXIT(/*frames*/ 1), EXIT() };

/* ---- the levels' warp nodes, from their scripts ---- */

#define STUB_LEVEL(_0, _1, _2, _3, _4, _5, _6, _7, _8)
#define DEFINE_LEVEL(_0, levelenum, _2, folder, _4, _5, _6, _7, _8, _9, _10) [levelenum] = level_ ## folder ## _entry,
static const LevelScript *const sScripts[LEVEL_COUNT] = {
#include "levels/level_defines.h"
};
#undef STUB_LEVEL
#undef DEFINE_LEVEL

#define MARIO_POS_NODE -1 /* where the level has Mario start, as a warp node */

struct EntryNode {
    u8 spawn; /* a MARIO_SPAWN_* */
    s16 pos[3], angle;
};

/* A warp node of a level's area, as DynOS has it (its DynOS_Level_ParseScript): the script read to its first SLEEP, every
 * IF taken, what's after it once that returns. One with no object is at 0, 0, 0, as DynOS has it. */
static bool find_node(const LevelScript *script, s16 area, s8 id, struct EntryNode *node) {
    extern const BehaviorScript *sWarpBhvSpawnTable[]; /* src/game/area.c */
    extern u8 sSpawnTypeFromWarpBhv[];
    const u8 *cmd = (const u8 *) script, *stack[32];
    u32 top = 0;
    s16 in = 0;
    bool found = false;
    *node = (struct EntryNode) { .spawn = MARIO_SPAWN_NONE };
#define HALF(offset) (*(const s16 *) (cmd + (offset)))
#define POINTER(offset) (*(const void *const *) (cmd + (offset)))
#define PUSH(next) { if (top < ARRAY_COUNT(stack)) { stack[top++] = (next); } }
    while (cmd != NULL) {
        const u8 *next = cmd + cmd[1];
        switch (cmd[0]) {
            case 0x02: case 0x03: case 0x04: return found; /* EXIT, SLEEP, SLEEP_BEFORE_EXIT */
            case 0x05: next = POINTER(4); break; /* JUMP */
            case 0x06: PUSH(next); next = POINTER(4); break; /* JUMP_LINK */
            case 0x07: next = top != 0 ? stack[--top] : NULL; break; /* RETURN */
            case 0x0C: case 0x0D: PUSH(next); next = POINTER(8); break; /* JUMP_IF, JUMP_LINK_IF */
            case 0x1F: in = cmd[2]; break; /* AREA */
            case 0x24: /* OBJECT: the first of a warp's behavior */
                if (in != area || (s8) cmd[17] != id || node->spawn != MARIO_SPAWN_NONE) { break; }
                for (u32 i = 0; i < 20; i++) {
                    if (sWarpBhvSpawnTable[i] != POINTER(20)) { continue; }
                    *node = (struct EntryNode) { sSpawnTypeFromWarpBhv[i], { HALF(4), HALF(6), HALF(8) }, HALF(12) * 0x8000 / 180 };
                    found = true;
                    break;
                }
                break;
            case 0x26: case 0x27: /* WARP_NODE, PAINTING_WARP_NODE */
                if (in == area && (s8) cmd[2] == id) { found = true; }
                break;
            case 0x2B: /* MARIO_POS */
                if (id != MARIO_POS_NODE || cmd[2] != area) { break; }
                *node = (struct EntryNode) { MARIO_SPAWN_IDLE, { HALF(6), HALF(8), HALF(10) }, HALF(4) * 0x8000 / 180 - 0x8000 };
                found = true;
                break;
        }
        cmd = next;
    }
    return found;
}

/* the one a warp to a level's area comes in by (DynOS_Level_GetWarpEntry) */
static bool find_entry(const LevelScript *script, s16 level, s16 area, struct EntryNode *node) {
    s8 id = 0x0A;
    if (level == LEVEL_CASTLE) { id = area == 3 ? 0x00 : 0x01; }
    if (level == LEVEL_CASTLE_COURTYARD) { id = 0x01; }
    if (level == LEVEL_CASTLE_GROUNDS) { id = MARIO_POS_NODE; }
    return find_node(script, area, id, node);
}

/* ---- the warp ---- */

/* A pack's level's script is in the cartridge until it's loaded: whether it has the area isn't known here (its Mario starts
 * where he does then), only that there's the level. */
bool dynos_warp_to_level(s32 level, s32 area, s32 act) {
    struct EntryNode node;
    if (n64_lobby_in_menus()) { return false; } /* (a message of the host's mod's to a player who isn't in the game yet) */
    if (level >= CUSTOM_LEVEL_NUM_START) {
        if (n64_level_asset(level) == NULL) { return false; }
    } else if (level <= 0 || level >= LEVEL_COUNT || sScripts[level] == NULL || !find_entry(sScripts[level], level, area, &node)) {
        return false;
    }
    if (sGoing.level == level && sGoing.area == area && sGoing.act == act) { return true; }
    play_music(SEQ_PLAYER_LEVEL, 0, 0); /* the level's stops */
    sAsked = (struct LevelWarp) { level, area, act };
    return true;
}

bool n64_warping(void) {
    return sGoing.level != 0;
}

/* The level left, and what the next will be set (DynOS_Warp_UpdateWarp's phase 1) */
static void leave(void) {
    sGoing = sAsked;
    sAsked.level = 0;

    /* the pause menu closed, every music stopped; the volume and the sounds as a level change has them (update_level) */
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
    reset_volume();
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
    gCurrActNum = gCurrCourseNum <= COURSE_STAGES_MAX ? MAX(0, sGoing.act) : 0;
    gDialogCourseActNum = gCurrActNum;
    gCurrAreaIndex = sGoing.area;
    gCurrActStarNum = sGoing.act;

    sWarpBefore = sWarpDest;
    sWarpDest = (struct WarpDest) { .areaIdx = gCurrAreaIndex };
}

void set_mario_initial_action(struct MarioState *m, u32 spawnType, u32 actionArg); /* src/game/level_update.c */

/* Mario put at the level's entry, once the level has him where he'd start (its phase 3) */
static void enter(void) {
    struct EntryNode node;
    const LevelScript *script = gCurrLevelNum >= CUSTOM_LEVEL_NUM_START ? n64_custom_level_script() : sScripts[gCurrLevelNum];
    if (find_entry(script, gCurrLevelNum, gCurrAreaIndex, &node)) {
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
        default:                               play_transition(WARP_TRANSITION_FADE_FROM_STAR,   0x10, 0x00, 0x00, 0x00); break;
    }
    if (gMarioState->flags & MARIO_METAL_CAP)  { play_cap_music(SEQUENCE_ARGS(4, gLevelValues.metalCapSequence)); }
    if (gMarioState->flags & MARIO_VANISH_CAP) { play_cap_music(SEQUENCE_ARGS(4, gLevelValues.vanishCapSequence)); }
    if (gMarioState->flags & MARIO_WING_CAP)   { play_cap_music(SEQUENCE_ARGS(4, gLevelValues.wingCapSequence)); }

    smlua_call_event_hooks(HOOK_ON_WARP, sWarpBefore.type, sGoing.level, sGoing.area, -1, sWarpBefore.arg);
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
    leave();
    return (void *) sLeave;
}
