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
#define gsSPCopyLightsPlayerPart(part) \
    gsSPLight(N64_PLAYER_LIGHT(part, 0), 1), \
    gsSPLight(N64_PLAYER_LIGHT(part, 1), 2)
/* Slot 2 * (part + 1) + 1 is a part's directional light, the next its ambient. */
#define gsSPCopyLightEXT(dst, src) \
    gsSPLight(N64_PLAYER_LIGHT(((src) - 3) / 2, ((src) - 3) % 2), dst)
