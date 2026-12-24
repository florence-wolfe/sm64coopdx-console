/* What's hidden in a pack's level isn't drawn. The RDP takes about a microsecond for each row of each triangle, seen or not, and three
 * for a triangle (a console's, December 2026, n64/src/rdp_try.c; Ares's takes none): Flood's CO had 2,800 of the 3,400 on its screen
 * behind others, and 44 ms of it. Such a level's meshes are pieces, each with the box it's in, which the RSP leaves out if that's off
 * the screen (the app's netplay/app/src/convert/model.rs, Pieces). So the RDP copies every 8th pixel of a frame's depths at its end,
 * and two frames on, once they're there, a piece whose box was behind all of those it covered, as that frame's camera saw it, is left
 * out too: its list's first command, which loads the box, ends it. What comes out from behind something so does up to two frames
 * late, but for a margin about the box; what a turn of the camera brings in is drawn, as is everything after a cut. Drawing only:
 * the game reads none of it.
 * The sky is drawn only in the part of the screen where nothing was, 1.5 ms for all of it, and often it's none.
 * And a mod's sea, flat and level and reaching further than the RSP has the bits for (n64/port.h's N64_LIST_REACH), Flood's flood, is
 * drawn only in the part of the screen where it was in front of anything: it lies under most of a level, where the RDP read every
 * pixel it might have been drawn through, 2-4 ms a frame. */
#include <ultra64.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "sm64.h"
#include "macros.h"
#include "buffers/zbuffer.h"
#include "game/game_init.h"
#include "engine/graph_node.h"
#include "engine/math_util.h"
#include "n64/regions.h"
#include "hidden.h"

void display_frame_buffer(void); /* src/game/game_init.c */
extern Vp *gViewportOverride, *gViewportClip; /* src/game/area.c */

#define STEP 8 /* pixels */
#define COLUMNS (SCREEN_WIDTH / STEP)
#define ROWS (SCREEN_HEIGHT / STEP)
#define MARGIN 1.0f /* about a box, in STEPs */
#define AWAY 7      /* a visible piece is looked at every AWAY + 1 frames; a hidden one each */

/* A frame's: its camera, as what it makes of a point (its column and row of the depths, times how far it is, and that), and the depths. */
struct Seen {
    u16 depths[ROWS][COLUMNS] __attribute__((aligned(16)));
    f32 to[4][3], size[3][3];     /* a point's; and a box's half's, whichever way each of its sides goes */
    f32 near, farthest, perNear;  /* a depth in the RDP's 18 bits: farthest - perNear / how far */
    Vec3f from;
    u32 frame;
};
static struct Seen sSeen[2] __attribute__((aligned(16))); /* the last frame's and the one's before it, the depths of which are there */
static struct Seen sNow;                                  /* the frame's being made, all but its depths */

struct Piece { /* two lines of the data cache */
    f32 center[3], half[3]; /* where it is in the level */
    Gfx *list;
    u16 next; /* the one after it and those its list calls */
    bool hidden;
} __attribute__((aligned(16)));
static struct Piece *sPieces;
static u32 sCount, sRoom;
/* The level's lists, each with its pieces and its place (its matrix but for the camera's), as it was drawn first. One that moves is
 * drawn whole. */
static struct List { const Gfx *list; u16 from, to; bool moves; Vec3f place, across; } sLists[64];
static u32 sListCount;
static Mat4 sToLevel; /* the frame's camera's matrix, the other way */
static bool sLevel;       /* a pack's level */
static u32 sSeaFrame;     /* the last a sea was drawn in */
static u32 sSkyFrame;     /* and a sky, */
static Gfx *sSky;         /* its list's first commands and its color */
static u32 sSkyColor;
static u32 sNeeded;       /* frames left of all this: until some have been without a wait for the RDP */
static bool sSeenBefore;  /* the frame before last's depths are there, from about here */
static bool sTurned;      /* its camera looked another way */
static bool sAnyHidden;
u32 gN64HiddenOut, gN64HiddenLooks, gN64HiddenCycles; /* over the log's 60 frames (n64/src/frame.c): pieces left out, looked at; the time */

/* The level's seas' lists looked at so far: whether one is flat, and how high. */
static struct Sea { const Gfx *list; bool flat; f32 y; } sSeas[2];

