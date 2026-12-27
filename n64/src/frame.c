/* The console's frame (src/pc/pc_main.c's on PC). coopdx's game draws each frame as it was the frame
 * before, then patches its display list toward the current one for each frame the PC shows
 * (patch_interpolations). The console shows one a game frame, the current: its scene drawing draws
 * that (src/game/rendering_graph_node.c), and the rest is patched at delta 1. */
#include <ultra64.h>
#include <math.h>
#include <stdio.h>
#include "types.h"
#include "course_table.h"
#include "buffers/buffers.h"
#include "engine/math_util.h"
#include "game/level_update.h"
#include "game/save_file.h"
#include "pc/utils/misc.h"
#include "pc/debug_context.h"
#include "game/game_init.h"
#include "paging.h"
#include "stages.h"

u8 gRenderingInterpolated = 0;
f32 gRenderingDelta = 1.0f;

void patch_mtx_before(void);
void patch_screen_transition_before(void);
void patch_title_screen_before(void);
void patch_dialog_before(void);
void patch_hud_before(void);
void patch_paintings_before(void);
void patch_bubble_particles_before(void);
void patch_snow_particles_before(void);
void patch_djui_hud_before(void);
void patch_scroll_targets_before(void);
void patch_mtx_interpolated(f32 delta);
void patch_screen_transition_interpolated(f32 delta);
void patch_title_screen_interpolated(f32 delta);
void patch_dialog_interpolated(f32 delta);
void patch_hud_interpolated(f32 delta);
void patch_paintings_interpolated(f32 delta);
void patch_bubble_particles_interpolated(f32 delta);
void patch_snow_particles_interpolated(f32 delta);
void patch_djui_hud(f32 delta);
void patch_scroll_targets_interpolated(f32 delta);

/* Where a frame's time goes, in the log every 60 frames (CPU cycles: 46.875 MHz): the game's logic
 * (the level script: coopdx's CTX_LEVEL_SCRIPT), drawing it (the rest of level_script_execute), patching
 * it (n64_frame_end), and waiting for the RSP and the screen (display_and_vsync). */
static u32 sFrameStart;
static u32 sFrameCycles, sPatchCycles, sFrames;
static u32 sContextStart[CTX_MAX], sContextCycles[CTX_MAX];
static u32 sGfxPeak; /* the most of the frame's gfx pool a frame used, display list and allocations */
u32 gN64GfxPeak;     /* the same since n64/src/autoplay.c last cleared it */
u32 gN64ScriptCycles, gN64DisplayCycles; /* src/game/game_init.c */
u32 gN64NetCycles;                       /* coopdx's network update, before each frame's (src/game/game_init.c) */
u32 gN64FramePeriod;                     /* the last whole frame's time, begin to begin (n64/src/autoplay.c) */
u32 gN64AudioDry, gN64AudioLate, gN64AudioFull, gN64AudioDmaLate; /* src/audio/external.c's, 0 without sound */
u32 gN64StageCycles[N64_STAGE_COUNT];                             /* n64/src/stages.h */
u32 gN64SoundCycles;
u32 gN64MariosDrawn;

/* Whether the game is within a context, as coopdx's (src/pc/debug_context.c): an object spawned within the
 * level script or a hook gets a context (spawn_object.c), and only then a sync ID, which coopdx's behaviors
 * expect (a Bowser bomb whose ID is 0 takes itself for hit and explodes). */
s32 gN64ContextDepth[CTX_MAX]; /* (n64/src/lua_hooks.c has the hooks' itself) */
void debug_context_begin(enum DebugContext ctx) {
    gN64ContextDepth[ctx]++;
    sContextStart[ctx] = n64_game_clock();
}
void debug_context_end(enum DebugContext ctx) {
    gN64ContextDepth[ctx]--;
    sContextCycles[ctx] += n64_game_clock() - sContextStart[ctx];
}
bool debug_context_within(enum DebugContext ctx) { return ctx < CTX_MAX && gN64ContextDepth[ctx] > 0; }

/* The game's and the sound's threads' stacks, filled with a mark before they start (src/game/main.c): the
 * deepest each has gone is where the mark ends, logged when it grows. A stack that has gone past its end
 * shows as all of it used, and below it are the RSP's display list stack and its yield buffer
 * (src/buffers/buffers.c). */
#define STACK_MARK 0x57AC57AC
void n64_stack_mark(u8 *stack, u32 size) {
    for (u32 *w = (u32 *) stack; w < (u32 *) (stack + size); w++) { *w = STACK_MARK; }
}

