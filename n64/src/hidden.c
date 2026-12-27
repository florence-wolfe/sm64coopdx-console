/* What's hidden in a pack's level isn't drawn. The RDP takes about a microsecond for each row of each triangle, seen or not, and three
 * for a triangle (a console's, December 2026, n64/src/rdp_try.c; Ares's takes none): Flood's CO had 2,800 of the 3,400 on its screen
 * behind others, and 44 ms of it. Such a level's meshes are pieces, each with the box it's in, which the RSP leaves out if that's off
 * the screen (the app's netplay/app/src/convert/model.rs, Pieces). So the RDP copies every 8th pixel of a frame's depths at its end,
 * and two frames on, once they're there, a piece whose box was behind all of those it covered, as that frame's camera saw it, is left
 * out too: its list's first command, which loads the box, ends it. What comes out from behind something so does up to two frames
 * late, but for a margin about the box; what a turn of the camera brings in is drawn, as is everything after a cut. Drawing only:
 * the game reads none of it.
 * Of a piece that's seen, the big triangles that are hidden are left out a command, one or two of them, at a time: in Avalanche Peaks
 * some 20 commands at once, up to 50, were 2.4 ms of a frame's, up to 6; in CO more than the 48 there was room for. The command is made one that does nothing.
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
#define BLOCK 4     /* of those each way, whose farthest is found first */
#define MARGIN 1.0f /* about a box, in STEPs */
#define TURN 0.7f   /* a turn of the camera's, in STEPs, that brings in something at an edge: a degree */
#define TURNS 7     /* a visible piece is looked at every TURNS + 1 frames; a hidden one every other, or each if the camera's quick */
#define QUICK 0.35f /* a turn of its in two frames, in STEPs, or a step, in units, that is */
#define QUICK_STEP 30
#define BIG 500     /* a command's triangles are looked at if they're as long as that, */
#define WORTH 20.0f /* and take the RDP 25 us or more: their rows times their columns and 11, in STEPs */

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
static s32 sFrom[3];                                      /* where the frame before last's camera was */

static u16 sFarthest[(ROWS + BLOCK - 1) / BLOCK][COLUMNS / BLOCK]; /* of each block of the frame before last's depths */

struct Piece { /* two lines of the data cache */
    f32 box[6]; /* where it is in the level: its middle, and half of each side */
    Gfx *list;
    u16 next : 14; /* the one after it and those its list calls */
    u16 boxed : 1; /* it begins with its box, so it can be left out; if not, it's here for its pairs */
    u16 hidden : 1;
    u16 pairs; /* its first; the next piece's is after its last */
} __attribute__((aligned(16)));
static struct Piece *sPieces;
static u32 sCount, sRoom;
/* A command's one or two triangles, if they're big: their box, and the command's address / 8 (20 bits) and which way they face, 4 bits an
 * axis, or 0 if the two face different ways. A line of the data cache. */
struct Pair {
    s16 box[6];
    u32 command;
} __attribute__((aligned(16)));
#define COMMAND(p) ((Gfx *) (0x80000000 | (p)->command << 12 >> 9))
static struct Pair *sPairs;
static u32 sPairCount, sPairRoom;
static const Vtx *sSlots[64]; /* the RSP's vertices, as find goes through a list */
static s32 sBig;              /* and what's as long as BIG in the level is in that list */
static struct Out { const struct Pair *pair; u32 word; u16 piece; } sOut[128]; /* those left out, and their commands' first words */
static u32 sOutCount;
/* The level's lists, each with its pieces and its place (its matrix but for the camera's), as it was drawn first. One that moves is
 * drawn whole. */
