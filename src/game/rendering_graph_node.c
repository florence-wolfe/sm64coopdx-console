#include <PR/ultratypes.h>

#include "area.h"
#include "engine/math_util.h"
#include "engine/lighting_engine.h"
#include "data/dynos_cmap.cpp.h"
#include "game_init.h"
#include "gfx_dimensions.h"
#include "main.h"
#include "memory.h"
#include "print.h"
#include "rendering_graph_node.h"
#include "shadow.h"
#include "sm64.h"
#include "game/level_update.h"
#include "pc/lua/smlua_hooks.h"
#include "pc/utils/misc.h"
#include "pc/debuglog.h"
#include "skybox.h"
#include "first_person_cam.h"
#include "course_table.h"
#include "skybox.h"
#include "mario.h"
#include "hardcoded.h"
#ifdef TARGET_N64
#include "n64/regions.h"
#include "n64/src/stages.h"
#include "n64/src/characters.h"
#include "n64/src/moves.h"
#include "n64/src/tint.h"
#include "n64/src/hidden.h"
#include "n64/src/lua_calls.h"
#include "pc/lua/utils/smlua_level_utils.h"
#include "behavior_data.h"
#include "mario_misc.h"
#include "object_helpers.h"
#include "buffers/buffers.h"
#include <string.h>
#endif

/**
 * This file contains the code that processes the scene graph for rendering.
 * The scene graph is responsible for drawing everything except the HUD / text boxes.
 * First the root of the scene graph is processed when geo_process_root
 * is called from level_script.c. The rest of the tree is traversed recursively
 * using the function geo_process_node_and_siblings, which switches over all
 * geo node types and calls a specialized function accordingly.
 * The types are defined in engine/graph_node.h
 *
 * The scene graph typically looks like:
 * - Root (viewport)
 *  - Master list
 *   - Ortho projection
 *    - Background (skybox)
 *  - Master list
 *   - Perspective
 *    - Camera
 *     - <area-specific display lists>
 *     - Object parent
 *      - <group with 240 object nodes>
 *  - Master list
 *   - Script node (Cannon overlay)
 *
 */

#define DISPLAY_LIST_HEAP_SIZE 32000

#define MAX_FAR_PLANE_DIST 1000000.f

f32 gProjectionMaxNearValue = 5;
s16 gProjectionVanillaNearValue = 100;
s16 gProjectionVanillaFarValue = 1000;

s16 gMatStackIndex;
Mat4 gMatStack[MATRIX_STACK_SIZE] = {};
Mat4 gMatStackPrev[MATRIX_STACK_SIZE] = {};
Mtx *gMatStackFixed[MATRIX_STACK_SIZE] = { 0 };
Mtx *gMatStackPrevFixed[MATRIX_STACK_SIZE] = { 0 };

s32 gCamSkipInterp = 0;
Vec3f gCamSkipInterpDisplacement = { 0 };

u8 sUsingCamSpace = FALSE;
Mtx sPrevCamTranf, sCurrCamTranf = {
    .m = {
        {1.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f}
    }
};

static Gfx obj_sanitize_gfx[] = {
    gsSPClearGeometryMode(G_CULL_BOTH | G_FOG | G_TEXTURE_GEN
                        | G_TEXTURE_GEN_LINEAR | G_LOD | G_PACKED_NORMALS_EXT
                        | G_LIGHT_MAP_EXT | G_LIGHTING_ENGINE_EXT | G_CULL_INVERT_EXT
                        | G_FRESNEL_COLOR_EXT | G_FRESNEL_ALPHA_EXT),
    gsSPSetGeometryMode(G_SHADE | G_SHADING_SMOOTH | G_CULL_BACK | G_LIGHTING),
    gsDPSetCombineMode(G_CC_SHADE, G_CC_SHADE),
    gsSPTexture(0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_OFF),
    gsDPSetEnvColor(0xFF, 0xFF, 0xFF, 0xFF),
    gsDPSetPrimColor(0, 0, 0xFF, 0xFF, 0xFF, 0xFF),
    gsDPSetFogColor(0x00, 0x00, 0x00, 0x00),
    gsDPSetAlphaCompare(G_AC_NONE),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsSPNumLights(NUMLIGHTS_1),
    gsSPEndDisplayList(),
};

static Gfx obj_load_gfx_state[] = {
    gsSPLoadState(G_STATE_GEOMETRY_MODE
                | G_STATE_COMBINE_MODE
                | G_STATE_OTHER_MODE
                | G_STATE_ENV_COLOR
                | G_STATE_PRIM_COLOR
                | G_STATE_FOG_COLOR
                | G_STATE_FILL_COLOR
                | G_STATE_FRESNEL
                | G_STATE_TEXTURES
                | G_STATE_LIGHTS),
    gsSPEndDisplayList(),
};

static Gfx obj_save_gfx_state[] = {
    gsSPSaveState(G_STATE_GEOMETRY_MODE
                | G_STATE_COMBINE_MODE
                | G_STATE_OTHER_MODE
                | G_STATE_ENV_COLOR
                | G_STATE_PRIM_COLOR
                | G_STATE_FOG_COLOR
                | G_STATE_FILL_COLOR
                | G_STATE_FRESNEL
                | G_STATE_TEXTURES
                | G_STATE_LIGHTS),
    gsSPEndDisplayList(),
};

/**
 * Animation nodes have state in global variables, so this struct captures
 * the animation state so a 'context switch' can be made when rendering the
 * held object.
 */
struct GeoAnimState {
    /*0x00*/ u8 type;
    /*0x01*/ u8 enabled;
    /*0x02*/ s16 frame;
    /*0x04*/ f32 translationMultiplier;
    /*0x08*/ u16 *attribute;
    /*0x0C*/ struct Animation* anim;
    s16 prevFrame;
};

// For some reason, this is a GeoAnimState struct, but the current state consists
// of separate global variables. It won't match EU otherwise.
struct GeoAnimState gGeoTempState;

u8 gCurAnimType;
u8 gCurAnimEnabled;
s16 gCurrAnimFrame;
s16 gPrevAnimFrame;
f32 gCurAnimTranslationMultiplier;
u16 *gCurrAnimAttribute = NULL;
struct Animation *gCurAnim = NULL;

struct GrowingPool* gDisplayListHeap = NULL;

struct RenderModeContainer {
    u32 modes[8];
};

/* Rendermode settings for cycle 1 for all 8 layers. */
struct RenderModeContainer renderModeTable_1Cycle[2] = { { {
    G_RM_OPA_SURF,
    G_RM_AA_OPA_SURF,
    G_RM_AA_OPA_SURF,
    G_RM_AA_OPA_SURF,
    G_RM_AA_TEX_EDGE,
    G_RM_AA_XLU_SURF,
    G_RM_AA_XLU_SURF,
    G_RM_AA_XLU_SURF,
    } },
    { {
    /* z-buffered */
    G_RM_ZB_OPA_SURF,
    G_RM_AA_ZB_OPA_SURF,
    G_RM_AA_ZB_OPA_DECAL,
    G_RM_AA_ZB_OPA_INTER,
    G_RM_AA_ZB_TEX_EDGE,
    G_RM_AA_ZB_XLU_SURF,
    G_RM_AA_ZB_XLU_DECAL,
    G_RM_AA_ZB_XLU_INTER,
    } } };

/* Rendermode settings for cycle 2 for all 8 layers. */
struct RenderModeContainer renderModeTable_2Cycle[2] = { { {
    G_RM_OPA_SURF2,
    G_RM_AA_OPA_SURF2,
    G_RM_AA_OPA_SURF2,
    G_RM_AA_OPA_SURF2,
    G_RM_AA_TEX_EDGE2,
    G_RM_AA_XLU_SURF2,
    G_RM_AA_XLU_SURF2,
    G_RM_AA_XLU_SURF2,
    } },
    { {
    /* z-buffered */
    G_RM_ZB_OPA_SURF2,
    G_RM_AA_ZB_OPA_SURF2,
    G_RM_AA_ZB_OPA_DECAL2,
    G_RM_AA_ZB_OPA_INTER2,
    G_RM_AA_ZB_TEX_EDGE2,
    G_RM_AA_ZB_XLU_SURF2,
    G_RM_AA_ZB_XLU_DECAL2,
    G_RM_AA_ZB_XLU_INTER2,
    } } };

struct GraphNodeRoot *gCurGraphNodeRoot = NULL;
struct GraphNodeMasterList *gCurGraphNodeMasterList = NULL;
struct GraphNodePerspective *gCurGraphNodeCamFrustum = NULL;
struct GraphNodeCamera *gCurGraphNodeCamera = NULL;
struct GraphNodeObject *gCurGraphNodeObject = NULL;
struct GraphNodeHeldObject *gCurGraphNodeHeldObject = NULL;
struct MarioBodyState *gCurMarioBodyState = NULL;
u16 gAreaUpdateCounter = 0;

#ifdef F3DEX_GBI_2
LookAt lookAt;
#endif

static struct GraphNodePerspective *sPerspectiveNode = NULL;
static Gfx* sPerspectivePos   = NULL;
static Mtx* sPerspectiveMtx   = NULL;
static f32 sPerspectiveAspect = 0;

static Vp*  sViewport        = NULL;
static Gfx* sViewportPos     = NULL;
static Gfx* sViewportClipPos = NULL;
static Vp   sViewportPrev    = { 0 };
static Vp   sViewportInterp  = { 0 };

Gfx* gBackgroundSkyboxGfx = NULL;
Mtx* gBackgroundSkyboxMtx = NULL;

static struct GraphNodeBackground* sBackgroundNode = NULL;
static struct GraphNodeRoot* sBackgroundNodeRoot = NULL;
static struct GraphNodeCamera* sCameraNode = NULL;

static struct GrowingArray* sShadowInterp = NULL;
struct ShadowInterp* gShadowInterpCurrent = NULL;

struct MtxInterp {
    Gfx *pos;
    Mtx *mtx;
    Mtx *mtxPrev;
    void *displayList;
    Mtx interp;
    u8 usingCamSpace;
};

static struct GrowingArray* sMtxTbl = NULL;

struct Object* gCurGraphNodeProcessingObject = NULL;
struct MarioState* gCurGraphNodeMarioState = NULL;

f32 gOverrideFOV = 0;
f32 gOverrideNear = 0;
f32 gOverrideFar = 0;

static void init_mtx(void) {

    // matrices
    if (!sMtxTbl) {
        sMtxTbl = growing_array_init(NULL, 1024, malloc, free);
        if (!sMtxTbl) {
            sys_fatal("Cannot allocate matrix buffer for interpolation");
        }
    }
    sMtxTbl->count = 0;

    // shadows
    if (!sShadowInterp) {
        sShadowInterp = growing_array_init(NULL, 32, malloc, free);
        if (!sShadowInterp) {
            sys_fatal("Cannot allocate shadow buffer for interpolation");
        }
    }
    sShadowInterp->count = 0;
    gShadowInterpCurrent = NULL;
}

static void reset_mtx(void) {
    growing_array_free(&sMtxTbl);
    growing_array_free(&sShadowInterp);
    init_mtx();
}

void patch_mtx_before(void) {
    init_mtx();

    if (sPerspectiveNode != NULL) {
        sPerspectiveNode->prevFov = sPerspectiveNode->fov;
        sPerspectiveNode = NULL;
    }

    if (sViewport != NULL) {
        sViewportPrev    = *sViewport;
        sViewport        = NULL;
        sViewportPos     = NULL;
        sViewportClipPos = NULL;
    }

    if (sBackgroundNode != NULL) {
        vec3f_copy(sBackgroundNode->prevCameraPos, gLakituState.pos);
        vec3f_copy(sBackgroundNode->prevCameraFocus, gLakituState.focus);
        sBackgroundNode->prevCameraTimestamp = gGlobalTimer;
        sBackgroundNode = NULL;
        gBackgroundSkyboxGfx = NULL;
    }
}