#define BOX_LOAD 0x01008010 /* gsSPVertex(its corners, 8, 0) */
#define UNCACHED(p) ((volatile u32 *) (((u32) (p) & 0x1FFFFFFF) | 0xA0000000))

/* The CPU's time at a frame's end until the RDP had drawn the one before (game_init.c's display_and_vsync). Where it has none to
 * wait, looking for what's hidden, 0.3-0.8 ms of it, would only make the frame longer. */
void n64_hidden_waited(u32 count) {
#ifdef N64_RDP_TRY
    count = 46875; /* (always, in the builds that compare pictures: in Ares the RDP takes no time) */
#endif
    if (count > 46875 / 4) { sNeeded = 90; } /* a quarter of a millisecond */
}

/* A depth's 18 bits as the RDP keeps them in a pixel's 16: 3 of how many ones it begins with, 11 after them, and 2 of the slope's. Of
 * two depths the less is so in these too. */
static u32 as_kept(u32 depth) {
    u32 ones = 0;
    while (ones < 7 && (depth & 0x20000 >> ones)) { ones++; }
    return (ones << 11 | (depth << (ones < 6 ? ones : 6) >> 6 & 0x7FF)) << 2;
}

/* A level's memory is another's, or a pack's level's now. */
void n64_hidden_level(bool pack) {
    free(sPieces);
    sPieces = NULL;
    sCount = sRoom = sListCount = 0;
    sAnyHidden = false;
    for (u32 i = 0; i < 2; i++) {
        sSeen[i].frame = 0;
        memset(sSeen[i].depths, 0xFF, sizeof(sSeen[i].depths)); /* nothing in front of anything (and so it stays where there's no RDP) */
        osWritebackDCache(sSeen[i].depths, sizeof(sSeen[i].depths));
    }
    sSeas[0].list = sSeas[1].list = NULL;
    sLevel = pack;
}

/* list's pieces, and those of the lists it calls, drawn with that matrix. */
static void find(Gfx *list, Mat4 place) {
    u32 at = sCount;
    bool piece = list[0].words.w0 == BOX_LOAD && list[1].words.w0 >> 24 == G_CULLDL;
    if (piece) {
        if (sCount == sRoom) {
            sRoom = sRoom != 0 ? sRoom * 2 : 128;
            sPieces = realloc(sPieces, sRoom * sizeof(struct Piece));
        }
        const Vtx *corners = (const Vtx *) PHYSICAL_TO_VIRTUAL(list[0].words.w1); /* its least first, its most last */
        struct Piece *p = &sPieces[sCount++];
        for (u32 i = 0; i < 3; i++) {
            p->center[i] = place[3][i];
            p->half[i] = 1;
            for (u32 j = 0; j < 3; j++) {
                p->center[i] += place[j][i] * (corners[0].v.ob[j] + corners[7].v.ob[j]) / 2;
                p->half[i] += __builtin_fabsf(place[j][i]) * (corners[7].v.ob[j] - corners[0].v.ob[j]) / 2;
            }
        }
        p->list = list;
        p->hidden = false;
    }
    for (Gfx *g = list; g->words.w0 >> 24 != G_ENDDL; g++) {
        if (g->words.w0 >> 24 != G_DL) { continue; }
        if (g->words.w1 >> 24 == 0 || g->words.w1 >> 24 == 0x80) { find((Gfx *) PHYSICAL_TO_VIRTUAL(g->words.w1), place); } /* (none of a segment's) */
        if (g->words.w0 >> 16 & 0xFF) { break; } /* it goes on there */
    }
    if (piece) { sPieces[at].next = sCount; }
}

/* What was seen in those columns and rows of the frame before last's depths, as the camera looks now, and some about it: the part of
 * the screen that is, or whether it's all or none. */