static struct List { const Gfx *list; u16 from, to, hidden; u8 like; bool moves; Vec3f place, across; } sLists[64]; /* (how many of its are hidden; the first of the lists in the same place) */
static u32 sListCount;
static u32 sNextList;      /* the one after the last that was drawn */
static struct List *sLast; /* the frame's last whose place was looked at, */
static u32 sLastPlace[6];  /* and the words of its matrix that tell it */
static Mat4 sToLevel; /* the frame's camera's matrix, the other way */
static bool sLevel;       /* a pack's level, */
static u32 sLevelFrame;   /* and since when */
static u32 sSeaFrame;     /* the last a sea was drawn in */
static u32 sSkyFrame;     /* and a sky, */
static Gfx *sSky;         /* its list's first commands and its color */
static u32 sSkyColor;
static u32 sNeeded;       /* frames left of all this: until some have been without a wait for the RDP */
static bool sSeenBefore;  /* the frame before last's depths are there, from about here */
static f32 sTurn[2];      /* where what's now in the middle was on its screen, in STEPs right and down of its middle */
static bool sTurnedFar;   /* so far that it's another picture */
static u32 sHalf;         /* 1 if half of those that are hidden are looked at, 0 if all */
u32 gN64HiddenOut, gN64HiddenLooks, gN64HiddenPairs, gN64HiddenCycles; /* over the log's 60 frames (n64/src/frame.c): pieces left out, looked at; pairs left out; the time */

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
static inline u32 as_kept(u32 depth) {
    u32 ones = depth >= 0x38000 ? 3 : 0; /* (most are far) */
    while (ones < 7 && (depth & 0x20000 >> ones)) { ones++; }
    return ones << 13 | (depth << (ones < 6 ? ones : 6) >> 4 & 0x1FFC);
}

/* A level's memory is another's, or a pack's level's now. */
void n64_hidden_level(bool pack) {
    free(sPieces);
    free(sPairs);
    sPieces = NULL, sPairs = NULL;
    sCount = sRoom = sListCount = sPairCount = sPairRoom = sOutCount = 0;
    for (u32 i = 0; i < 2; i++) {
        sSeen[i].frame = 0;
        memset(sSeen[i].depths, 0xFF, sizeof(sSeen[i].depths)); /* nothing in front of anything (and so it stays where there's no RDP) */
        osWritebackDCache(sSeen[i].depths, sizeof(sSeen[i].depths));
    }
    sSeas[0].list = sSeas[1].list = NULL;
    sLevel = pack, sLevelFrame = gGlobalTimer;
}

/* A place for one more piece, and for what's after the last. */
static struct Piece *new_piece(Gfx *list, bool boxed) {
    if (sCount + 1 >= sRoom) {
        sRoom = sRoom != 0 ? sRoom * 2 : 128;
        sPieces = realloc(sPieces, sRoom * sizeof(struct Piece));
    }
    struct Piece *p = &sPieces[sCount++];
    p->list = list, p->boxed = boxed, p->hidden = false, p->pairs = sPairCount, p->next = sCount;
    return p;
}

/* A box of a list's, drawn with that matrix, in the level. */
static void place_box(f32 *box, const s32 *least, const s32 *most, Mat4 place, f32 more) {
    for (u32 i = 0; i < 3; i++) {
        box[i] = place[3][i], box[3 + i] = more;
        for (u32 j = 0; j < 3; j++) {
            box[i] += place[j][i] * (least[j] + most[j]) / 2;
            box[3 + i] += __builtin_fabsf(place[j][i]) * (most[j] - least[j]) / 2;
        }
    }
}

/* Which way three vertices' triangle faces, as long as it's big. */
static void facing(Vec3f to, const Vtx *const *v) {
    Vec3f a, b;
    for (u32 i = 0; i < 3; i++) { a[i] = v[1]->v.ob[i] - v[0]->v.ob[i], b[i] = v[2]->v.ob[i] - v[0]->v.ob[i]; }
    vec3f_cross(to, a, b);
}