void patch_mtx_interpolated(f32 delta) {
    if (sPerspectiveNode != NULL) {
        if (gCamSkipInterp) {
            sPerspectiveNode->prevFov = sPerspectiveNode->fov;
        }
        u16 perspNorm;
        f32 fovInterpolated = delta_interpolate_f32(sPerspectiveNode->prevFov, sPerspectiveNode->fov, delta);
        f32 near = get_first_person_enabled() ? 1.f : replace_value_if_not_zero(MIN(sPerspectiveNode->near, gProjectionMaxNearValue), gOverrideNear);
        f32 far = replace_value_if_not_zero(sPerspectiveNode->far, gOverrideFar);

        // "infinite" draw distance
        if (gOverrideFar == 0 && configDrawDistance == 6) { far = max(far, MAX_FAR_PLANE_DIST); }

        guPerspective(sPerspectiveMtx, &perspNorm, fovInterpolated, sPerspectiveAspect, near, far, 1.0f);
        gSPMatrix(sPerspectivePos, VIRTUAL_TO_PHYSICAL(sPerspectiveNode), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    }

    if (sViewportClipPos != NULL) {
        delta_interpolate_vec3s(sViewportInterp.vp.vtrans, sViewportPrev.vp.vtrans, sViewport->vp.vtrans, delta);
        delta_interpolate_vec3s(sViewportInterp.vp.vscale, sViewportPrev.vp.vscale, sViewport->vp.vscale, delta);

        Gfx *saved = gDisplayListHead;

        gDisplayListHead = sViewportClipPos;
        make_viewport_clip_rect(&sViewportInterp);
        gSPViewport(gDisplayListHead, VIRTUAL_TO_PHYSICAL(&sViewportInterp));

        gDisplayListHead = saved;
    }

    if (sBackgroundNode != NULL) {
        Vec3f posCopy;
        Vec3f focusCopy;
        struct GraphNodeRoot* rootCopy = gCurGraphNodeRoot;

        gCurGraphNodeRoot = sBackgroundNodeRoot;
        vec3f_copy(posCopy, gLakituState.pos);
        vec3f_copy(focusCopy, gLakituState.focus);
        if (gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
            delta_interpolate_vec3f(gLakituState.pos, sBackgroundNode->prevCameraPos, posCopy, delta);
            delta_interpolate_vec3f(gLakituState.focus, sBackgroundNode->prevCameraFocus, focusCopy, delta);
        }
        sBackgroundNode->fnNode.func(GEO_CONTEXT_RENDER, &sBackgroundNode->fnNode.node, NULL);

        vec3f_copy(gLakituState.pos, posCopy);
        vec3f_copy(gLakituState.focus, focusCopy);
        gCurGraphNodeRoot = rootCopy;
    }

    struct GraphNodeObject* savedObj = gCurGraphNodeObject;
    for (u32 i = 0; i < sShadowInterp->count; i++) {
        struct ShadowInterp* interp = sShadowInterp->buffer[i];
        if (!interp->gfx) { continue; }
        gShadowInterpCurrent = interp;
        Vec3f posInterp;
        delta_interpolate_vec3f(posInterp, interp->shadowPosPrev, interp->shadowPos, delta);
        gCurGraphNodeObject = interp->obj;
        extern u8 gInterpolatingSurfaces;
        gInterpolatingSurfaces = true;
        gShadowInterpCurrent->gfx = create_shadow_below_xyz(posInterp[0], posInterp[1], posInterp[2], interp->shadowScale, interp->node->shadowSolidity, interp->node->shadowType);
        gInterpolatingSurfaces = false;
        gShadowInterpCurrent = NULL;
    }
    gCurGraphNodeObject = savedObj;

    // calculate outside of for loop to reduce overhead
    // technically this is improper use of mtxf functions, but coop doesn't target N64
    Mtx camTranfInv, prevCamTranfInv;
    Mtx camInterp;
    bool translateCamSpace = (sMtxTbl->count > 0) && sCameraNode && (sCameraNode->matrixPtr != NULL) && (sCameraNode->matrixPtrPrev != NULL);
    if (translateCamSpace) {
        // compute inverse camera matrix to transform out of camera space later
        mtxf_inverse(camTranfInv.m, *sCameraNode->matrixPtr);
        mtxf_inverse(prevCamTranfInv.m, *sCameraNode->matrixPtrPrev);

        // use camera node's stored information to calculate interpolated camera transform
        Vec3f posInterp, focusInterp;
        delta_interpolate_vec3f(posInterp, sCameraNode->prevPos, sCameraNode->pos, delta);
        delta_interpolate_vec3f(focusInterp, sCameraNode->prevFocus, sCameraNode->focus, delta);
        mtxf_lookat(camInterp.m, posInterp, focusInterp, sCameraNode->roll);
        mtxf_to_mtx(&camInterp, camInterp.m);
    }

    for (u32 i = 0; i < sMtxTbl->count; i++) {
        struct MtxInterp *interp = sMtxTbl->buffer[i];
        Gfx *pos = interp->pos;
        Mtx *srcMtx = interp->mtx;
        Mtx *srcMtxPrev = interp->mtxPrev;

        if (interp->usingCamSpace && translateCamSpace) {
            // transform out of camera space so the matrix can interp in world space
            Mtx bufMtx, bufMtxPrev;
            mtxf_copy(bufMtx.m, srcMtx->m);
            mtxf_copy(bufMtxPrev.m, srcMtxPrev->m);
            mtxf_mul(bufMtx.m, bufMtx.m, camTranfInv.m);
            mtxf_mul(bufMtxPrev.m, bufMtxPrev.m, prevCamTranfInv.m);
            srcMtx = &bufMtx;
            srcMtxPrev = &bufMtxPrev;
        }
        delta_interpolate_mtx(&interp->interp, srcMtxPrev, srcMtx, delta);
        if (interp->usingCamSpace) {
            // transform back to camera space, respecting camera interpolation
            mtxf_mul(interp->interp.m, interp->interp.m, camInterp.m);
        }
        gSPMatrix(pos++, VIRTUAL_TO_PHYSICAL(&interp->interp),
                  G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    }

    gCamSkipInterp = 0;
}

/**
 * Graph node interpolation
 */
static void *sGraphNodeInterpDataMap = NULL;

struct GraphNodeInterpData *geo_get_interp_data(void *node, struct GraphNodeObject *obj) {

    // Map for nodes
    if (!sGraphNodeInterpDataMap) {
        sGraphNodeInterpDataMap = hmap_create(true);
        if (!sGraphNodeInterpDataMap) {
            return NULL;
        }
    }

    // Map for objects
    void *nodeInterpData = hmap_get(sGraphNodeInterpDataMap, (int64_t) node);
    if (!nodeInterpData) {
        nodeInterpData = hmap_create(true);
        if (!nodeInterpData) {
            return NULL;
        }
        hmap_put(sGraphNodeInterpDataMap, (int64_t) node, nodeInterpData);
    }

    // Node/object interp data
    struct GraphNodeInterpData *interp = hmap_get(nodeInterpData, (int64_t) obj);
    if (!interp) {
        interp = calloc(1, sizeof(struct GraphNodeInterpData));
        if (!interp) {
            return NULL;
        }
        hmap_put(nodeInterpData, (int64_t) obj, interp);
    }

    return interp;
}

static void geo_init_or_update_interp_data(struct GraphNodeInterpData *interp, Vec3s translation, Vec3s rotation, Vec3f scale, bool update) {
    if (interp && (update || interp->timestamp < gGlobalTimer - 1)) {
        if (translation) { vec3s_copy(interp->translation, translation); }
        if (rotation) { vec3s_copy(interp->rotation, rotation); }
        if (scale) { vec3f_copy(interp->scale, scale); }
        interp->timestamp = gGlobalTimer;
    }
}

static bool geo_should_interpolate(struct GraphNodeInterpData *interp) {
    return interp != NULL && interp->timestamp == gGlobalTimer - 1;
}

void geo_clear_interp_data() {
    for (void *nodeInterpData = hmap_begin(sGraphNodeInterpDataMap); nodeInterpData; nodeInterpData = hmap_next(sGraphNodeInterpDataMap)) {
        for (struct GraphNodeInterpData *interp = hmap_begin(nodeInterpData); interp; interp = hmap_next(nodeInterpData)) {
            free(interp);
        }
        hmap_destroy(nodeInterpData);
    }
    hmap_destroy(sGraphNodeInterpDataMap);
    sGraphNodeInterpDataMap = NULL;
    reset_mtx();
}

#ifdef TARGET_N64
// The console draws each frame as it is (n64/src/frame.c): no previous frame to keep.
#define geo_update_interpolation(translation, rotation, scale, ...)
#else
#define geo_update_interpolation(translation, rotation, scale, ...) { \
    struct GraphNodeInterpData *interp = geo_get_interp_data(node, gCurGraphNodeObject); \
    geo_init_or_update_interp_data(interp, translation, rotation, scale, false); \
    { __VA_ARGS__; } \
    geo_init_or_update_interp_data(interp, translation, rotation, scale, true); \
}
#endif

#ifdef TARGET_N64
// Each kind of node's processor a function of its own on the console, as in vanilla: inlined into
// geo_process_node_and_siblings, they gave every level of the walk a 288-byte stack frame and 17 registers to save
// and load, and made one 7.7 KB function of the code that the linker script keeps side by side (n64/sm64.ld).
static NOINLINE void geo_process_master_list(struct GraphNodeMasterList *node);
static NOINLINE void geo_process_ortho_projection(struct GraphNodeOrthoProjection *node);
static NOINLINE void geo_process_perspective(struct GraphNodePerspective *node);
static NOINLINE void geo_process_level_of_detail(struct GraphNodeLevelOfDetail *node);
static NOINLINE void geo_process_switch(struct GraphNodeSwitchCase *node);
static NOINLINE void geo_process_camera(struct GraphNodeCamera *node);
static NOINLINE void geo_process_translation_rotation(struct GraphNodeTranslationRotation *node);
static NOINLINE void geo_process_translation(struct GraphNodeTranslation *node);
static NOINLINE void geo_process_rotation(struct GraphNodeRotation *node);
static NOINLINE void geo_process_scale(struct GraphNodeScale *node);
static NOINLINE void geo_process_scale_xyz(struct GraphNodeScaleXYZ *node);
static NOINLINE void geo_process_billboard(struct GraphNodeBillboard *node);
static NOINLINE void geo_process_display_list(struct GraphNodeDisplayList *node);
static NOINLINE void geo_process_generated_list(struct GraphNodeGenerated *node);
static NOINLINE void geo_process_background(struct GraphNodeBackground *node);
static NOINLINE void geo_process_animated_part(struct GraphNodeAnimatedPart *node);
static NOINLINE void geo_process_shadow(struct GraphNodeShadow *node);
static NOINLINE void geo_process_object(struct Object *node);
static NOINLINE void geo_process_object_parent(struct GraphNodeObjectParent *node);
NOINLINE void geo_process_held_object(struct GraphNodeHeldObject *node);
static NOINLINE void geo_process_bone(struct GraphNodeBone *node);
#endif

/**
 * Increments the matrix stack index and sets the matrixs at the new index.
 */
static u8 increment_mat_stack(void) {
#ifdef TARGET_N64
    // the node's matrix made fixed point once, from the stack, and loaded as it is (gSPMatrixFixed,
    // n64/src/gu.c), if a list is drawn with it (fixed_matrix): a third of them have none; no previous frame
    gMatStackIndex++;
    if (gMatStackIndex >= MATRIX_STACK_SIZE) {
        LOG_ERROR("Exceeded matrix stack size.");
        gMatStackIndex = MATRIX_STACK_SIZE - 1;
        return FALSE;
    }
    gMatStackFixed[gMatStackIndex] = NULL;
    return TRUE;
#else
    Mtx *mtx = alloc_display_list(sizeof(*mtx));
    Mtx *mtxPrev = alloc_display_list(sizeof(*mtxPrev));
    if (mtx == NULL || mtxPrev == NULL) {
        LOG_ERROR("Failed to allocate our matrices for the matrix stack.");
        return FALSE;
    }

    gMatStackIndex++;
    if (gMatStackIndex >= MATRIX_STACK_SIZE) {
        LOG_ERROR("Exceeded matrix stack size.");
        gMatStackIndex = MATRIX_STACK_SIZE - 1;
        return FALSE;
    }

    mtxf_to_mtx(mtx, gMatStack[gMatStackIndex]);
    mtxf_to_mtx(mtxPrev, gMatStackPrev[gMatStackIndex]);
    gMatStackFixed[gMatStackIndex] = mtx;
    gMatStackPrevFixed[gMatStackIndex] = mtxPrev;
    return TRUE;
#endif
}

#ifdef TARGET_N64
// The stack's matrix as the RSP takes it: what's in the stack is a node's until the next at its depth
bool gN64GeoHooks; // a mod has a hook for the nodes that it marks (src/pc/lua/smlua_hooks.c)
static inline Mtx *fixed_matrix(void) {
    Mtx **fixed = &gMatStackFixed[gMatStackIndex];
    if (*fixed == NULL) { *fixed = n64_mtx_fixed_from(gMatStack[gMatStackIndex]); }
    return *fixed;
}

/**
 * Whether a list is a mod's: of a pack's model or made by its Lua (in the heap), or of its level (in the level region).
 * They leave the RSP's and RDP's state as they like (Flood's flood its fog, with which what's shaded had no alpha: the
 * HUD's boxes), as on PC each object is drawn between obj_sanitize_gfx's; the game's own leave it as they found it.
 */
static bool mods_list(const void *displayList) {
    extern u8 _heapStart[], _heapEnd[]; // n64/sm64.ld
    u32 list = (u32) displayList;
    return list - (u32) _heapStart < (u32) (_heapEnd - _heapStart)
           || (gN64PackLevel != NULL && list - REGION_07 < REGION_08 - REGION_07);
}

/**
 * The power of 2 by which a matrix is made smaller for a list that reaches so far (n64/port.h's N64_LIST_REACH). The RSP
 * has 16 bits, their sign one, for the whole part of where the camera has a corner, times the projection's: one past them
 * is put at their most, and a triangle that comes near the camera with such corners is drawn somewhere else (Flood's flood,
 * 49152 from its middle to its edge, came up across the screen). With all of the matrix smaller, x, y, z and w alike, it's
 * in the same place on the screen and as deep; w's norm is as much bigger for it to keep its bits.
 */
static u32 reach_shift(const Mtx *fixed, u32 reach) { // (read back from past the cache: n64_read_back)
    const u16 *half = (const u16 *) fixed; // the 16 whole parts, then the fractions
    f32 most = 0.0f;
    for (u32 column = 0; column < 3; column++) {
        f32 far = 0.0f;
        for (u32 i = column; i < 16; i += 4) { far += absf((s32) (half[i] << 16 | half[16 + i])) * (i < 12 ? reach : 1); }
        most = MAX(most, far);
    }
    u32 shift = 0;
    while (most * 2.5f > 32767.0f * 65536.0f * (1 << shift)) { shift++; } // (the projection's y at the game's 45 degrees)
    return shift;
}

static Mtx *smaller_matrix(const Mtx *fixed, u32 shift) {
    const u16 *half = (const u16 *) fixed;
    u16 *to = n64_alloc_display_list_uninit(sizeof(Mtx_Fixed));
    for (u32 i = 0; i < 16; i++) {
        s32 value = (s32) (half[i] << 16 | half[16 + i]) >> shift;
        to[i] = value >> 16;
        to[16 + i] = value;
    }
    return (Mtx *) to;
}
static u16 sPerspNorm; // the projection's
static f32 sNear, sFar;

// that state again as the game's lists have it, after a run of them
static const Gfx sAfterMods[] = {
    gsDPPipeSync(),
    gsSPClearGeometryMode(G_CULL_BOTH | G_FOG | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR | G_LOD),
    gsSPSetGeometryMode(G_SHADE | G_SHADING_SMOOTH | G_CULL_BACK | G_LIGHTING),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPSetCombineMode(G_CC_SHADE, G_CC_SHADE),
    gsSPTexture(0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_OFF),
    gsDPSetTextureLUT(G_TT_NONE),
    gsDPSetTextureFilter(G_TF_BILERP),
    gsDPSetTexturePersp(G_TP_PERSP),
    gsDPSetAlphaCompare(G_AC_NONE),
    gsDPSetEnvColor(0xFF, 0xFF, 0xFF, 0xFF),
    gsDPSetPrimColor(0, 0, 0xFF, 0xFF, 0xFF, 0xFF),
    gsSPNumLights(NUMLIGHTS_1),
    gsSPEndDisplayList(),
};
#endif

/**
 * Process a master list node.
 */
static void geo_process_master_list_sub(struct GraphNodeMasterList *node) {
    struct DisplayListNode *currList = NULL;
    s32 enableZBuffer = (node->node.flags & GRAPH_RENDER_Z_BUFFER) != 0;
    struct RenderModeContainer *modeList = &renderModeTable_1Cycle[enableZBuffer];
    struct RenderModeContainer *mode2List = &renderModeTable_2Cycle[enableZBuffer];

    // @bug This is where the LookAt values should be calculated but aren't.
    // As a result, environment mapping is broken on Fast3DEX2 without the
    // changes below.
#ifdef F3DEX_GBI_2
    Mtx lMtx;
    guLookAtReflect(&lMtx, &lookAt, 0, 0, 0, /* eye */ 0, 0, 1, /* at */ 1, 0, 0 /* up */);
#ifdef TARGET_N64
    // loaded here, once for the lists drawn below: it is the same each time, and with every list appended and
    // object held (as off the console) the RSP loaded it hundreds of times a frame before the first was drawn
    gSPLookAt(gDisplayListHead++, &lookAt);
#endif
#endif

    if (enableZBuffer != 0) {
        gDPPipeSync(gDisplayListHead++);
        gSPSetGeometryMode(gDisplayListHead++, G_ZBUFFER);
    }

    for (s32 i = 0; i < GFX_NUM_MASTER_LISTS; i++) {
        if ((currList = node->listHeads[i]) != NULL) {
#ifdef TARGET_N64
            bool prevMarked = FALSE;
#endif
            gDPSetRenderMode(gDisplayListHead++, modeList->modes[i], mode2List->modes[i]);
#ifdef TARGET_N64
            // the layer's mode in a list of its own, for a model to set again after it drew in two cycles
            // (n64/port.h's gsSPN64LayerMode)
            Gfx *layerMode = n64_alloc_display_list_uninit(3 * sizeof(Gfx));
            gDPSetCycleType(&layerMode[0], G_CYC_1CYCLE);
            gDPSetRenderMode(&layerMode[1], modeList->modes[i], mode2List->modes[i]);
            gSPEndDisplayList(&layerMode[2]);
            gSPSegment(gDisplayListHead++, N64_LAYER_MODE_SEGMENT, VIRTUAL_TO_PHYSICAL(layerMode));
#endif
            while (currList != NULL) {
#ifdef TARGET_N64
                // the layer's render mode again around a display list that changes its blender, which
                // starts with a mark (n64/port.h's gsSPMarkBlenderChanged): after it, for the next, and before
                // it, whose second cycle blends with the layer's, which vanilla's lists leave as they like
                // (bob_seg7_dl_0700A920 ends with G_RM_NOOP2)
                const Gfx *first = segmented_to_virtual(currList->displayList);
                bool marked = first->words.w1 == N64_BLENDER_CHANGED_MARK;
                u32 shift = 0;
                enum Hidden hidden = HIDDEN_NONE;
                if (N64_LIST_REACH(first) != 0) {
                    const Mtx *matrix = n64_read_back(currList->transform, sizeof(Mtx_Fixed));
                    s32 part[4]; // of the screen, where it's seen (n64/src/hidden.c)
                    if (mods_list(first)) { hidden = n64_hidden_sea(first, matrix, part); } // (water's is made anew each frame)
                    if (hidden == HIDDEN_BUT) { gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, part[0], part[1], part[2], part[3]); }
                    shift = reach_shift(matrix, N64_LIST_REACH(first));
                }
                if (currList != node->listHeads[i] && (marked || prevMarked)) {
                    gDPSetRenderMode(gDisplayListHead++, modeList->modes[i], mode2List->modes[i]);
                }
                prevMarked = marked;
                if (hidden == HIDDEN_ALL) {
                } else if (currList->correction != NULL) { // a Mario's body part drawn again (body_again)
                    gSPMatrixFixed(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(currList->correction),
                                   G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
                    gSPMatrixFixed(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(currList->transform),
                                   G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_NOPUSH);
                } else if (shift != 0) {
                    gSPMatrixFixed(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(smaller_matrix(N64_IN_CACHE(currList->transform), shift)),
                                   G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
                    gSPPerspNormalize(gDisplayListHead++, MIN(sPerspNorm << shift, 0xFFFF));
                } else {
                    gSPMatrixFixed(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(currList->transform),
                                   G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
                }
#else
                detect_and_skip_mtx_interpolation(&currList->transform, &currList->transformPrev);

                struct MtxInterp *interp = growing_array_alloc(sMtxTbl, sizeof(struct MtxInterp));
                interp->pos = gDisplayListHead;
                interp->mtx = currList->transform;
                interp->mtxPrev = currList->transformPrev;
                interp->displayList = currList->displayList;
                interp->usingCamSpace = currList->usingCamSpace;

                gSPMatrix(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(currList->transformPrev),
                          G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
#endif

#ifdef TARGET_N64
                if (hidden != HIDDEN_ALL)
#endif
                gSPDisplayList(gDisplayListHead++, currList->displayList);

#ifdef TARGET_N64
                if (shift != 0) { gSPPerspNormalize(gDisplayListHead++, sPerspNorm); }
                if (hidden == HIDDEN_BUT) { gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT); }
                if (mods_list(currList->displayList) && (currList->next == NULL || !mods_list(currList->next->displayList))) {
                    gSPDisplayList(gDisplayListHead++, sAfterMods);
                    prevMarked = TRUE; // (the layer's render mode again, too)
                }
#endif
                currList = currList->next;
            }
        }
    }
    if (enableZBuffer != 0) {
        gDPPipeSync(gDisplayListHead++);
        gSPClearGeometryMode(gDisplayListHead++, G_ZBUFFER);
    }
}

/**
 * Appends the display list to one of the master lists based on the layer
 * parameter. Look at the RenderModeContainer struct to see the corresponding
 * render modes of layers.
 */
#ifdef TARGET_N64
static void body_record(Mtx *transform, void *displayList, s16 layer);
// A player's colors (geo_mario_set_player_colors), whose they are and the layers they've been set in this frame. A model's geo
// layout has them set in some; a part of it may be in another too (Extra Characters' Daisy's, a decal), where they'd be those of
// the player drawn before: with fewer than its own lists call, the RSP is lost, and the console hangs.
static struct { const struct GraphNodeObject *of; void *list; u32 layers; } sColors;
static void player_colors_in(s16 layer);
#endif

static void geo_append_display_list(void *displayList, s16 layer) {

#if defined(F3DEX_GBI_2) && !defined(TARGET_N64) // the console's: geo_process_master_list_sub
    gSPLookAt(gDisplayListHead++, &lookAt);
#endif
    if (gCurGraphNodeMasterList != 0) {
#ifdef TARGET_N64
        if (gCurGraphNodeObject == NULL && gCurGraphNodeCamera != NULL) { n64_hidden_list(displayList, gMatStack[gMatStackIndex]); }
        if (gCurGraphNodeObject != NULL && gCurGraphNodeObject == sColors.of && !(sColors.layers >> layer & 1)) { player_colors_in(layer); }
        // from the frame's display list memory, which the master list is drawn from this frame: each field set
        // below, without the growing pool's search for room and zeroing (a few hundred nodes a frame)
        struct DisplayListNode *listNode = n64_alloc_display_list_uninit(sizeof(struct DisplayListNode));
#else
        struct DisplayListNode *listNode = growing_pool_alloc(gDisplayListHeap, sizeof(struct DisplayListNode));
#endif

#ifdef TARGET_N64
        listNode->transform = fixed_matrix();
        listNode->correction = NULL;
        body_record(listNode->transform, displayList, layer);
#else
        listNode->transform = gMatStackFixed[gMatStackIndex];
        listNode->transformPrev = gMatStackPrevFixed[gMatStackIndex];
#endif
        listNode->displayList = displayList;
        listNode->next = 0;
        listNode->usingCamSpace = sUsingCamSpace;
        if (gCurGraphNodeMasterList->listHeads[layer] == 0) {
            gCurGraphNodeMasterList->listHeads[layer] = listNode;
        } else {
            gCurGraphNodeMasterList->listTails[layer]->next = listNode;
        }
        gCurGraphNodeMasterList->listTails[layer] = listNode;
    }
}

static void geo_append_display_list_to_all_layers(void *displayList) {
    geo_append_display_list(displayList, LAYER_OPAQUE);
    geo_append_display_list(displayList, LAYER_OPAQUE_DECAL);
    geo_append_display_list(displayList, LAYER_OPAQUE_INTER);
    geo_append_display_list(displayList, LAYER_ALPHA);
    geo_append_display_list(displayList, LAYER_TRANSPARENT);
    geo_append_display_list(displayList, LAYER_TRANSPARENT_DECAL);
    geo_append_display_list(displayList, LAYER_TRANSPARENT_INTER);
}

/**
 * Process the master list node.
 */
static void geo_process_master_list(struct GraphNodeMasterList *node) {
    if (gCurGraphNodeMasterList == NULL && node->node.children != NULL) {
        gCurGraphNodeMasterList = node;
        for (s32 i = 0; i < GFX_NUM_MASTER_LISTS; i++) {
            node->listHeads[i] = NULL;
        }
        geo_process_node_and_siblings(node->node.children);
        geo_process_master_list_sub(node);
        gCurGraphNodeMasterList = NULL;
    }
}

/**
 * Process an orthographic projection node.
 */
static void geo_process_ortho_projection(struct GraphNodeOrthoProjection *node) {
    if (node->node.children != NULL) {
        Mtx *mtx = alloc_display_list(sizeof(*mtx));
        if (mtx == NULL) { return; }
        f32 left   = ((gCurGraphNodeRoot->x - gCurGraphNodeRoot->width)  / 2.0f) * node->scale;
        f32 right  = ((gCurGraphNodeRoot->x + gCurGraphNodeRoot->width)  / 2.0f) * node->scale;
        f32 top    = ((gCurGraphNodeRoot->y - gCurGraphNodeRoot->height) / 2.0f) * node->scale;
        f32 bottom = ((gCurGraphNodeRoot->y + gCurGraphNodeRoot->height) / 2.0f) * node->scale;

        guOrtho(mtx, left, right, bottom, top, -2.0f, 2.0f, 1.0f);
        gSPPerspNormalize(gDisplayListHead++, 0xFFFF);
        gSPMatrix(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(mtx), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);

        geo_process_node_and_siblings(node->node.children);
    }
}

/**
 * Process a perspective projection node.
 */
static void geo_process_perspective(struct GraphNodePerspective *node) {
    if (node->fnNode.func != NULL) {
        node->fnNode.func(GEO_CONTEXT_RENDER, &node->fnNode.node, gMatStack[gMatStackIndex]);
    }
    if (node->fnNode.node.children == NULL) { return; }

    u16 perspNorm;
    Mtx *mtx = alloc_display_list(sizeof(*mtx));
    if (mtx == NULL) { return; }

    f32 divisor = (f32) gCurGraphNodeRoot->height;
    if (divisor == 0) { divisor = 1; }
#ifdef VERSION_EU
    f32 aspect = ((f32) gCurGraphNodeRoot->width / divisor) * 1.1f;
#else
    f32 aspect = (f32) gCurGraphNodeRoot->width / divisor;
#endif

    gProjectionVanillaNearValue = node->near;
    gProjectionVanillaFarValue = node->far;
#ifdef TARGET_N64
    // the level's near plane, as vanilla: coopdx's nearer one (gProjectionMaxNearValue) relies on its PC
    // renderer remapping depth (gfx_pc.c's sDepthZAdd); in the RDP's depth buffer it leaves too little
    // precision for decals on walls, which flicker through them
    f32 near = get_first_person_enabled() ? 1.f : replace_value_if_not_zero(node->near, gOverrideNear);
    // a mod's level can have it past 32767 (37856 in Flood's Competition), which is less than 0 in its 16 bits: the
    // projection's normalization was then for the nearest of planes, and what's far was drawn anywhere. On PC it's as
    // far as can be, whatever the level has
    f32 far = replace_value_if_not_zero((u16) node->far, gOverrideFar);
#else
    f32 near = get_first_person_enabled() ? 1.f : replace_value_if_not_zero(MIN(node->near, gProjectionMaxNearValue), gOverrideNear);
    f32 far = replace_value_if_not_zero(node->far, gOverrideFar);
#endif

    // "infinite" draw distance
    if (gOverrideFar == 0 && configDrawDistance == 6) { far = max(far, MAX_FAR_PLANE_DIST); }

#ifdef TARGET_N64
    guPerspective(mtx, &perspNorm, node->fov, aspect, near, far, 1.0f);
#else
    guPerspective(mtx, &perspNorm, node->prevFov, aspect, near, far, 1.0f);
#endif

    sPerspectiveNode = node;
    sPerspectiveMtx = mtx;
    sPerspectivePos = gDisplayListHead;
    sPerspectiveAspect = aspect;

#ifdef TARGET_N64
    sPerspNorm = perspNorm;
    sNear = near, sFar = far;
#endif
    gSPPerspNormalize(gDisplayListHead++, perspNorm);
    gSPMatrix(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(mtx), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);

    gCurGraphNodeCamFrustum = node;
    geo_process_node_and_siblings(node->fnNode.node.children);
    gCurGraphNodeCamFrustum = NULL;
}

/**
 * Process a level of detail node. From the current transformation matrix,
 * the perpendicular distance to the camera is extracted and the children
 * of this node are only processed if that distance is within the render
 * range of this node.
 */
static void geo_process_level_of_detail(struct GraphNodeLevelOfDetail *node) {
#ifdef TARGET_N64
    // the stack's floats: the console's gMatStackFixed are fixed point (increment_mat_stack)
    f32 distanceFromCam = gBehaviorValues.ProcessLODs ? (s32) -gMatStack[gMatStackIndex][3][2] : 0;
#else
    Mtx *mtx = gMatStackFixed[gMatStackIndex];
    f32 distanceFromCam = gBehaviorValues.ProcessLODs ? (s32) -mtx->m[3][2] : 0; // z-component of the translation column
#endif

    if ((f32)node->minDistance <= distanceFromCam && distanceFromCam < (f32)node->maxDistance) {
        if (node->node.children != 0) {
            geo_process_node_and_siblings(node->node.children);
        }
    }
}

/**
 * Process a switch case node. The node's selection function is called
 * if it is 0, and among the node's children, only the selected child is
 * processed next.
 */
static void geo_process_switch(struct GraphNodeSwitchCase *node) {
    struct GraphNode *selectedChild = node->fnNode.node.children;

    if (node->fnNode.func != NULL) {
        node->fnNode.func(GEO_CONTEXT_RENDER, &node->fnNode.node, gMatStack[gMatStackIndex]);
    }
#ifdef TARGET_N64
    if (node->selectedCase != 0 && node->fnNode.func == (GraphNodeFunc) n64_lua_geo) {
        struct GraphNode *shape = n64_moves_shape(&node->fnNode.node);
        if (shape != NULL) {
            geo_process_node_and_siblings(shape);
            return;
        }
    }
#endif
    for (s32 i = 0; selectedChild != NULL && node->selectedCase > i; i++) {
        selectedChild = selectedChild->next;
    }
    if (selectedChild != NULL) {
        geo_process_node_and_siblings(selectedChild);
    }
}

/**
 * Process a camera node.
 */
static void geo_process_camera(struct GraphNodeCamera *node) {
    Mat4 cameraTransform;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    Mtx *rollMtx = alloc_display_list(sizeof(*rollMtx));
    if (rollMtx == NULL) { return; }

    vec3f_copy(node->prevPos, node->pos);
    vec3f_copy(node->prevFocus, node->focus);

    if (node->fnNode.func != NULL) {
        node->fnNode.func(GEO_CONTEXT_RENDER, &node->fnNode.node, gMatStack[gMatStackIndex]);
    }
    mtxf_rotate_xy(rollMtx->m, node->rollScreen);

    gSPMatrix(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(rollMtx), G_MTX_PROJECTION | G_MTX_MUL | G_MTX_NOPUSH);

    mtxf_lookat(cameraTransform, node->pos, node->focus, node->roll);
    mtxf_mul(gMatStack[gMatStackIndex + 1], cameraTransform, gMatStack[gMatStackIndex]);

    if (gCamSkipInterp) {
        // apply prevpos camera offset
        vec3f_copy(node->prevPos, node->pos);
        vec3f_add(node->prevPos, gCamSkipInterpDisplacement);
        vec3f_copy(node->prevFocus, node->focus);
        vec3f_add(node->prevFocus, gCamSkipInterpDisplacement);
    }

    // save prevpos camera offset
    vec3f_copy(gCamSkipInterpDisplacement, node->prevPos);
    vec3f_sub(gCamSkipInterpDisplacement, node->pos);

    if (gGlobalTimer == node->prevTimestamp + 1 && gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
        mtxf_lookat(cameraTransform, node->prevPos, node->prevFocus, node->roll);
        mtxf_mul(gMatStackPrev[gMatStackIndex + 1], cameraTransform, gMatStackPrev[gMatStackIndex]);
    } else {
        mtxf_lookat(cameraTransform, node->pos, node->focus, node->roll);
        mtxf_mul(gMatStackPrev[gMatStackIndex + 1], cameraTransform, gMatStackPrev[gMatStackIndex]);
    }
    node->prevTimestamp = gGlobalTimer;
    sCameraNode = node;

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    // save the camera matrix
    if (gCamera) {
        mtxf_copy(gCamera->mtx, gMatStack[gMatStackIndex]);
    }
#ifdef TARGET_N64
    if (sPerspectiveNode != NULL) {
        n64_hidden_camera(gMatStack[gMatStackIndex], node->rollScreen, node->pos, sViewport, sPerspectiveNode->fov, sPerspectiveAspect, sNear, sFar);
    }
#endif

#ifndef TARGET_N64 // the console has neither
    // compute inverse matrix for lighting engine and fresnel
    Mat4 invCameraMatrix;
    if (mtxf_inverse_non_affine(invCameraMatrix, gCamera->mtx)) {
        Mtx *invMtx = alloc_display_list(sizeof(Mtx));
        mtxf_to_mtx(invMtx, invCameraMatrix);
        gSPMatrix(gDisplayListHead++, invMtx, G_MTX_INVERSE_CAMERA_EXT);
    }
#endif

    if (node->fnNode.node.children != 0) {
        gCurGraphNodeCamera = node;
        sUsingCamSpace = TRUE;
        node->matrixPtr = &gMatStack[gMatStackIndex];
        node->matrixPtrPrev = &gMatStackPrev[gMatStackIndex];
        geo_process_node_and_siblings(node->fnNode.node.children);
        gCurGraphNodeCamera = NULL;
        sUsingCamSpace = FALSE;
    }
    gMatStackIndex--;
}

/**
 * Process a translation / rotation node. A transformation matrix based
 * on the node's translation and rotation is created and pushed on both
 * the float and fixed point matrix stacks.
 * For the rest it acts as a normal display list node.
 */
static void geo_process_translation_rotation(struct GraphNodeTranslationRotation *node) {
    Mat4 mtxf;
    Vec3f translation;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    // current frame
    vec3s_to_vec3f(translation, node->translation);
    mtxf_rotate_zxy_and_translate(mtxf, translation, node->rotation);
    mtxf_mul(gMatStack[gMatStackIndex + 1], mtxf, gMatStack[gMatStackIndex]);

    // previous frame
    geo_update_interpolation(node->translation, node->rotation, NULL,
        if (geo_should_interpolate(interp)) {
            vec3s_to_vec3f(translation, interp->translation);
            mtxf_rotate_zxy_and_translate(mtxf, translation, interp->rotation);
        }
        mtxf_mul(gMatStackPrev[gMatStackIndex + 1], mtxf, gMatStackPrev[gMatStackIndex]);
    );

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
    gMatStackIndex--;
}

/**
 * Process a translation node. A transformation matrix based on the node's
 * translation is created and pushed on both the float and fixed point matrix stacks.
 * For the rest it acts as a normal display list node.
 */
static void geo_process_translation(struct GraphNodeTranslation *node) {
    Mat4 mtxf;
    Vec3f translation;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    // current frame
    vec3s_to_vec3f(translation, node->translation);
    mtxf_rotate_zxy_and_translate(mtxf, translation, gVec3sZero);
    mtxf_mul(gMatStack[gMatStackIndex + 1], mtxf, gMatStack[gMatStackIndex]);

    // previous frame
    geo_update_interpolation(node->translation, NULL, NULL,
        if (geo_should_interpolate(interp)) {
            vec3s_to_vec3f(translation, interp->translation);
            mtxf_rotate_zxy_and_translate(mtxf, translation, gVec3sZero);
        }
        mtxf_mul(gMatStackPrev[gMatStackIndex + 1], mtxf, gMatStackPrev[gMatStackIndex]);
    );

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
    gMatStackIndex--;
}

/**
 * Process a rotation node. A transformation matrix based on the node's
 * rotation is created and pushed on both the float and fixed point matrix stacks.
 * For the rest it acts as a normal display list node.
 */
static void geo_process_rotation(struct GraphNodeRotation *node) {
    Mat4 mtxf;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    // current frame
    mtxf_rotate_zxy_and_translate(mtxf, gVec3fZero, node->rotation);
    mtxf_mul(gMatStack[gMatStackIndex + 1], mtxf, gMatStack[gMatStackIndex]);

    // previous frame
    geo_update_interpolation(NULL, node->rotation, NULL,
        if (geo_should_interpolate(interp)) {
            mtxf_rotate_zxy_and_translate(mtxf, gVec3fZero, interp->rotation);
        }
        mtxf_mul(gMatStackPrev[gMatStackIndex + 1], mtxf, gMatStackPrev[gMatStackIndex]);
    );

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
    gMatStackIndex--;
}

/**
 * Process a scaling node. A transformation matrix based on the node's
 * scale is created and pushed on both the float and fixed point matrix stacks.
 * For the rest it acts as a normal display list node.
 */
static void geo_process_scale(struct GraphNodeScale *node) {
    Vec3f scaleVec;
    Vec3f prevScaleVec;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    // current frame
    vec3f_set(scaleVec, node->scale, node->scale, node->scale);
    mtxf_scale_vec3f(gMatStack[gMatStackIndex + 1], gMatStack[gMatStackIndex], scaleVec);

    // previous frame
    geo_update_interpolation(NULL, NULL, scaleVec,
        vec3f_copy(prevScaleVec,
            geo_should_interpolate(interp) ?
            interp->scale :
            scaleVec
        );
        mtxf_scale_vec3f(gMatStackPrev[gMatStackIndex + 1], gMatStackPrev[gMatStackIndex], prevScaleVec);
    );

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
    gMatStackIndex--;
}

/**
 * Process an XYZ scaling node. A transformation matrix based on the node's
 * scale is created and pushed on both the float and fixed point matrix stacks.
 * For the rest it acts as a normal display list node.
 */
static void geo_process_scale_xyz(struct GraphNodeScaleXYZ *node) {

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    // current frame
    mtxf_scale_vec3f(gMatStack[gMatStackIndex + 1], gMatStack[gMatStackIndex], node->scale);

    // previous frame
    geo_update_interpolation(NULL, NULL, node->scale,
        mtxf_scale_vec3f(gMatStackPrev[gMatStackIndex + 1], gMatStackPrev[gMatStackIndex],
            geo_should_interpolate(interp) ?
            interp->scale :
            node->scale
        );
    );

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
    gMatStackIndex--;
}

/**
 * Process a billboard node. A transformation matrix is created that makes its
 * children face the camera, and it is pushed on the floating point and fixed
 * point matrix stacks.
 * For the rest it acts as a normal display list node.
 */
static void geo_process_billboard(struct GraphNodeBillboard *node) {
    Vec3f translation;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    s16 nextMatStackIndex = gMatStackIndex + 1;

    // current frame
    vec3s_to_vec3f(translation, node->translation);
    mtxf_billboard(gMatStack[nextMatStackIndex], gMatStack[gMatStackIndex], translation, gCurGraphNodeCamera->roll);

    // previous frame
    geo_update_interpolation(node->translation, NULL, NULL,
        if (geo_should_interpolate(interp)) {
            vec3s_to_vec3f(translation, interp->translation);
        }
        mtxf_billboard(gMatStackPrev[nextMatStackIndex], gMatStackPrev[gMatStackIndex], translation, gCurGraphNodeCamera->roll);
    );

    if (gCurGraphNodeHeldObject != NULL) {
        mtxf_scale_vec3f(gMatStack[nextMatStackIndex], gMatStack[nextMatStackIndex],
                         gCurGraphNodeHeldObject->objNode->header.gfx.scale);
#ifndef TARGET_N64 // (no previous frame on the console)
        mtxf_scale_vec3f(gMatStackPrev[nextMatStackIndex], gMatStackPrev[nextMatStackIndex],
                         gCurGraphNodeHeldObject->objNode->header.gfx.prevScale);
#endif
    } else if (gCurGraphNodeObject != NULL) {
        mtxf_scale_vec3f(gMatStack[nextMatStackIndex], gMatStack[nextMatStackIndex],
                         gCurGraphNodeObject->scale);
#ifndef TARGET_N64
        mtxf_scale_vec3f(gMatStackPrev[nextMatStackIndex], gMatStackPrev[nextMatStackIndex],
                         gCurGraphNodeObject->prevScale);
#endif
    } else {
        //LOG_ERROR("gCurGraphNodeObject and gCurGraphNodeHeldObject are both NULL!");
    }

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
    gMatStackIndex--;
}

/**
 * Process a display list node. It draws a display list without first pushing
 * a transformation on the stack, so all transformations are inherited from the
 * parent node. It processes its children if it has them.
 */
static void geo_process_display_list(struct GraphNodeDisplayList *node) {
    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
}

/**
 * Process a generated list. Instead of storing a pointer to a display list,
 * the list is generated on the fly by a function.
 */
#ifdef TARGET_N64
/* A distant remote Mario's body (what his geo_mirror_mario_set_alpha node has under it: his parts, not his shadow,
 * colors or nametag) made anew every other frame, and in between drawn as last made: each part's matrix, copied
 * into this frame's pool, multiplied by how his object's matrix moved since (the RSP's G_MTX_MUL, with
 * the correction loaded first). He's where he is, in last frame's pose: his body's 15 poses a second, at half its
 * drawing's cost (most of a Mario's), for Marios too far away to tell. Not a Mario whose drawing the game reads
 * back: the local player's, one holding something (heldObjLastPosition), a character with an animation offset
 * (minimumBoneY), or one near the local player's Mario (torsoPos, which the players' collisions and attacks
 * read, a body drawn again not updating it: those need the two within a few hitboxes, so 1000 units away it's
 * read for nothing), nor a body with a list made in the frame's pool (an earlier frame's isn't kept). His
 * nametag's place, his head's (headPos), is last made's, moved as his object has. */
#define BODY_AGAIN_DISTANCE 1000.0f
#define BODY_PARTS_MAX 48
struct BodyPart { Mtx *transform; Gfx *displayList; s16 layer; };
static struct BodyRecord {
    u32 frame;                // the gGlobalTimer of its parts' pool, which the next frame's doesn't write
    Mat4 world;               // the body's parent matrix when made
    u16 count;
    struct BodyPart *parts;   // in that frame's pool
    bool headMade;            // the head's place from his object's then (head)
    Vec3f head;
} sBodies[MAX_PLAYERS];
static struct BodyRecord *sRecording;
static struct BodyPart sRecorded[BODY_PARTS_MAX];
static u16 sRecordedCount;
u32 gN64BodiesAgain; // over the log's 60 frames (n64/src/frame.c)

/* The bodies' records forgotten: a character's block let go, whose lists they may have (n64/src/characters.c). */
void n64_bodies_forget(void) {
    for (s32 i = 0; i < MAX_PLAYERS; i++) { sBodies[i].count = 0; }
}

static void body_record(Mtx *transform, void *displayList, s16 layer) {
    if (sRecording == NULL) { return; }
    if (sRecordedCount < BODY_PARTS_MAX) {
        sRecorded[sRecordedCount] = (struct BodyPart) { transform, displayList, layer };
    }
    sRecordedCount++;
}

static bool in_gfx_pool(const void *p) {
    uintptr_t a = (uintptr_t) p & 0x1FFFFFFF;
    for (s32 i = 0; i < GFX_NUM_POOLS; i++) {
        uintptr_t start = (uintptr_t) gGfxPools[i].buffer & 0x1FFFFFFF; // (VIRTUAL_TO_PHYSICAL here is the PC's: the address as it is)
        if (a >= start && a < start + sizeof(gGfxPools[i].buffer)) { return true; }
    }
    return false;
}

/* the record for the Mario whose body this is, if it's one to draw again; and how often it's made anew (each
 * Mario's frames for it his own, so a frame makes some of the Marios' anew, not all or none) */
static struct BodyRecord *body_again_record(u32 *every) {
#ifdef N64_AUTOPLAY
    extern u8 gN64BodyAgainEvery; /* n64/src/autoplay.c */
    bool test = gN64BodyAgainEvery != 0;
#else
    bool test = false;
#endif
    struct Object *obj = (struct Object *) gCurGraphNodeObject;
    if (obj == NULL || ((struct GraphNodeObject *) obj - gMirrorMario >= 0
                        && (struct GraphNodeObject *) obj - gMirrorMario < MAX_PLAYERS)) { return NULL; } // a mirror's
    if (obj->behavior != bhvMario) { return NULL; }
    s32 index = obj->oBehParams - 1;
    if (index < 0 || index >= MAX_PLAYERS || gMarioStates[index].marioObj != obj) { return NULL; }
    if (gMarioStates[index].heldObj != NULL || (obj->header.gfx.node.flags & GRAPH_RENDER_PLAYER)) { return NULL; }
    if (!test) {
        f32 *p = obj->header.gfx.cameraToObject;
        if (index == 0 || p[0] * p[0] + p[1] * p[1] + p[2] * p[2] < BODY_AGAIN_DISTANCE * BODY_AGAIN_DISTANCE
            || dist_between_objects(obj, gMarioStates[0].marioObj) < BODY_AGAIN_DISTANCE) {
            return NULL;
        }
    }
#ifdef N64_AUTOPLAY
    *every = test ? gN64BodyAgainEvery : 2;
#else
    *every = 2;
#endif
    return &sBodies[index];
}

static void body_again(struct BodyRecord *body, Mat4 world) {
    Mat4 inverse, correction;
    mtxf_inverse(inverse, body->world);
    mtxf_mul(correction, inverse, world); // the made body's parent to the one now
    Mtx *fixed = n64_mtx_fixed_from(correction);
    struct BodyPart *parts = n64_alloc_display_list_uninit(body->count * sizeof(struct BodyPart));
    for (u16 i = 0; i < body->count; i++) {
        parts[i] = body->parts[i];
        parts[i].transform = n64_alloc_past_cache(sizeof(Mtx_Fixed));
        f64 *to = (f64 *) parts[i].transform;
        const f64 *from = (const f64 *) body->parts[i].transform;
        for (u32 k = 0; k < sizeof(Mtx_Fixed) / sizeof(f64); k++) { to[k] = from[k]; }
        geo_append_display_list(parts[i].displayList, parts[i].layer);
        struct DisplayListNode *node = gCurGraphNodeMasterList->listTails[parts[i].layer];
        node->transform = parts[i].transform;
        node->correction = fixed;
    }
    body->parts = parts; // this frame's pool's, for a next frame drawing it again
    body->frame = gGlobalTimer;
    struct MarioBodyState *bodyState = gMarioStates[body - sBodies].marioBodyState;
    if (body->headMade && bodyState != NULL) { // for his nametag (src/pc/nametags.c), drawn only if it's this frame's
        vec3f_sum(bodyState->headPos, gCurGraphNodeObject->pos, body->head);
        bodyState->updateHeadPosTime = gGlobalTimer;
    }
    gN64BodiesAgain++;
}
#endif

#ifdef TARGET_N64
static void player_colors_made(void *list, s16 layer) {
    if (sColors.of != gCurGraphNodeObject || sColors.list != list) {
        sColors.of = gCurGraphNodeObject;
        sColors.list = list;
        sColors.layers = 0;
    }
    sColors.layers |= 1 << layer;
}

static void player_colors_in(s16 layer) {
    struct BodyRecord *recording = sRecording;
    sColors.layers |= 1 << layer;
    sRecording = NULL; // (none of the body's parts: a body drawn again has them by itself)
    geo_append_display_list(sColors.list, layer);
    sRecording = recording;
}
#endif

static void geo_process_generated_list(struct GraphNodeGenerated *node) {
    if (node->fnNode.func != NULL) {
#ifdef TARGET_N64
        // a mod's own may write to gMatStack, which on PC what's drawn with this node's matrix has no more of
        if (node->fnNode.func == (GraphNodeFunc) geo_process_lua_function || node->fnNode.func == (GraphNodeFunc) n64_lua_geo) { fixed_matrix(); }
#endif
        Gfx *list = node->fnNode.func(GEO_CONTEXT_RENDER, &node->fnNode.node, gMatStack[gMatStackIndex]);

        if (list != NULL) {
#ifdef TARGET_N64
            if (node->fnNode.func == (GraphNodeFunc) geo_mario_set_player_colors) { player_colors_made((void *) VIRTUAL_TO_PHYSICAL(list), node->fnNode.node.flags >> 8); }
#endif
            geo_append_display_list((void *) VIRTUAL_TO_PHYSICAL(list), node->fnNode.node.flags >> 8);
        }
    }
#ifdef TARGET_N64
    u32 every;
    struct BodyRecord *body;
    if (node->fnNode.func == (GraphNodeFunc) geo_mirror_mario_set_alpha && node->fnNode.node.children != NULL
        && gCurGraphNodeMasterList != NULL && sRecording == NULL && (body = body_again_record(&every)) != NULL) {
        if (body->frame == gGlobalTimer - 1 && body->count != 0 && (gGlobalTimer + (body - sBodies)) % every != 0) {
            body_again(body, gMatStack[gMatStackIndex]);
            return;
        }
        sRecording = body;
        sRecordedCount = 0;
        geo_process_node_and_siblings(node->fnNode.node.children);
        sRecording = NULL;
        bool whole = sRecordedCount <= BODY_PARTS_MAX;
        for (u16 i = 0; whole && i < sRecordedCount; i++) {
            whole = sRecorded[i].transform != NULL && !in_gfx_pool(sRecorded[i].displayList); // virtual or physical
        }
        body->count = whole ? sRecordedCount : 0;
        if (whole && sRecordedCount != 0) {
            body->parts = n64_alloc_display_list_uninit(sRecordedCount * sizeof(struct BodyPart));
            memcpy(body->parts, sRecorded, sRecordedCount * sizeof(struct BodyPart));
            mtxf_copy(body->world, gMatStack[gMatStackIndex]);
        }
        struct MarioBodyState *bodyState = gMarioStates[body - sBodies].marioBodyState;
        body->headMade = bodyState != NULL && bodyState->updateHeadPosTime == gGlobalTimer;
        if (body->headMade) { vec3f_dif(body->head, bodyState->headPos, gCurGraphNodeObject->pos); }
        body->frame = gGlobalTimer;
        return;
    }
#endif
    if (node->fnNode.node.children != NULL) {
        geo_process_node_and_siblings(node->fnNode.node.children);
    }
}

/**
 * Process a background node. Tries to retrieve a background display list from
 * the function of the node. If that function is null or returns null, a black
 * rectangle is drawn instead.
 */
static void geo_process_background(struct GraphNodeBackground *node) {
    Gfx *list = NULL;

    if (node->fnNode.func != NULL) {
        Vec3f posCopy;
        Vec3f focusCopy;

        vec3f_copy(posCopy, gLakituState.pos);
        vec3f_copy(focusCopy, gLakituState.focus);
#ifdef TARGET_N64
        if (FALSE) { // the console draws the sky from where the camera is
#else
        if (gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
#endif
            vec3f_copy(gLakituState.pos, node->prevCameraPos);
            vec3f_copy(gLakituState.focus, node->prevCameraFocus);
            sBackgroundNode = node;
            sBackgroundNodeRoot = gCurGraphNodeRoot;
        }
        list = node->fnNode.func(GEO_CONTEXT_RENDER, &node->fnNode.node, NULL);
        vec3f_copy(gLakituState.pos, posCopy);
        vec3f_copy(gLakituState.focus, focusCopy);
    }

    if (list != NULL) {
        geo_append_display_list((void *) VIRTUAL_TO_PHYSICAL(list), node->fnNode.node.flags >> 8);
    } else if (gCurGraphNodeMasterList != NULL) {
#ifndef F3DEX_GBI_2E
        Gfx *gfxStart = alloc_display_list(sizeof(Gfx) * 7);
#else
        Gfx *gfxStart = alloc_display_list(sizeof(Gfx) * 8);
#endif
        Gfx *gfx = gfxStart;
        if (gfx == NULL) { return; }

        gDPPipeSync(gfx++);
        gDPSetCycleType(gfx++, G_CYC_FILL);
        gDPSetFillColor(gfx++, node->background);
        gDPFillRectangle(gfx++, GFX_DIMENSIONS_RECT_FROM_LEFT_EDGE(0), BORDER_HEIGHT,
        GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(0) - 1, SCREEN_HEIGHT - BORDER_HEIGHT - 1);
        gDPPipeSync(gfx++);
        gDPSetCycleType(gfx++, G_CYC_1CYCLE);
        gSPEndDisplayList(gfx++);
        gReadOnlyBackground = -1;

        geo_append_display_list((void *) VIRTUAL_TO_PHYSICAL(gfxStart), 0);
    }
    if (node->fnNode.node.children != NULL) {
        geo_process_node_and_siblings(node->fnNode.node.children);
    }
}

static void anim_process(Vec3f translation, Vec3s rotation, Vec3f scale, u8 *animType, s16 animFrame, u16 **animAttribute) {
    if (*animType == ANIM_TYPE_TRANSLATION) {
        translation[0] += retrieve_animation_value(gCurAnim, animFrame, animAttribute) * gCurAnimTranslationMultiplier;
        translation[1] += retrieve_animation_value(gCurAnim, animFrame, animAttribute) * gCurAnimTranslationMultiplier;
        translation[2] += retrieve_animation_value(gCurAnim, animFrame, animAttribute) * gCurAnimTranslationMultiplier;
        *animType = ANIM_TYPE_ROTATION;
    } else {
        if (*animType == ANIM_TYPE_LATERAL_TRANSLATION) {
            translation[0] += retrieve_animation_value(gCurAnim, animFrame, animAttribute) * gCurAnimTranslationMultiplier;
            *animAttribute += 2;
            translation[2] += retrieve_animation_value(gCurAnim, animFrame, animAttribute) * gCurAnimTranslationMultiplier;
            *animType = ANIM_TYPE_ROTATION;
        } else {
            if (*animType == ANIM_TYPE_VERTICAL_TRANSLATION) {
                *animAttribute += 2;
                translation[1] += retrieve_animation_value(gCurAnim, animFrame, animAttribute) * gCurAnimTranslationMultiplier;
                *animAttribute += 2;
                *animType = ANIM_TYPE_ROTATION;
            } else if (*animType == ANIM_TYPE_NO_TRANSLATION) {
                *animAttribute += 6;
                *animType = ANIM_TYPE_ROTATION;
            }
        }
    }

    if (*animType == ANIM_TYPE_ROTATION) {
        // GEO_ANIMATED_PART: rotation = (0 + AnimValue)
        // GEO_BONE: rotation = (BoneRotation + AnimValue)
        rotation[0] += retrieve_animation_value(gCurAnim, animFrame, animAttribute);
        rotation[1] += retrieve_animation_value(gCurAnim, animFrame, animAttribute);
        rotation[2] += retrieve_animation_value(gCurAnim, animFrame, animAttribute);

        if (gCurAnim->flags & ANIM_FLAG_BONE_SCALE) {
            s16 scaleX = retrieve_animation_value(gCurAnim, animFrame, animAttribute);
            s16 scaleY = retrieve_animation_value(gCurAnim, animFrame, animAttribute);
            s16 scaleZ = retrieve_animation_value(gCurAnim, animFrame, animAttribute);

            if (scale != NULL) {
                scale[0] *= ((f32) scaleX) / 256.0f;
                scale[1] *= ((f32) scaleY) / 256.0f;
                scale[2] *= ((f32) scaleZ) / 256.0f;
            }
        }

        if (gCurAnim->flags & ANIM_FLAG_BONE_TRANS) {
            *animType = ANIM_TYPE_TRANSLATION;
        }
    }
}

#ifdef TARGET_N64
// An animated part's matrix, `moved` from its parent's and turned as the animation has it: what anim_process,
// mtxf_rotate_xyz_and_translate and mtxf_mul make of it, float for float, without their calls and what goes through memory from one to
// the next. A console draws some 30 for each player. For those only turned, all of a body's but its first; false for others.
static OPTIMIZE_O3 bool turned_part(Mat4 dest, const Vec3s moved, Mat4 parent, Vec3s turned) {
    const struct Animation *anim = gCurAnim;
    const u16 *attribute = gCurrAnimAttribute;
    if (gCurAnimType != ANIM_TYPE_ROTATION || attribute == NULL || (anim->flags & (ANIM_FLAG_BONE_SCALE | ANIM_FLAG_BONE_TRANS))) { return false; }
    u32 at = attribute - anim->index;
    if (at + 5 >= anim->indexLength) { return false; }

    // retrieve_animation_value's, of the three
    s32 frame = gCurrAnimFrame < 0 ? 0 : gCurrAnimFrame, values = anim->valuesLength;
    for (u32 i = 0; i < 3; i++) {
        s32 index = attribute[2 * i + 1] + (frame < attribute[2 * i] ? frame : attribute[2 * i] - 1);
        if (index < 0) { index = 0; }
        if (index > values) { index = values - 1; }
        turned[i] = anim->values[index];
    }
    gCurrAnimAttribute = (u16 *) (at + 6 < anim->indexLength ? attribute + 6 : &anim->index[anim->indexLength - 1]);

    const f32 *z_ = &gSineTable[(u16) turned[2] >> 4]; // (sins, coss)
    f32 sz = z_[0], cz = z_[0x400];
#define ROW(i, a, b, c, plus) do {                                                                       \
        f32 x = (a), y = (b), z = (c);                                                                   \
        dest[i][0] = x * parent[0][0] + y * parent[1][0] + z * parent[2][0] + (plus ? parent[3][0] : 0.0f); \
        dest[i][1] = x * parent[0][1] + y * parent[1][1] + z * parent[2][1] + (plus ? parent[3][1] : 0.0f); \
        dest[i][2] = x * parent[0][2] + y * parent[1][2] + z * parent[2][2] + (plus ? parent[3][2] : 0.0f); \
        dest[i][3] = plus ? 1.0f : 0.0f;                                                                 \
    } while (0)
    if ((u16) (turned[0] | turned[1]) >> 4 == 0) { // about z alone, as elbows and knees are, 7 of a Mario's 20: the others' sines are 0, their cosines 1
        for (u32 j = 0; j < 3; j++) {
            f32 x = parent[0][j], y = parent[1][j];
            dest[0][j] = cz * x + sz * y;
            dest[1][j] = cz * y - sz * x;
            dest[2][j] = parent[2][j];
        }
        dest[0][3] = dest[1][3] = dest[2][3] = 0.0f;
    } else {
        const f32 *x_ = &gSineTable[(u16) turned[0] >> 4], *y_ = &gSineTable[(u16) turned[1] >> 4];
        f32 sx = x_[0], cx = x_[0x400], sy = y_[0], cy = y_[0x400];
        ROW(0, cy * cz, cy * sz, -sy, false);
        ROW(1, sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy, false);
        ROW(2, cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy, false);
    }
    ROW(3, moved[0], moved[1], moved[2], true);
#undef ROW
    return true;
}
#endif

#ifdef TARGET_N64
/**
 * Render an animated part, and those under it for as long as each is the only one there, as a body's limbs are
 * (a shoulder, an arm and a forearm): 12 of a Mario's 20 without geo_process_node_and_siblings in between.
 * The current animation state is not part of the node but set in global variables. If an animated part is
 * skipped, everything afterwards desyncs.
 */
static void geo_process_animated_part(struct GraphNodeAnimatedPart *node) {
    s16 index = gMatStackIndex;
    struct MarioBodyState *body = gCurGraphNodeHeldObject == NULL ? gCurMarioBodyState : NULL;
    while (TRUE) {
        if (body != NULL) { body->currAnimPart++; }
        if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Exceeded matrix stack size."); break; }
        f32 (*parent)[4] = gMatStack[gMatStackIndex], (*own)[4] = gMatStack[gMatStackIndex + 1];
        Vec3s rotation = { 0, 0, 0 };
        if (!turned_part(own, node->translation, parent, rotation)) {
            Mat4 matrix;
            Vec3f translation, scale = { 1.0f, 1.0f, 1.0f };
            vec3s_to_vec3f(translation, node->translation);
            anim_process(translation, rotation, scale, &gCurAnimType, gCurrAnimFrame, &gCurrAnimAttribute);
            mtxf_rotate_xyz_and_translate(matrix, translation, rotation);
            mtxf_scale_vec3f(matrix, matrix, scale);
            mtxf_mul(own, matrix, parent);
        }
        increment_mat_stack();
        if (gN64LuaParts && body != NULL && body->currAnimPart > MARIO_ANIM_PART_NONE && body->currAnimPart < MARIO_ANIM_PART_MAX) {
            get_pos_from_transform_mtx(body->animPartsPos[body->currAnimPart], own, *gCurGraphNodeCamera->matrixPtr);
            vec3s_set(body->animPartsRot[body->currAnimPart], rotation[2], rotation[0], rotation[1]);
        }
        if (gCurGraphNodeMarioState != NULL) {
            Vec3f translated;
            get_pos_from_transform_mtx(translated, own, *gCurGraphNodeCamera->matrixPtr);
            gCurGraphNodeMarioState->minimumBoneY = fmin(gCurGraphNodeMarioState->minimumBoneY, translated[1] - gCurGraphNodeMarioState->marioObj->header.gfx.pos[1]);
        }
        if (node->displayList != NULL) { geo_append_display_list(node->displayList, node->node.flags >> 8); }
        struct GraphNode *child = node->node.children;
        if (child == NULL) { break; }
        if ((gN64GeoHooks && (node->node.hookProcess || child->hookProcess)) || child->next != child || child->type != GRAPH_NODE_TYPE_ANIMATED_PART || (child->flags & (GRAPH_RENDER_ACTIVE | GRAPH_RENDER_CHILDREN_FIRST)) != GRAPH_RENDER_ACTIVE) {
            geo_process_node_and_siblings(child);
            break;
        }
        node = (struct GraphNodeAnimatedPart *) child;
    }
    gMatStackIndex = index;
}
#else
/**
 * Render an animated part. The current animation state is not part of the node
 * but set in global variables. If an animated part is skipped, everything afterwards desyncs.
 */
static void geo_process_animated_part(struct GraphNodeAnimatedPart *node) {
    if (gCurMarioBodyState && !gCurGraphNodeHeldObject) {
        gCurMarioBodyState->currAnimPart++;
    }

    Mat4 matrix;
    Vec3s rotation;
    Vec3f translation;
    Vec3f scale;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    u16 *animAttribute = gCurrAnimAttribute;
    u8 animType = gCurAnimType;

    // current frame
    vec3s_copy(rotation, gVec3sZero);
    vec3s_to_vec3f(translation, node->translation);
    vec3f_copy(scale, gVec3fOne);
    anim_process(translation, rotation, scale, &gCurAnimType, gCurrAnimFrame, &gCurrAnimAttribute);
    mtxf_rotate_xyz_and_translate(matrix, translation, rotation);
    mtxf_scale_vec3f(matrix, matrix, scale);
    mtxf_mul(gMatStack[gMatStackIndex + 1], matrix, gMatStack[gMatStackIndex]);

    // previous frame
    geo_update_interpolation(node->translation, NULL, NULL,
        vec3s_to_vec3f(translation,
            geo_should_interpolate(interp) ?
            interp->translation :
            node->translation
        );
        vec3s_copy(rotation, gVec3sZero);
        vec3f_copy(scale, gVec3fOne);
        anim_process(translation, rotation, scale, &animType, gPrevAnimFrame, &animAttribute);
        mtxf_rotate_xyz_and_translate(matrix, translation, rotation);
        mtxf_scale_vec3f(matrix, matrix, scale);
        mtxf_mul(gMatStackPrev[gMatStackIndex + 1], matrix, gMatStackPrev[gMatStackIndex]);
    );

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    // Mario anim part pos and rot
    if (gCurMarioBodyState && !gCurGraphNodeHeldObject && gCurMarioBodyState->currAnimPart > MARIO_ANIM_PART_NONE && gCurMarioBodyState->currAnimPart < MARIO_ANIM_PART_MAX) {
        get_pos_from_transform_mtx(
            gCurMarioBodyState->animPartsPos[gCurMarioBodyState->currAnimPart],
            gMatStack[gMatStackIndex],
            *gCurGraphNodeCamera->matrixPtr
        );

        Vec3s rot = { rotation[2], rotation[0], rotation[1] };
        vec3s_copy(gCurMarioBodyState->animPartsRot[gCurMarioBodyState->currAnimPart], rot);
    }

    if (gCurGraphNodeMarioState != NULL) {
        Vec3f translated = { 0 };
        get_pos_from_transform_mtx(translated, gMatStack[gMatStackIndex], *gCurGraphNodeCamera->matrixPtr);
        gCurGraphNodeMarioState->minimumBoneY = fmin(gCurGraphNodeMarioState->minimumBoneY, translated[1] - gCurGraphNodeMarioState->marioObj->header.gfx.pos[1]);
    }
    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
    gMatStackIndex--;
}
#endif

/**
 * Initialize the animation-related global variables for the currently drawn
 * object's animation.
 */
void geo_set_animation_globals(struct AnimInfo *node, s32 hasAnimation) {
    struct Animation *anim = node->curAnim;

    if (hasAnimation) {
        node->animFrame = geo_update_animation_frame(node, &node->animFrameAccelAssist);
    }
    node->animTimer = gAreaUpdateCounter;
    if (anim->flags & ANIM_FLAG_HOR_TRANS) {
        gCurAnimType = ANIM_TYPE_VERTICAL_TRANSLATION;
    } else if (anim->flags & ANIM_FLAG_VERT_TRANS) {
        gCurAnimType = ANIM_TYPE_LATERAL_TRANSLATION;
    } else if (anim->flags & ANIM_FLAG_6) {
        gCurAnimType = ANIM_TYPE_NO_TRANSLATION;
    } else {
        gCurAnimType = ANIM_TYPE_TRANSLATION;
    }

    gCurrAnimFrame = node->animFrame;
    if (node->prevAnimPtr == anim && node->prevAnimID == node->animID &&
        gGlobalTimer == node->prevAnimFrameTimestamp + 1) {
        gPrevAnimFrame = node->prevAnimFrame;
    } else {
        gPrevAnimFrame = node->animFrame;
    }
    node->prevAnimPtr = anim;
    node->prevAnimID = node->animID;
    node->prevAnimFrame = node->animFrame;
    node->prevAnimFrameTimestamp = gGlobalTimer;

    gCurAnimEnabled = (anim->flags & ANIM_FLAG_5) == 0;
    gCurrAnimAttribute = segmented_to_virtual((void *) anim->index);
    gCurAnim = anim;

    if (anim->animYTransDivisor == 0) {
        gCurAnimTranslationMultiplier = 1.0f;
    } else {
        gCurAnimTranslationMultiplier = (f32) node->animYTrans / (f32) anim->animYTransDivisor;
    }
}

/**
 * Process a shadow node. Renders a shadow under an object offset by the
 * translation of the first animated component and rotated according to
 * the floor below it.
 */
static void geo_process_shadow(struct GraphNodeShadow *node) {
    Mat4 mtxf;
    Vec3f shadowPosPrev;
    Vec3f animOffset;
    f32 shadowScale;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    if (gCurGraphNodeCamera != NULL && gCurGraphNodeObject != NULL) {
        if (gCurGraphNodeHeldObject != NULL) {
            get_pos_from_transform_mtx(gCurGraphNodeObject->shadowPos, gMatStack[gMatStackIndex],
                                       *gCurGraphNodeCamera->matrixPtr);
            shadowScale = node->shadowScale;
        } else {
            if (!gCurGraphNodeObject->disableAutomaticShadowPos) {
                vec3f_copy(gCurGraphNodeObject->shadowPos, gCurGraphNodeObject->pos);
            }
            shadowScale = node->shadowScale * gCurGraphNodeObject->scale[0];
        }

        Vec3f objScale = { 1, 1, 1 };
        if (gCurAnimEnabled) {
            if (gCurAnimType == ANIM_TYPE_TRANSLATION
                || gCurAnimType == ANIM_TYPE_LATERAL_TRANSLATION) {
                struct GraphNode *geo = node->node.children;
                if (geo != NULL) {
                    switch (geo->type) {
                        case GRAPH_NODE_TYPE_SCALE:
                            vec3f_mul(objScale, ((struct GraphNodeScale *) geo)->scale);
                            break;
                        case GRAPH_NODE_TYPE_SCALE_XYZ:
                            vec3f_copy(objScale, ((struct GraphNodeScaleXYZ *) geo)->scale);
                            break;
                    }
                }
                animOffset[0] = retrieve_animation_value(gCurAnim, gCurrAnimFrame, &gCurrAnimAttribute) * gCurAnimTranslationMultiplier * objScale[0];
                animOffset[1] = 0.0f;
                gCurrAnimAttribute += 2;
                animOffset[2] = retrieve_animation_value(gCurAnim, gCurrAnimFrame, &gCurrAnimAttribute) * gCurAnimTranslationMultiplier * objScale[2];
                gCurrAnimAttribute -= 6;

                // simple matrix rotation so the shadow offset rotates along with the object
                f32 sinAng = sins(gCurGraphNodeObject->angle[1]);
                f32 cosAng = coss(gCurGraphNodeObject->angle[1]);

                gCurGraphNodeObject->shadowPos[0] += animOffset[0] * cosAng + animOffset[2] * sinAng;
                gCurGraphNodeObject->shadowPos[2] += -animOffset[0] * sinAng + animOffset[2] * cosAng;
            }
        }

#ifndef TARGET_N64 // (the console's below)
        if (gCurGraphNodeHeldObject != NULL) {

            if (gGlobalTimer == gCurGraphNodeHeldObject->prevShadowPosTimestamp + 1) {
                vec3f_copy(shadowPosPrev, gCurGraphNodeHeldObject->prevShadowPos);
            } else {
                vec3f_copy(shadowPosPrev, gCurGraphNodeObject->shadowPos);
            }

            vec3f_copy(gCurGraphNodeHeldObject->prevShadowPos, gCurGraphNodeObject->shadowPos);
            gCurGraphNodeHeldObject->prevShadowPosTimestamp = gGlobalTimer;
        } else {
            if (gGlobalTimer == gCurGraphNodeObject->prevShadowPosTimestamp + 1 &&
                gGlobalTimer != gCurGraphNodeObject->skipInterpolationTimestamp &&
                gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
                vec3f_copy(shadowPosPrev, gCurGraphNodeObject->prevShadowPos);
            } else {
                vec3f_copy(shadowPosPrev, gCurGraphNodeObject->shadowPos);
            }
            vec3f_copy(gCurGraphNodeObject->prevShadowPos, gCurGraphNodeObject->shadowPos);
            gCurGraphNodeObject->prevShadowPosTimestamp = gGlobalTimer;
        }
#endif

#ifdef TARGET_N64
        // the console draws the shadow where it is
        vec3f_copy(shadowPosPrev, gCurGraphNodeObject->shadowPos);
        gShadowInterpCurrent = NULL;
#else
        struct ShadowInterp* interp = growing_array_alloc(sShadowInterp, sizeof(struct ShadowInterp));
        gShadowInterpCurrent = interp;
        interp->gfx = NULL;
        interp->node = node;
        interp->shadowScale = shadowScale;
        interp->obj = gCurGraphNodeObject;
        vec3f_copy(interp->shadowPos, gCurGraphNodeObject->shadowPos);
        vec3f_copy(interp->shadowPosPrev, shadowPosPrev);
#endif

#ifdef TARGET_N64
        u32 n64Start = n64_game_clock();
#endif
        Gfx *shadowListPrev = create_shadow_below_xyz(shadowPosPrev[0], shadowPosPrev[1],
                                                      shadowPosPrev[2], shadowScale,
                                                      node->shadowSolidity, node->shadowType);
#ifdef TARGET_N64
        gN64StageCycles[N64_STAGE_SHADOWS] += n64_game_clock() - n64Start;
#endif

        if (gShadowInterpCurrent != NULL) {
            gShadowInterpCurrent->gfx = shadowListPrev;
        }

        if (gCurGraphNodeObject->shadowInvisible || (gCurGraphNodeObject == &gMarioState->marioObj->header.gfx && get_first_person_enabled())) {
            shadowListPrev = NULL;
        }

        if (shadowListPrev != NULL) {
            mtxf_translate(mtxf, gCurGraphNodeObject->shadowPos);
            mtxf_mul(gMatStack[gMatStackIndex + 1], mtxf, *gCurGraphNodeCamera->matrixPtr);
#ifndef TARGET_N64 // (no previous frame on the console)
            mtxf_translate(mtxf, shadowPosPrev);
            mtxf_mul(gMatStackPrev[gMatStackIndex + 1], mtxf, *gCurGraphNodeCamera->matrixPtrPrev);
#endif

            // Increment the matrix stack, If we fail to do so. Just return.
            if (!increment_mat_stack()) { return; }

            if (gShadowAboveWaterOrLava == TRUE) {
                geo_append_display_list((void *) VIRTUAL_TO_PHYSICAL(shadowListPrev), 4);
            } else if (gMarioOnIceOrCarpet == TRUE) {
                geo_append_display_list((void *) VIRTUAL_TO_PHYSICAL(shadowListPrev), 5);
            } else {
                geo_append_display_list((void *) VIRTUAL_TO_PHYSICAL(shadowListPrev), 6);
            }
            gMatStackIndex--;
        }
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
}

/**
 * Check whether an object is in view to determine whether it should be drawn.
 * This is known as frustum culling.
 * It checks whether the object is far away, very close / behind the camera,
 * or horizontally out of view. It does not check whether it is vertically
 * out of view. It assumes a sphere of 300 units around the object's position
 * unless the object has a culling radius node that specifies otherwise.
 *
 * The matrix parameter should be the top of the matrix stack, which is the
 * object's transformation matrix times the camera 'look-at' matrix. The math
 * is counter-intuitive, but it checks column 3 (translation vector) of this
 * matrix to determine where the origin (0,0,0) in object space will be once
 * transformed to camera space (x+ = right, y+ = up, z = 'coming out the screen').
 * In 3D graphics, you typically model the world as being moved in front of a
 * static camera instead of a moving camera through a static world, which in
 * this case simplifies calculations. Note that the perspective matrix is not
 * on the matrix stack, so there are still calculations with the fov to compute
 * the slope of the lines of the frustum.
 *
 *        z-
 *
 *  \     |     /
 *   \    |    /
 *    \   |   /
 *     \  |  /
 *      \ | /
 *       \|/
 *        C       x+
 *
 * Since (0,0,0) is unaffected by rotation, columns 0, 1 and 2 are ignored.
 */
static s32 obj_is_in_view(struct GraphNodeObject *node, Mat4 matrix) {
    if (!node || !gCurGraphNodeCamFrustum) { return FALSE; }

    if (node->node.flags & GRAPH_RENDER_INVISIBLE) {
        return FALSE;
    } else if (node->skipInViewCheck) {
        return TRUE;
    }

    // ! @bug The aspect ratio is not accounted for. When the fov value is 45,
    // the horizontal effective fov is actually 60 degrees, so you can see objects
    // visibly pop in or out at the edge of the screen.
    //
    // Half of the fov in in-game angle units instead of degrees.
#ifdef TARGET_N64
    // its sine and cosine kept while the fov is the same: the same for every object (a division by 180 each)
    static f32 sFov = -1, sSin, sCos;
    if (gCurGraphNodeCamFrustum->fov != sFov) {
        sFov = gCurGraphNodeCamFrustum->fov;
        s16 halfFov = (sFov / 2.0f + 1.0f) * 32768.0f / 180.0f + 0.5f;
        sSin = sins(halfFov);
        sCos = coss(halfFov);
    }
    f32 divisor = sCos;
    if (divisor == 0) { divisor = 1; }
    f32 hScreenEdge = -matrix[3][2] * sSin / divisor;
#else
    s16 halfFov = (gCurGraphNodeCamFrustum->fov / 2.0f + 1.0f) * 32768.0f / 180.0f + 0.5f;

    f32 divisor = coss(halfFov);
    if (divisor == 0) { divisor = 1; }
    f32 hScreenEdge = -matrix[3][2] * sins(halfFov) / divisor;
#endif
    // -matrix[3][2] is the depth, which gets multiplied by tan(halfFov) to get
    // the amount of units between the center of the screen and the horizontal edge
    // given the distance from the object to the camera.

#ifndef TARGET_N64 // the console's: vanilla's, from the vertical field of view (its objects at the screen's sides
                   // pop out a little early); coopdx's, a third wider, drew more objects (BOB's trees 5.3 a frame
                   // where vanilla has 3.8)
    // This multiplication should really be performed on 4:3 as well,
    // but the issue will be more apparent on widescreen.
    hScreenEdge *= GFX_DIMENSIONS_ASPECT_RATIO;
#endif

    s16 cullingRadius = 300;
    struct GraphNode *geo = node->sharedChild;
    if (geo != NULL && geo->type == GRAPH_NODE_TYPE_CULLING_RADIUS) {
        cullingRadius = (f32)((struct GraphNodeCullingRadius *) geo)->cullingRadius; //! Why is there a f32 cast?
    }

    // Don't render if the object is close to or behind the camera
    if (matrix[3][2] > -100.0f + cullingRadius) {
        return FALSE;
    }

    //! This makes the HOLP not update when the camera is far away, and it
    //  makes PU travel safe when the camera is locked on the main map.
    //  If Mario were rendered with a depth over 65536 it would cause overflow
    //  when converting the transformation matrix to a fixed point matrix.
    if (configDrawDistance != 6 && matrix[3][2] < -20000.0f - cullingRadius) {
        return FALSE;
    }

    // Check whether the object is horizontally in view
    if (matrix[3][0] > hScreenEdge + cullingRadius) {
        return FALSE;
    }
    if (matrix[3][0] < -hScreenEdge - cullingRadius) {
        return FALSE;
    }
    return TRUE;
}

// On the console, none: vanilla's models set the state they draw with, and each of these is a node in
// every layer, a matrix load and a display list for the RSP, for each object drawn (in BOB's widest view
// 700 of 935 matrices). gsSPSaveState and gsSPLoadState are no-ops there anyway (n64/override/PR/gbi.h).
static void geo_sanitize_object_gfx(void) {
#ifndef TARGET_N64
    geo_append_display_list_to_all_layers(obj_sanitize_gfx);
#endif
}

static void geo_load_object_gfx_state(void) {
#ifndef TARGET_N64
    geo_append_display_list_to_all_layers(obj_load_gfx_state);
#endif
}

static void geo_save_object_gfx_state(void) {
#ifndef TARGET_N64
    geo_append_display_list_to_all_layers(obj_save_gfx_state);
#endif
}

static struct MarioBodyState *get_mario_body_state_from_mario_object(struct Object *marioObj) {
    struct MarioState *m = get_mario_state_from_object(marioObj);
    return m ? m->marioBodyState : NULL;
}

/**
 * Process an object node.
 */
static void geo_process_object(struct Object *node) {
    struct Object* lastProcessingObject = gCurGraphNodeProcessingObject;
    struct MarioState* lastMarioState = gCurGraphNodeMarioState;
    gCurGraphNodeProcessingObject = node;
    Mat4 mtxf;
    s32 hasAnimation = (node->header.gfx.node.flags & GRAPH_RENDER_HAS_ANIMATION) != 0;
#ifdef TARGET_N64
    // No previous frame on the console: of its position, angle, scale and throw matrix only interpolation's
    // matrices read what's kept of them (gMatStackPrev, geo_update_interpolation), which it hasn't
    s32 inView = -1; // unknown until the object's matrix is made, but for the console's early test below
#else
    Vec3f scalePrev;
#endif

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }
#ifdef TARGET_N64
    bool n64Player = node->behavior == bhvMario; // a player's Mario, timed (n64/src/stages.h)
    u32 n64Start = n64Player ? n64_game_clock() : 0;
#ifdef N64_PROFILE
    extern u8 gN64ProfileDrawing; // n64/src/profile.c: its samples here tagged a Mario's
    if (n64Player) { gN64ProfileDrawing = 2; }
#endif
#endif

    if (!node->header.gfx.inited) {
        node->header.gfx.inited = true;
        obj_update_gfx_pos_and_angle(node);
#ifndef TARGET_N64
        vec3f_copy(node->header.gfx.prevPos, node->header.gfx.pos);
        vec3s_copy(node->header.gfx.prevAngle, node->header.gfx.angle);
#endif
    }

    if (node->hookRender) {
        smlua_call_event_hooks(HOOK_ON_OBJECT_RENDER, node);
    }

    if (node->header.gfx.node.flags & GRAPH_RENDER_PLAYER) {
        gCurGraphNodeMarioState = get_mario_state_from_object(node);
        if (gCurGraphNodeMarioState != NULL) {
            gCurGraphNodeMarioState->minimumBoneY = 9999;
        }
    }

    bool noBillboard = (node->header.gfx.sharedChild && node->header.gfx.sharedChild->extraFlags & GRAPH_EXTRA_FORCE_3D);
    if (node->header.gfx.areaIndex == gCurGraphNodeRoot->areaIndex) {
        if (node->header.gfx.throwMatrix != NULL) {

            mtxf_mul(gMatStack[gMatStackIndex + 1], *node->header.gfx.throwMatrix,
                     gMatStack[gMatStackIndex]);

#ifndef TARGET_N64 // the console has no previous frame (geo_update_interpolation)
            if (gGlobalTimer == node->header.gfx.prevThrowMatrixTimestamp + 1 &&
                gGlobalTimer != node->header.gfx.skipInterpolationTimestamp &&
                gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
                mtxf_copy(mtxf, node->header.gfx.prevThrowMatrix);
                mtxf_mul(gMatStackPrev[gMatStackIndex + 1], mtxf, gMatStackPrev[gMatStackIndex]);
            } else {
                mtxf_mul(gMatStackPrev[gMatStackIndex + 1], (void *) node->header.gfx.throwMatrix, gMatStackPrev[gMatStackIndex]);
            }

            mtxf_copy(node->header.gfx.prevThrowMatrix, *node->header.gfx.throwMatrix);
            node->header.gfx.prevThrowMatrixTimestamp = gGlobalTimer;
#endif

        } else if (node->header.gfx.node.flags & GRAPH_RENDER_CYLBOARD && !noBillboard) {

#ifndef TARGET_N64
            Vec3f posPrev;

            if (gGlobalTimer == node->header.gfx.prevTimestamp + 1 &&
                gGlobalTimer != node->header.gfx.skipInterpolationTimestamp &&
                gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
                vec3f_copy(posPrev, node->header.gfx.prevPos);
            } else {
                vec3f_copy(posPrev, node->header.gfx.pos);
            }

            vec3f_copy(node->header.gfx.prevPos, node->header.gfx.pos);
            node->header.gfx.prevTimestamp = gGlobalTimer;
#endif
            mtxf_cylboard(gMatStack[gMatStackIndex + 1], gMatStack[gMatStackIndex], node->header.gfx.pos, gCurGraphNodeCamera->roll);
#ifndef TARGET_N64
            mtxf_cylboard(gMatStackPrev[gMatStackIndex + 1], gMatStackPrev[gMatStackIndex], posPrev, gCurGraphNodeCamera->roll);
#endif

        } else if (node->header.gfx.node.flags & GRAPH_RENDER_BILLBOARD && !noBillboard) {

#ifndef TARGET_N64
            Vec3f posPrev;

            if (gGlobalTimer == node->header.gfx.prevTimestamp + 1 &&
                gGlobalTimer != node->header.gfx.skipInterpolationTimestamp &&
                gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
                vec3f_copy(posPrev, node->header.gfx.prevPos);
            } else {
                vec3f_copy(posPrev, node->header.gfx.pos);
            }

            vec3f_copy(node->header.gfx.prevPos, node->header.gfx.pos);
            node->header.gfx.prevTimestamp = gGlobalTimer;
#endif
            mtxf_billboard(gMatStack[gMatStackIndex + 1], gMatStack[gMatStackIndex], node->header.gfx.pos, gCurGraphNodeCamera->roll);
#ifndef TARGET_N64
            mtxf_billboard(gMatStackPrev[gMatStackIndex + 1], gMatStackPrev[gMatStackIndex], posPrev, gCurGraphNodeCamera->roll);
#endif

        } else {

#ifndef TARGET_N64
            Vec3f posPrev;
            Vec3s anglePrev;

            if (gGlobalTimer == node->header.gfx.prevTimestamp + 1 &&
                gGlobalTimer != node->header.gfx.skipInterpolationTimestamp &&
                gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
                vec3f_copy(posPrev, node->header.gfx.prevPos);
                vec3s_copy(anglePrev, node->header.gfx.prevAngle);
            } else {
                vec3f_copy(posPrev, node->header.gfx.pos);
                vec3s_copy(anglePrev, node->header.gfx.angle);
            }

            vec3f_copy(node->header.gfx.prevPos, node->header.gfx.pos);
            vec3s_copy(node->header.gfx.prevAngle, node->header.gfx.angle);
            node->header.gfx.prevTimestamp = gGlobalTimer;
#endif
#ifdef TARGET_N64
            // Whether it's in view takes only its position in the camera's space, the matrix's last row: out
            // of view, the console makes no more of the matrix (its rotation, the stack's multiply, its scale)
            Mat4 *cam = &gMatStack[gMatStackIndex];
            f32 *pos = node->header.gfx.pos;
            for (s32 i = 0; i < 3; i++) {
                mtxf[3][i] = pos[0] * (*cam)[0][i] + pos[1] * (*cam)[1][i] + pos[2] * (*cam)[2][i] + (*cam)[3][i];
            }
            inView = obj_is_in_view(&node->header.gfx, mtxf);
            if (inView) {
                mtxf_rotate_zxy_and_translate(mtxf, node->header.gfx.pos, node->header.gfx.angle);
                mtxf_mul(gMatStack[gMatStackIndex + 1], mtxf, gMatStack[gMatStackIndex]);
            } else {
                vec3f_copy(gMatStack[gMatStackIndex + 1][3], mtxf[3]); // for cameraToObject below
            }
#else
            mtxf_rotate_zxy_and_translate(mtxf, node->header.gfx.pos, node->header.gfx.angle);
            mtxf_mul(gMatStack[gMatStackIndex + 1], mtxf, gMatStack[gMatStackIndex]);
#endif
#ifndef TARGET_N64
            mtxf_rotate_zxy_and_translate(mtxf, posPrev, anglePrev);
            mtxf_mul(gMatStackPrev[gMatStackIndex + 1], mtxf, gMatStackPrev[gMatStackIndex]);
#endif
        }

#ifndef TARGET_N64
        if (gGlobalTimer == node->header.gfx.prevScaleTimestamp + 1 &&
            gGlobalTimer != node->header.gfx.skipInterpolationTimestamp &&
            gGlobalTimer != gLakituState.skipCameraInterpolationTimestamp) {
            vec3f_copy(scalePrev, node->header.gfx.prevScale);
        } else {
            vec3f_copy(scalePrev, node->header.gfx.scale);
        }

        vec3f_copy(node->header.gfx.prevScale, node->header.gfx.scale);
        node->header.gfx.prevScaleTimestamp = gGlobalTimer;
#endif

#ifdef TARGET_N64
        if (inView != 0) // (the scale leaves the last row as it is)
#endif
        mtxf_scale_vec3f(gMatStack[gMatStackIndex + 1], gMatStack[gMatStackIndex + 1],
                         node->header.gfx.scale);
#ifndef TARGET_N64
        mtxf_scale_vec3f(gMatStackPrev[gMatStackIndex + 1], gMatStackPrev[gMatStackIndex + 1],
                         scalePrev);
#endif
        node->header.gfx.throwMatrix = &gMatStack[++gMatStackIndex];
        node->header.gfx.throwMatrixPrev = &gMatStackPrev[gMatStackIndex];
        node->header.gfx.cameraToObject[0] = gMatStack[gMatStackIndex][3][0];
        node->header.gfx.cameraToObject[1] = gMatStack[gMatStackIndex][3][1];
        node->header.gfx.cameraToObject[2] = gMatStack[gMatStackIndex][3][2];

        // FIXME: correct types
        if (node->header.gfx.animInfo.curAnim != NULL) {
            dynos_gfx_swap_animations(node);
            geo_set_animation_globals(&node->header.gfx.animInfo, hasAnimation);
            if (node->hookRender) smlua_call_event_hooks(HOOK_ON_OBJECT_ANIM_UPDATE, node);
            dynos_gfx_swap_animations(node);
        }
#ifdef TARGET_N64
        if (inView < 0) { inView = obj_is_in_view(&node->header.gfx, gMatStack[gMatStackIndex]); }
        if (inView) {
#else
        if (obj_is_in_view(&node->header.gfx, gMatStack[gMatStackIndex])) {
#endif
#ifdef TARGET_N64
            gMatStackFixed[gMatStackIndex] = NULL; // increment_mat_stack's
#else
            Mtx *mtx = alloc_display_list(sizeof(*mtx));
            Mtx *mtxPrev = alloc_display_list(sizeof(*mtxPrev));
            if (mtx == NULL || mtxPrev == NULL) { return; }

            mtxf_to_mtx(mtx, gMatStack[gMatStackIndex]);
            gMatStackFixed[gMatStackIndex] = mtx;
            mtxf_to_mtx(mtxPrev, gMatStackPrev[gMatStackIndex]);
            gMatStackPrevFixed[gMatStackIndex] = mtxPrev;
#endif

            if (node->header.gfx.sharedChild != NULL) {
                gCurMarioBodyState = get_mario_body_state_from_mario_object(node);
                if (gCurMarioBodyState) {
                    gCurMarioBodyState->currAnimPart = MARIO_ANIM_PART_NONE;
                }
                gCurGraphNodeObject = (struct GraphNodeObject *) node;
                node->header.gfx.sharedChild->parent = &node->header.gfx.node;
                geo_sanitize_object_gfx();
                geo_process_node_and_siblings(node->header.gfx.sharedChild);
                node->header.gfx.sharedChild->parent = NULL;
                gCurGraphNodeObject = NULL;
                gCurMarioBodyState = NULL;
            }

            if (node->header.gfx.node.children != NULL) {
                geo_process_node_and_siblings(node->header.gfx.node.children);
            }

        } else {
            node->header.gfx.prevThrowMatrixTimestamp = 0;
            node->header.gfx.prevTimestamp = 0;
            node->header.gfx.prevScaleTimestamp = 0;
        }

        gMatStackIndex--;
        gCurAnimType = ANIM_TYPE_NONE;
        node->header.gfx.throwMatrix = NULL;
        node->header.gfx.throwMatrixPrev = NULL;
    }
#ifdef TARGET_N64
    if (n64Player) {
        gN64StageCycles[N64_STAGE_MARIO_DRAWS] += n64_game_clock() - n64Start;
        gN64MariosDrawn += inView > 0;
#ifdef N64_PROFILE
        gN64ProfileDrawing = 1;
#endif
    }
#endif
    gCurGraphNodeProcessingObject = lastProcessingObject;
    gCurGraphNodeMarioState = lastMarioState;
}

/**
 * Process an object parent node. Temporarily assigns itself as the parent of
 * the subtree rooted at 'sharedChild' and processes the subtree, after which the
 * actual children are be processed. (in practice they are null though)
 */
static void geo_process_object_parent(struct GraphNodeObjectParent *node) {
    if (node->sharedChild != NULL) {
        node->sharedChild->parent = (struct GraphNode *) node;
        geo_process_node_and_siblings(node->sharedChild);
        node->sharedChild->parent = NULL;
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
}

/**
 * Process a held object node.
 */
void geo_process_held_object(struct GraphNodeHeldObject *node) {
    Mat4 mat;
    Vec3f translation;
    Vec3f scalePrev;
    Vec3s anglePrev;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

#if defined(F3DEX_GBI_2) && !defined(TARGET_N64) // the console's: geo_process_master_list_sub
    gSPLookAt(gDisplayListHead++, &lookAt);
#endif

    if (node->fnNode.func != NULL) {
        node->fnNode.func(GEO_CONTEXT_RENDER, &node->fnNode.node, gMatStack[gMatStackIndex]);
    }
    if (node->objNode != NULL && node->objNode->header.gfx.sharedChild != NULL) {
        s32 hasAnimation = (node->objNode->header.gfx.node.flags & GRAPH_RENDER_HAS_ANIMATION) != 0;

        translation[0] = node->translation[0] / 4.0f;
        translation[1] = node->translation[1] / 4.0f;
        translation[2] = node->translation[2] / 4.0f;

        if (gGlobalTimer == node->objNode->header.gfx.prevScaleTimestamp + 1) {
            vec3f_copy(scalePrev, node->objNode->header.gfx.prevScale);
            vec3s_copy(anglePrev, node->objNode->header.gfx.prevAngle);
        } else {
            vec3f_copy(scalePrev, node->objNode->header.gfx.scale);
            vec3s_copy(anglePrev, node->objNode->header.gfx.angle);
        }
        vec3f_copy(node->objNode->header.gfx.prevScale, node->objNode->header.gfx.scale);
        node->objNode->header.gfx.prevScaleTimestamp = gGlobalTimer;

        if (node->objNode->header.gfx.sharedChild->extraFlags & GRAPH_EXTRA_ROTATE_HELD) {
            vec3s_copy(node->objNode->header.gfx.prevAngle, node->objNode->header.gfx.angle);
            mtxf_rotate_zxy_and_translate(mat, translation, node->objNode->header.gfx.angle);
        } else {
            mtxf_translate(mat, translation);
        }
        mtxf_copy(gMatStack[gMatStackIndex + 1], *gCurGraphNodeObject->throwMatrix);
        gMatStack[gMatStackIndex + 1][3][0] = gMatStack[gMatStackIndex][3][0];
        gMatStack[gMatStackIndex + 1][3][1] = gMatStack[gMatStackIndex][3][1];
        gMatStack[gMatStackIndex + 1][3][2] = gMatStack[gMatStackIndex][3][2];
        mtxf_mul(gMatStack[gMatStackIndex + 1], mat, gMatStack[gMatStackIndex + 1]);
        mtxf_scale_vec3f(gMatStack[gMatStackIndex + 1], gMatStack[gMatStackIndex + 1], node->objNode->header.gfx.scale);
#ifndef TARGET_N64 // the console has no previous frame (geo_update_interpolation)
        if (node->objNode->header.gfx.sharedChild->extraFlags & GRAPH_EXTRA_ROTATE_HELD) {
            mtxf_rotate_zxy_and_translate(mat, translation, anglePrev);
        }
        mtxf_copy(gMatStackPrev[gMatStackIndex + 1], (void *) gCurGraphNodeObject->throwMatrixPrev);
        gMatStackPrev[gMatStackIndex + 1][3][0] = gMatStackPrev[gMatStackIndex][3][0];
        gMatStackPrev[gMatStackIndex + 1][3][1] = gMatStackPrev[gMatStackIndex][3][1];
        gMatStackPrev[gMatStackIndex + 1][3][2] = gMatStackPrev[gMatStackIndex][3][2];
        mtxf_mul(gMatStackPrev[gMatStackIndex + 1], mat, gMatStackPrev[gMatStackIndex + 1]);
        mtxf_scale_vec3f(gMatStackPrev[gMatStackIndex + 1], gMatStackPrev[gMatStackIndex + 1],
                         scalePrev);
#endif

        if (node->fnNode.func != NULL) {
            node->fnNode.func(GEO_CONTEXT_HELD_OBJ, &node->fnNode.node, (struct DynamicPool *) gMatStack[gMatStackIndex + 1]);
        }

        s32 savedMatStackIndex = gMatStackIndex;
        // Increment the matrix stack, If we fail to do so. Just return.
        if (!increment_mat_stack()) { return; }

        gGeoTempState.type = gCurAnimType;
        gGeoTempState.enabled = gCurAnimEnabled;
        gGeoTempState.frame = gCurrAnimFrame;
        gGeoTempState.translationMultiplier = gCurAnimTranslationMultiplier;
        gGeoTempState.attribute = gCurrAnimAttribute;
        gGeoTempState.anim = gCurAnim;
        gGeoTempState.prevFrame = gPrevAnimFrame;
        gCurAnimType = 0;
        gCurGraphNodeHeldObject = (void *) node;
        if (node->objNode->header.gfx.animInfo.curAnim != NULL) {
            dynos_gfx_swap_animations(node->objNode);
            geo_set_animation_globals(&node->objNode->header.gfx.animInfo, hasAnimation);
            if (node->objNode->hookRender) smlua_call_event_hooks(HOOK_ON_OBJECT_ANIM_UPDATE, node->objNode);
            dynos_gfx_swap_animations(node->objNode);
        }

        // The held object is going to change the gfx state before
        // the holder finishes rendering, so let's save the state now
        geo_save_object_gfx_state();

        geo_sanitize_object_gfx();
        // While rendering the held object's geo tree, ensure "current object" globals
        // refer to the held object, otherwise Lua geo callbacks can accidentally
        // mutate the holder's render state (e.g. make Wario limbs disappear).
        struct GraphNodeObject *savedCurGraphNodeObject = gCurGraphNodeObject;
        gCurGraphNodeObject = &node->objNode->header.gfx;
        geo_process_node_and_siblings(node->objNode->header.gfx.sharedChild);
        gCurGraphNodeObject = savedCurGraphNodeObject;
        gCurGraphNodeHeldObject = NULL;
        gCurAnimType = gGeoTempState.type;
        gCurAnimEnabled = gGeoTempState.enabled;
        gCurrAnimFrame = gGeoTempState.frame;
        gCurAnimTranslationMultiplier = gGeoTempState.translationMultiplier;
        gCurrAnimAttribute = gGeoTempState.attribute;
        gCurAnim = gGeoTempState.anim;
        gPrevAnimFrame = gGeoTempState.prevFrame;

        // Force-restore matrix stack index to avoid any imbalance caused by
        // held object geo trees (including Lua geo callbacks).
        gMatStackIndex = savedMatStackIndex;

        // Restore the previously saved state before continuing
        geo_load_object_gfx_state();
    }

    if (node->fnNode.node.children != NULL) {
        geo_process_node_and_siblings(node->fnNode.node.children);
    }
}

/**
 * Render an animated part with initial rotation and scale values.
 */
static void geo_process_bone(struct GraphNodeBone *node) {
    if (gCurMarioBodyState && !gCurGraphNodeHeldObject) {
        gCurMarioBodyState->currAnimPart++;
    }

    Mat4 matrix;
    Vec3s rotation;
    Vec3f translation;
    Vec3f scale;

    // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
    if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) { LOG_ERROR("Preventing attempt to exceed the maximum size %i for our matrix stack with size of %i.", MATRIX_STACK_SIZE - 1, gMatStackIndex); return; }

    u16 *animAttribute = gCurrAnimAttribute;
    u8 animType = gCurAnimType;

    // current frame
    vec3s_copy(rotation, node->rotation);
    vec3s_to_vec3f(translation, node->translation);
    vec3f_copy(scale, node->scale);
    anim_process(translation, rotation, scale, &gCurAnimType, gCurrAnimFrame, &gCurrAnimAttribute);
    mtxf_rotate_xyz_and_translate(matrix, translation, rotation);
    mtxf_scale_vec3f(matrix, matrix, scale);
    mtxf_mul(gMatStack[gMatStackIndex + 1], matrix, gMatStack[gMatStackIndex]);

    // previous frame
    geo_update_interpolation(node->translation, node->rotation, node->scale,
        if (geo_should_interpolate(interp)) {
            vec3s_copy(rotation, interp->rotation);
            vec3s_to_vec3f(translation, interp->translation);
            vec3f_copy(scale, interp->scale);
        } else {
            vec3s_copy(rotation, node->rotation);
            vec3s_to_vec3f(translation, node->translation);
            vec3f_copy(scale, node->scale);
        }
        anim_process(translation, rotation, scale, &animType, gPrevAnimFrame, &animAttribute);
        mtxf_rotate_xyz_and_translate(matrix, translation, rotation);
        mtxf_scale_vec3f(matrix, matrix, scale);
        mtxf_mul(gMatStackPrev[gMatStackIndex + 1], matrix, gMatStackPrev[gMatStackIndex]);
    );

    // Increment the matrix stack, If we fail to do so. Just return.
    if (!increment_mat_stack()) { return; }

    // Mario anim part pos and rot
#ifdef TARGET_N64 // (only Lua's functions read them)
    if (gN64LuaParts && gCurMarioBodyState && !gCurGraphNodeHeldObject && gCurMarioBodyState->currAnimPart > MARIO_ANIM_PART_NONE && gCurMarioBodyState->currAnimPart < MARIO_ANIM_PART_MAX) {
#else
    if (gCurMarioBodyState && !gCurGraphNodeHeldObject && gCurMarioBodyState->currAnimPart > MARIO_ANIM_PART_NONE && gCurMarioBodyState->currAnimPart < MARIO_ANIM_PART_MAX) {
#endif
        get_pos_from_transform_mtx(
            gCurMarioBodyState->animPartsPos[gCurMarioBodyState->currAnimPart],
            gMatStack[gMatStackIndex],
            *gCurGraphNodeCamera->matrixPtr
        );

        Vec3s rot = { rotation[2], rotation[0], rotation[1] };
        vec3s_copy(gCurMarioBodyState->animPartsRot[gCurMarioBodyState->currAnimPart], rot);
    }

    if (gCurGraphNodeMarioState != NULL) {
        Vec3f translated = { 0 };
        get_pos_from_transform_mtx(translated, gMatStack[gMatStackIndex], *gCurGraphNodeCamera->matrixPtr);
        gCurGraphNodeMarioState->minimumBoneY = fmin(gCurGraphNodeMarioState->minimumBoneY, translated[1] - gCurGraphNodeMarioState->marioObj->header.gfx.pos[1]);
    }
    if (node->displayList != NULL) {
        geo_append_display_list(node->displayList, node->node.flags >> 8);
    }
    if (node->node.children != NULL) {
        geo_process_node_and_siblings(node->node.children);
    }
    gMatStackIndex--;
}

/**
 * Processes the children of the given GraphNode if it has any
 */
void geo_try_process_children(struct GraphNode *node) {
    if (node->children != NULL) {
        geo_process_node_and_siblings(node->children);
    }
}

#define MAX_GRAPH_NODE_DEPTH 5000
/**
 * Process a generic geo node and its siblings.
 * The first argument is the start node, and all its siblings will
 * be iterated over.
 */
#ifdef TARGET_N64
/* A mod's hook for a node that it marked. It may write to gMatStack, which on PC what's drawn with a node's matrix has no more of */
static NOINLINE void hooked_node(u32 hook, struct GraphNode *node, s32 index) {
    if (index == gMatStackIndex) { fixed_matrix(); }
    switch (hook) {
        case HOOK_BEFORE_GEO_PROCESS: smlua_call_event_hooks(HOOK_BEFORE_GEO_PROCESS, node, index); break;
        case HOOK_ON_GEO_PROCESS: smlua_call_event_hooks(HOOK_ON_GEO_PROCESS, node, index); break;
        case HOOK_ON_GEO_PROCESS_CHILDREN: smlua_call_event_hooks(HOOK_ON_GEO_PROCESS_CHILDREN, node, index); break;
    }
}
#endif

void geo_process_node_and_siblings(struct GraphNode *firstNode) {
    s16 iterateChildren = TRUE;
#ifdef TARGET_N64
    const bool hooks = gN64GeoHooks;
#endif
    struct GraphNode *curGraphNode = firstNode;
    if (curGraphNode == NULL) { return; }
    u32 depthSanity = 0;

    struct GraphNode *parent = curGraphNode->parent;

    // In the case of a switch node, exactly one of the children of the node is
    // processed instead of all children like usual
    if (parent != NULL) {
        iterateChildren = (parent->type != GRAPH_NODE_TYPE_SWITCH_CASE);

#ifdef TARGET_N64 // (each check read a second line of each node)
        if (hooks && parent->hookProcess) { hooked_node(HOOK_ON_GEO_PROCESS_CHILDREN, parent, gMatStackIndex); }
#else
        if (parent->hookProcess) smlua_call_event_hooks(HOOK_ON_GEO_PROCESS_CHILDREN, parent, gMatStackIndex);
#endif
    }

    do {
        if (curGraphNode == NULL) {
            LOG_ERROR("Graph Node null!");
            break;
        }

#ifdef DEBUG
        if (curGraphNode->_guard1 != GRAPH_NODE_GUARD || curGraphNode->_guard2 != GRAPH_NODE_GUARD) {
            LOG_ERROR("Graph Node corrupted!");
            break;
        }
#endif

        // Sanity check our stack index, If we above or equal to our stack size. Return to prevent OOB\.
        if ((gMatStackIndex + 1) >= MATRIX_STACK_SIZE) {
            LOG_ERROR("Graph Node matrix stack overflow!");
            break;
        }

        // Break out of endless loops
        if (++depthSanity > MAX_GRAPH_NODE_DEPTH) {
            LOG_ERROR("Graph Node too deep!");
            break;
        }

        if (curGraphNode->flags & GRAPH_RENDER_ACTIVE) {
#ifdef TARGET_N64
            if (hooks && curGraphNode->hookProcess) { hooked_node(HOOK_BEFORE_GEO_PROCESS, curGraphNode, gMatStackIndex); }
#else
            if (curGraphNode->hookProcess) smlua_call_event_hooks(HOOK_BEFORE_GEO_PROCESS, curGraphNode, gMatStackIndex);
#endif
            if (curGraphNode->flags & GRAPH_RENDER_CHILDREN_FIRST) {
                geo_try_process_children(curGraphNode);
            } else {
                switch (curGraphNode->type) {
                    case GRAPH_NODE_TYPE_ORTHO_PROJECTION:
                        geo_process_ortho_projection((struct GraphNodeOrthoProjection *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_PERSPECTIVE:
                        geo_process_perspective((struct GraphNodePerspective *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_MASTER_LIST:
                        geo_process_master_list((struct GraphNodeMasterList *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_LEVEL_OF_DETAIL:
                        geo_process_level_of_detail((struct GraphNodeLevelOfDetail *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_SWITCH_CASE:
                        geo_process_switch((struct GraphNodeSwitchCase *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_CAMERA:
                        geo_process_camera((struct GraphNodeCamera *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_TRANSLATION_ROTATION:
                        geo_process_translation_rotation(
                            (struct GraphNodeTranslationRotation *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_TRANSLATION:
                        geo_process_translation((struct GraphNodeTranslation *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_ROTATION:
                        geo_process_rotation((struct GraphNodeRotation *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_OBJECT:
                        geo_process_object((struct Object *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_ANIMATED_PART:
                        geo_process_animated_part((struct GraphNodeAnimatedPart *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_BILLBOARD:
                        geo_process_billboard((struct GraphNodeBillboard *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_DISPLAY_LIST:
                        geo_process_display_list((struct GraphNodeDisplayList *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_SCALE:
                        geo_process_scale((struct GraphNodeScale *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_SCALE_XYZ:
                        geo_process_scale_xyz((struct GraphNodeScaleXYZ *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_SHADOW:
                        geo_process_shadow((struct GraphNodeShadow *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_OBJECT_PARENT:
                        geo_process_object_parent((struct GraphNodeObjectParent *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_GENERATED_LIST:
                        geo_process_generated_list((struct GraphNodeGenerated *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_BACKGROUND:
                        geo_process_background((struct GraphNodeBackground *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_HELD_OBJ:
                        geo_process_held_object((struct GraphNodeHeldObject *) curGraphNode);
                        break;
                    case GRAPH_NODE_TYPE_BONE:
                        geo_process_bone((struct GraphNodeBone *) curGraphNode);
                        break;
                    default:
                        geo_try_process_children((struct GraphNode *) curGraphNode);
                        break;
                }
            }
#ifdef TARGET_N64
            if (hooks && curGraphNode->hookProcess) { hooked_node(HOOK_ON_GEO_PROCESS, curGraphNode, gMatStackIndex + 1); }
#else
            if (curGraphNode->hookProcess) smlua_call_event_hooks(HOOK_ON_GEO_PROCESS, curGraphNode, gMatStackIndex + 1);
#endif
        } else {
            if (curGraphNode && curGraphNode->type == GRAPH_NODE_TYPE_OBJECT) {
#ifdef TARGET_N64 // written only when set: most aren't, and the write has the cache line written back to memory
                if (((struct GraphNodeObject *) curGraphNode)->throwMatrix != NULL)
#endif
                ((struct GraphNodeObject *) curGraphNode)->throwMatrix = NULL;
            }
        }
    } while (iterateChildren && curGraphNode && (curGraphNode = curGraphNode->next) != firstNode);
}

static void geo_clear_interp_variables(void) {
    sPerspectiveNode = NULL;
    sPerspectivePos   = NULL;
    sPerspectiveMtx   = NULL;
    sPerspectiveAspect = 0;

    sViewport        = NULL;
    sViewportPos     = NULL;
    sViewportClipPos = NULL;

    sBackgroundNode = NULL;
    gBackgroundSkyboxGfx = NULL;
    gBackgroundSkyboxMtx = NULL;
    sBackgroundNodeRoot = NULL;

    sShadowInterp->count = 0;
    gShadowInterpCurrent = NULL;

    sMtxTbl->count = 0;
    sCameraNode = NULL;
    gCurGraphNodeProcessingObject = NULL;
    gCurGraphNodeMarioState = NULL;
}

/**
 * Process a root node. This is the entry point for processing the scene graph.
 * The root node itself sets up the viewport, then all its children are processed
 * to set up the projection and draw display lists.
 */
void geo_process_root(struct GraphNodeRoot *node, Vp *b, Vp *c, s32 clearColor) {
    // clear interp stuff
    geo_clear_interp_variables();

    if (node->node.flags & GRAPH_RENDER_ACTIVE) {
        gDisplayListHeap = growing_pool_init(gDisplayListHeap, DISPLAY_LIST_HEAP_SIZE);

        Vp *viewport = alloc_display_list(sizeof(*viewport));
        if (viewport == NULL) { return; }

#ifndef TARGET_N64
        Mtx *initialMatrix = alloc_display_list(sizeof(*initialMatrix));
        if (initialMatrix == NULL) { return; }
#endif

        gMatStackIndex = 0;
        gCurAnimType = 0;
        vec3s_set(viewport->vp.vtrans, node->x * 4, node->y * 4, 511);
        vec3s_set(viewport->vp.vscale, node->width * 4, node->height * 4, 511);

        if (b != NULL) {
            clear_frame_buffer(clearColor);

#ifdef TARGET_N64
            make_viewport_clip_rect(b); // this frame's
#else
            sViewportClipPos = gDisplayListHead;
            make_viewport_clip_rect(&sViewportPrev);
#endif

            *viewport = *b;
        } else if (c != NULL) {
            clear_frame_buffer(clearColor);
            make_viewport_clip_rect(c);
        }

        mtxf_identity(gMatStack[gMatStackIndex]);
#ifdef TARGET_N64
        sColors.of = NULL; // (the last frame's)
        Mtx *initialMatrix = n64_mtx_fixed_from(gMatStack[gMatStackIndex]); // increment_mat_stack's
#else
        mtxf_to_mtx(initialMatrix, gMatStack[gMatStackIndex]);
#endif
        gMatStackFixed[gMatStackIndex] = initialMatrix;

        sViewport = viewport;
        sViewportPos = gDisplayListHead;

        // vvv 60 FPS PATCH vvv
        mtxf_identity(gMatStackPrev[gMatStackIndex]);
        gMatStackPrevFixed[gMatStackIndex] = initialMatrix;
        // ^^^              ^^^

#ifdef TARGET_N64
        gSPViewport(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(viewport));
#else
        gSPViewport(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(&sViewportPrev));
#endif
#ifdef TARGET_N64
        gSPMatrixFixed(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(gMatStackFixed[gMatStackIndex]), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
#else
        gSPMatrix(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(gMatStackFixed[gMatStackIndex]), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
#endif

        gCurGraphNodeRoot = node;
#ifdef TARGET_N64
        bool tinted = n64_tint_begin();
#endif
        if (node->node.children != NULL) {
            geo_process_node_and_siblings(node->node.children);
        }
#ifdef TARGET_N64
        if (tinted) { n64_tint_end(); }
#endif

        gCurGraphNodeRoot = NULL;
    }
}