static enum Hidden part_now(const struct Seen *s, s32 left, s32 top, s32 right, s32 bottom, s32 part[4]) {
    /* where that is now: the way the camera looks now, as that frame saw it, is the middle; and what a turn brings in at an edge */
    f32 ahead = 0, shiftX = 0, shiftY = 0;
    for (u32 i = 0; i < 3; i++) {
        shiftX += sNow.to[i][2] * s->to[i][0], shiftY += sNow.to[i][2] * s->to[i][1], ahead += sNow.to[i][2] * s->to[i][2];
    }
    if (ahead < 0.7f) { return HIDDEN_NONE; }
    shiftX /= ahead, shiftY /= ahead;
    if (right >= 0) { left -= (s32) (shiftX + 100.0f) - 100, right -= (s32) (shiftX + 100.0f) - 100, top -= (s32) (shiftY + 100.0f) - 100, bottom -= (s32) (shiftY + 100.0f) - 100; }
    bool turns = __builtin_fabsf(shiftX) > 0.5f || __builtin_fabsf(shiftY) > 0.5f;
    if (turns) {
        if (shiftX > 0.5f) { right = COLUMNS; left = MIN(left, COLUMNS - 1 - (s32) shiftX); }
        if (shiftX < -0.5f) { left = 0; right = MAX(right, (s32) -shiftX + 1); }
        if (shiftY > 0.5f) { bottom = ROWS; top = MIN(top, ROWS - 1 - (s32) shiftY); }
        if (shiftY < -0.5f) { top = 0; bottom = MAX(bottom, (s32) -shiftY + 1); }
        if (__builtin_fabsf(shiftX) > 0.5f) { top = 0, bottom = ROWS; }
        if (__builtin_fabsf(shiftY) > 0.5f) { left = 0, right = COLUMNS; }
    }
    if (right < 0) { return HIDDEN_ALL; }
#define AROUND 2
    part[0] = MAX((left - AROUND) * STEP, 0), part[1] = MAX((top - AROUND) * STEP, 0);
    part[2] = MIN((right + 1 + AROUND) * STEP, SCREEN_WIDTH), part[3] = MIN((bottom + 1 + AROUND) * STEP, SCREEN_HEIGHT);
    if (part[0] >= part[2] || part[1] >= part[3]) { return HIDDEN_ALL; }
    return HIDDEN_BUT;
}

/* The sky's list begins with those N64_HIDDEN_SKY commands, made before the frame's camera is known. */
void n64_hidden_sky(Gfx *first, u32 color) {
    for (u32 i = 0; i < N64_HIDDEN_SKY; i++) { gSPNoOp(&first[i]); }
    sSky = first, sSkyColor = color, sSkyFrame = gGlobalTimer;
}

/* Then: the sky where it was seen, and an eighth of the screen filled with its color, another each time, for pixels between those
 * whose depths were copied, that nothing covers and that would keep what they had (all of it takes the RDP a millisecond). */
#define BANDS 8
static void cut_sky(const struct Seen *s) {
    s32 left = COLUMNS, right = -1, top = ROWS, bottom = -1, part[4];
    for (s32 row = 0; row < ROWS; row++) {
        for (s32 column = 0; column < COLUMNS; column++) {
            if (s->depths[row][column] < 0xFFFC) { continue; } /* (what they're cleared to) */
            if (column < left) { left = column; }
            if (column > right) { right = column; }
            if (row < top) { top = row; }
            bottom = row;
        }
    }
    enum Hidden hidden = part_now(s, left, top, right, bottom, part);
    if (hidden == HIDDEN_NONE) { return; }
    Gfx *g = sSky;
    u32 band = gGlobalTimer / 3 % BANDS * (SCREEN_HEIGHT / BANDS); /* (3 frame buffers by turns) */
    gDPPipeSync(g++);
    gDPSetCycleType(g++, G_CYC_FILL);
    gDPSetFillColor(g++, sSkyColor << 16 | sSkyColor);
    gDPFillRectangle(g++, 0, band, SCREEN_WIDTH - 1, band + SCREEN_HEIGHT / BANDS - 1);
    gDPPipeSync(g++);
    gDPSetCycleType(g++, G_CYC_1CYCLE);
    if (hidden == HIDDEN_ALL) {
        gSPEndDisplayList(g);
    } else {
        gDPSetScissor(g, G_SC_NON_INTERLACE, part[0], part[1], part[2], part[3]);
    }
}

/* The frame's camera: its matrix, how far its picture is turned on the screen, and the projection's (rendering_graph_node.c's
 * geo_process_camera). */
