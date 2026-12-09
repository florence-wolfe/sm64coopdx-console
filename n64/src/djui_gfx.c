/* The console's version of src/pc/djui/djui_gfx.c: DJUI's drawing in Fast3D's commands. coopdx's PC
 * renderer takes extensions of its own there (a texture of any size by its address, clipping by moving
 * UVs); here a texture, or a font glyph's tile of its atlas, is loaded into TMEM as the RDP takes it, and
 * an element is clipped by the RDP's scissor.
 *
 * DJUI's units are its own: at its scale on a 320x240 screen (0.5, djui_gfx_get_scale), two to a pixel,
 * so the normal font's 8x16 glyphs draw at their size. Its elements draw as on PC: a unit quad each, which
 * matrices move and scale. The console's fonts are 4-bit intensity atlases (n64/tools/djui_fonts.py), the
 * glyphs' alpha, whatever format DJUI's font code names: their color is the text's. */
#include <ultra64.h>
#include "sm64.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_gfx.h"
#include "pc/djui/djui_hud_utils.h"
#include "pc/configfile.h"
#include "game/game_init.h"
#include "game/ingame_menu.h"
#include "game/memory.h"
#include "gfx_dimensions.h"

/* Text: the text's color (the environment's, as DJUI sets it), the glyph's alpha (an intensity texel's is
 * its intensity) times the color's; then times the primitive color (djui_hud's tint). */
#define G_CC_DJUI_GLYPH 0, 0, 0, ENVIRONMENT, TEXEL0, 0, ENVIRONMENT, 0

void djui_gfx_displaylist_begin(void) {}

/* The scissor DJUI's elements left, back to the screen's. */
void djui_gfx_displaylist_end(void) {
    gDPPipeSync(gDisplayListHead++);
    gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
}

void gfx_get_dimensions(u32 *width, u32 *height) {
    *width = SCREEN_WIDTH;
    *height = SCREEN_HEIGHT;
}

static const Vtx vertex_djui_menu_rect[] = {
    {{{ 0, -1, 0 }, 0, { 0, 0 }, { 0x96, 0x96, 0x96, 0xff }}},
    {{{ 1, -1, 0 }, 0, { 0, 0 }, { 0x96, 0x96, 0x96, 0xff }}},
    {{{ 1,  0, 0 }, 0, { 0, 0 }, { 0xff, 0xff, 0xff, 0xff }}},
    {{{ 0,  0, 0 }, 0, { 0, 0 }, { 0xff, 0xff, 0xff, 0xff }}},
};

static const Vtx vertex_djui_simple_rect[] = {
    {{{ 0, -1, 0 }, 0, { 0, 0 }, { 0xff, 0xff, 0xff, 0xff }}},
    {{{ 1, -1, 0 }, 0, { 0, 0 }, { 0xff, 0xff, 0xff, 0xff }}},
    {{{ 1,  0, 0 }, 0, { 0, 0 }, { 0xff, 0xff, 0xff, 0xff }}},
    {{{ 0,  0, 0 }, 0, { 0, 0 }, { 0xff, 0xff, 0xff, 0xff }}},
};

/* A rect (and a border's piece) is drawn at its clipped rectangle (DJUI's clip), so with the whole screen's
 * scissor, not what the text or image before it left. */
const Gfx dl_djui_menu_rect[] = {
    gsDPPipeSync(),
    gsDPSetScissor(G_SC_NON_INTERLACE, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT),
    gsSPClearGeometryMode(G_LIGHTING | G_CULL_BOTH),
    gsSPSetGeometryMode(G_SHADE | G_SHADING_SMOOTH),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPSetCombineMode(G_CC_FADE, G_CC_FADE),
    gsDPSetRenderMode(G_RM_XLU_SURF, G_RM_XLU_SURF2),
    gsSPVertex(vertex_djui_menu_rect, 4, 0),
    gsSP2Triangles(0, 1, 2, 0x0, 0, 2, 3, 0x0),
    gsSPEndDisplayList(),
};

const Gfx dl_djui_simple_rect[] = {
    gsDPPipeSync(),
    gsDPSetScissor(G_SC_NON_INTERLACE, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT),
    gsSPClearGeometryMode(G_LIGHTING | G_CULL_BOTH),
    gsSPSetGeometryMode(G_SHADE | G_SHADING_SMOOTH),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPSetCombineMode(G_CC_FADE, G_CC_FADE),
    gsDPSetRenderMode(G_RM_XLU_SURF, G_RM_XLU_SURF2),
    gsSPVertex(vertex_djui_simple_rect, 4, 0),
    gsSP2Triangles(0, 1, 2, 0x0, 0, 2, 3, 0x0),
    gsSPEndDisplayList(),
};

f32 djui_gfx_get_scale(void) {
    switch (configDjuiScale) {
        case 1:  return 0.5f;
        case 2:  return 0.75f;
        case 3:  return 1.0f;
        case 4:  return 1.5f;
        default: return 0.5f; /* auto, as coopdx's comes to on a 240-line screen */
    }
}