/* A command's triangles, if they're big: one more pair, of that piece or, if it's of none yet, one of its own. The piece. */
static s32 find_pair(Gfx *g, Mat4 place, s32 piece) {
    const Vtx *v[6];
    u32 count = g->words.w0 >> 24 == G_TRI2 ? 6 : 3;
    s32 least[3] = { 32767, 32767, 32767 }, most[3] = { -32768, -32768, -32768 };
    for (u32 i = 0; i < count; i++) {
        v[i] = sSlots[(i < 3 ? g->words.w0 : g->words.w1) >> (17 - i % 3 * 8) & 63];
        if (v[i] == NULL) { return piece; }
        for (u32 j = 0; j < 3; j++) { least[j] = MIN(least[j], v[i]->v.ob[j]), most[j] = MAX(most[j], v[i]->v.ob[j]); }
    }
    if (most[0] - least[0] < sBig && most[1] - least[1] < sBig && most[2] - least[2] < sBig) { return piece; }
    if (sPairCount >= sPairRoom) { /* (counted: n64_hidden_list makes room) */
        sPairCount++;
        return piece;
    }
    f32 box[6];
    place_box(box, least, most, place, 1);
    for (u32 i = 0; i < 6; i++) { if (__builtin_fabsf(box[i]) > 32000) { return piece; } } /* (past what a pair's box has) */
    if (piece < 0) {
        struct Piece *p = new_piece(NULL, false);
        memcpy(p->box, box, sizeof(p->box));
        piece = sCount - 1;
    } else if (!sPieces[piece].boxed) {
        f32 *all = sPieces[piece].box;
        for (u32 i = 0; i < 3; i++) {
            f32 from = MIN(all[i] - all[3 + i], box[i] - box[3 + i]), to = MAX(all[i] + all[3 + i], box[i] + box[3 + i]);
            all[i] = (from + to) / 2, all[3 + i] = (to - from) / 2;
        }
    }
    Vec3f one, two;
    facing(one, v);
    f32 size = vec3f_dot(one, one);
    if (count == 6) {
        facing(two, &v[3]);
        f32 alike = vec3f_dot(one, two);
        if (alike <= 0 || alike * alike < 0.96f * size * vec3f_dot(two, two)) { size = 0; }
    }
    size = size > 0 ? 7 / sqrtf(size) : 0;
    struct Pair *p = &sPairs[sPairCount++];
    p->command = ((u32) g & 0x7FFFFF) >> 3;
    for (u32 i = 0; i < 3; i++) { p->command |= ((s32) ((place[0][i] * one[0] + place[1][i] * one[1] + place[2][i] * one[2]) * size + 8.5f) - 8 & 15) << (20 + 4 * i); }
    for (u32 i = 0; i < 6; i++) { p->box[i] = (s32) (box[i] + 32768.0f) - 32768 + (i >= 3); } /* (its middle down, its sides out) */
    return piece;
}

/* list's pieces, and those of the lists it calls, drawn with that matrix. */
static void find(Gfx *list, Mat4 place) {
    s32 at = sCount, piece = -1; /* the piece that its triangles are of */
    bool boxed = list[0].words.w0 == BOX_LOAD && list[1].words.w0 >> 24 == G_CULLDL;
    if (boxed) {
        const Vtx *corners = (const Vtx *) PHYSICAL_TO_VIRTUAL(list[0].words.w1); /* its least first, its most last */
        s32 least[3], most[3];
        for (u32 i = 0; i < 3; i++) { least[i] = corners[0].v.ob[i], most[i] = corners[7].v.ob[i]; }
        place_box(new_piece(list, true)->box, least, most, place, 1);
        piece = at;
    }
    for (Gfx *g = list; g->words.w0 >> 24 != G_ENDDL; g++) {
        u32 w0 = g->words.w0, w1 = g->words.w1;
        bool here = w1 >> 24 == 0 || w1 >> 24 == 0x80; /* (not a segment's) */
        switch (w0 >> 24) {
            case G_VTX:
                for (u32 i = 0, n = w0 >> 12 & 0xFF, first = (w0 >> 1 & 0x7F) - n; i < n; i++) {
                    sSlots[(first + i) & 63] = here ? (const Vtx *) PHYSICAL_TO_VIRTUAL(w1) + i : NULL;
                }
                break;
            case G_TRI1:
            case G_TRI2: piece = find_pair(g, place, piece); break;
            case G_DL:
                if (here) { find((Gfx *) PHYSICAL_TO_VIRTUAL(w1), place); }
                piece = -1;
                break;
        }
        if (w0 >> 24 == G_DL && w0 >> 16 & 0xFF) { break; } /* it goes on there */
    }
    if (boxed) { sPieces[at].next = sCount; }
}