void n64_hidden_camera(Mat4 camera, s16 turn, Vec3f from, const Vp *viewport, f32 fov, f32 aspect, f32 near, f32 far) {
    if (sNeeded == 0 || (!sLevel && gGlobalTimer - sSeaFrame > 3 && sSkyFrame != gGlobalTimer)) {
        for (u32 i = 0; i < sCount && sAnyHidden; i++) { /* everything there again */
            if (sPieces[i].hidden) { *UNCACHED(sPieces[i].list) = BOX_LOAD; }
            sPieces[i].hidden = false;
        }
        sAnyHidden = sSeenBefore = false;
        return;
    }
    sNeeded--;
    struct Seen *n = &sNow;
    f32 cot = coss(degrees_to_sm64(fov / 2)) / sins(degrees_to_sm64(fov / 2));
    f32 across = cot / aspect * viewport->vp.vscale[0] / (4 * STEP), down = -cot * viewport->vp.vscale[1] / (4 * STEP);
    for (u32 i = 0; i < 4; i++) {
        f32 x = camera[i][0] * coss(turn) - camera[i][1] * sins(turn), y = camera[i][0] * sins(turn) + camera[i][1] * coss(turn);
        n->to[i][0] = x * across, n->to[i][1] = y * down, n->to[i][2] = -camera[i][2];
        for (u32 j = 0; j < 3 && i < 3; j++) { n->size[i][j] = __builtin_fabsf(n->to[i][j]); }
    }
    f32 depth = viewport->vp.vscale[2] * 256.0f; /* 10 bits of it on the screen, 18 in the RDP */
    n->near = near;
    n->farthest = viewport->vp.vtrans[2] * 256.0f + depth * (far + near) / (far - near);
    n->perNear = depth * 2 * far * near / (far - near);
    vec3f_copy(n->from, from);
    n->frame = gGlobalTimer;
    for (u32 i = 0; i < 3; i++) { /* (its axes are at right angles, and one long) */
        for (u32 j = 0; j < 3; j++) { sToLevel[i][j] = camera[j][i]; }
        sToLevel[3][i] = -(camera[3][0] * camera[i][0] + camera[3][1] * camera[i][1] + camera[3][2] * camera[i][2]);
        sToLevel[i][3] = 0;
    }
    sToLevel[3][3] = 1;

    struct Seen *s = &sSeen[gGlobalTimer & 1];
    f32 moved = sqr(s->from[0] - n->from[0]) + sqr(s->from[1] - n->from[1]) + sqr(s->from[2] - n->from[2]);
    sSeenBefore = s->frame != 0 && s->frame == gGlobalTimer - 2 && moved < sqr(400.0f) && gViewportOverride == NULL && gViewportClip == NULL;
    sTurned = s->to[0][2] * n->to[0][2] + s->to[1][2] * n->to[1][2] + s->to[2][2] * n->to[2][2] < 0.9998f; /* a degree */
    if (!sSeenBefore) { return; }
    osInvalDCache(s->depths, sizeof(s->depths));
    if (sSkyFrame == gGlobalTimer) { cut_sky(s); }
}

/* Whether all of its box was behind what was drawn. */
static bool behind(const struct Seen *s, const struct Piece *p) {
    f32 x = p->center[0], y = p->center[1], z = p->center[2], a = p->half[0], b = p->half[1], c = p->half[2];
    f32 far = x * s->to[0][2] + y * s->to[1][2] + z * s->to[2][2] + s->to[3][2], deep = a * s->size[0][2] + b * s->size[1][2] + c * s->size[2][2];
    f32 near = far - deep;
    if (near <= s->near) { return false; }
    f32 across = x * s->to[0][0] + y * s->to[1][0] + z * s->to[2][0] + s->to[3][0], wide = a * s->size[0][0] + b * s->size[1][0] + c * s->size[2][0];
    f32 down = x * s->to[0][1] + y * s->to[1][1] + z * s->to[2][1] + s->to[3][1], high = a * s->size[0][1] + b * s->size[1][1] + c * s->size[2][1];
    f32 atNear = 1.0f / near, atFar = 1.0f / (far + deep);
    f32 left = across - wide, right = across + wide, top = down - high, bottom = down + high;
    left = left * (left < 0 ? atNear : atFar) + (COLUMNS / 2 - MARGIN), right = right * (right > 0 ? atNear : atFar) + (COLUMNS / 2 + MARGIN);
    top = top * (top < 0 ? atNear : atFar) + (ROWS / 2 - MARGIN), bottom = bottom * (bottom > 0 ? atNear : atFar) + (ROWS / 2 + MARGIN);
    if (left < 0 || right >= COLUMNS || top < 0 || bottom >= ROWS) {
        if (sTurned || right < 0 || left >= COLUMNS || bottom < 0 || top >= ROWS) { return false; }
        if (left < 0) { left = 0; }
        if (top < 0) { top = 0; }
        if (right > COLUMNS - 1) { right = COLUMNS - 1; }
        if (bottom > ROWS - 1) { bottom = ROWS - 1; }
    }
    u32 least = as_kept((s32) (s->farthest - s->perNear * atNear)); /* its nearest; what's before it is less */
    s32 first = left, count = (s32) right - first + 1, last = bottom;
    for (s32 row = top; row <= last; row++) {
        const u16 *d = &s->depths[row][first], *end = d + count;
        do {
            if (*d >= least) { return false; }
        } while (++d != end);
    }
    return true;
}

