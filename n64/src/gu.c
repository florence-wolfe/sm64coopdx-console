/* The console's matrices (n64/override/PR/gbi.h) are floats, as coopdx's game code has them. libultra's
 * gu functions (n64/lib/src/gu*F.c, built with the game) make them through guMtxF2L, which here
 * copies. The RSP reads fixed point: gSPMatrix gives it a copy (n64_mtx_fixed). */
#include <ultra64.h>
#include <string.h>
#include "game/memory.h"

void guMtxIdentF(float mf[4][4]) {
    for (s32 r = 0; r < 4; r++) {
        for (s32 c = 0; c < 4; c++) {
            mf[r][c] = r == c ? 1.0f : 0.0f;
        }
    }
}

void guMtxF2L(float mf[4][4], Mtx *m) {
    memcpy(m->m, mf, sizeof(Mtx));
}

void guMtxL2F(float mf[4][4], Mtx *m) {
    memcpy(mf, m->m, sizeof(Mtx));
}

void guMtxIdent(Mtx *m) {
    guMtxIdentF(m->m);
}

/* Two words in one write, by a double's two registers: past the data cache (n64_alloc_past_cache) each write is as long as any */
static inline void put(s32 *at, s32 first, s32 second) {
    f64 both;
    __asm__(".set push\n\t.set fp=32\n\tmtc1 %2, %0\n\tmtc1 %1, %D0\n\t.set pop" : "=f"(both) : "r"(first), "r"(second));
    *(f64 *) at = both;
}

/* The decomp's guMtxF2L: the integer halves of the 16.16 values, then the fractions. */
static void to_fixed(Mtx_Fixed *dst, float mf[4][4]) {
    s32 *ints = &dst->m[0][0];
    s32 *fracs = &dst->m[2][0];
    for (s32 r = 0; r < 4; r++) {
        for (s32 c = 0; c < 2; c++) {
            s32 a = mf[r][2 * c] * 65536.0f;
            s32 b = mf[r][2 * c + 1] * 65536.0f;
            *ints++ = (a & 0xFFFF0000) | ((b >> 16) & 0xFFFF);
            *fracs++ = ((a << 16) & 0xFFFF0000) | (b & 0xFFFF);
        }
    }
}

/* A value in 16.16: its float's exponent 16 more, where multiplying it by 65536 took the FPU 5 cycles (0 becomes 2^-111, whole 0 too) */
static inline s32 fixed(const f32 *value) {
    union { s32 word; f32 value; } more = { .word = *(const s32 *) value + (16 << 23) };
    return more.value;
}

/* The same of a node's in the scene, whose last column is always 0, 0, 0, 1 (mtxf_mul leaves it so) */
static void to_fixed_node(Mtx_Fixed *dst, float mf[4][4]) {
    s32 *ints = &dst->m[0][0];
    s32 *fracs = &dst->m[2][0];
    for (s32 r = 0; r < 4; r++) {
        s32 a = fixed(&mf[r][0]), b = fixed(&mf[r][1]), c = fixed(&mf[r][2]);
        put(ints, (a & 0xFFFF0000) | ((b >> 16) & 0xFFFF), (c & 0xFFFF0000) | (r == 3));
        put(fracs, (a << 16) | (b & 0xFFFF), c << 16);
        ints += 2;
        fracs += 2;
    }
}

/* A fixed-point copy of the float matrix at mtx (physical or virtual), in the frame's display list
 * memory. Returns its physical address, for the RSP. A matrix loaded again in the same frame gets the
 * copy it got the first time: remembered by its address and a checksum of its floats, so one changed in
 * place is copied again. */
u32 gMtxFixedCalls, gMtxFixedConverted; /* for the log (n64/src/frame.c) */

#define MEMO_SIZE 1024 /* a power of 2 */
static struct { u32 src, frame, sum, dst; } sMemo[MEMO_SIZE];

uintptr_t n64_mtx_fixed(uintptr_t mtx) {
    extern u32 gN64Frame; /* n64/src/frame.c */
    gMtxFixedCalls++;
    Mtx *src = (Mtx *) (mtx | 0x80000000);
    u32 sum = 0;
    for (u32 *w = (u32 *) src->m; w < (u32 *) src->m + 16; w++) { sum = (sum << 1 | sum >> 31) ^ *w; }
    u32 slot = ((u32) src >> 3) & (MEMO_SIZE - 1);
    for (s32 probe = 0; probe < 8; probe++, slot = (slot + 1) & (MEMO_SIZE - 1)) {
        if (sMemo[slot].frame != gN64Frame) { break; } /* free this frame */
        if (sMemo[slot].src == (u32) src && sMemo[slot].sum == sum) {
            return sMemo[slot].dst;
        }
    }
    Mtx_Fixed *dst = n64_alloc_past_cache(sizeof(Mtx_Fixed));
    gMtxFixedConverted++;
    to_fixed(dst, src->m);
    if (sMemo[slot].frame != gN64Frame) { /* remembered if the probe ended at a free slot */
        sMemo[slot].src = (u32) src;
        sMemo[slot].frame = gN64Frame;
        sMemo[slot].sum = sum;
        sMemo[slot].dst = VIRTUAL_TO_PHYSICAL(dst);
    }
    return VIRTUAL_TO_PHYSICAL(dst);
}

/* A fixed-point copy of mf in the frame's display list memory, for gSPMatrixFixed: what the scene's
 * nodes get (src/game/rendering_graph_node.c), made once from the matrix stack instead of a float copy
 * converted at each load. Typed Mtx, as coopdx's pointers to it are, but nothing reads it as floats. */
Mtx *n64_mtx_fixed_from(float mf[4][4]) {
    Mtx_Fixed *dst = n64_alloc_past_cache(sizeof(Mtx_Fixed));
    to_fixed_node(dst, mf);
    gMtxFixedConverted++;
    return (Mtx *) dst;
}

#ifdef N64_F3DEX3
/* gSPViewport's copy of the viewport at vp (physical or virtual) as F3DEX3 reads one, in the frame's
 * display list memory: the Y scale negated, and the depth's 10 bits made its 15. */
uintptr_t n64_vp_f3dex3(uintptr_t vp) {
    Vp *src = (Vp *) (vp | 0x80000000);
    Vp *dst = n64_alloc_display_list_uninit(sizeof(Vp));
    *dst = *src;
    dst->vp.vscale[1] = -src->vp.vscale[1];
    dst->vp.vscale[2] = src->vp.vscale[2] << 5 | 0x1F;
    dst->vp.vtrans[2] = src->vp.vtrans[2] << 5 | 0x1F;
    return VIRTUAL_TO_PHYSICAL(dst);
}
#endif

/* mf in fixed point into dst, a gSPMatrixFixed's matrix already in the display list (the RSP reads it as
 * the list runs): for a matrix filled in after its load is written (src/pc/djui/djui_hud_utils.c). */
void n64_mtx_fixed_into(Mtx *dst, float mf[4][4]) {
    to_fixed((Mtx_Fixed *) dst, mf);
}