/* One more of the level's lists: its pieces, and their pairs. */
static void find_list(struct List *l, Gfx *list, Mat4 matrix) {
    Mat4 whole;
    mtxf_mul(whole, matrix, sToLevel);
    sListCount++;
    l->list = list, l->from = sCount, l->hidden = 0, l->moves = false;
    u32 pairs = sPairCount;
    sBig = BIG / sqrtf(sqr(whole[0][0]) + sqr(whole[0][1]) + sqr(whole[0][2]) + 1e-6f);
    find(list, whole);
    if (sPairCount > sPairRoom) { /* (counted, without room for them: made, and once more) */
        struct Pair *more = realloc(sPairs, sPairCount * sizeof(struct Pair));
        if (more != NULL) {
            sPairs = more, sPairRoom = sPairCount;
            sCount = l->from, sPairCount = pairs;
            find(list, whole);
        } else { /* its pieces alone */
            sPairCount = pairs;
            for (u32 at = l->from; at < sCount; at++) { sPieces[at].pairs = pairs; }
        }
    }
    l->to = sCount;
    if (sPieces != NULL) { sPieces[sCount].pairs = sPairCount; }
}

/* The i-th of those left out there again; the last has its place. */
static void put_back(u32 i) {
    *UNCACHED(COMMAND(sOut[i].pair)) = sOut[i].word;
    sOut[i] = sOut[--sOutCount];
}

/* And all of those pieces'. */
static void put_all_back(u32 from, u32 to) {
    for (u32 i = 0; i < sOutCount;) {
        if (sOut[i].piece >= from && sOut[i].piece < to) { put_back(i); } else { i++; }
    }
}

/* The farthest depth of each block of the frame before last's: most boxes are told by those alone, however big. */
static void find_farthest(const struct Seen *s) {
    for (u32 row = 0; row < ROWS; row++) {
        u16 *to = sFarthest[row / BLOCK];
        for (const u16 *d = s->depths[row], *end = d + COLUMNS; d != end; d += BLOCK, to++) {
            u32 most = row % BLOCK != 0 ? *to : 0, a = d[0], b = d[1], c = d[2], e = d[3];
            if (a > most) { most = a; }
            if (b > most) { most = b; }
            if (c > most) { most = c; }
            if (e > most) { most = e; }
            *to = most;
        }
    }
}

/* Whether all of those columns' and rows' depths are less. */
static __attribute__((noinline)) bool all_less(const struct Seen *s, u32 first, u32 last, u32 begin, u32 end, u32 least) {
    for (u32 row = begin / BLOCK; row <= end / BLOCK; row++) {
        const u16 *farthest = &sFarthest[row][first / BLOCK], *stop = &sFarthest[row][last / BLOCK];
        for (; farthest <= stop; farthest++) {
            if (*farthest < least) { continue; }
            u32 column = (farthest - sFarthest[row]) * BLOCK; /* some of the block's aren't: of those in it that count? */
            u32 from = MAX(first, column), to = MIN(last, column + BLOCK - 1), below = MIN(end, row * BLOCK + BLOCK - 1);
            for (u32 i = MAX(begin, row * BLOCK); i <= below; i++) {
                for (u32 j = from; j <= to; j++) {
                    if (s->depths[i][j] >= least) { return false; }
                }
            }
        }
    }
    return true;
}