/* Loads the texture's part from (x0, y0) to (x1, y1), inclusive, as the render tile, in its coordinates. */
static void load_tile(const Texture *texture, u32 w, u32 h, u8 fmt, u8 siz, u32 x0, u32 y0, u32 x1, u32 y1) {
    switch (siz) {
        case G_IM_SIZ_4b:
            gDPLoadTextureTile_4b(gDisplayListHead++, texture, fmt, w, h, x0, y0, x1, y1, 0, G_TX_CLAMP, G_TX_CLAMP,
                                  G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            break;
        case G_IM_SIZ_8b:
            gDPLoadTextureTile(gDisplayListHead++, texture, fmt, G_IM_SIZ_8b, w, h, x0, y0, x1, y1, 0, G_TX_CLAMP,
                               G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            break;
        case G_IM_SIZ_16b:
            gDPLoadTextureTile(gDisplayListHead++, texture, fmt, G_IM_SIZ_16b, w, h, x0, y0, x1, y1, 0, G_TX_CLAMP,
                               G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            break;
        default:
            gDPLoadTextureTile(gDisplayListHead++, texture, fmt, G_IM_SIZ_32b, w, h, x0, y0, x1, y1, 0, G_TX_CLAMP,
                               G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            break;
    }
}

/* Whether a tile's texels fit TMEM (4 KiB; a 32-bit texture's take all of it, as two halves). */
static bool fits_tmem(u8 siz, u32 tileW, u32 tileH) {
    u32 bits = siz == G_IM_SIZ_4b ? 4 : siz == G_IM_SIZ_8b ? 8 : siz == G_IM_SIZ_16b ? 16 : 32;
    return tileW * tileH * bits / 8 <= 4096;
}

/* A scale by 1/32 (s15.16: the integer parts' 8 words, then the fractions'), for quads that DJUI makes a
 * fraction of its unit wide (a glyph is half a unit), which a vertex's integer position can't be: their
 * vertices are in 1/32 units inside it. Constant, so loaded as it is. */
static const Mtx_Fixed sTileUnits = { .m = {
    { 0x00000000, 0x00000000, 0x00000000, 0x00000000 },
    { 0x00000000, 0x00010000, 0x00000000, 0x00000001 },
    { 0x08000000, 0x00000000, 0x00000800, 0x00000000 },
    { 0x00000000, 0x00000000, 0x00000000, 0x00000000 },
} };

/* A quad of the unit square's height and `aspect` wide, textured with the tile from (x0, y0), tileW by
 * tileH texels, in the loaded tile's coordinates (s10.5). */
static void tile_quad(f32 aspect, u32 x0, u32 y0, u32 tileW, u32 tileH) {
    Vtx *vtx = alloc_display_list(sizeof(Vtx) * 4);
    if (vtx == NULL) { return; }
    s16 s0 = x0 << 5, s1 = (x0 + tileW) << 5, t0 = y0 << 5, t1 = (y0 + tileH) << 5;
    s16 right = aspect * 32.0f + 0.5f;
    vtx[0] = (Vtx) {{{ 0,     -32, 0 }, 0, { s0, t1 }, { 0xff, 0xff, 0xff, 0xff }}};
    vtx[1] = (Vtx) {{{ right, -32, 0 }, 0, { s1, t1 }, { 0xff, 0xff, 0xff, 0xff }}};
    vtx[2] = (Vtx) {{{ right,   0, 0 }, 0, { s1, t0 }, { 0xff, 0xff, 0xff, 0xff }}};
    vtx[3] = (Vtx) {{{ 0,       0, 0 }, 0, { s0, t0 }, { 0xff, 0xff, 0xff, 0xff }}};
    gSPMatrixFixed(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(&sTileUnits), G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
    gSPVertex(gDisplayListHead++, vtx, 4, 0);
    gSP2Triangles(gDisplayListHead++, 0, 1, 2, 0x0, 0, 2, 3, 0x0);
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
}

static void image_begin(bool filter, bool font) {
    gDPPipeSync(gDisplayListHead++);
    gSPClearGeometryMode(gDisplayListHead++, G_LIGHTING | G_CULL_BOTH);
    gDPSetCycleType(gDisplayListHead++, G_CYC_2CYCLE);
    if (font) {
        gDPSetCombineMode(gDisplayListHead++, G_CC_DJUI_GLYPH, G_CC_MODULATERGBA_PRIM2);
    } else {
        gDPSetCombineMode(gDisplayListHead++, G_CC_FADEA, G_CC_MODULATERGBA_PRIM2);
    }
    gDPSetRenderMode(gDisplayListHead++, G_RM_PASS, G_RM_XLU_SURF2);
    gDPSetTextureFilter(gDisplayListHead++, filter ? G_TF_BILERP : G_TF_POINT);
    gSPTexture(gDisplayListHead++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
}

static void image_end(void) {
    gDPPipeSync(gDisplayListHead++);
    gSPTexture(gDisplayListHead++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_OFF);
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
    gDPSetCombineMode(gDisplayListHead++, G_CC_SHADE, G_CC_SHADE);
    gDPSetTextureFilter(gDisplayListHead++, G_TF_BILERP);
    gSPSetGeometryMode(gDisplayListHead++, G_LIGHTING | G_CULL_BACK);
}

void djui_gfx_render_texture(const Texture *texture, u32 w, u32 h, u8 fmt, u8 siz, bool filter) {
    djui_gfx_render_texture_tile(texture, w, h, fmt, siz, 0, 0, w, h, filter);
}

void djui_gfx_render_texture_tile(const Texture *texture, u32 w, u32 h, u8 fmt, u8 siz, u32 tileX, u32 tileY, u32 tileW,
                                  u32 tileH, bool filter) {
    if (texture == NULL || tileW == 0 || tileH == 0 || !fits_tmem(siz, tileW, tileH)) { return; }
    image_begin(filter, false);
    load_tile(texture, w, h, fmt, siz, tileX, tileY, tileX + tileW - 1, tileY + tileH - 1);
    tile_quad((f32) tileW / tileH, tileX, tileY, tileW, tileH);
    image_end();
}

/* Fonts drawn a whole glyph at a time (the HUD's, its own textures): as their textures are. */
void djui_gfx_render_texture_font_begin(void) {
    image_begin(djui_hud_get_filter(), false);
}

void djui_gfx_render_texture_font(const Texture *texture, u32 w, u32 h, u8 fmt, u8 siz) {
    if (texture == NULL || !fits_tmem(siz, w, h)) { return; }
    load_tile(texture, w, h, fmt, siz, 0, 0, w - 1, h - 1);
    tile_quad(1.0f, 0, 0, w, h);
}

void djui_gfx_render_texture_font_end(void) {
    image_end();
}

/* Fonts drawn a tile of an atlas at a time: the console's 4-bit intensity atlases. */
void djui_gfx_render_texture_tile_font_begin(void) {
    image_begin(false, true);
}

void djui_gfx_render_texture_tile_font(const Texture *texture, u32 w, u32 h, UNUSED u8 fmt, UNUSED u8 siz, u32 tileX,
                                       u32 tileY, u32 tileW, u32 tileH) {
    if (texture == NULL || tileW == 0 || tileH == 0) { return; }
    load_tile(texture, w, h, G_IM_FMT_I, G_IM_SIZ_4b, tileX, tileY, tileX + tileW - 1, tileY + tileH - 1);
    tile_quad((f32) tileW / tileH, tileX, tileY, tileW, tileH);
}

void djui_gfx_render_texture_tile_font_end(void) {
    image_end();
}

/* DJUI's units to the ortho matrix's (create_dl_ortho_matrix: pixels, from the bottom left). */
void djui_gfx_position_translate(f32 *x, f32 *y) {
    *x = GFX_DIMENSIONS_FROM_LEFT_EDGE(0) + *x * djui_gfx_get_scale();
    *y = SCREEN_HEIGHT - *y * djui_gfx_get_scale();
}

void djui_gfx_scale_translate(f32 *width, f32 *height) {
    *width = *width * djui_gfx_get_scale();
    *height = *height * djui_gfx_get_scale();
}

void djui_gfx_size_translate(f32 *size) {
    *size = *size * djui_gfx_get_scale();
}

/* true if the element (dX, dY, dW, dH, in DJUI's units) is outside its clip rectangle; otherwise the
 * scissor is that rectangle, in pixels. */
bool djui_gfx_add_clipping_specific(struct DjuiBase *base, f32 dX, f32 dY, f32 dW, f32 dH) {
    struct DjuiBaseRect *clip = &base->clip;
    f32 clipX2 = clip->x + clip->width;
    f32 clipY2 = clip->y + clip->height;
    if (dX + dW < clip->x || dX > clipX2 || dY + dH < clip->y || dY > clipY2) { return true; }

    f32 scale = djui_gfx_get_scale();
    f32 left = GFX_DIMENSIONS_FROM_LEFT_EDGE(0);
    s32 x0 = left + clip->x * scale, y0 = clip->y * scale;
    s32 x1 = left + clipX2 * scale + 0.999f, y1 = clipY2 * scale + 0.999f;
    if (x0 < 0) { x0 = 0; }
    if (y0 < 0) { y0 = 0; }
    if (x1 > SCREEN_WIDTH) { x1 = SCREEN_WIDTH; }
    if (y1 > SCREEN_HEIGHT) { y1 = SCREEN_HEIGHT; }
    if (x1 <= x0 || y1 <= y0) { return true; }
    gDPPipeSync(gDisplayListHead++);
    gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, x0, y0, x1, y1);
    return false;
}

bool djui_gfx_add_clipping(struct DjuiBase *base) {
    struct DjuiBaseRect *comp = &base->comp;
    return djui_gfx_add_clipping_specific(base, comp->x, comp->y, comp->width, comp->height);
}