/* A list of the level's, drawn with that matrix: its hidden pieces left out, the others there. */
void n64_hidden_list(const void *drawn, Mat4 matrix) {
    const Gfx *list = (const Gfx *) PHYSICAL_TO_VIRTUAL(drawn);
    if (!sLevel || sNow.frame != gGlobalTimer || (u32) list < REGION_07 || (u32) list >= REGION_08) { return; } /* (not one of its block's) */
    Vec3f place, across; /* the matrix's last row and its first, but for the camera's */
    for (u32 i = 0; i < 3; i++) {
        place[i] = matrix[3][0] * sToLevel[0][i] + matrix[3][1] * sToLevel[1][i] + matrix[3][2] * sToLevel[2][i] + sToLevel[3][i];
        across[i] = matrix[0][0] * sToLevel[0][i] + matrix[0][1] * sToLevel[1][i] + matrix[0][2] * sToLevel[2][i];
    }
    u32 i = 0;
    while (i < sListCount && sLists[i].list != list) { i++; }
    if (i == sListCount) {
        if (sListCount == ARRAY_COUNT(sLists)) { return; }
        struct List *l = &sLists[sListCount++];
        Mat4 whole;
        mtxf_mul(whole, matrix, sToLevel);
        l->list = list, l->from = sCount, l->moves = false;
        vec3f_copy(l->place, place);
        vec3f_copy(l->across, across);
        find((Gfx *) list, whole);
        l->to = sCount;
        return;
    }
    struct List *l = &sLists[i];
    for (u32 j = 0; j < 3; j++) { l->moves |= __builtin_fabsf(place[j] - l->place[j]) > 4 || __builtin_fabsf(across[j] - l->across[j]) > 0.01f; }
    const struct Seen *s = &sSeen[gGlobalTimer & 1];
    u32 begin = osGetCount();
    for (u32 at = l->from; at < l->to;) {
        struct Piece *p = &sPieces[at];
        bool look = sSeenBefore && !l->moves && (p->hidden || ((gGlobalTimer + at) & AWAY) == 0);
        bool hidden = look && behind(s, p);
        gN64HiddenLooks += look;
        gN64HiddenOut += hidden;
        if (hidden != p->hidden) {
            p->hidden = hidden;
            sAnyHidden |= hidden;
            *UNCACHED(p->list) = hidden ? (u32) G_ENDDL << 24 : BOX_LOAD;
        }
        at = hidden ? p->next : at + 1;
    }
    gN64HiddenCycles += osGetCount() - begin;
}

/* list's vertices all as high as *y, the first's (none yet: *any). */
static bool flat(const Gfx *list, bool *any, f32 *y) {
    for (const Gfx *g = list; g->words.w0 >> 24 != G_ENDDL; g++) {
        if (g->words.w0 >> 24 != G_DL && g->words.w0 >> 24 != G_VTX) { continue; }
        if (g->words.w1 >> 24 & 0x7F) { return false; } /* (a segment's) */
        const void *to = (const void *) PHYSICAL_TO_VIRTUAL(g->words.w1);
        if (g->words.w0 >> 24 == G_DL) {
            if (!flat(to, any, y)) { return false; }
            if (g->words.w0 >> 16 & 0xFF) { break; }
            continue;
        }
        for (u32 i = 0; i < (g->words.w0 >> 12 & 0xFF); i++) {
            if (!*any) { *any = true, *y = ((const Vtx *) to)[i].v.ob[1]; }
            if (((const Vtx *) to)[i].v.ob[1] != *y) { return false; }
        }
    }
    return true;
}

