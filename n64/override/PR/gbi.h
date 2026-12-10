/* The console's gbi.h: the decomp's (n64/include/PR/gbi.h), the commands Fast3D, the console's
 * microcode, reads. coopdx's own (include/PR/gbi.h) is its PC renderer's: it packs rectangles into
 * single commands and has floats in vertices. With what coopdx's game code needs of it:
 * - matrices of floats (Mtx), which the game computes with: gSPMatrix gives the RSP a fixed-point copy
 *   (n64/src/gu.c), and libultra's gu functions make floats too;
 * - its extensions' constants (gbi_extension.h), and the few extensions the game uses, as Fast3D can
 *   do them. */
#ifndef N64_GBI_H
#define N64_GBI_H

#define Mtx Mtx_Fixed /* the decomp's fixed-point matrix, which the RSP reads */
#define Mtx_t Mtx_t_Fixed
#include "../../include/PR/gbi.h"
#undef Mtx
#undef Mtx_t

typedef float Mtx_t[4][4];
typedef struct {
    float m[4][4];
} Mtx;

uintptr_t n64_mtx_fixed(uintptr_t mtx);
#undef gSPMatrix
#define gSPMatrix(pkt, m, p) gDma1p((pkt), G_MTX, n64_mtx_fixed((uintptr_t) (m)), sizeof(Mtx), p)
/* A matrix made fixed point already (n64_mtx_fixed_from), loaded as it is. */
Mtx *n64_mtx_fixed_from(float mf[4][4]);
void n64_mtx_fixed_into(Mtx *dst, float mf[4][4]);
#define gSPMatrixFixed(pkt, m, p) gDma1p((pkt), G_MTX, (uintptr_t) (m), sizeof(Mtx), p)

#include <PR/gbi_extension.h>

#undef gSPVertexNonGlobal
#define gSPVertexNonGlobal(pkt, v, n, v0) gSPVertex(pkt, v, n, v0)
#undef gsSPVertexNonGlobal
#define gsSPVertexNonGlobal(v, n, v0) gsSPVertex(v, n, v0)
#undef gsSPSaveState
#define gsSPSaveState(...) gsSPNoOp()
#undef gsSPLoadState
#define gsSPLoadState(...) gsSPNoOp()

#endif