u32 n64_stack_used(u8 *stack, u32 size) {
    u32 *w = (u32 *) stack;
    while (w < (u32 *) (stack + size) && *w == STACK_MARK) { w++; }
    return stack + size - (u8 *) w;
}

static void stack_stats(void) {
    static u32 sGame, sSound;
    u32 game = n64_stack_used(gThread5Stack, THREAD5_STACK_SIZE), sound = n64_stack_used(gThread4Stack, 0x2000);
    if (game > sGame || sound > sSound) {
        printf("stack: the game thread's deepest %u bytes of %u, the sound thread's %u\n", game, THREAD5_STACK_SIZE, sound);
        sGame = game;
        sSound = sound;
    }
}

static void frame_stats(void) {
    extern u32 gMtxFixedCalls, gMtxFixedConverted, gFpuEmulated, gHeapUsed;
    extern s16 gCurrLevelNum, gCurrAreaIndex;
    u32 now = osGetCount();
    if (sFrameStart != 0) {
        gN64FramePeriod = now - sFrameStart;
        sFrameCycles += gN64FramePeriod;
    }
    if (sFrameStart != 0 && now - sFrameStart > 47 * 500000) { /* half a second: the watchdog's is three */
        printf("long frame: %u ms, frame %u, now level %d area %d\n", (now - sFrameStart) / 47 / 1000,
               gGlobalTimer, gCurrLevelNum, gCurrAreaIndex);
    }
    sFrameStart = now;
    if (++sFrames == 60) {
        stack_stats();
        u32 logic = sContextCycles[CTX_LEVEL_SCRIPT];
        extern u32 gN64GfxTaskCycles, gN64GfxRspCycles, gN64AudioTaskCycles; /* src/game/main.c */
        extern u32 gN64AudioTasksDropped;
        extern u32 gN64RdpClock, gN64RdpPipe, gN64RdpTmem, gN64RdpBuffer; /* src/game/main.c, 62.5 MHz */
        printf("frames: %u us/frame: logic %u, draw %u, net %u, patch %u, display %u (mtx %u calls, %u copies), "
               "rsp+rdp %u (rsp %u), audio task %u; fpu %u, heap %u, gfx %u; level %d area %d\n",
               sFrameCycles / 60 / 47, logic / 60 / 47, (gN64ScriptCycles - logic) / 60 / 47, gN64NetCycles / 60 / 47,
               sPatchCycles / 60 / 47, (gN64DisplayCycles - sPatchCycles) / 60 / 47, gMtxFixedCalls / 60,
               gMtxFixedConverted / 60, gN64GfxTaskCycles / 60 / 47,
               gN64GfxRspCycles / 60 / 47, gN64AudioTaskCycles / 60 / 47, gFpuEmulated, gHeapUsed, sGfxPeak,
               gCurrLevelNum, gCurrAreaIndex);
        static u32 sPagingFaults, sPagingCycles;
        u32 faults = gN64PagingFaults - sPagingFaults, cycles = gN64PagingCycles - sPagingCycles;
        printf("paging: %u copies, %u us each, the longest yet %u us\n", faults,
               faults != 0 ? cycles / faults * 64 / 3000 : 0, gN64PagingMostCycles * 64 / 3000);
        sPagingFaults = gN64PagingFaults;
        sPagingCycles = gN64PagingCycles;
        printf("rcp: us/frame: rdp clock %u, pipe %u, tmem %u, buffer %u; audio dry %u, late %u, full %u, "
               "dma late %u, dropped %u\n",
               gN64RdpClock / 60 * 2 / 125, gN64RdpPipe / 60 * 2 / 125, gN64RdpTmem / 60 * 2 / 125,
               gN64RdpBuffer / 60 * 2 / 125, gN64AudioDry, gN64AudioLate, gN64AudioFull, gN64AudioDmaLate,
               gN64AudioTasksDropped);
        u32 *s = gN64StageCycles;
        printf("stages: us/frame: objects %u (terrain %u, collisions %u, marios %u), camera %u; scene %u "
               "(shadows %u, marios %u, %u.%u drawn, %u.%u again), djui %u; sound %u\n",
               s[N64_STAGE_OBJECTS] / 60 / 47, s[N64_STAGE_TERRAIN] / 60 / 47, s[N64_STAGE_COLLISIONS] / 60 / 47,
               s[N64_STAGE_MARIOS] / 60 / 47, s[N64_STAGE_CAMERA] / 60 / 47, s[N64_STAGE_SCENE] / 60 / 47,
               s[N64_STAGE_SHADOWS] / 60 / 47, s[N64_STAGE_MARIO_DRAWS] / 60 / 47, gN64MariosDrawn / 60,
               gN64MariosDrawn % 60 / 6, gN64BodiesAgain / 60, gN64BodiesAgain % 60 / 6, s[N64_STAGE_DJUI] / 60 / 47,
               s[N64_STAGE_SOUND] / 60 / 47);
        for (s32 i = 0; i < N64_STAGE_COUNT; i++) { s[i] = 0; }
        gN64MariosDrawn = gN64BodiesAgain = 0;
        void link_report(void); /* n64/src/link.h */
        link_report();
        extern u32 gN64HiddenOut, gN64HiddenLooks, gN64HiddenPairs, gN64HiddenCycles; /* n64/src/hidden.c */
        if (gN64HiddenCycles != 0) { printf("hidden: per frame: %u pieces left out, %u looked at, %u pairs left out, %u us\n", gN64HiddenOut / 60, gN64HiddenLooks / 60, gN64HiddenPairs / 60, gN64HiddenCycles / 60 / 47); }
        gN64HiddenOut = gN64HiddenLooks = gN64HiddenPairs = gN64HiddenCycles = 0;
#ifdef N64_DLCOUNT
        void dlcount_report(void); /* n64/src/dlcount.c */
        dlcount_report();
#endif
        gN64RdpClock = gN64RdpPipe = gN64RdpTmem = gN64RdpBuffer = 0;
        gN64GfxTaskCycles = gN64GfxRspCycles = gN64AudioTaskCycles = 0;
        gN64AudioDry = gN64AudioLate = gN64AudioFull = gN64AudioDmaLate = gN64AudioTasksDropped = 0;
        sFrames = sFrameCycles = sPatchCycles = gMtxFixedCalls = gMtxFixedConverted = sGfxPeak = 0;
        gN64ScriptCycles = gN64DisplayCycles = gN64NetCycles = sContextCycles[CTX_LEVEL_SCRIPT] = 0;
    }
}

