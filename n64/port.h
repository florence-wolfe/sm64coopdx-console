/* Included first in every console-built game file (n64/Makefile): what the console build defines
 * in place of coopdx's PC-only pieces. */
#pragma once

/* coopdx's display list extensions (include/PR/gbi.h, F3DEX2E only) copy a player part's lights from
 * light slots 3-18, which its PC renderer fills per player. Fast3D has neither those slots nor a
 * copy command: the part's lights are loaded from a table of Lights1 (24 bytes: the ambient light,
 * then the directional one) that segment N64_PLAYER_LIGHTS_SEGMENT points to while that player is
 * drawn (geo_mario_create_player_colors_dl in src/game/mario_misc.c). Segment 0x0F holds only geo
 * layouts on the CPU side, which the RSP never reads. */
#define N64_PLAYER_LIGHTS_SEGMENT 0x0F
#define N64_PLAYER_LIGHT(part, ambient) \
    ((N64_PLAYER_LIGHTS_SEGMENT << 24) + (part) * 24 + ((ambient) ? 0 : 8))
/* Each sets the light count too, as vanilla's gsSPSetLights1 did where coopdx's models copy lights:
 * otherwise the parts take the count, and so which slot is the ambient light, from whatever was drawn
 * before them (a stale green from the grass). */
#ifdef N64_F3DEX3 /* whose Lights1 is the directional light, then the ambient one */
#undef N64_PLAYER_LIGHT
#define N64_PLAYER_LIGHT(part, ambient) \
    ((N64_PLAYER_LIGHTS_SEGMENT << 24) + (part) * 24 + ((ambient) ? 16 : 0))
#define gsSPCopyLightsPlayerPart(part) /* its gsSPLight sets the count (n64/override/PR/gbi.h) */ \
    gsSPLight(N64_PLAYER_LIGHT(part, 0), 1), \
    gsSPLight(N64_PLAYER_LIGHT(part, 1), 2)
#else
#define gsSPCopyLightsPlayerPart(part) \
    gsSPNumLights(NUMLIGHTS_1), \
    gsSPLight(N64_PLAYER_LIGHT(part, 0), 1), \
    gsSPLight(N64_PLAYER_LIGHT(part, 1), 2)
#endif
/* The blender's first cycle passing the color through (G_RM_PASS's), for display lists that switch to
 * two-cycle mode in a layer whose render mode is set for one cycle (n64/tools/rdp_models.py): the
 * layer's mode in both cycles would blend with the frame buffer twice. The fields of G_RM_*'s first
 * cycle are 2 bits at 30, 26, 22 and 18. */
/* The first command of a display list that sets that (n64/tools/rdp_models.py marks it, and a list that
 * calls one): a no-op to the RSP, after which the master list sets the layer's render mode again
 * (src/game/rendering_graph_node.c). */
#define N64_BLENDER_CHANGED_MARK 0x424C4E44 /* "BLND" */
#define gsSPMarkBlenderChanged() {{ _SHIFTL(G_SPNOOP, 24, 8), N64_BLENDER_CHANGED_MARK }}
/* How far from its origin a mod's list's triangles reach, if some are so long or so far that the RSP hasn't the bits for
 * where the camera has their corners, in that no-op or one of its own (netplay/app/src/convert/model.rs's reaches); else 0.
 * The master list has its matrix smaller then. */
#define N64_LIST_REACH(list) (_SHIFTR((list)->words.w0, 24, 8) == G_SPNOOP ? _SHIFTR((list)->words.w0, 0, 24) : 0)
#define gsDPSetBlenderPassFirstCycle() \
    gsSPSetOtherMode(G_SETOTHERMODE_L, 30, 2, G_BL_CLR_IN << 30), \
    gsSPSetOtherMode(G_SETOTHERMODE_L, 26, 2, G_BL_0 << 26), \
    gsSPSetOtherMode(G_SETOTHERMODE_L, 22, 2, G_BL_CLR_IN << 22), \
    gsSPSetOtherMode(G_SETOTHERMODE_L, 18, 2, G_BL_1 << 18)

/* The texture as it is, as G_CC_DECALRGBA and G_CC_DECALRGB have it, but for the color that a mod gives the world's light, or its
 * vertices (n64/src/tint.c): the texel times 1 less a constant that nothing else has a use for, the chroma key's scale or center, 0 with
 * none. For vanilla's display lists that coopdx's light and vertex colors reach (n64/tools/vanilla_dls.py). */
#define G_CC_DECALRGBA_LIGHT  0, TEXEL0, SCALE, TEXEL0, 0, 0, 0, TEXEL0
#define G_CC_DECALRGB_LIGHT   0, TEXEL0, SCALE, TEXEL0, 0, 0, 0, SHADE
#define G_CC_DECALRGBA_VERTEX 0, CENTER, TEXEL0, TEXEL0, 0, 0, 0, TEXEL0
#define G_CC_DECALRGB_VERTEX  0, CENTER, TEXEL0, TEXEL0, 0, 0, 0, SHADE

/* The layer's render mode again, in one cycle: a display list that segment N64_LAYER_MODE_SEGMENT points to while a
 * layer's lists are drawn (src/game/rendering_graph_node.c's master list), which a converted model calls after
 * triangles it drew in two-cycle mode (n64/tools/dynos_to_c.py), so its next materials blend as the layer does. */
#define N64_LAYER_MODE_SEGMENT 0x0D
#define gsSPN64LayerMode() gsSPDisplayList(N64_LAYER_MODE_SEGMENT << 24)

/* A player's color for the primitive or environment color, its alpha the material's (primitive) or the player's
 * (environment: the vanish cap's), where coopdx's models copy a part's color (gsSPCopyPlayerPartToColor) or set the
 * environment's but its alpha (gsDPSetEnvRGB), which the RDP can't: a list of segment N64_PLAYER_COLORS_SEGMENT,
 * which points to those of the player drawn, made with its lights (src/game/mario_misc.c) from its model's table
 * (n64/tools/dynos_to_c.py's n64_color_sites). */
#define N64_PLAYER_COLORS_SEGMENT 0x0E
#define gsSPN64PlayerColor(i) gsSPDisplayList((N64_PLAYER_COLORS_SEGMENT << 24) + (i) * 2 * sizeof(Gfx))

/* Slot 2 * (part + 1) + 1 is a part's directional light, the next its ambient. */
#define gsSPCopyLightEXT(dst, src) \
    gsSPNumLights(NUMLIGHTS_1), \
    gsSPLight(N64_PLAYER_LIGHT(((src) - 3) / 2, ((src) - 3) % 2), dst)