/* Where a list that reaches so far is to be drawn, by its matrix (its words, the camera's in it): everywhere (HIDDEN_NONE), in the part of
 * the screen in `part`, its left, top, right and bottom (HIDDEN_BUT), or nowhere (HIDDEN_ALL). */
enum Hidden n64_hidden_sea(const Gfx *list, const Mtx *matrix, s32 part[4]) {
    sSeaFrame = gGlobalTimer;
    if (!sSeenBefore || sNow.frame != gGlobalTimer) { return HIDDEN_NONE; }
    struct Sea *sea = &sSeas[sSeas[0].list != NULL && sSeas[0].list != list];
    if (sea->list != list) {
        bool any = false;
        sea->list = list;
        sea->flat = flat(list, &any, &sea->y) && any;
    }
    if (!sea->flat) { return HIDDEN_NONE; }
    /* its plane in the level: level, or it's no sea */
    const u16 *half = (const u16 *) matrix;
#define AT(i, j) ((f32) (s32) (half[4 * (i) + (j)] << 16 | half[16 + 4 * (i) + (j)]) / 65536.0f)
    Vec3f up, at;
    for (u32 i = 0; i < 3; i++) {
        up[i] = AT(1, 0) * sToLevel[0][i] + AT(1, 1) * sToLevel[1][i] + AT(1, 2) * sToLevel[2][i];
        at[i] = AT(3, 0) * sToLevel[0][i] + AT(3, 1) * sToLevel[1][i] + AT(3, 2) * sToLevel[2][i] + sToLevel[3][i];
    }
    if (sqr(up[0]) + sqr(up[2]) > sqr(up[1]) / 1024) { return HIDDEN_NONE; }
    f32 y = at[1] + sea->y * up[1];

    /* one over how far it is at a column and row, the frame before last's: as far from the middle as they are, times `per`, and its depth
     * there, in the RDP's 18 bits and 4 more */
    const struct Seen *s = &sSeen[gGlobalTimer & 1];
    const f32 *x0 = s->to[0], *z0 = s->to[2];
    f32 o0 = y * s->to[1][0] + s->to[3][0], o1 = y * s->to[1][1] + s->to[3][1], o2 = y * s->to[1][2] + s->to[3][2];
    f32 per0 = x0[1] * z0[2] - x0[2] * z0[1], per1 = x0[2] * z0[0] - x0[0] * z0[2], per2 = x0[0] * z0[1] - x0[1] * z0[0];
    f32 whole = o0 * per0 + o1 * per1 + o2 * per2;
    if (__builtin_fabsf(whole) < 1e-6f) { return HIDDEN_NONE; }
    f32 scale = -s->perNear * 16 / whole;
    f32 first = s->farthest * 16 + scale * (per0 * (0.5f - COLUMNS / 2) + per1 * (0.5f - ROWS / 2) + per2);
    f32 most = __builtin_fabsf(scale) * (__builtin_fabsf(per0) * COLUMNS + __builtin_fabsf(per1) * ROWS + __builtin_fabsf(per2));
    if (most > 1e9f) { return HIDDEN_NONE; } /* (the camera all but in it) */
    s32 across = scale * per0, down = scale * per1, start = first, farthest = MIN(s->farthest, 262143.0f) * 16;
    static const struct { u32 shift, add; } sFrom[8] = { { 10, 0 }, { 9, 0x200000 }, { 8, 0x300000 }, { 7, 0x380000 }, { 6, 0x3C0000 }, { 5, 0x3E0000 }, { 4, 0x3F0000 }, { 4, 0x3F8000 } };
    s32 left = COLUMNS, right = -1, top = ROWS, bottom = -1;
    for (s32 row = 0; row < ROWS; row++, start += down) {
        const u16 *d = s->depths[row];
        s32 depth = start, one = -1, last = -1, end = start + across * (COLUMNS - 1);
        if (MAX(start, end) <= 0 || MIN(start, end) >= farthest) { continue; } /* (nearer than can be drawn, or none of it there) */
        if (__builtin_fabsf(across) < 8) { /* as good as level, most often: the same all along */
            u32 least = as_kept(MAX(MIN(start, end) / 16 - 32, 0));
            const u16 *begin = d, *stop = d + COLUMNS;
            while (d != stop && *d < least) { d++; }
            if (d == stop) { continue; }
            one = d - begin;
            while (*--stop < least) {}
            last = stop - begin;
        }
        for (s32 column = one < 0 ? 0 : COLUMNS; column < COLUMNS; column++, d++, depth += across) {
            if (depth <= 0 || depth >= farthest) { continue; }
            u32 there = *d >> 2;
            if (depth > (s32) ((there & 0x7FF) << sFrom[there >> 11].shift) + (s32) sFrom[there >> 11].add + 512) { continue; }
            if (one < 0) { one = column; }
            last = column;
        }
        if (one < 0) { continue; }
        if (one < left) { left = one; }
        if (last > right) { right = last; }
        if (row < top) { top = row; }
        bottom = row;
    }