/* How a box was as that frame's camera saw it: off the screen, or too small there for `worth`; seen, or not to be told; or behind all
 * that was drawn. The rest of it, for one that's on the screen: how far it begins and ends, and its middle and half its size there, times that. */
enum Look { LOOK_AWAY, LOOK_SEEN, LOOK_BEHIND };
static __attribute__((noinline)) enum Look look_closer(const struct Seen *s, const f32 *at, f32 worth) {
    f32 atNear = 1.0f / at[0], atFar = 1.0f / at[1];
    f32 left = at[2] - at[3], right = at[2] + at[3], top = at[4] - at[5], bottom = at[4] + at[5];
    left = left * (left < 0 ? atNear : atFar) + (COLUMNS / 2 - MARGIN), right = right * (right > 0 ? atNear : atFar) + (COLUMNS / 2 + MARGIN);
    top = top * (top < 0 ? atNear : atFar) + (ROWS / 2 - MARGIN), bottom = bottom * (bottom > 0 ? atNear : atFar) + (ROWS / 2 + MARGIN);
    if (left < 0 || right >= COLUMNS || top < 0 || bottom >= ROWS) {
        if (sTurnedFar || (left < 0 && sTurn[0] < -TURN) || (right >= COLUMNS && sTurn[0] > TURN) || (top < 0 && sTurn[1] < -TURN) || (bottom >= ROWS && sTurn[1] > TURN)) {
            return LOOK_SEEN; /* there's more of it now, that wasn't on the screen */
        }
        if (left < 0) { left = 0; }
        if (top < 0) { top = 0; }
        if (right > COLUMNS - 1) { right = COLUMNS - 1; }
        if (bottom > ROWS - 1) { bottom = ROWS - 1; }
    }
    if (worth != 0 && (bottom - top - 2 * MARGIN) * (right - left + 11 - 2 * MARGIN) < worth) { return LOOK_AWAY; }
    u32 least = as_kept((s32) (s->farthest - s->perNear * atNear)); /* its nearest; what's before it is less */
    return all_less(s, (s32) left, (s32) right, (s32) top, (s32) bottom, least) ? LOOK_BEHIND : LOOK_SEEN;
}
static enum Look look(const struct Seen *s, const f32 *box, f32 worth) {
    f32 at[6], x = box[0], y = box[1], z = box[2], a = box[3], b = box[4], c = box[5];
    f32 far = x * s->to[0][2] + y * s->to[1][2] + z * s->to[2][2] + s->to[3][2], deep = a * s->size[0][2] + b * s->size[1][2] + c * s->size[2][2];
    at[0] = far - deep, at[1] = far = far + deep;
    if (far <= s->near) { return LOOK_AWAY; }
    if (at[0] <= s->near) { return LOOK_SEEN; }
    f32 middle = x * s->to[0][0] + y * s->to[1][0] + z * s->to[2][0] + s->to[3][0], half = a * s->size[0][0] + b * s->size[1][0] + c * s->size[2][0];
    at[2] = middle, at[3] = half;
    if (__builtin_fabsf(middle) - half >= (COLUMNS / 2 + MARGIN) * far) { return LOOK_AWAY; }
    middle = x * s->to[0][1] + y * s->to[1][1] + z * s->to[2][1] + s->to[3][1], half = a * s->size[0][1] + b * s->size[1][1] + c * s->size[2][1];
    at[4] = middle, at[5] = half;
    if (__builtin_fabsf(middle) - half >= (ROWS / 2 + MARGIN) * far) { return LOOK_AWAY; }
    return look_closer(s, at, worth);
}