u32 gN64Frame; /* game frames begun, for n64/src/n64_main.c's watchdog */

/* Before the game's frame (pc_main.c: patch_interpolations_before). */
void n64_frame_begin(void) {
    gN64Frame++;
    void n64_characters_update(void); /* n64/src/characters.c */
    n64_characters_update();
    frame_stats();
#ifdef N64_PAGES
    void n64_pages_frame(void); /* n64/src/paging.c */
    n64_pages_frame();
#endif
    patch_mtx_before();
    patch_screen_transition_before();
    patch_title_screen_before();
    patch_dialog_before();
    patch_hud_before();
    patch_paintings_before();
    patch_bubble_particles_before();
    patch_snow_particles_before();
    patch_djui_hud_before();
    patch_scroll_targets_before();
}

/* Before its display list goes to the RSP (pc_main.c: patch_interpolations, at delta 1): the scene's, which the RSP may begin on
 * before the rest is made (src/game/game_init.c's n64_picture_begin) */
void n64_frame_scene(void) {
    extern u8 gSkipInterpolationTitleScreen;
    if (gSkipInterpolationTitleScreen) { return; }
    u32 start = osGetCount();
    gRenderingInterpolated = TRUE;
    patch_title_screen_interpolated(1.0f);
    patch_paintings_interpolated(1.0f);
    patch_bubble_particles_interpolated(1.0f);
    patch_snow_particles_interpolated(1.0f);
    patch_scroll_targets_interpolated(1.0f);
    gRenderingInterpolated = FALSE;
    sPatchCycles += osGetCount() - start;
}

/* and the rest */
void n64_frame_end(void) {
    extern u8 gSkipInterpolationTitleScreen;
    if (gSkipInterpolationTitleScreen) { return; }
    u32 start = osGetCount();
    gRenderingInterpolated = TRUE;
    patch_screen_transition_interpolated(1.0f);
    patch_dialog_interpolated(1.0f);
    patch_hud_interpolated(1.0f);
    patch_djui_hud(1.0f);
    gRenderingInterpolated = FALSE;
    sPatchCycles += osGetCount() - start;

    u8 *poolEnd = (u8 *) (gGfxPool->buffer + GFX_POOL_SIZE), *head = (u8 *) N64_IN_CACHE(gDisplayListHead);
    if (head > gGfxPoolEnd) { /* commands written over the frame's allocations */
        void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */
        n64_fatal("the display list ran into the frame's allocations (list, allocations)",
                  head - (u8 *) gGfxPool->buffer, poolEnd - gGfxPoolEnd);
    }
    u32 used = head - (u8 *) gGfxPool->buffer + (poolEnd - gGfxPoolEnd);
    if (used > sGfxPeak) { sGfxPeak = used; }
    if (used > gN64GfxPeak) { gN64GfxPeak = used; }
}