    return part_now(s, left, top, right, bottom, part);
}

/* The scene drawn (area.c's render_game): its depths copied, a row of 40 texels at a time, for the frame after next. */
void n64_hidden_depths(void) {
    if (sNow.frame != gGlobalTimer || (sCount == 0 && gGlobalTimer - sSeaFrame > 3 && sSkyFrame != gGlobalTimer)) { return; }
#define ROW(j)                                                                                                            \
    gsDPSetTextureImage(G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, &gZBuffer[((j) * STEP + STEP / 2) * SCREEN_WIDTH]), gsDPLoadSync(), \
        gsDPLoadBlock(G_TX_LOADTILE, 0, 0, SCREEN_WIDTH - 1, 0), gsDPPipeSync(),                                          \
        gsSPTextureRectangle(0, (j) << 2, COLUMNS << 2, ((j) + 1) << 2, G_TX_RENDERTILE, STEP / 2 << 5, 0, STEP << 10, 1 << 10)
#define ROWS5(j) ROW(j), ROW(j + 1), ROW(j + 2), ROW(j + 3), ROW(j + 4)
    static const Gfx sCopy[] = {
        gsDPPipeSync(),
        gsDPSetCycleType(G_CYC_1CYCLE),
        gsDPSetRenderMode(G_RM_OPA_SURF, G_RM_OPA_SURF2),
        gsDPSetCombineMode(G_CC_DECALRGBA, G_CC_DECALRGBA),
        gsDPSetTextureLUT(G_TT_NONE),
        gsDPSetTextureFilter(G_TF_POINT),
        gsDPSetTexturePersp(G_TP_NONE),
        gsDPSetColorDither(G_CD_DISABLE),
        gsDPSetAlphaCompare(G_AC_NONE),
        gsDPSetScissor(G_SC_NON_INTERLACE, 0, 0, COLUMNS, ROWS),
        gsDPSetTile(G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0),
        gsDPSetTile(G_IM_FMT_RGBA, G_IM_SIZ_16b, SCREEN_WIDTH * 2 / 8, 0, G_TX_RENDERTILE, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0),
        gsDPSetTileSize(G_TX_RENDERTILE, 0, 0, (SCREEN_WIDTH - 1) << 2, 0),
        ROWS5(0), ROWS5(5), ROWS5(10), ROWS5(15), ROWS5(20), ROWS5(25),
        gsDPPipeSync(),
        gsDPSetCombineMode(G_CC_SHADE, G_CC_SHADE), /* and the rest as my_rdp_init has it */
        gsDPSetTextureFilter(G_TF_BILERP),
        gsDPSetTexturePersp(G_TP_PERSP),
        gsDPSetColorDither(G_CD_MAGICSQ),
        gsSPEndDisplayList(),
    };
    struct Seen *s = &sSeen[gGlobalTimer & 1];
    memcpy(&s->to, &sNow.to, sizeof(*s) - offsetof(struct Seen, to));
    gDPPipeSync(gDisplayListHead++);
    gDPSetColorImage(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, COLUMNS, s->depths);
    gSPDisplayList(gDisplayListHead++, sCopy);
    display_frame_buffer(); /* what's drawn next to the picture again */
}
