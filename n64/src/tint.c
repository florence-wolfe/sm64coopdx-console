/* The world's light, its vertices' colors and its fog as Lua has set them (coopdx's set_lighting_color, set_vertex_color,
 * set_fog_color and the like): from the start of the world's drawing to its end the RSP's microcode multiplies each color with
 * its own (tintVertex and the others in n64/rsp/f3dex3/f3dex3.s), as coopdx's PC renderer does (src/pc/gfx/gfx_pc.c). What's drawn
 * here as its texture is, where that has it lit or its vertices' colors in it, the RDP colors (n64/port.h's G_CC_DECALRGBA_LIGHT). */
#include <ultra64.h>
#include "sm64.h"
#include "game/game_init.h"
#include "game/memory.h"
#include "engine/math_util.h"
#include "tint.h"

/* what the PC's renderer reads them from (n64/src/stubs.c) */
extern Vec3f gLightingDir;
extern Color gLightingColor[2]; /* the lights', the ambient light's */
extern Color gVertexColor, gFogColor;
extern f32 gFogIntensity;

#ifdef N64_F3DEX3
/* the microcode's, in its occlusion plane's place, which this one hasn't; all but the fog's twice, for two vertices at once */
struct Tint {
    u8 vertex[2][4]; /* 0: none */
    s8 dir[2][4];
    u8 ambient[2][4], light[2][4]; /* 0: none */
    s16 fog[4]; /* s.15 */
};
_Static_assert(sizeof(struct Tint) == sizeof(OcclusionPlane) + 16, "n64/rsp/f3dex3/f3dex3.s's tintVertex to tintFog");
#define gSPTint(pkt, tint) gDma2p((pkt), G_MOVEMEM, VIRTUAL_TO_PHYSICAL(tint), sizeof(struct Tint), G_MV_LIGHT, G_MAX_LIGHTS * 0x10 + 0x18)
#define TINT_FOG_FACTOR 0x88 /* tintFogFactor, after G_MW_FX's: s15.16 */

static bool sDense;

static bool white(const Color color) { return (color[0] & color[1] & color[2]) == 0xFF; }

static void color_to(u8 to[4], const Color color) {
    for (u32 i = 0; i < 3; i++) { to[i] = color[i]; }
    to[3] = 0xFF;
}

/* what's lit on a PC, and flat here: as a surface that faces the camera, a little up, would be, against how bright the game's light has that */
static void flat_light(u8 less[3]) {
    Vec3f from;
    for (u32 i = 0; i < 3; i++) { from[i] = 0x28 / 127.0f + gLightingDir[i]; } /* the game's lights' (their models') */
    vec3f_normalize(from);
    f32 facing = MAX(0.5f * from[1] + 0.866f * from[2], 0);
    for (u32 i = 0; i < 3; i++) { less[i] = 0xFF - MIN(gLightingColor[1][i] * 0.5f + gLightingColor[0][i] * facing, 0xFF); }
}

static void key(const u8 light[3], const u8 vertex[3]) {
    gDPPipeSync(gDisplayListHead++);
    gDPSetKeyR(gDisplayListHead++, vertex[0], light[0], 0);
    gDPSetKeyGB(gDisplayListHead++, vertex[1], light[1], 0, vertex[2], light[2], 0);
}

bool n64_tint_begin(void) {
    bool vertices = !white(gVertexColor), lights = !white(gLightingColor[0]) || !white(gLightingColor[1]);
    bool turned = gLightingDir[0] != 0 || gLightingDir[1] != 0 || gLightingDir[2] != 0;
    sDense = gFogIntensity != 1;
    if (!vertices && !lights && !turned && !sDense && white(gFogColor)) { return false; }
    struct Tint *tint = alloc_display_list(sizeof(*tint));
    if (tint == NULL) { return false; }
    bzero(tint, sizeof(*tint));
    for (u32 k = 0; k < 2; k++) {
        if (vertices) { color_to(tint->vertex[k], gVertexColor); }
        if (lights) {
            color_to(tint->ambient[k], gLightingColor[1]);
            color_to(tint->light[k], gLightingColor[0]);
        }
        for (u32 i = 0; i < 3; i++) { tint->dir[k][i] = MAX(MIN(gLightingDir[i], 1.0f), -1.0f) * 127; }
    }
    for (u32 i = 0; i < 3; i++) { tint->fog[i] = gFogColor[i] * 0x7FFF / 0xFF; }
    tint->fog[3] = 0x7FFF;
    gSPTint(gDisplayListHead++, tint);
    u8 light[3], vertex[3];
    flat_light(light);
    for (u32 i = 0; i < 3; i++) { vertex[i] = 0xFF - gVertexColor[i]; }
    key(light, vertex);
    if (sDense) { gMoveWd(gDisplayListHead++, G_MW_FX, TINT_FOG_FACTOR, (s32) (MAX(MIN(gFogIntensity, 32767.0f), -32768.0f) * 0x10000)); }
    return true;
}

void n64_tint_end(void) {
    static const struct Tint sNone = { .fog = { 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF } };
    static const u8 sKey[3];
    gSPTint(gDisplayListHead++, &sNone);
    key(sKey, sKey);
    if (sDense) { gMoveWd(gDisplayListHead++, G_MW_FX, TINT_FOG_FACTOR, 0x10000); }
}
#else
bool n64_tint_begin(void) { return false; }
void n64_tint_end(void) {}
#endif

void n64_tint_forget(void) {
    vec3f_set(gLightingDir, 0, 0, 0);
    memset(gLightingColor, 0xFF, sizeof(gLightingColor));
    memset(gVertexColor, 0xFF, sizeof(gVertexColor));
    memset(gFogColor, 0xFF, sizeof(gFogColor));
    gFogIntensity = 1;
}