/* The same of a pair, if any of it faces that camera. */
static inline enum Look look_at_pair(const struct Seen *s, const struct Pair *p, f32 worth) {
    s32 x = p->box[0], y = p->box[1], z = p->box[2], faces = p->command;
    if ((u32) faces >> 20 != 0 && (faces << 8 >> 28) * (sFrom[0] - x) + (faces << 4 >> 28) * (sFrom[1] - y) + (faces >> 28) * (sFrom[2] - z) <= 0) { return LOOK_AWAY; }
    f32 box[6] = { x, y, z, p->box[3], p->box[4], p->box[5] };
    return look(s, box, worth);
}

/* A piece that isn't left out: its pairs that are hidden are. Half of them each time, by turns. */
static void look_through(const struct Seen *s, u32 piece) {
    const struct Pair *end = &sPairs[sPieces[piece + 1].pairs];
    for (const struct Pair *p = &sPairs[sPieces[piece].pairs] + (gGlobalTimer / (TURNS + 1) & 1); p < end && sOutCount < ARRAY_COUNT(sOut); p += 2) {
        if (look_at_pair(s, p, WORTH) != LOOK_BEHIND) { continue; }
        u32 word = *UNCACHED(COMMAND(p));
        if (word >> 24 == G_SPNOOP) { continue; } /* (it's out) */
        *UNCACHED(COMMAND(p)) = (u32) G_SPNOOP << 24;
        sOut[sOutCount++] = (struct Out) { p, word, piece };
    }
}

/* What was seen in those columns and rows of the frame before last's depths, as the camera looks now, and some about it: the part of
 * the screen that is, or whether it's all or none. */
