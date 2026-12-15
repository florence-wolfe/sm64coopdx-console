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
#ifdef N64_F3DEX3 /* F3DEX3's encoding of the command (PR/gbi_f3dex3.h) */
#define gSPMatrixFixed(pkt, m, p) \
    gDma2p((pkt), G_MTX, (uintptr_t) (m), sizeof(Mtx), (p) ^ G_MTX_PUSH ^ G_MTX_LOAD, 0)
#else
#define gSPMatrixFixed(pkt, m, p) gDma1p((pkt), G_MTX, (uintptr_t) (m), sizeof(Mtx), p)
#endif
#define gSPMatrix(pkt, m, p) gSPMatrixFixed(pkt, n64_mtx_fixed((uintptr_t) (m)), p)
/* A matrix made fixed point already (n64_mtx_fixed_from), loaded as it is: gSPMatrixFixed. */
Mtx *n64_mtx_fixed_from(float mf[4][4]);
void n64_mtx_fixed_into(Mtx *dst, float mf[4][4]);

#ifdef N64_F3DEX3
/* F3DEX3's viewports have their Y scale negated and a deeper Z (G_NEW_MAXZ): the game's stay as they are
 * (it reads them too), and the RSP gets a copy made so (n64/src/gu.c). */
uintptr_t n64_vp_f3dex3(uintptr_t vp);
/* F3DEX3 keeps each light's direction in model space beside it, made again after a matrix or the light
 * count is set but not after a light is loaded, which writes over it: its gsSPSetLights sets the count
 * first. The models load a material's lights as vanilla's do, the directional one (1) then the ambient
 * (2), so the first sets the count too. */
#undef gsSPLight
#define gsSPLight(l, n) N64_F3DEX3_LIGHT_##n(l)
#define N64_F3DEX3_LIGHT_1(l) \
    gsSPNumLights(NUMLIGHTS_1), gsDma2p(G_MOVEMEM, (l), sizeof(Light), G_MV_LIGHT, _LIGHT_TO_OFFSET(1))
#define N64_F3DEX3_LIGHT_2(l) gsSPAmbient(l, 2)
#undef gSPViewport
#define gSPViewport(pkt, v) \
    gDma2p((pkt), G_MOVEMEM, n64_vp_f3dex3((uintptr_t) (v)), sizeof(Vp), G_MV_VIEWPORT, 0)
#endif

#include <PR/gbi_extension.h>

/* coopdx's player part colors for a material's primitive or environment color, which a pack's characters use
 * (n64/tools/dynos_to_c.py): not on the console yet, the material's own color stands. */
#undef gsSPCopyPlayerPartToColor
#define gsSPCopyPlayerPartToColor(color, part, offset) gsSPNoOp()
#undef gsDPSetEnvRGB
#define gsDPSetEnvRGB(r, g, b) gsDPSetEnvColor(r, g, b, 255)

#undef gSPVertexNonGlobal
#define gSPVertexNonGlobal(pkt, v, n, v0) gSPVertex(pkt, v, n, v0)
#undef gsSPVertexNonGlobal
#define gsSPVertexNonGlobal(v, n, v0) gsSPVertex(v, n, v0)
#undef gsSPSaveState
#define gsSPSaveState(...) gsSPNoOp()
#undef gsSPLoadState
#define gsSPLoadState(...) gsSPNoOp()

#endif
