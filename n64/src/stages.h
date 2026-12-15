/* Where the game's frame goes, finer than n64/src/frame.c's logic and drawing: the CPU's cycles (46.875 MHz)
 * each stage took over the log's 60 frames, logged with them ("stages:"). A stage is the game thread's
 * time from its start to its end by the game's clock, which leaves out the sound thread's (whichever stage
 * it interrupts, which varies from build to build); the interrupts' within it are in it. The sound thread's
 * own is N64_STAGE_SOUND. */
#ifndef N64_STAGES_H
#define N64_STAGES_H

#include <ultra64.h>

enum N64Stage {
    N64_STAGE_OBJECTS,    /* update_objects: every object's behavior, the Marios' among them */
    N64_STAGE_TERRAIN,    /* within it: spawners and objects with surfaces, their surfaces cleared and loaded */
    N64_STAGE_COLLISIONS, /* within it: which objects touch (detect_object_collisions) */
    N64_STAGE_MARIOS,     /* within it: the players' Marios (OBJ_LIST_PLAYER) */
    N64_STAGE_CAMERA,     /* update_camera */
    N64_STAGE_SCENE,      /* geo_process_root: the scene graph, its objects and shadows */
    N64_STAGE_SHADOWS,    /* within it: create_shadow_below_xyz */
    N64_STAGE_MARIO_DRAWS, /* within it: the players' Marios (bhvMario's objects), their shadows among them, hidden
                            * ones too; gN64MariosDrawn of them in view */
    N64_STAGE_DJUI,       /* DJUI's drawing: nametags and its panels and HUD */
    N64_STAGE_SOUND,      /* the sound thread's (create_next_audio_frame_task) */
    N64_STAGE_COUNT
};

extern u32 gN64StageCycles[N64_STAGE_COUNT]; /* n64/src/frame.c */
extern u32 gN64SoundCycles;                  /* the sound thread's since boot (src/game/sound_init.c) */
extern u32 gN64MariosDrawn, gN64BodiesAgain; /* over the log's 60 frames (src/game/rendering_graph_node.c) */

#define n64_game_clock() (osGetCount() - gN64SoundCycles)

#define N64_STAGE(stage, call) do {                              \
    u32 n64StageStart_ = n64_game_clock();                       \
    call;                                                        \
    gN64StageCycles[stage] += n64_game_clock() - n64StageStart_; \
} while (0)

#endif