/* ---- coopdx's (src/pc/utils/misc.c, which is otherwise the PC's) ---- */

void update_all_mario_stars(void) {
    s32 numStars = save_file_get_total_star_count(gCurrSaveFileNum - 1, COURSE_MIN - 1, COURSE_MAX - 1);
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        gMarioStates[i].numStars = numStars;
    }
}

/* src/pc/utils/misc.c's, which is the PC's otherwise: DJUI's panels slide with it. */
float smooth_step(float edge0, float edge1, float x) {
    float t = (x - edge0) / (edge1 - edge0);
    if (t < 0) { t = 0; }
    if (t > 1) { t = 1; }
    return t * t * (3.0f - 2.0f * t);
}

f32 delta_interpolate_f32(f32 a, f32 b, f32 delta) {
    return a * (1.0f - delta) + b * delta;
}

s32 delta_interpolate_s32(s32 a, s32 b, f32 delta) {
    return a * (1.0f - delta) + b * delta;
}

void delta_interpolate_vec3f(VEC_OUT Vec3f res, Vec3f a, Vec3f b, f32 delta) {
    f32 antiDelta = 1.0f - delta;
    res[0] = ((a[0] * antiDelta) + (b[0] * delta));
    res[1] = ((a[1] * antiDelta) + (b[1] * delta));
    res[2] = ((a[2] * antiDelta) + (b[2] * delta));
}

void delta_interpolate_vec3s(VEC_OUT Vec3s res, Vec3s a, Vec3s b, f32 delta) {
    f32 antiDelta = 1.0f - delta;
    res[0] = ((a[0] * antiDelta) + (b[0] * delta));
    res[1] = ((a[1] * antiDelta) + (b[1] * delta));
    res[2] = ((a[2] * antiDelta) + (b[2] * delta));
}

void delta_interpolate_normal(s8 *res, s8 *a, s8 *b, f32 delta) {
    f32 antiDelta = 1.0f - delta;
    res[0] = ((a[0] * antiDelta) + (b[0] * delta));
    res[1] = ((a[1] * antiDelta) + (b[1] * delta));
    res[2] = ((a[2] * antiDelta) + (b[2] * delta));
}

void delta_interpolate_rgba(u8 *res, u8 *a, u8 *b, f32 delta) {
    f32 antiDelta = 1.0f - delta;
    res[0] = ((a[0] * antiDelta) + (b[0] * delta));
    res[1] = ((a[1] * antiDelta) + (b[1] * delta));
    res[2] = ((a[2] * antiDelta) + (b[2] * delta));
    res[3] = ((a[3] * antiDelta) + (b[3] * delta));
}

void delta_interpolate_mtx(Mtx *out, Mtx *a, Mtx *b, f32 delta) {
    f32 antiDelta = 1.0f - delta;
    for (s32 i = 0; i < 4; i++) {
        for (s32 j = 0; j < 4; j++) {
            out->m[i][j] = (a->m[i][j] * antiDelta) + (b->m[i][j] * delta);
        }
    }
}

void detect_and_skip_mtx_interpolation(Mtx **mtxPrev, Mtx **mtx) {
    // if the matrix has changed "too much", then skip interpolation
    const f32 minDot = sqrt(2.0f) / -3.0f;
    Vec3f prevX; vec3f_copy(prevX, (f32 *) (*mtxPrev)->m[0]); vec3f_normalize(prevX);
    Vec3f prevY; vec3f_copy(prevY, (f32 *) (*mtxPrev)->m[1]); vec3f_normalize(prevY);
    Vec3f prevZ; vec3f_copy(prevZ, (f32 *) (*mtxPrev)->m[2]); vec3f_normalize(prevZ);

    Vec3f nextX; vec3f_copy(nextX, (f32 *) (*mtx)->m[0]); vec3f_normalize(nextX);
    Vec3f nextY; vec3f_copy(nextY, (f32 *) (*mtx)->m[1]); vec3f_normalize(nextY);
    Vec3f nextZ; vec3f_copy(nextZ, (f32 *) (*mtx)->m[2]); vec3f_normalize(nextZ);

    f32 dotX = vec3f_dot(prevX, nextX);
    f32 dotY = vec3f_dot(prevY, nextY);
    f32 dotZ = vec3f_dot(prevZ, nextZ);

    if ((dotX < minDot) || (dotY < minDot) || (dotZ < minDot)) {
        *mtx = *mtxPrev;
    }
}
