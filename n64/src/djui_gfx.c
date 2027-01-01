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
#include "pc/djui/djui_unicode.h"
#include "pc/configfile.h"
#include "game/game_init.h"
#include "game/ingame_menu.h"
#include "game/memory.h"
#include "gfx_dimensions.h"
#include "laotmod.h"
#include "mod_assets.h"
#include "hud_kept.h"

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

/* djui_hud's rect of alpha 255, nothing under it to show (djui_hud_utils.c): opaque, not blended. As the rect
 * above, an alpha of 255 is the combiner's 254 (shade times environment), and the blender dithered that much of
 * what's under it into the 16-bit frame buffer: Hide & Seek's starting seeker saw the hiders' ghosts. */
const Gfx dl_djui_simple_rect_opaque[] = {
    gsDPPipeSync(),
    gsDPSetScissor(G_SC_NON_INTERLACE, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT),
    gsSPClearGeometryMode(G_LIGHTING | G_CULL_BOTH),
    gsSPSetGeometryMode(G_SHADE | G_SHADING_SMOOTH),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPSetCombineMode(G_CC_FADE, G_CC_FADE),
    gsDPSetRenderMode(G_RM_OPA_SURF, G_RM_OPA_SURF2),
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

/* `glyph`: its texels are an alpha; `text`: times the primitive color (djui_hud's tint), which an image isn't: it's what the last
 * text's was, or what was drawn before the HUD left */
static void image_begin(bool filter, bool glyph, bool text) {
    gDPPipeSync(gDisplayListHead++);
    gSPClearGeometryMode(gDisplayListHead++, G_LIGHTING | G_CULL_BOTH);
    gDPSetCycleType(gDisplayListHead++, text ? G_CYC_2CYCLE : G_CYC_1CYCLE);
    if (text) {
        if (glyph) {
            gDPSetCombineMode(gDisplayListHead++, G_CC_DJUI_GLYPH, G_CC_MODULATERGBA_PRIM2);
        } else {
            gDPSetCombineMode(gDisplayListHead++, G_CC_FADEA, G_CC_MODULATERGBA_PRIM2);
        }
        gDPSetRenderMode(gDisplayListHead++, G_RM_PASS, G_RM_XLU_SURF2);
    } else {
        if (glyph) {
            gDPSetCombineMode(gDisplayListHead++, G_CC_DJUI_GLYPH, G_CC_DJUI_GLYPH);
        } else {
            gDPSetCombineMode(gDisplayListHead++, G_CC_FADEA, G_CC_FADEA);
        }
        gDPSetRenderMode(gDisplayListHead++, G_RM_XLU_SURF, G_RM_XLU_SURF2);
    }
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

/* A scale by 1/64, as sTileUnits': a mod's texture's cells' edges, across its quad. No finer: times the projection's 2/320,
 * 1/1024 of 4 pixels is a unit and a half of the RSP's matrices' last bit, and they were 2.5 wide. */
static const Mtx_Fixed sCellUnits = { .m = {
    { 0x00000000, 0x00000000, 0x00000000, 0x00000000 },
    { 0x00000000, 0x00010000, 0x00000000, 0x00000001 },
    { 0x04000000, 0x00000000, 0x00000400, 0x00000000 },
    { 0x00000000, 0x00000000, 0x00000000, 0x00000000 },
} };

/* The part from (x, y), w by h, of a mod's texture (n64/src/mod_assets.c), in the texels its mod knows it by: a quad for
 * each cell it's in, over the unit square's height and `aspect` of its width. */
static void mod_texture_tile(const struct laot_Texture *t, u32 x, u32 y, u32 w, u32 h, f32 aspect, bool filter) {
    /* in the texels it has here */
    f32 toX = (f32) t->w / t->width, toY = (f32) t->h / t->height;
    f32 left = x * toX, top = y * toY, right = MIN((x + w) * toX, t->w), bottom = MIN((y + h) * toY, t->h);
    f32 across = 64.0f * aspect / (w * toX), down = 64.0f / (h * toY); /* the quad's units a texel */
    u32 columns = (t->w + t->cell_w - 1) / t->cell_w;
    bool picture = t->kind == LAOT_PICTURE || t->kind == LAOT_GAME;
    if (left >= right || top >= bottom) { return; }
    image_begin(filter || t->w < t->width, !picture, false);
    if (t->kind == LAOT_PICTURE) {
        const u8 *palette = n64_mod_texture_cell(t, N64_PALETTE);
        if (palette == NULL) { goto end; }
        gDPSetTextureLUT(gDisplayListHead++, G_TT_RGBA16);
        gDPLoadTLUT_pal256(gDisplayListHead++, palette);
    }
    gSPMatrixFixed(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(&sCellUnits), G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
    for (u32 row = top / t->cell_h; row * t->cell_h < bottom; row++) {
        for (u32 column = left / t->cell_w; column * t->cell_w < right; column++) {
            const u8 *cell = n64_mod_texture_cell(t, row * columns + column);
            Vtx *vtx = cell != NULL ? alloc_display_list(sizeof(Vtx) * 4) : NULL;
            if (vtx == NULL) { continue; }
            if (t->kind == LAOT_MASK4) {
                gDPLoadTextureBlock_4b(gDisplayListHead++, cell, G_IM_FMT_I, t->cell_w, t->cell_h, 0, G_TX_CLAMP, G_TX_CLAMP,
                                       G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            } else if (t->kind == LAOT_GAME) {
                gDPLoadTextureBlock(gDisplayListHead++, cell, G_IM_FMT_RGBA, G_IM_SIZ_16b, t->cell_w, t->cell_h, 0,
                                    G_TX_CLAMP, G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            } else {
                gDPLoadTextureBlock(gDisplayListHead++, cell, picture ? G_IM_FMT_CI : G_IM_FMT_I, G_IM_SIZ_8b, t->cell_w,
                                    t->cell_h, 0, G_TX_CLAMP, G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            }
            f32 cx = column * t->cell_w, cy = row * t->cell_h;
            f32 x0 = MAX(left, cx), y0 = MAX(top, cy), x1 = MIN(right, cx + t->cell_w), y1 = MIN(bottom, cy + t->cell_h);
            s16 l = (x0 - left) * across + 0.5f, r = (x1 - left) * across + 0.5f;
            s16 u = -((y0 - top) * down + 0.5f), d = -((y1 - top) * down + 0.5f);
            s16 s0 = (x0 - cx) * 32, s1 = (x1 - cx) * 32, t0 = (y0 - cy) * 32, t1 = (y1 - cy) * 32;
            vtx[0] = (Vtx) {{{ l, d, 0 }, 0, { s0, t1 }, { 0xff, 0xff, 0xff, 0xff }}};
            vtx[1] = (Vtx) {{{ r, d, 0 }, 0, { s1, t1 }, { 0xff, 0xff, 0xff, 0xff }}};
            vtx[2] = (Vtx) {{{ r, u, 0 }, 0, { s1, t0 }, { 0xff, 0xff, 0xff, 0xff }}};
            vtx[3] = (Vtx) {{{ l, u, 0 }, 0, { s0, t0 }, { 0xff, 0xff, 0xff, 0xff }}};
            gSPVertex(gDisplayListHead++, vtx, 4, 0);
            gSP2Triangles(gDisplayListHead++, 0, 1, 2, 0x0, 0, 2, 3, 0x0);
        }
    }
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
    if (t->kind == LAOT_PICTURE) {
        gDPPipeSync(gDisplayListHead++);
        gDPSetTextureLUT(gDisplayListHead++, G_TT_NONE);
    }
end:
    image_end();
}

static void render_part(const Texture *texture, u32 w, u32 h, u8 fmt, u8 siz, u32 tileX, u32 tileY, u32 tileW, u32 tileH,
                        f32 aspect, bool filter) {
    if (n64_is_mod_texture(texture)) {
        if (tileW != 0 && tileH != 0) { mod_texture_tile((const void *) texture, tileX, tileY, tileW, tileH, aspect, filter); }
        return;
    }
    if (texture == NULL || tileW == 0 || tileH == 0 || !fits_tmem(siz, tileW, tileH)) { return; }
    image_begin(filter, false, false);
    load_tile(texture, w, h, fmt, siz, tileX, tileY, tileX + tileW - 1, tileY + tileH - 1);
    tile_quad(aspect, tileX, tileY, tileW, tileH);
    image_end();
}

/* A whole texture is over the unit square whatever its shape, its size in the matrix that scales it; a part of one is as
 * wide as its own shape has it (both as coopdx's). */
void djui_gfx_render_texture(const Texture *texture, u32 w, u32 h, u8 fmt, u8 siz, bool filter) {
    render_part(texture, w, h, fmt, siz, 0, 0, w, h, 1.0f, filter);
}

void djui_gfx_render_texture_tile(const Texture *texture, u32 w, u32 h, u8 fmt, u8 siz, u32 tileX, u32 tileY, u32 tileW,
                                  u32 tileH, bool filter) {
    render_part(texture, w, h, fmt, siz, tileX, tileY, tileW, tileH, tileH != 0 ? (f32) tileW / tileH : 1.0f, filter);
}

/* Fonts drawn a whole glyph at a time (the HUD's, its own textures): as their textures are. */
void djui_gfx_render_texture_font_begin(void) {
    image_begin(djui_hud_get_filter(), false, true);
}

void djui_gfx_render_texture_font(const Texture *texture, u32 w, u32 h, u8 fmt, u8 siz) {
    if (texture == NULL || !fits_tmem(siz, w, h)) { return; }
    load_tile(texture, w, h, fmt, siz, 0, 0, w - 1, h - 1);
    tile_quad(1.0f, 0, 0, w, h);
}

void djui_gfx_render_texture_font_end(void) {
    image_end();
}

static void glyph_rect(f32 x, f32 y, f32 w, f32 h, s32 step, u32 s0, u32 t0);

/* djui_hud_print_text's glyphs (src/pc/djui/djui_hud_utils.c), and DJUI's own texts' (djui_text.c), from n64_djui_pen_begin to n64_djui_pen_end: each
 * with its top left at the pen, `unit` pixels a unit, not a quad that matrices move and scale. Those took a mod's HUD of a
 * few lines 2 ms of a frame. The atlases' fonts only (point sampled). */
static struct {
    bool on, prim;  /* prim: its color is the primitive's (djui_hud's), not the environment's (DJUI's own) */
    u32 color, set; /* that, and what the RDP was last told */
    f32 x, y, unit;
    const Texture *loaded; /* the tile loaded last since it began */
    u32 s, t;
} sPen;

static void set_color(u32 color) {
    if (color == sPen.set) { return; }
    sPen.set = color;
    gDPPipeSync(gDisplayListHead++);
    if (sPen.prim) {
        gDPSetPrimColor(gDisplayListHead++, 0, 0, color >> 24, color >> 16 & 0xFF, color >> 8 & 0xFF, color & 0xFF);
    } else {
        gDPSetEnvColor(gDisplayListHead++, color >> 24, color >> 16 & 0xFF, color >> 8 & 0xFF, color & 0xFF);
    }
}

/* What the pen draws in from now on. FALSE if it isn't on: the caller tells the RDP. */
bool n64_djui_pen_color(bool prim, u8 r, u8 g, u8 b, u8 a) {
    sPen.color = r << 24 | g << 16 | b << 8 | a;
    if (!sPen.on) { sPen.prim = prim, sPen.set = sPen.color; }
    return sPen.on;
}

/* A line of a text that stays as it is, is one texture. The RDP takes close to a microsecond for each row of a rectangle, however
 * narrow (n64/src/rdp_try.c), so each letter of 8 pixels by 16 took what all of its line does so, and a popup's were 40, its
 * shadow's with them. So the letters that are drawn a texel a pixel are only noted as the pen goes, those of a row and a color
 * together; then each such line's are put beside each other in the frame's memory, loaded at once and drawn as one rectangle. The
 * CPU takes twice as long for that as for a rectangle a letter, so it's done for what's kept as a list then (gN64HudStays), once. */
#define LINES 4   /* at a time: a popup's shadow, and its letters in three colors */
#define GLYPHS 64 /* of one */
static struct Line {
    u32 color;
    s16 y, rows;
    u16 stride, count; /* the bytes from a row of its glyphs' texels to the next */
    struct { const u8 *texels; s32 x; } glyphs[GLYPHS]; /* each 8 texels wide */
} sLines[LINES];
static u32 sLineCount;

static bool row_empty(const struct Line *l, s32 row) {
    for (u32 i = 0; i < l->count; i++) {
        if (*(const u32 *) (l->glyphs[i].texels + row * l->stride) != 0) { return false; }
    }
    return true;
}

static void lines_draw(void) {
    if (sLineCount == 0) { return; }
    for (struct Line *l = sLines; l != &sLines[sLineCount]; l++) {
        s32 top = 0, rows = l->rows, left = l->glyphs[0].x, width = l->glyphs[l->count - 1].x + 8 - left;
        while (rows != 0 && row_empty(l, rows - 1)) { rows--; }
        while (rows != 0 && row_empty(l, top)) { top++, rows--; }
        if (rows == 0) { continue; }
        u32 words = (width + 15) / 16 * 2; /* a row's: 8 texels each, two to one of TMEM's */
        u32 *texture = alloc_display_list(words * rows * sizeof(u32));
        for (u32 i = 0; i < l->count; i++) {
            const u8 *from = l->glyphs[i].texels + top * l->stride;
            u32 x = l->glyphs[i].x - left, word = x / 8, shift = x % 8 * 4, *to = texture;
            for (s32 row = 0; row < rows; row++, from += l->stride, to += words) {
                u32 texels = *(const u32 *) from, odd = row & 1; /* TMEM has an odd row's words the other way round */
                if (texels == 0) { continue; }
                to[word ^ odd] |= texels >> shift;
                if (shift != 0) { to[(word + 1) ^ odd] |= texels << (32 - shift); }
            }
        }
        set_color(l->color);
        gDPLoadTextureBlock_4bS(gDisplayListHead++, texture, G_IM_FMT_I, words * 8, rows, 0, G_TX_CLAMP, G_TX_CLAMP,
                                G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
        glyph_rect(left, l->y + top, width, rows, 1 << 10, 0, 0);
    }
    sLineCount = 0;
    sPen.loaded = NULL;
}

/* 8 texels a row noted, from `texels` on, with their top left at (x, y) */
static void line_add(const u8 *texels, u32 stride, s32 x, s32 y, s32 rows) {
    if (x <= -8 || x >= SCREEN_WIDTH || y <= -rows || y >= SCREEN_HEIGHT) { return; }
    struct Line *l = sLines;
    while (l != &sLines[sLineCount] && (l->color != sPen.color || l->y != y || l->rows != rows || l->stride != stride)) { l++; }
    if (l == &sLines[LINES] || (l != &sLines[sLineCount] && (l->count == GLYPHS || x < l->glyphs[l->count - 1].x
                                                            || (x + 8 - l->glyphs[0].x + 15) / 16 * rows > 512))) { /* (TMEM's 512 words) */
        lines_draw();
        l = sLines;
    }
    if (l == &sLines[sLineCount]) {
        l->color = sPen.color, l->y = y, l->rows = rows, l->stride = stride, l->count = 0;
        sLineCount++;
    }
    l->glyphs[l->count].texels = texels;
    l->glyphs[l->count++].x = x;
}

/* All that's noted is drawn, and the RDP told the pen's last color */
static void lines_end(void) {
    if (!sPen.on) { return; }
    lines_draw();
    set_color(sPen.color);
}

void n64_djui_pen_begin(f32 unit) {
    sPen.on = true;
    sPen.unit = unit;
    sPen.loaded = NULL;
    gDPSetTexturePersp(gDisplayListHead++, G_TP_NONE);
}

void n64_djui_pen_move(f32 x, f32 y) {
    sPen.x = x;
    sPen.y = y;
}

/* after the font's render_end, its pipe sync */
void n64_djui_pen_end(void) {
    sPen.on = false;
    gDPSetTexturePersp(gDisplayListHead++, G_TP_PERSP);
}

/* Fonts drawn a tile of an atlas at a time: the console's 4-bit intensity atlases. */
void djui_gfx_render_texture_tile_font_begin(void) {
    image_begin(false, true, true);
}

void djui_gfx_render_texture_tile_font(const Texture *texture, u32 w, u32 h, UNUSED u8 fmt, UNUSED u8 siz, u32 tileX,
                                       u32 tileY, u32 tileW, u32 tileH) {
    if (texture == NULL || tileW == 0 || tileH == 0) { return; }
    if (sPen.on) {
        s32 x = sPen.x * 4, y = sPen.y * 4; /* as glyph_rect has them. On part of a pixel, it's the next one that a rectangle begins with */
        if (gN64HudStays && (s32) (tileH * 1024 / sPen.unit) == 1 << 10 && (y & 3) == 0) {
            const u8 *texels = texture + (tileY * w + tileX) / 2;
            for (u32 i = 0; i < tileW; i += 8) { line_add(texels + i / 2, w / 2, ((x + 3) >> 2) + i, y >> 2, tileH); }
            return;
        }
        lines_end(); /* what's before it, first */
    }
    if (!sPen.on || sPen.loaded != texture || sPen.s != tileX || sPen.t != tileY) {
        load_tile(texture, w, h, G_IM_FMT_I, G_IM_SIZ_4b, tileX, tileY, tileX + tileW - 1, tileY + tileH - 1);
        sPen.loaded = texture, sPen.s = tileX, sPen.t = tileY;
    }
    if (sPen.on) {
        glyph_rect(sPen.x, sPen.y, sPen.unit * tileW / tileH, sPen.unit, tileH * 1024 / sPen.unit, tileX, tileY);
        return;
    }
    tile_quad((f32) tileW / tileH, tileX, tileY, tileW, tileH);
}

void djui_gfx_render_texture_tile_font_end(void) {
    lines_end();
    image_end();
}

/* A nametag's color: the text's, times the outline's darkness for its outline (as djui_hud_set_color's
 * tint does it), with the tag's alpha. */
static void nametag_color(const struct DjuiColor *color, u8 shade, u8 alpha) {
    gDPSetPrimColor(gDisplayListHead++, 0, 0, color->r * shade / 255, color->g * shade / 255, color->b * shade / 255,
                    color->a * alpha / 255);
}

/* A glyph of the loaded tile (its texels from s0, t0) as a texture rectangle with its top left at (x, y),
 * w by h pixels, step texels a pixel (s5.10); what's off the screen's top or left left out. */
static void glyph_rect(f32 x, f32 y, f32 w, f32 h, s32 step, u32 s0, u32 t0) {
    s32 xl = x * 4, yl = y * 4, xh = (x + w) * 4, yh = (y + h) * 4;
    if (xh <= 0 || yh <= 0 || xl >= SCREEN_WIDTH * 4 || yl >= SCREEN_HEIGHT * 4) { return; }
    s32 s = s0 << 5, t = t0 << 5;
    if (xl < 0) { s += (-xl * step) >> 7; xl = 0; } /* 10.2 times 5.10, to 10.5 */
    if (yl < 0) { t += (-yl * step) >> 7; yl = 0; }
    if (xh > SCREEN_WIDTH * 4) { xh = SCREEN_WIDTH * 4; }
    if (yh > SCREEN_HEIGHT * 4) { yh = SCREEN_HEIGHT * 4; }
    gSPTextureRectangle(gDisplayListHead++, xl, yl, xh, yh, G_TX_RENDERTILE, s, t, step, step);
}

/* The console's small fonts (n64/small_font.txt and n64/small_font_bold.txt) */
#define SMALL_ACROSS 32 /* glyphs a row of the atlas */
#define SMALL_ROWS 3
#define SMALL_CELL 8
static const struct SmallFont {
    u8 atlas[SMALL_ACROSS * SMALL_ROWS * SMALL_CELL * SMALL_CELL / 2];
    u8 widths['~' - '!' + 1];
    u8 above; /* its rows over the baseline */
} ALIGNED8 sSmallFonts[] = {
#include "n64gen/small_fonts.inc.c"
};

/* their glyph for the character at `c` */
static u32 small_glyph(char *c) {
    char base = (u8) *c < 0x80 ? *c : djui_unicode_get_base_char(c);
    return base > ' ' && base <= '~' ? base - '!' : '?' - '!';
}

/* The pixels from the character at `c` to the next: a space's as wide as `font` has it at `unit` pixels, as a mod may place
 * what's after it by that */
static f32 small_advance(const struct SmallFont *small, char *c, const struct DjuiFont *font, f32 unit) {
    if (small == NULL) { return font->char_width(*c == '\t' ? " " : c) * 16.0f; }
    return *c == ' ' || *c == '\t' ? (s32) (font->char_width(" ") * unit + 0.5f) : small->widths[small_glyph(c)] + 1;
}

/* djui_hud_print_text's text where `font`'s glyphs (16 texels high) would be smaller than they are: a mod's HUD is made for a
 * PC's screen, and a letter of four pixels by eight lost half its strokes. It's in one of the small fonts instead, a texel a
 * pixel, with its top left at (left, top) and its baseline where theirs is; or if they'd be nearly as big as they are (a menu's
 * line of 14 pixels), in its own font, as big. It may be wider than what's asked for, by which
 * the mod places it and what's around it: more of that goes to its left the nearer it is to the screen's right, so what's at
 * an edge stays there and what's in the middle does too. A piece printed where another ended (text of several colors) goes
 * on from where that one did. */
#define NEARLY 14.0f
struct N64TextEnd gN64TextEnd; /* the last one's */
/* where it goes on from, printed at (left, top); INT32_MIN: from nothing's end */
s32 n64_djui_goes_on(f32 left, f32 top) {
    f32 after = left - gN64TextEnd.asked;
    return top == gN64TextEnd.top && after > -1.0f && after < 1.0f ? gN64TextEnd.x : INT32_MIN;
}
void n64_djui_small_text(const char *text, f32 left, f32 top, f32 unit, const struct DjuiFont *font, const struct DjuiColor *textColor) {
    const struct SmallFont *small = unit < NEARLY ? &sSmallFonts[unit >= 12.0f] : NULL; /* NULL: its own */
    const char *end = text + strlen(text);
    struct DjuiColor color = *textColor;
    f32 asked = 0, width = 0;
    for (char *c = (char *) text; *c != '\0' && *c != '\n';) { /* its first line's */
        if (djui_text_parse_color(c, end, false, NULL, &c, NULL)) { continue; }
        if (*c == '\t' || djui_text_is_printable(c)) {
            width += small_advance(small, c, font, unit);
            asked += font->char_width(*c == '\t' ? " " : c) * unit;
        }
        c = djui_unicode_next_char(c);
    }
    f32 room = SCREEN_WIDTH - 2 * gN64HudHidden - asked;
    f32 share = room > 0.0f ? (left - gN64HudHidden) / room : 0.0f; /* of the screen's free width, what's on its left */
    s32 from = n64_djui_goes_on(left, top);
    if (from == INT32_MIN) { from = left - (width - asked) * MAX(0.0f, MIN(share, 1.0f)) + 0.5f; }
    f32 x = from;
    s32 y = top + unit * 0.75f + 0.5f - (small != NULL ? small->above : 12);
    gN64TextEnd.asked = left + asked;
    gN64TextEnd.top = top;

    image_begin(false, true, true);
    gDPSetPrimColor(gDisplayListHead++, 0, 0, color.r, color.g, color.b, color.a);
    n64_djui_pen_color(true, color.r, color.g, color.b, color.a);
    n64_djui_pen_begin(16.0f);
    if (small != NULL && !gN64HudStays) {
        gDPLoadTextureBlock_4b(gDisplayListHead++, small->atlas, G_IM_FMT_I, SMALL_ACROSS * SMALL_CELL, SMALL_ROWS * SMALL_CELL, 0,
                               G_TX_CLAMP, G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
    }
    for (char *c = (char *) text; *c != '\0';) {
        if (djui_text_parse_color(c, end, false, textColor, &c, &color)) {
            n64_djui_pen_color(true, color.r, color.g, color.b, color.a);
            if (!gN64HudStays) { set_color(sPen.color); }
            continue;
        }
        if (*c == '\n') {
            x = from;
            y += MAX(font->lineHeight * unit, small != NULL ? small->above + 2 : 0);
        } else if (*c == '\t' || djui_text_is_printable(c)) {
            if (small == NULL && *c != '\t') {
                n64_djui_pen_move(x, y);
                font->render_char(c);
            } else if (*c != ' ' && *c != '\t') {
                u32 glyph = small_glyph(c), s = glyph % SMALL_ACROSS * SMALL_CELL, t = glyph / SMALL_ACROSS * SMALL_CELL;
                if (gN64HudStays) {
                    line_add(&small->atlas[(t * SMALL_ACROSS * SMALL_CELL + s) / 2], SMALL_ACROSS * SMALL_CELL / 2, x, y, SMALL_CELL);
                } else {
                    glyph_rect(x, y, small->widths[glyph], SMALL_CELL, 1 << 10, s, t);
                }
            }
            x += small_advance(small, c, font, unit);
        }
        c = djui_unicode_next_char(c);
    }
    gN64TextEnd.x = x;
    lines_end();
    image_end();
    n64_djui_pen_end();
}

/* Texel color none, the primitive color's; alpha the glyph's (an intensity texel's) times the primitive's. */
#define G_CC_NAMETAG 0, 0, 0, PRIMITIVE, TEXEL0, 0, PRIMITIVE, 0

/* A nametag's text (src/pc/nametags.c), outlined: as djui_hud_print_text draws it in the special font at
 * the N64 resolution, at (x, y), its top left on the screen, scaled by scale, four times a little around
 * for the outline, in the color darkened, then once more in the color. DJUI draws each glyph a quad with
 * matrices of its own, which took nametags 3-4 ms of a frame with two others in sight; here each is a
 * texture rectangle, its texels loaded once for the outline's four and once more for itself. Color codes
 * change the color, as DJUI's; tabs and new lines aren't in names. */
void n64_nametag_print(const char *text, f32 x, f32 y, f32 scale, u8 r, u8 g, u8 b, u8 a, f32 outlineDarkness) {
    extern ALIGNED8 const Texture texture_font_special[];
    const struct DjuiFont *font = gDjuiFonts[FONT_SPECIAL];
    f32 unit = font->defaultFontScale * scale; /* pixels: a glyph is half a unit wide (8 texels), one high (16) */
    if (unit < 1.0f) { return; }
    s32 step = 8 * 1024 / (unit * 0.5f);
    f32 offset = 2 * scale; /* the outline's */
    u8 shades[2] = { 255 * outlineDarkness, 255 };
    const char *end = text + strlen(text);

    gDPPipeSync(gDisplayListHead++);
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
    gDPSetCombineMode(gDisplayListHead++, G_CC_NAMETAG, G_CC_NAMETAG);
    gDPSetRenderMode(gDisplayListHead++, G_RM_XLU_SURF, G_RM_XLU_SURF2);
    gDPSetTextureFilter(gDisplayListHead++, G_TF_POINT);
    gDPSetTexturePersp(gDisplayListHead++, G_TP_NONE);
    for (s32 pass = 0; pass < 2; pass++) {
        struct DjuiColor color = { r, g, b, 255 };
        nametag_color(&color, shades[pass], a);
        f32 left = GFX_DIMENSIONS_FROM_LEFT_EDGE(gN64HudHidden) + x + font->xOffset * scale;
        f32 top = y + font->yOffset * scale;
        char *c = (char *) text;
        while (*c != '\0') {
            struct DjuiColor parsed;
            if (djui_text_parse_color(c, end, false, &color, &c, &parsed)) {
                nametag_color(&parsed, shades[pass], a);
                continue;
            }
            if (!djui_text_is_printable(c) || *c == '\n' || *c == '\t') {
                c = djui_unicode_next_char(c);
                continue;
            }
            u32 index = djui_unicode_get_sprite_index(c);
            if (*c != ' ' && !(index & 0x010000)) { /* no Japanese glyphs on the console */
                u32 s0 = index % 32 * 8, t0 = index / 32 * 16;
                load_tile(texture_font_special, 256, 128, G_IM_FMT_I, G_IM_SIZ_4b, s0, t0, s0 + 7, t0 + 15);
                if (pass == 0) {
                    glyph_rect(left - offset, top, unit * 0.5f, unit, step, s0, t0);
                    glyph_rect(left + offset, top, unit * 0.5f, unit, step, s0, t0);
                    glyph_rect(left, top - offset, unit * 0.5f, unit, step, s0, t0);
                    glyph_rect(left, top + offset, unit * 0.5f, unit, step, s0, t0);
                } else {
                    glyph_rect(left, top, unit * 0.5f, unit, step, s0, t0);
                }
            }
            left += font->char_width(c) * unit;
            c = djui_unicode_next_char(c);
        }
    }
    gDPPipeSync(gDisplayListHead++);
    gDPSetTexturePersp(gDisplayListHead++, G_TP_PERSP);
    gDPSetTextureFilter(gDisplayListHead++, G_TF_BILERP);
    gDPSetCombineMode(gDisplayListHead++, G_CC_SHADE, G_CC_SHADE);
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