static enum Hidden part_now(s32 left, s32 top, s32 right, s32 bottom, s32 part[4]) {
    /* where that is now: the way the camera looks now, as that frame saw it, is the middle; and what a turn brings in at an edge */
    f32 shiftX = sTurn[0], shiftY = sTurn[1];
    if (sTurnedFar) { return HIDDEN_NONE; }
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
#define all_nearer(s, first, last, begin, end) all_less(s, first, last, begin, end, 0xFFFC)
static void cut_sky(const struct Seen *s) {
    s32 left = COLUMNS, right = -1, top = ROWS, bottom = -1, part[4];
    for (s32 row = 0; row < ROWS / BLOCK + 1; row++) { /* the blocks that have some */
        for (s32 column = 0; column < COLUMNS / BLOCK; column++) {
            if (sFarthest[row][column] < 0xFFFC) { continue; } /* (what they're cleared to) */
            if (column < left) { left = column; }
            if (column > right) { right = column; }
            if (row < top) { top = row; }
            bottom = row;
        }
    }
    if (right >= 0) { /* and in those at the sides, the first of it and the last */
        s32 l = left * BLOCK, r = right * BLOCK + BLOCK - 1, t = top * BLOCK, b = MIN(bottom * BLOCK + BLOCK, ROWS) - 1;
        while (all_nearer(s, l, l, t, b)) { l++; }
        while (all_nearer(s, r, r, t, b)) { r--; }
        while (all_nearer(s, l, r, t, t)) { t++; }
        while (all_nearer(s, l, r, b, b)) { b--; }
        left = l, right = r, top = t, bottom = b;
    }
    enum Hidden hidden = part_now(left, top, right, bottom, part);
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
        for (struct List *l = sLists; l != &sLists[sListCount]; l++) { /* everything there again */
            for (u32 i = l->from; i < l->to && l->hidden != 0; i++) {
                if (sPieces[i].hidden) { *UNCACHED(sPieces[i].list) = BOX_LOAD, l->hidden--; }
                sPieces[i].hidden = false;
            }
        }
        put_all_back(0, sCount);
        sSeenBefore = false;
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
    sLast = NULL, sNextList = 0;
    for (u32 i = 0; i < 3; i++) { /* (its axes are at right angles, and one long) */
        for (u32 j = 0; j < 3; j++) { sToLevel[i][j] = camera[j][i]; }
        sToLevel[3][i] = -(camera[3][0] * camera[i][0] + camera[3][1] * camera[i][1] + camera[3][2] * camera[i][2]);
        sToLevel[i][3] = 0;
    }
    sToLevel[3][3] = 1;

    struct Seen *s = &sSeen[gGlobalTimer & 1];
    f32 moved = sqr(s->from[0] - n->from[0]) + sqr(s->from[1] - n->from[1]) + sqr(s->from[2] - n->from[2]);
    sSeenBefore = s->frame != 0 && s->frame == gGlobalTimer - 2 && moved < sqr(400.0f) && gViewportOverride == NULL && gViewportClip == NULL;
    f32 ahead = 0;
    sTurn[0] = sTurn[1] = 0;
    for (u32 i = 0; i < 3; i++) { sTurn[0] += n->to[i][2] * s->to[i][0], sTurn[1] += n->to[i][2] * s->to[i][1], ahead += n->to[i][2] * s->to[i][2]; }
    sTurnedFar = ahead < 0.7f;
    if (!sTurnedFar) { sTurn[0] /= ahead, sTurn[1] /= ahead; }
    sHalf = moved < sqr((f32) QUICK_STEP) && __builtin_fabsf(sTurn[0]) < QUICK && __builtin_fabsf(sTurn[1]) < QUICK;
    if (!sSeenBefore) {
        put_all_back(0, sCount);
        return;
    }
    u32 begin = osGetCount();
    for (u32 i = 0; i < 3; i++) { sFrom[i] = s->from[i]; }
    osInvalDCache(s->depths, sizeof(s->depths));
    find_farthest(s);
    if (sSkyFrame == gGlobalTimer) { cut_sky(s); }
    for (u32 i = 0; i < sOutCount;) {
        const struct Pair *p = sOut[i].pair;
        if ((((u32) p / sizeof(*p) + gGlobalTimer) & sHalf) != 0 || look_at_pair(s, p, WORTH / 2) == LOOK_BEHIND) { i++; } else { put_back(i); }
    }
    gN64HiddenPairs += sOutCount;
    gN64HiddenCycles += osGetCount() - begin;
}

/* Whether that list of the level's, one more if it's drawn for the first time, isn't where it was then. */
static bool has_moved(struct List *l, Gfx *list, Mat4 matrix) {
    const u32 *words = (const u32 *) matrix; /* its first row and its last tell */
    bool first = l == &sLists[sListCount], moves = false;
    bool same = sLast != NULL && words[0] == sLastPlace[0] && words[1] == sLastPlace[1] && words[2] == sLastPlace[2] && words[12] == sLastPlace[3] && words[13] == sLastPlace[4] && words[14] == sLastPlace[5];
    if (same && !first && l->like == sLast->like) { return sLast->moves; }
    Vec3f place, across; /* those rows, but for the camera's */
    for (u32 i = 0; i < 3; i++) {
        place[i] = matrix[3][0] * sToLevel[0][i] + matrix[3][1] * sToLevel[1][i] + matrix[3][2] * sToLevel[2][i] + sToLevel[3][i];
        across[i] = matrix[0][0] * sToLevel[0][i] + matrix[0][1] * sToLevel[1][i] + matrix[0][2] * sToLevel[2][i];
        sLastPlace[i] = words[i], sLastPlace[3 + i] = words[12 + i];
    }
    if (first) {
        find_list(l, list, matrix);
        vec3f_copy(l->place, place);
        vec3f_copy(l->across, across);
        l->like = same ? sLast->like : l - sLists;
    }
    for (u32 i = 0; i < 3; i++) { moves |= __builtin_fabsf(place[i] - l->place[i]) > 4 || __builtin_fabsf(across[i] - l->across[i]) > 0.01f; }
    return moves;
}

/* A list of the level's, drawn with that matrix: its hidden pieces left out, the others there. */
void n64_hidden_list(const void *drawn, Mat4 matrix) {
    const Gfx *list = (const Gfx *) PHYSICAL_TO_VIRTUAL(drawn);
    if (!sLevel || sNow.frame != gGlobalTimer || (u32) list < REGION_07 || (u32) list >= REGION_08) { return; } /* (not one of its block's) */
    u32 i = sNextList; /* (they're drawn in one order) */
    if (i >= sListCount || sLists[i].list != list) {
        i = 0;
        while (i < sListCount && sLists[i].list != list) { i++; }
        if (i == ARRAY_COUNT(sLists)) { return; }
    }
    sNextList = i + 1;
    struct List *l = &sLists[i];
    if (i < sListCount && l->from == l->to) { return; } /* (nothing in it to look at) */
    if (i == sListCount || ((gGlobalTimer + i) & TURNS) == 0 || gGlobalTimer - sLevelFrame < 30) { /* (one that moves does from the level's start) */
        if (has_moved(l, (Gfx *) list, matrix) && !l->moves) {
            l->moves = true;
            put_all_back(l->from, l->to);
        }
        sLast = l;
    }

    const struct Seen *s = &sSeen[gGlobalTimer & 1];
    bool still = sSeenBefore && !l->moves; /* it can be told what's hidden */
    u32 begin = osGetCount(), step = l->hidden != 0 ? 1 : TURNS + 1; /* those that are, and those whose turn it is */
    for (u32 at = l->from + (step == 1 ? 0 : -(gGlobalTimer + l->from) & TURNS); at < l->to;) {
        struct Piece *p = &sPieces[at];
        if (still && p->hidden && ((gGlobalTimer + at) & sHalf) != 0) { /* (not its turn) */
            at = p->next;
            continue;
        }
        bool turn = ((gGlobalTimer + at) & TURNS) == 0, looks = still && (p->hidden || turn);
        enum Look how = looks ? look(s, p->box, 0) : LOOK_AWAY;
        bool hidden = how == LOOK_BEHIND && p->boxed;
        gN64HiddenLooks += looks;
        if (hidden != p->hidden) {
            p->hidden = hidden;
            l->hidden += hidden ? 1 : -1;
            *UNCACHED(p->list) = hidden ? (u32) G_ENDDL << 24 : BOX_LOAD;
            if (hidden) { put_all_back(at, p->next); }
        }
        if (turn && !hidden && how != LOOK_AWAY) { look_through(s, at); }
        at = hidden && step == 1 ? p->next : at + step;
    }
    gN64HiddenOut += l->hidden;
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
        if (row % BLOCK == 0) { /* four rows at once, if all of what's drawn there is nearer than the nearest of it */
            s32 nearest = start + MIN(0, across * (COLUMNS - 1)) + MIN(0, down * (BLOCK - 1)), column = 0;
            u32 least = as_kept(MAX(nearest / 16 - 32, 0));
            while (column < COLUMNS / BLOCK && sFarthest[row / BLOCK][column] < least) { column++; }
            if (column == COLUMNS / BLOCK) {
                row += BLOCK - 1, start += down * (BLOCK - 1);
                continue;
            }
        }
        const u16 *d = s->depths[row];
        s32 depth = start, one = -1, last = -1, end = start + across * (COLUMNS - 1);
        if (MAX(start, end) <= 0 || MIN(start, end) >= farthest) { continue; } /* (nearer than can be drawn, or none of it there) */
        if (__builtin_fabsf(across) < 8) { /* as good as level, most often: the same all along */
            u32 least = as_kept(MAX(MIN(start, end) / 16 - 32, 0));
            const u16 *blocks = sFarthest[row / BLOCK], *begin = d, *stop = d + COLUMNS;
            while (d != stop) { /* the first that's no less, by the blocks and then in one */
                if (*blocks++ < least) { d += BLOCK; continue; }
                const u16 *after = d + BLOCK;
                while (d != after && *d < least) { d++; }
                if (d != after) { break; }
            }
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

    return part_now(left, top, right, bottom, part);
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
