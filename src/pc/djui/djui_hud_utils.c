#include <stdio.h>
#include <PR/ultratypes.h>
#include <PR/gbi.h>
#include <string.h>

#include "pc/controller/controller_mouse.h"
#include "pc/gfx/gfx_pc.h"
#include "pc/gfx/gfx_window_manager_api.h"
#include "pc/pc_main.h"
#include "pc/utils/misc.h"

#include "djui_gfx.h"
#include "gfx_dimensions.h"
#include "config.h"
#include "djui.h"
#include "djui_unicode.h"
#include "djui_hud_utils.h"
#include "djui_panel_pause.h"
#include "game/camera.h"
#include "game/hud.h"
#include "game/rendering_graph_node.h"
#include "game/first_person_cam.h"
#include "pc/lua/smlua.h"

#include "engine/math_util.h"
#ifdef TARGET_N64
#include "n64/src/hud_kept.h"
#include "n64/src/draws.h"
#else
#define N64_DREW(...)
#endif

#define INTERP_INIT(v) {v, v}

typedef struct {
    f32 prev, curr;
} InterpFieldF32;

struct HudUtilsState {
    enum HudUtilsResolution resolution;
    enum HudUtilsFilter filter;
    enum DjuiFontType font;
    struct DjuiColor color;
    struct DjuiColor textColor;
    struct {
        InterpFieldF32 degrees;
        InterpFieldF32 pivotX;
        InterpFieldF32 pivotY;
    } rotation;
    struct {
        InterpFieldF32 h;
        InterpFieldF32 v;
    } textAlignment;
};

static struct HudUtilsState sHudUtilsState = {
    .resolution = RESOLUTION_DJUI,
    .filter = FILTER_NEAREST,
    .font = FONT_NORMAL,
    .color = { 255, 255, 255, 255 },
    .textColor = { 255, 255, 255, 255 },
    .rotation = {
        .degrees = INTERP_INIT(0),
        .pivotX = INTERP_INIT(ROTATION_PIVOT_X_LEFT),
        .pivotY = INTERP_INIT(ROTATION_PIVOT_Y_TOP),
    },
    .textAlignment = {
        .h = INTERP_INIT(TEXT_HALIGN_LEFT),
        .v = INTERP_INIT(TEXT_VALIGN_TOP),
    },
};

static struct DjuiColor sRefColor = { 255, 255, 255, 255 };
static struct DjuiColor sRefTextColor = { 255, 255, 255, 255 };

f32 gDjuiHudUtilsZ = 0;
bool gDjuiHudLockMouse = false;
#ifdef TARGET_N64
// The video never shows a line's first 4 pixels and its last 3 and a half, so a mod's screen is what's between them, 312
// wide: what it puts at its edge can be seen, and what it puts 4 from there is 4 from there. 0 for the console's own mods,
// which are laid out by all 320 (n64/src/mods.c).
f32 gN64HudHidden = 4.0f;
// A DJUI unit in the window's pixels, as djui_gfx_get_scale has it, here the screen's. Mods lay out what they draw in them by
// a PC's screen, most often 1080 units high, and so theirs is: by the console's own scale, 480, a menu ran off it, twice as
// big, and at 960 one of 13 lines still did.
static f32 djui_hud_get_scale(void) {
    return gN64HudHidden != 0.0f ? 0.2222f : djui_gfx_get_scale();
}
// What a script has set, while its mod's loaded as the game goes on (n64/src/lua_calls.c), and what the game had: changed as they take
// turns, as a frame's HUD sets all of it anew.
void n64_hud_change(bool begins) {
    static struct { struct HudUtilsState state; struct DjuiColor color, textColor; f32 z; } sOther, sNow;
    sNow.state = sHudUtilsState;
    sNow.color = sRefColor;
    sNow.textColor = sRefTextColor;
    sNow.z = gDjuiHudUtilsZ;
    if (!begins) {
        sHudUtilsState = sOther.state;
        sRefColor = sOther.color;
        sRefTextColor = sOther.textColor;
        gDjuiHudUtilsZ = sOther.z;
    }
    sOther = sNow;
}
#else
#define djui_hud_get_scale djui_gfx_get_scale
#endif

extern ALIGNED8 const u8 texture_hud_char_camera[];
extern ALIGNED8 const u8 texture_hud_char_lakitu[];
extern ALIGNED8 const u8 texture_hud_char_no_camera[];
extern ALIGNED8 const u8 texture_hud_char_arrow_up[];
extern ALIGNED8 const u8 texture_hud_char_arrow_down[];
extern ALIGNED8 const u8 texture_hud_char_coin[];
extern ALIGNED8 const u8 texture_hud_char_star[];
extern ALIGNED8 const u8 texture_hud_char_mario_head[];
extern ALIGNED8 const u8 texture_hud_char_luigi_head[];
extern ALIGNED8 const u8 texture_hud_char_toad_head[];
extern ALIGNED8 const u8 texture_hud_char_waluigi_head[];
extern ALIGNED8 const u8 texture_hud_char_wario_head[];
extern ALIGNED8 const u8 texture_hud_char_apostrophe[];
extern ALIGNED8 const u8 texture_hud_char_double_quote[];

struct GlobalTextures gGlobalTextures = {
    .camera       = { .texture = texture_hud_char_camera,       "texture_hud_char_camera",       .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .lakitu       = { .texture = texture_hud_char_lakitu,       "texture_hud_char_lakitu",       .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .no_camera    = { .texture = texture_hud_char_no_camera,    "texture_hud_char_no_camera",    .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .arrow_up     = { .texture = texture_hud_char_arrow_up,     "texture_hud_char_arrow_up",     .width =  8, .height =  8, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .arrow_down   = { .texture = texture_hud_char_arrow_down,   "texture_hud_char_arrow_down",   .width =  8, .height =  8, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .coin         = { .texture = texture_hud_char_coin,         "texture_hud_char_coin",         .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .star         = { .texture = texture_hud_char_star,         "texture_hud_char_star",         .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .apostrophe   = { .texture = texture_hud_char_apostrophe,   "texture_hud_char_apostrophe",   .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .double_quote = { .texture = texture_hud_char_double_quote, "texture_hud_char_double_quote", .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .mario_head   = { .texture = texture_hud_char_mario_head,   "texture_hud_char_mario_head",   .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .luigi_head   = { .texture = texture_hud_char_luigi_head,   "texture_hud_char_luigi_head",   .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .toad_head    = { .texture = texture_hud_char_toad_head,    "texture_hud_char_toad_head",    .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .waluigi_head = { .texture = texture_hud_char_waluigi_head, "texture_hud_char_waluigi_head", .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b },
    .wario_head   = { .texture = texture_hud_char_wario_head,   "texture_hud_char_wario_head",   .width = 16, .height = 16, .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_16b }
};

#ifdef TARGET_N64
// Whether an element is drawn already, from the list kept of it, all that its commands come from as it was last frame
// (n64/src/hud_kept.c). If not, it's drawn after this, and then n64_hud_drawn. The color's its own command, before it.
enum { HUD_TEXT, HUD_TEXTURE, HUD_TILE, HUD_RECT };
static bool djui_hud_again(u32 what, u32 texture, f32 x, f32 y, f32 w, f32 h, u32 a, u32 b, u32 c, struct N64TextEnd *end) {
    struct HudUtilsState *s = &sHudUtilsState;
    if (s->rotation.degrees.prev != 0 || s->rotation.degrees.curr != 0) { return n64_hud_none(); }
    const union { f32 f[6]; u32 u[6]; } at = {{ x, y, w, h, s->textAlignment.h.curr, s->textAlignment.v.curr }};
    const u32 key[N64_HUD_KEY] = {
        what, at.u[0], at.u[1], at.u[2], at.u[3], at.u[4], at.u[5], texture, a, b, c,
        s->textColor.r << 24 | s->textColor.g << 16 | s->textColor.b << 8 | s->textColor.a,
        s->resolution | s->filter << 4 | (u8) s->font << 8 | (gN64HudHidden != 0) << 16 | (s->color.a == 255) << 17,
    };
    if (!n64_hud_again(key, texture, end)) { return false; }
    gDjuiHudUtilsZ += 0.001f; // (those after it where they were)
    return true;
}
#endif

static inline const struct DjuiFont *djui_hud_get_text_font() {
#ifdef TARGET_N64
    // the title font as big and as wide as coopdx has it, by which a mod sizes its text (DJUI's own titles are the
    // normal font's on the console, at its size)
    extern const struct DjuiFont gN64DjuiFontTitle; // djui_font.c
    if (sHudUtilsState.font == FONT_MENU) { return &gN64DjuiFontTitle; }
#endif
    return gDjuiFonts[sHudUtilsState.font < 0 ? FONT_NORMAL : sHudUtilsState.font];
}

static inline bool djui_hud_text_font_is_legacy() {
    return sHudUtilsState.font < 0;
}

static void djui_hud_position_translate(f32* x, f32* y) {
    if (sHudUtilsState.resolution == RESOLUTION_DJUI) {
#ifdef TARGET_N64
        *x = GFX_DIMENSIONS_FROM_LEFT_EDGE(0) + *x * djui_hud_get_scale();
        *y = SCREEN_HEIGHT - *y * djui_hud_get_scale();
#else
        djui_gfx_position_translate(x, y);
#endif
    } else {
        *x = GFX_DIMENSIONS_FROM_LEFT_EDGE(0) + *x;
        *y = SCREEN_HEIGHT - *y;
    }
    *x += gN64HudHidden;
}

static void djui_hud_size_translate(f32* size) {
    if (sHudUtilsState.resolution == RESOLUTION_DJUI) {
#ifdef TARGET_N64
        *size *= djui_hud_get_scale();
#else
        djui_gfx_size_translate(size);
#endif
    }
}

// Translates position and scale to N64 resolution
static void djui_hud_translate_positions(f32 *outX, f32 *outY, f32 *outW, f32 *outH) {
    // translate position
    djui_hud_position_translate(outX, outY);
    *outX -= GFX_DIMENSIONS_FROM_LEFT_EDGE(0);
    *outY -= SCREEN_HEIGHT;

    // translate scale
    if (sHudUtilsState.resolution == RESOLUTION_DJUI) {
        u32 windowWidth, windowHeight;
        gfx_get_dimensions(&windowWidth, &windowHeight);
        f32 screenWidth = (f32) windowWidth / djui_hud_get_scale();
        f32 screenHeight = (f32) windowHeight / djui_hud_get_scale();
        *outW = (*outW / screenWidth)  * SCREEN_WIDTH;
        *outH = (*outH / screenHeight) * SCREEN_HEIGHT;
    }
}

  ////////////
 // interp //
////////////

enum InterpHudType {
    INTERP_HUD_TRANSLATION,
    INTERP_HUD_ROTATION,
    INTERP_HUD_SCALE,
    INTERP_HUD_HALIGN,
    INTERP_HUD_VALIGN,
    INTERP_HUD_NEW_LINE,
};

typedef struct {
    enum InterpHudType type;
    Gfx *pos;
    f32 params[1]; // we don't need more for now
} InterpHudGfx;

struct InterpHud {
    f32 z;
    InterpFieldF32 posX, posY;
    InterpFieldF32 scaleX, scaleY;
    f32 width, height;
    struct HudUtilsState state;
    struct GrowingArray *gfx;
};

static struct GrowingArray *sInterpHuds = NULL;
static u32 sInterpHudCount = 0;

static void interp_hud_free(void *ptr) {
    struct InterpHud *interp = ptr;
    if (interp) {
        growing_array_free(&interp->gfx);
        free(interp);
    }
}

void patch_djui_hud_before(void) {
    sInterpHudCount = 0;
}

void patch_djui_hud(f32 delta) {
    f32 savedZ = gDjuiHudUtilsZ;
    Gfx* savedHeadPos = gDisplayListHead;
    struct HudUtilsState savedState = sHudUtilsState;

    for (u32 i = 0; i < sInterpHudCount; i++) {
        struct InterpHud *interp = sInterpHuds->buffer[i];

        f32 x = delta_interpolate_f32(interp->posX.prev, interp->posX.curr, delta);
        f32 y = delta_interpolate_f32(interp->posY.prev, interp->posY.curr, delta);
        f32 scaleW = delta_interpolate_f32(interp->scaleX.prev, interp->scaleX.curr, delta);
        f32 scaleH = delta_interpolate_f32(interp->scaleY.prev, interp->scaleY.curr, delta);
        sHudUtilsState = interp->state;
        gDjuiHudUtilsZ = interp->z;

        for (u32 j = 0; j != interp->gfx->count; ++j) {
            const InterpHudGfx *gfx = interp->gfx->buffer[j];
            gDisplayListHead = gfx->pos;

            switch (gfx->type) {
                case INTERP_HUD_TRANSLATION: {
                    f32 translatedX = x;
                    f32 translatedY = y;
                    djui_hud_position_translate(&translatedX, &translatedY);
                    create_dl_translation_matrix(DJUI_MTX_PUSH, translatedX, translatedY, gDjuiHudUtilsZ);
                } break;

                case INTERP_HUD_ROTATION: {
                    if (sHudUtilsState.rotation.degrees.prev != 0 || sHudUtilsState.rotation.degrees.curr != 0) {
                        f32 translatedW = scaleW;
                        f32 translatedH = scaleH;
                        djui_hud_size_translate(&translatedW);
                        djui_hud_size_translate(&translatedH);
                        s16 rotPrev = degrees_to_sm64(sHudUtilsState.rotation.degrees.prev);
                        s16 rotCurr = degrees_to_sm64(sHudUtilsState.rotation.degrees.curr);
                        s32 normalizedDiff = (((s32) rotCurr - (s32) rotPrev + 0x8000) & 0xFFFF) - 0x8000; // Fix modular overflow/underflow
                        s32 rotation = delta_interpolate_s32(rotCurr - normalizedDiff, rotCurr, delta);
                        f32 pivotX = delta_interpolate_f32(sHudUtilsState.rotation.pivotX.prev, sHudUtilsState.rotation.pivotX.curr, delta);
                        f32 pivotY = delta_interpolate_f32(sHudUtilsState.rotation.pivotY.prev, sHudUtilsState.rotation.pivotY.curr, delta);
                        f32 pivotTranslationX = interp->width * translatedW * pivotX;
                        f32 pivotTranslationY = interp->height * translatedH * pivotY;
                        create_dl_translation_matrix(DJUI_MTX_NOPUSH, +pivotTranslationX, -pivotTranslationY, 0);
                        create_dl_rotation_matrix(DJUI_MTX_NOPUSH, sm64_to_degrees(rotation), 0, 0, 1);
                        create_dl_translation_matrix(DJUI_MTX_NOPUSH, -pivotTranslationX, +pivotTranslationY, 0);
                    }
                } break;

                case INTERP_HUD_SCALE: {
                    f32 translatedW = scaleW;
                    f32 translatedH = scaleH;
                    djui_hud_size_translate(&translatedW);
                    djui_hud_size_translate(&translatedH);
                    create_dl_scale_matrix(DJUI_MTX_NOPUSH, interp->width * translatedW, interp->height * translatedH, 1.0f);
                } break;

                case INTERP_HUD_HALIGN: {
                    f32 textHAlign = delta_interpolate_f32(sHudUtilsState.textAlignment.h.prev, sHudUtilsState.textAlignment.h.curr, delta);
                    f32 lineWidth = gfx->params[0];
                    create_dl_translation_matrix(DJUI_MTX_NOPUSH, -lineWidth * textHAlign, 0, 0);
                } break;

                case INTERP_HUD_VALIGN: {
                    f32 textVAlign = delta_interpolate_f32(sHudUtilsState.textAlignment.v.prev, sHudUtilsState.textAlignment.v.curr, delta);
                    f32 textHeight = gfx->params[0];
                    create_dl_translation_matrix(DJUI_MTX_NOPUSH, 0, textHeight * textVAlign, 0);
                } break;

                case INTERP_HUD_NEW_LINE: {
                    const struct DjuiFont *font = djui_hud_get_text_font();
                    f32 textHAlign = delta_interpolate_f32(sHudUtilsState.textAlignment.h.prev, sHudUtilsState.textAlignment.h.curr, delta);
                    f32 lineWidth = gfx->params[0];
                    create_dl_translation_matrix(DJUI_MTX_NOPUSH, -lineWidth * (1.f - textHAlign), -font->lineHeight, 0);
                } break;
            }
        }
    }

    sHudUtilsState = savedState;
    gDisplayListHead = savedHeadPos;
    gDjuiHudUtilsZ = savedZ;
}

#ifndef TARGET_N64 // the console shows one picture a frame, the current one: its _interpolated functions draw that
static struct InterpHud *djui_hud_create_interp() {
    struct InterpHud *interp = (
        sInterpHudCount < sInterpHuds->count ?
        sInterpHuds->buffer[sInterpHudCount] :
        growing_array_alloc(sInterpHuds, sizeof(struct InterpHud))
    );

    if (interp) {
        interp->z = gDjuiHudUtilsZ;
        interp->state = sHudUtilsState;
        if (!interp->gfx) {
            interp->gfx = growing_array_init(NULL, 8, malloc, free);
        } else {
            interp->gfx->count = 0;
        }
        sInterpHudCount++;
    }

    return interp;
}
#endif

static InterpHudGfx *djui_hud_create_interp_gfx(struct InterpHud *interp, enum InterpHudType type) {
    if (!interp) { return NULL; }

    InterpHudGfx *gfx = growing_array_alloc(interp->gfx, sizeof(InterpHudGfx));
    gfx->type = type;
    gfx->pos = gDisplayListHead;
    return gfx;
}

void djui_hud_clear_interp_data() {
    sInterpHuds = growing_array_init(sInterpHuds, 16, malloc, interp_hud_free);
    sInterpHudCount = 0;
}

  ////////////
 // others //
////////////

#ifdef TARGET_N64
u32 djui_hud_state(void) {
    u32 sum = 0;
    for (u32 i = 0; i < sizeof(sHudUtilsState) / 4; i++) { sum = (sum ^ ((const u32 *) &sHudUtilsState)[i]) * 0x01000193; }
    return sum;
}
STATIC_ASSERT(sizeof(sHudUtilsState) <= N64_HUD_STATE * 4, "N64_HUD_STATE");
void djui_hud_state_get(u32 *to) { memcpy(to, &sHudUtilsState, sizeof(sHudUtilsState)); }
void djui_hud_state_set(const u32 *from) { memcpy(&sHudUtilsState, from, sizeof(sHudUtilsState)); }
#endif

u8 djui_hud_get_resolution(void) {
    return sHudUtilsState.resolution;
}

void djui_hud_set_resolution(enum HudUtilsResolution resolutionType) {
    if (resolutionType >= RESOLUTION_COUNT) { return; }
    N64_DREW(N64_DREW_RESOLUTION, NULL, resolutionType);
    sHudUtilsState.resolution = resolutionType;
}

u8 djui_hud_get_filter(void) {
    return sHudUtilsState.filter;
}

void djui_hud_set_filter(enum HudUtilsFilter filterType) {
    if (filterType >= FILTER_COUNT) { return; }
    N64_DREW(N64_DREW_FILTER, NULL, filterType);
    sHudUtilsState.filter = filterType;
}

s8 djui_hud_get_font(void) {
    return sHudUtilsState.font;
}

void djui_hud_set_font(s8 fontType) {
    if (fontType >= FONT_COUNT || fontType < -1) { return; }
    N64_DREW(N64_DREW_FONT, NULL, fontType);
    sHudUtilsState.font = fontType;
}

struct DjuiColor* djui_hud_get_color(void) {
    sRefColor.r = sHudUtilsState.color.r;
    sRefColor.g = sHudUtilsState.color.g;
    sRefColor.b = sHudUtilsState.color.b;
    sRefColor.a = sHudUtilsState.color.a;
    return &sRefColor;
}

void djui_hud_set_color(u8 r, u8 g, u8 b, u8 a) {
    N64_DREW(N64_DREW_COLOR, NULL, r, g, b, a);
    sHudUtilsState.color.r = r;
    sHudUtilsState.color.g = g;
    sHudUtilsState.color.b = b;
    sHudUtilsState.color.a = a;
    gDPSetEnvColor(gDisplayListHead++, r, g, b, a);
}

void djui_hud_reset_color(void) {
    N64_DREW(N64_DREW_COLOR, NULL, 255, 255, 255, 255);
    sHudUtilsState.color.r = 255;
    sHudUtilsState.color.g = 255;
    sHudUtilsState.color.b = 255;
    sHudUtilsState.color.a = 255;
    gDPSetEnvColor(gDisplayListHead++, 255, 255, 255, 255);
}

struct DjuiColor* djui_hud_get_text_color(void) {
    sRefTextColor.r = sHudUtilsState.textColor.r;
    sRefTextColor.g = sHudUtilsState.textColor.g;
    sRefTextColor.b = sHudUtilsState.textColor.b;
    sRefTextColor.a = sHudUtilsState.textColor.a;
    return &sRefTextColor;
}

void djui_hud_set_text_color(u8 r, u8 g, u8 b, u8 a) {
    sHudUtilsState.textColor.r = r;
    sHudUtilsState.textColor.g = g;
    sHudUtilsState.textColor.b = b;
    sHudUtilsState.textColor.a = a;
}

void djui_hud_reset_text_color(void) {
    sHudUtilsState.textColor.r = 255;
    sHudUtilsState.textColor.g = 255;
    sHudUtilsState.textColor.b = 255;
    sHudUtilsState.textColor.a = 255;
}

void djui_hud_get_rotation(RET s16 *rotation, RET f32 *pivotX, RET f32 *pivotY) {
    *rotation = degrees_to_sm64(sHudUtilsState.rotation.degrees.curr);
    *pivotX = sHudUtilsState.rotation.pivotX.curr;
    *pivotY = sHudUtilsState.rotation.pivotY.curr;
}

void djui_hud_set_rotation(s16 rotation, f32 pivotX, f32 pivotY) {
    N64_DREW(N64_DREW_ROTATION, NULL, rotation, pivotX, pivotY, rotation, pivotX, pivotY);
    sHudUtilsState.rotation.degrees.prev = sHudUtilsState.rotation.degrees.curr = sm64_to_degrees(rotation);
    sHudUtilsState.rotation.pivotX.prev = sHudUtilsState.rotation.pivotX.curr = pivotX;
    sHudUtilsState.rotation.pivotY.prev = sHudUtilsState.rotation.pivotY.curr = pivotY;
}

void djui_hud_set_rotation_interpolated(s16 prevRotation, f32 prevPivotX, f32 prevPivotY, s16 rotation, f32 pivotX, f32 pivotY) {
    N64_DREW(N64_DREW_ROTATION, NULL, prevRotation, prevPivotX, prevPivotY, rotation, pivotX, pivotY);
    sHudUtilsState.rotation.degrees.prev = sm64_to_degrees(prevRotation);
    sHudUtilsState.rotation.degrees.curr = sm64_to_degrees(rotation);
    sHudUtilsState.rotation.pivotX.prev = prevPivotX;
    sHudUtilsState.rotation.pivotX.curr = pivotX;
    sHudUtilsState.rotation.pivotY.prev = prevPivotY;
    sHudUtilsState.rotation.pivotY.curr = pivotY;
}

void djui_hud_get_text_alignment(RET f32 *textHAlign, RET f32 *textVAlign) {
    *textHAlign = sHudUtilsState.textAlignment.h.curr;
    *textVAlign = sHudUtilsState.textAlignment.v.curr;
}

void djui_hud_set_text_alignment(f32 textHAlign, f32 textVAlign) {
    sHudUtilsState.textAlignment.h.prev = sHudUtilsState.textAlignment.h.curr = textHAlign;
    sHudUtilsState.textAlignment.v.prev = sHudUtilsState.textAlignment.v.curr = textVAlign;
}

void djui_hud_set_text_alignment_interpolated(f32 prevTextHAlign, f32 prevTextVAlign, f32 textHAlign, f32 textVAlign) {
    sHudUtilsState.textAlignment.h.prev = prevTextHAlign;
    sHudUtilsState.textAlignment.h.curr = textHAlign;
    sHudUtilsState.textAlignment.v.prev = prevTextVAlign;
    sHudUtilsState.textAlignment.v.curr = textVAlign;
}

u32 djui_hud_get_screen_width(void) {
    u32 windowWidth, windowHeight;
    gfx_get_dimensions(&windowWidth, &windowHeight);

    return (sHudUtilsState.resolution == RESOLUTION_N64)
        ? GFX_DIMENSIONS_ASPECT_RATIO * SCREEN_HEIGHT - 2 * gN64HudHidden
        : ((windowWidth - 2 * gN64HudHidden) / djui_hud_get_scale());
}

u32 djui_hud_get_screen_height(void) {
    u32 windowWidth, windowHeight;
    gfx_get_dimensions(&windowWidth, &windowHeight);

    return (sHudUtilsState.resolution == RESOLUTION_N64)
        ? SCREEN_HEIGHT
        : (windowHeight / djui_hud_get_scale());
}

f32 djui_hud_get_mouse_x(void) {
    controller_mouse_read_window();
    return mouse_window_x / djui_hud_get_scale();
}

f32 djui_hud_get_mouse_y(void) {
    controller_mouse_read_window();
    return mouse_window_y / djui_hud_get_scale();
}

f32 djui_hud_get_raw_mouse_x(void) {
    return mouse_x;
}

f32 djui_hud_get_raw_mouse_y(void) {
    return mouse_y;
}

bool djui_hud_is_mouse_locked(void) {
    return gDjuiHudLockMouse;
}

void djui_hud_set_mouse_locked(bool locked) {
    gDjuiHudLockMouse = locked;
}

u8 djui_hud_get_mouse_buttons_down(void) {
    return mouse_window_buttons;
}

u8 djui_hud_get_mouse_buttons_pressed(void) {
    return mouse_window_buttons_pressed;
}

u8 djui_hud_get_mouse_buttons_released(void) {
    return mouse_window_buttons_released;
}

f32 djui_hud_get_mouse_scroll_x(void) {
    return mouse_scroll_x;
}

f32 djui_hud_get_mouse_scroll_y(void) {
    return mouse_scroll_y;
}

void djui_hud_set_viewport(f32 x, f32 y, f32 width, f32 height) {
    // translate position and scale
    f32 translatedX = x, translatedY = y, translatedW = width, translatedH = height;
    djui_hud_translate_positions(&translatedX, &translatedY, &translatedW, &translatedH);

    // convert to viewport structure
    static Vp vp = {{
        { 640, 480, 511, 0 },
        { 640, 480, 511, 0 },
    }};
    Vp_t *viewport = &vp.vp;
    viewport->vscale[0] = translatedW * 2.0f;
    viewport->vscale[1] = translatedH * 2.0f;
    viewport->vtrans[0] = (translatedW + translatedX) * 2.0f;
    viewport->vtrans[1] = (translatedH + translatedY) * 2.0f;

    gSPViewport(gDisplayListHead++, &vp);
}

void djui_hud_reset_viewport(void) {
    extern Vp gViewportFullscreen;
    gSPViewport(gDisplayListHead++, &gViewportFullscreen);
}

void djui_hud_set_scissor(f32 x, f32 y, f32 width, f32 height) {
    // translate position and scale
    f32 translatedX = x, translatedY = y, translatedW = width, translatedH = height;
    djui_hud_translate_positions(&translatedX, &translatedY, &translatedW, &translatedH);

    // apply the scissor
    gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, translatedX, translatedY, translatedW + gN64HudHidden, translatedH);
}

void djui_hud_reset_scissor(void) {
    gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, BORDER_HEIGHT, SCREEN_WIDTH, SCREEN_HEIGHT - BORDER_HEIGHT);
}

void djui_hud_measure_text(const char* message, RET f32 *width, RET f32 *height) {
    if (message == NULL) { return; }
    const struct DjuiFont* font = djui_hud_get_text_font();

    f32 maxWidth = 0.f;
    *width = 0.f;
    *height = font->charHeight;

    char *c = (char *) message;
    const char *end = message + strlen(message);
    while (*c != '\0') {

        // check color code
        if (djui_text_parse_color(c, end, false, NULL, &c, NULL)) {
            continue;
        }

        // new line
        if (*c == '\n') {
            maxWidth = max(*width, maxWidth);
            *width = 0;
            *height += font->lineHeight;
        }

        // tab: align to the next (4 x space width)
        else if (*c == '\t') {
            f32 tabWidth = 4 * font->char_width(" ") * (djui_hud_text_font_is_legacy() ? 0.5f : 1.0f);
            *width += tabWidth - fmodf(*width, tabWidth);
        }

        // unprintable chars
        else if (!djui_text_is_printable(c)) {
            // treat them as empty
        }

        // regular chars
        else {
            *width += font->char_width(c) * (djui_hud_text_font_is_legacy() ? 0.5f : 1.0f);
        }

        c = djui_unicode_next_char(c);
    }

    *width = max(*width, maxWidth) * font->defaultFontScale;
    *height *= font->defaultFontScale * (djui_hud_text_font_is_legacy() ? 0.5f : 1.0f);
}

#ifdef TARGET_N64
// The console's gSPMatrix gives the RSP a fixed-point copy of the floats as it's written (n64/src/gu.c), and
// these are filled in after: each has its own copy right after it, which the load reads as the list runs, and
// fill_dl_translation_matrix writes.
static Mtx *allocate_dl_translation_matrix() {
    Mtx *matrix = (Mtx *) alloc_display_list(2 * sizeof(Mtx));
    if (matrix == NULL) { return NULL; }
    gSPMatrixFixed(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(matrix + 1), G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_NOPUSH);
    return matrix;
}

static void fill_dl_translation_matrix(Mtx *matrix, f32 x, f32 y, f32 z) {
    guTranslate(matrix, x, y, z);
    n64_mtx_fixed_into(matrix + 1, matrix->m);
}

bool n64_djui_pen_color(bool prim, u8 r, u8 g, u8 b, u8 a); // n64/src/djui_gfx.c
void n64_djui_pen_begin(f32 unit);
void n64_djui_pen_move(f32 x, f32 y);
void n64_djui_pen_end(void);

// Text neither turned, aligned nor interpolated, in an atlas's font at one scale: its glyphs at their places
// (n64/src/djui_gfx.c's pen), without the matrices that move and scale each one's quad. False for
// any other, which djui_hud_print_text_internal draws.
static bool djui_hud_print_text_pen(const char* message, f32 x, f32 y, f32 scaleX, f32 scaleY, struct InterpHud *interp) {
    const struct DjuiFont* font = djui_hud_get_text_font();
    if (interp != NULL || scaleX != scaleY || font->render_begin != djui_gfx_render_texture_tile_font_begin
        || sHudUtilsState.rotation.degrees.prev != 0 || sHudUtilsState.rotation.degrees.curr != 0
        || sHudUtilsState.textAlignment.h.curr != 0 || sHudUtilsState.textAlignment.v.curr != 0) {
        return false;
    }

    // the first glyph's top left, in pixels from the screen's top left, and a unit's pixels
    f32 left = x + (font->xOffset * scaleX);
    f32 top = y + (font->yOffset * scaleY);
    djui_hud_position_translate(&left, &top);
    top = SCREEN_HEIGHT - top;
    f32 unit = font->defaultFontScale * scaleY;
    djui_hud_size_translate(&unit);
    bool small = unit < 16.0f; // smaller than its glyphs are
    u32 text = 0x811C9DC5;
    for (const char *c = message; *c != '\0'; c++) { text = (text ^ (u8) *c) * 0x01000193; }
    if (djui_hud_again(HUD_TEXT, (u32) font, left, top, unit, 0, text, small ? n64_djui_goes_on(left, top) : 0, 0, small ? &gN64TextEnd : NULL)) { return true; }
    gDjuiHudUtilsZ += 0.001f;
    if (font->textBeginDisplayList != NULL) {
        gSPDisplayList(gDisplayListHead++, font->textBeginDisplayList);
    }
    if (small) {
        void n64_djui_small_text(const char *text, f32 left, f32 top, f32 unit, const struct DjuiFont *font, const struct DjuiColor *textColor);
        n64_djui_small_text(message, left, top, unit, font, &sHudUtilsState.textColor);
        n64_hud_drawn();
        return true;
    }

    char* c = (char*)message;
    const char *end = message + strlen(message);
    f32 lineWidth = 0;
    gDPSetPrimColor(gDisplayListHead++, 0, 0,
        sHudUtilsState.textColor.r,
        sHudUtilsState.textColor.g,
        sHudUtilsState.textColor.b,
        sHudUtilsState.textColor.a
    );
    n64_djui_pen_color(true, sHudUtilsState.textColor.r, sHudUtilsState.textColor.g, sHudUtilsState.textColor.b, sHudUtilsState.textColor.a);
    font->render_begin();
    n64_djui_pen_begin(unit);
    while (*c != '\0') {
        struct DjuiColor parsedColor;
        if (djui_text_parse_color(c, end, false, &sHudUtilsState.textColor, &c, &parsedColor)) {
            n64_djui_pen_color(true, parsedColor.r, parsedColor.g, parsedColor.b, parsedColor.a);
            continue;
        }
        if (*c == '\n') {
            lineWidth = 0;
            top += font->lineHeight * unit;
        } else if (*c == '\t') {
            f32 tabWidth = 4 * font->char_width(" ");
            lineWidth += tabWidth - fmodf(lineWidth, tabWidth);
        } else if (djui_text_is_printable(c)) {
            n64_djui_pen_move(left + lineWidth * unit, top);
            font->render_char(c);
            lineWidth += font->char_width(c);
        }
        c = djui_unicode_next_char(c);
    }
    font->render_end();
    n64_djui_pen_end();
    n64_hud_drawn();
    return true;
}
#else
static Mtx *allocate_dl_translation_matrix() {
    Mtx *matrix = (Mtx *) alloc_display_list(sizeof(Mtx));
    if (matrix == NULL) { return NULL; }
    gSPMatrix(gDisplayListHead++, matrix, G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_NOPUSH);
    return matrix;
}

static void fill_dl_translation_matrix(Mtx *matrix, f32 x, f32 y, f32 z) {
    guTranslate(matrix, x, y, z);
}
#endif

static void djui_hud_print_text_internal(const char* message, f32 x, f32 y, f32 scaleX, f32 scaleY, struct InterpHud *interp) {
    if (message == NULL) { return; }
#ifdef TARGET_N64
    if (djui_hud_print_text_pen(message, x, y, scaleX, scaleY, interp)) { return; }
#endif
    gDjuiHudUtilsZ += 0.001f;

    const struct DjuiFont* font = djui_hud_get_text_font();
    f32 fontScaleX = font->defaultFontScale * scaleX;
    f32 fontScaleY = font->defaultFontScale * scaleY;

    // setup display list
    if (font->textBeginDisplayList != NULL) {
        gSPDisplayList(gDisplayListHead++, font->textBeginDisplayList);
    }

    // translate position
    djui_hud_create_interp_gfx(interp, INTERP_HUD_TRANSLATION);
    f32 translatedX = x + (font->xOffset * scaleX);
    f32 translatedY = y + (font->yOffset * scaleY);
    djui_hud_position_translate(&translatedX, &translatedY);
    create_dl_translation_matrix(DJUI_MTX_PUSH, translatedX, translatedY, gDjuiHudUtilsZ);

    // rotate
    f32 translatedFontSizeX = fontScaleX;
    f32 translatedFontSizeY = fontScaleY;
    djui_hud_size_translate(&translatedFontSizeX);
    djui_hud_size_translate(&translatedFontSizeY);
    if (sHudUtilsState.rotation.degrees.prev != 0 || sHudUtilsState.rotation.degrees.curr != 0) {
        djui_hud_create_interp_gfx(interp, INTERP_HUD_ROTATION);
        f32 pivotTranslationX = font->defaultFontScale * translatedFontSizeX * sHudUtilsState.rotation.pivotX.curr;
        f32 pivotTranslationY = font->defaultFontScale * translatedFontSizeY * sHudUtilsState.rotation.pivotY.curr;
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, +pivotTranslationX, -pivotTranslationY, 0);
        create_dl_rotation_matrix(DJUI_MTX_NOPUSH, sHudUtilsState.rotation.degrees.curr, 0, 0, 1);
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, -pivotTranslationX, +pivotTranslationY, 0);
    }

    // compute font size
    djui_hud_create_interp_gfx(interp, INTERP_HUD_SCALE);
    create_dl_scale_matrix(DJUI_MTX_NOPUSH, translatedFontSizeX, translatedFontSizeY, 1.0f);

    // allocate the translation matrix for the vertical alignment
    InterpHudGfx *valignGfx = djui_hud_create_interp_gfx(interp, INTERP_HUD_VALIGN);
    Mtx *valignMatrix = allocate_dl_translation_matrix();
    if (valignMatrix == NULL) { return; }

    // allocate the translation matrix for the horizontal alignment
    InterpHudGfx *halignGfx = djui_hud_create_interp_gfx(interp, INTERP_HUD_HALIGN);
    Mtx *halignMatrix = allocate_dl_translation_matrix();
    if (halignMatrix == NULL) { return; }

    // render the line
    char* c = (char*)message;
    const char *end = message + strlen(message);
    f32 lineWidth = 0;
    f32 textHeight = font->lineHeight;

    // apply text color
    gDPSetPrimColor(gDisplayListHead++, 0, 0,
        sHudUtilsState.textColor.r,
        sHudUtilsState.textColor.g,
        sHudUtilsState.textColor.b,
        sHudUtilsState.textColor.a
    );

    font->render_begin();
    while (*c != '\0') {

        // check color code
        struct DjuiColor parsedColor;
        if (djui_text_parse_color(c, end, false, &sHudUtilsState.textColor, &c, &parsedColor)) {
            gDPSetPrimColor(gDisplayListHead++, 0, 0,
                parsedColor.r,
                parsedColor.g,
                parsedColor.b,
                parsedColor.a
            );
            continue;
        }

        // new line
        if (*c == '\n') {

            // compute the horizontal alignment matrix for the current line
            fill_dl_translation_matrix(halignMatrix, -lineWidth * sHudUtilsState.textAlignment.h.curr, 0, 0);
            if (halignGfx) { halignGfx->params[0] = lineWidth; }

            // allocate a new translation matrix for the next line
            halignGfx = djui_hud_create_interp_gfx(interp, INTERP_HUD_HALIGN);
            halignMatrix = allocate_dl_translation_matrix();
            if (halignMatrix == NULL) { return; }

            // cancel out the line translation and move to the next line
            // this is needed because otherwise the text would be rendered in a staircase way
            InterpHudGfx *newlineGfx = djui_hud_create_interp_gfx(interp, INTERP_HUD_NEW_LINE);
            create_dl_translation_matrix(DJUI_MTX_NOPUSH, -lineWidth * (1.f - sHudUtilsState.textAlignment.h.curr), -font->lineHeight, 0);
            if (newlineGfx) { newlineGfx->params[0] = lineWidth; }
            lineWidth = 0;
            textHeight += font->lineHeight;
            c = djui_unicode_next_char(c);
            continue;
        }

        // tab: align to the next (4 x space width)
        else if (*c == '\t') {
            f32 tabWidth = 4 * font->char_width(" ");
            f32 newLineWidth = lineWidth + tabWidth - fmodf(lineWidth, tabWidth);
            create_dl_translation_matrix(DJUI_MTX_NOPUSH, newLineWidth - lineWidth, 0, 0);
            lineWidth = newLineWidth;
            c = djui_unicode_next_char(c);
            continue;
        }

        // unprintable chars
        if (!djui_text_is_printable(c)) {
            c = djui_unicode_next_char(c);
            continue;
        }

        // render
        f32 charWidth = font->char_width(c);
        font->render_char(c);
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, charWidth, 0, 0);
        lineWidth += charWidth;

        c = djui_unicode_next_char(c);
    }
    font->render_end();

    // compute the horizontal alignment matrix for the last line
    fill_dl_translation_matrix(halignMatrix, -lineWidth * sHudUtilsState.textAlignment.h.curr, 0, 0);
    if (halignGfx) { halignGfx->params[0] = lineWidth; }

    // compute the vertical alignment matrix
    fill_dl_translation_matrix(valignMatrix, 0, textHeight * sHudUtilsState.textAlignment.v.curr, 0);
    if (valignGfx) { valignGfx->params[0] = textHeight; }

    // pop
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
}

void djui_hud_print_text(const char* message, f32 x, f32 y, f32 scaleX, f32 scaleY) {
    if (message == NULL) { return; }
    N64_DREW(N64_DREW_TEXT, message, x, y, scaleX, scaleY);

    if (djui_hud_text_font_is_legacy()) {
        scaleX *= 0.5f;
        scaleY *= 0.5f;
    }

    djui_hud_print_text_internal(message, x, y, scaleX, scaleY, NULL);
}

void djui_hud_print_text_interpolated(const char* message, f32 prevX, f32 prevY, f32 prevScaleX, f32 prevScaleY, f32 x, f32 y, f32 scaleX, f32 scaleY) {
#ifdef TARGET_N64
    djui_hud_print_text(message, x, y, scaleX, scaleY);
#else
    if (message == NULL) { return; }

    if (djui_hud_text_font_is_legacy()) {
        scaleX *= 0.5f;
        scaleY *= 0.5f;
        prevScaleX *= 0.5f;
        prevScaleY *= 0.5f;
    }

    struct InterpHud *interp = djui_hud_create_interp();
    if (interp) {
        const struct DjuiFont* font = djui_hud_get_text_font();
        interp->posX.prev = prevX;
        interp->posY.prev = prevY;
        interp->posX.curr = x;
        interp->posY.curr = y;
        interp->scaleX.prev = prevScaleX;
        interp->scaleY.prev = prevScaleY;
        interp->scaleX.curr = scaleX;
        interp->scaleY.curr = scaleY;
        interp->width = font->defaultFontScale;
        interp->height = font->defaultFontScale;
    }

    djui_hud_print_text_internal(message, x, y, scaleX, scaleY, interp);
#endif
}

static inline bool is_power_of_two(u32 n) {
    return (n > 0) && ((n & (n - 1)) == 0);
}

static void djui_hud_render_texture_raw(const Texture* texture, u32 width, u32 height, u8 fmt, u8 siz, f32 x, f32 y, f32 scaleW, f32 scaleH, struct InterpHud *interp) {
    if (!is_power_of_two(width) || !is_power_of_two(height)) {
        LOG_LUA_LINE("Tried to render DJUI HUD texture with NPOT width or height");
        return;
    }

    if (!texture) { return; }
#ifdef TARGET_N64
    if (djui_hud_again(HUD_TEXTURE | fmt << 8 | siz << 16, (u32) texture, x, y, scaleW, scaleH, width << 16 | height, 0, 0, NULL)) { return; }
#endif

    gDjuiHudUtilsZ += 0.001f;

    // translate position
    djui_hud_create_interp_gfx(interp, INTERP_HUD_TRANSLATION);
    f32 translatedX = x;
    f32 translatedY = y;
    djui_hud_position_translate(&translatedX, &translatedY);
    create_dl_translation_matrix(DJUI_MTX_PUSH, translatedX, translatedY, gDjuiHudUtilsZ);

    // rotate
    f32 translatedW = scaleW;
    f32 translatedH = scaleH;
    djui_hud_size_translate(&translatedW);
    djui_hud_size_translate(&translatedH);
    if (sHudUtilsState.rotation.degrees.prev != 0 || sHudUtilsState.rotation.degrees.curr != 0) {
        djui_hud_create_interp_gfx(interp, INTERP_HUD_ROTATION);
        f32 pivotTranslationX = width * translatedW * sHudUtilsState.rotation.pivotX.curr;
        f32 pivotTranslationY = height * translatedH * sHudUtilsState.rotation.pivotY.curr;
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, +pivotTranslationX, -pivotTranslationY, 0);
        create_dl_rotation_matrix(DJUI_MTX_NOPUSH, sHudUtilsState.rotation.degrees.curr, 0, 0, 1);
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, -pivotTranslationX, +pivotTranslationY, 0);
    }

    // translate scale
    djui_hud_create_interp_gfx(interp, INTERP_HUD_SCALE);
    create_dl_scale_matrix(DJUI_MTX_NOPUSH, width * translatedW, height * translatedH, 1.0f);

    // render
    djui_gfx_render_texture(texture, width, height, fmt, siz, sHudUtilsState.filter);

    // pop
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
#ifdef TARGET_N64
    n64_hud_drawn();
#endif
}

static void djui_hud_render_texture_tile_raw(const Texture* texture, u32 width, u32 height, u8 fmt, u8 siz, f32 x, f32 y, f32 scaleW, f32 scaleH, u32 tileX, u32 tileY, u32 tileW, u32 tileH, struct InterpHud *interp) {
    if (!texture) { return; }
#ifdef TARGET_N64
    if (djui_hud_again(HUD_TILE | fmt << 8 | siz << 16, (u32) texture, x, y, scaleW, scaleH, width << 16 | height, tileX << 16 | tileY, tileW << 16 | tileH, NULL)) { return; }
#endif

    gDjuiHudUtilsZ += 0.001f;
    if (width != 0) { scaleW *= (f32) tileW / (f32) width; }
    if (height != 0) { scaleH *= (f32) tileH / (f32) height; }

    // translate position
    djui_hud_create_interp_gfx(interp, INTERP_HUD_TRANSLATION);
    f32 translatedX = x;
    f32 translatedY = y;
    djui_hud_position_translate(&translatedX, &translatedY);
    create_dl_translation_matrix(DJUI_MTX_PUSH, translatedX, translatedY, gDjuiHudUtilsZ);

    // rotate
    f32 translatedW = scaleW;
    f32 translatedH = scaleH;
    djui_hud_size_translate(&translatedW);
    djui_hud_size_translate(&translatedH);
    if (sHudUtilsState.rotation.degrees.prev != 0 || sHudUtilsState.rotation.degrees.curr != 0) {
        djui_hud_create_interp_gfx(interp, INTERP_HUD_ROTATION);
        f32 aspect = tileH ? ((f32) tileW / (f32) tileH) : 1.f;
        f32 pivotTranslationX = width * translatedW * aspect * sHudUtilsState.rotation.pivotX.curr;
        f32 pivotTranslationY = height * translatedH * sHudUtilsState.rotation.pivotY.curr;
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, +pivotTranslationX, -pivotTranslationY, 0);
        create_dl_rotation_matrix(DJUI_MTX_NOPUSH, sHudUtilsState.rotation.degrees.curr, 0, 0, 1);
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, -pivotTranslationX, +pivotTranslationY, 0);
    }

    // translate scale
    djui_hud_create_interp_gfx(interp, INTERP_HUD_SCALE);
    create_dl_scale_matrix(DJUI_MTX_NOPUSH, width * translatedW, height * translatedH, 1.0f);

    // render
    djui_gfx_render_texture_tile(texture, width, height, fmt, siz, tileX, tileY, tileW, tileH, sHudUtilsState.filter);

    // pop
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
#ifdef TARGET_N64
    n64_hud_drawn();
#endif
}

void djui_hud_render_texture(struct TextureInfo* texInfo, f32 x, f32 y, f32 scaleW, f32 scaleH) {
    if (!texInfo) { return; }
    N64_DREW(N64_DREW_TEXTURE, texInfo->texture, x, y, scaleW, scaleH);
    djui_hud_render_texture_raw(texInfo->texture, texInfo->width, texInfo->height, texInfo->format, texInfo->size, x, y, scaleW, scaleH, NULL);
}

void djui_hud_render_texture_tile(struct TextureInfo* texInfo, f32 x, f32 y, f32 scaleW, f32 scaleH, u32 tileX, u32 tileY, u32 tileW, u32 tileH) {
    if (!texInfo) { return; }
    N64_DREW(N64_DREW_TILE, texInfo->texture, x, y, scaleW, scaleH, tileX, tileY, tileW, tileH);
    djui_hud_render_texture_tile_raw(texInfo->texture, texInfo->width, texInfo->height, texInfo->format, texInfo->size, x, y, scaleW, scaleH, tileX, tileY, tileW, tileH, NULL);
}

void djui_hud_render_texture_interpolated(struct TextureInfo* texInfo, f32 prevX, f32 prevY, f32 prevScaleW, f32 prevScaleH, f32 x, f32 y, f32 scaleW, f32 scaleH) {
#ifdef TARGET_N64
    djui_hud_render_texture(texInfo, x, y, scaleW, scaleH);
#else
    if (!texInfo) { return; }

    struct InterpHud *interp = djui_hud_create_interp();
    if (interp) {
        interp->posX.prev = prevX;
        interp->posY.prev = prevY;
        interp->posX.curr = x;
        interp->posY.curr = y;
        interp->scaleX.prev = prevScaleW;
        interp->scaleY.prev = prevScaleH;
        interp->scaleX.curr = scaleW;
        interp->scaleY.curr = scaleH;
        interp->width = texInfo->width;
        interp->height = texInfo->height;
    }

    djui_hud_render_texture_raw(texInfo->texture, texInfo->width, texInfo->height, texInfo->format, texInfo->size, prevX, prevY, prevScaleW, prevScaleH, interp);
#endif
}

void djui_hud_render_texture_tile_interpolated(struct TextureInfo* texInfo, f32 prevX, f32 prevY, f32 prevScaleW, f32 prevScaleH, f32 x, f32 y, f32 scaleW, f32 scaleH, u32 tileX, u32 tileY, u32 tileW, u32 tileH) {
#ifdef TARGET_N64
    djui_hud_render_texture_tile(texInfo, x, y, scaleW, scaleH, tileX, tileY, tileW, tileH);
#else
    if (!texInfo) { return; }

    // apply scale correction for tiles
    if (texInfo->width != 0) {
        scaleW *= ((f32)tileW / (f32)texInfo->width);
        prevScaleW *= ((f32)tileW / (f32)texInfo->width);
    }
    if (texInfo->height != 0) {
        scaleH *= ((f32)tileH / (f32)texInfo->height);
        prevScaleH *= ((f32)tileH / (f32)texInfo->height);
    }

    struct InterpHud *interp = djui_hud_create_interp();
    if (interp) {
        interp->posX.prev = prevX;
        interp->posY.prev = prevY;
        interp->posX.curr = x;
        interp->posY.curr = y;
        interp->scaleX.prev = prevScaleW;
        interp->scaleY.prev = prevScaleH;
        interp->scaleX.curr = scaleW;
        interp->scaleY.curr = scaleH;
        interp->width = texInfo->width;
        interp->height = texInfo->height;
    }

    djui_hud_render_texture_tile_raw(texInfo->texture, texInfo->width, texInfo->height, texInfo->format, texInfo->size, prevX, prevY, prevScaleW, prevScaleH, tileX, tileY, tileW, tileH, interp);
#endif
}

static void djui_hud_render_rect_internal(f32 x, f32 y, f32 width, f32 height, struct InterpHud *interp) {
#ifdef TARGET_N64
    if (djui_hud_again(HUD_RECT, 0, x, y, width, height, 0, 0, 0, NULL)) { return; }
#endif
    gDjuiHudUtilsZ += 0.001f;

    // translate position
    djui_hud_create_interp_gfx(interp, INTERP_HUD_TRANSLATION);
    f32 translatedX = x;
    f32 translatedY = y;
    djui_hud_position_translate(&translatedX, &translatedY);
    create_dl_translation_matrix(DJUI_MTX_PUSH, translatedX, translatedY, gDjuiHudUtilsZ);

    // rotate
    f32 translatedW = width;
    f32 translatedH = height;
    djui_hud_size_translate(&translatedW);
    djui_hud_size_translate(&translatedH);
#ifdef TARGET_N64
    // one to the screen's right edge has the half a pixel past it too, which can be seen
    if (sHudUtilsState.rotation.degrees.curr == 0 && x + width >= djui_hud_get_screen_width()) { translatedW += gN64HudHidden; }
#endif
    if (sHudUtilsState.rotation.degrees.prev != 0 || sHudUtilsState.rotation.degrees.curr != 0) {
        djui_hud_create_interp_gfx(interp, INTERP_HUD_ROTATION);
        f32 pivotTranslationX = translatedW * sHudUtilsState.rotation.pivotX.curr;
        f32 pivotTranslationY = translatedH * sHudUtilsState.rotation.pivotY.curr;
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, +pivotTranslationX, -pivotTranslationY, 0);
        create_dl_rotation_matrix(DJUI_MTX_NOPUSH, sHudUtilsState.rotation.degrees.curr, 0, 0, 1);
        create_dl_translation_matrix(DJUI_MTX_NOPUSH, -pivotTranslationX, +pivotTranslationY, 0);
    }

    // translate scale
    djui_hud_create_interp_gfx(interp, INTERP_HUD_SCALE);
    create_dl_scale_matrix(DJUI_MTX_NOPUSH, translatedW, translatedH, 1.0f);

    // render
#ifdef TARGET_N64
    // the console's: one with nothing showing through opaque (n64/src/djui_gfx.c)
    extern const Gfx dl_djui_simple_rect_opaque[];
    gSPDisplayList(gDisplayListHead++, sHudUtilsState.color.a == 255 ? dl_djui_simple_rect_opaque : dl_djui_simple_rect);
#else
    gSPDisplayList(gDisplayListHead++, dl_djui_simple_rect);
#endif

    // pop
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
#ifdef TARGET_N64
    n64_hud_drawn();
#endif
}

void djui_hud_render_rect(f32 x, f32 y, f32 width, f32 height) {
    N64_DREW(N64_DREW_RECT, NULL, x, y, width, height);
    djui_hud_render_rect_internal(x, y, width, height, NULL);
}

void djui_hud_render_rect_interpolated(f32 prevX, f32 prevY, f32 prevWidth, f32 prevHeight, f32 x, f32 y, f32 width, f32 height) {
#ifdef TARGET_N64
    djui_hud_render_rect(x, y, width, height);
#else
    struct InterpHud *interp = djui_hud_create_interp();
    if (interp) {
        interp->posX.prev = prevX;
        interp->posY.prev = prevY;
        interp->posX.curr = x;
        interp->posY.curr = y;
        interp->scaleX.prev = prevWidth;
        interp->scaleY.prev = prevHeight;
        interp->scaleX.curr = width;
        interp->scaleY.curr = height;
        interp->width = 1;
        interp->height = 1;
    }

    djui_hud_render_rect_internal(prevX, prevY, prevWidth, prevHeight, interp);
#endif
}

void djui_hud_render_line(f32 p1X, f32 p1Y, f32 p2X, f32 p2Y, f32 size) {
    f32 dx = p2X - p1X;
    f32 dy = p2Y - p1Y;
    f32 angle = atan2s(dy, dx) - 0x4000; // -90 degrees to adjust for djui rotation
    f32 hDist = sqrt(sqr(dx) + sqr(dy));
    djui_hud_set_rotation(angle, 0, 0.5);
    djui_hud_render_rect(p1X, p1Y, hDist, size);
}

static void hud_rotate_and_translate_vec3f(Vec3f vec, Mat4* mtx, Vec3f out) {
    out[0] = (*mtx)[0][0] * vec[0] + (*mtx)[1][0] * vec[1] + (*mtx)[2][0] * vec[2];
    out[1] = (*mtx)[0][1] * vec[0] + (*mtx)[1][1] * vec[1] + (*mtx)[2][1] * vec[2];
    out[2] = (*mtx)[0][2] * vec[0] + (*mtx)[1][2] * vec[1] + (*mtx)[2][2] * vec[2];
    out[0] += (*mtx)[3][0];
    out[1] += (*mtx)[3][1];
    out[2] += (*mtx)[3][2];
}

f32 get_current_fov() {
    return get_first_person_enabled() ? gFirstPersonCamera.fov : replace_value_if_not_zero(gFOVState.fov, gOverrideFOV) + gFOVState.fovOffset;
}

f32 djui_hud_get_fov_coeff() {
    // fov of 45.0 is the default fov
    f32 fov = get_current_fov();
    f32 fovDefault = tanf(45.f * ((f32)M_PI / 360.0f));
    f32 fovCurrent = tanf(fov * ((f32)M_PI / 360.0f));

    return (fovDefault / fovCurrent) * 1.13f;
}

bool gDjuiHudToWorldCalcViewport = true;

bool djui_hud_world_pos_to_screen_pos(Vec3f pos, VEC_OUT Vec3f out) {
    if (!gCamera) { return false; }
    hud_rotate_and_translate_vec3f(pos, &gCamera->mtx, out);
    if (out[2] >= 0.0f) {
        return false;
    }

    f32 screenWidth, screenHeight;
    if (sHudUtilsState.resolution == RESOLUTION_N64) {
        screenWidth = GFX_DIMENSIONS_ASPECT_RATIO * SCREEN_HEIGHT;
        screenHeight = SCREEN_HEIGHT;
    } else {
        u32 windowWidth, windowHeight;
        gfx_get_dimensions(&windowWidth, &windowHeight);
        screenWidth = (f32) windowWidth / djui_hud_get_scale();
        screenHeight = (f32) windowHeight / djui_hud_get_scale();
    }
#ifdef TARGET_N64
    screenWidth = djui_hud_get_screen_width();
#endif

    float scale = 256.0f * (screenHeight / 240.0f);
    out[0] *= scale / -out[2];
    out[1] *= scale /  out[2];

    f32 fovCoeff = djui_hud_get_fov_coeff();
    out[0] *= fovCoeff;
    out[1] *= fovCoeff;

    out[0] += screenWidth  / 2.0f;
    out[1] += screenHeight / 2.0f;

    extern Vp *gViewportOverride;
    if (gViewportOverride && gDjuiHudToWorldCalcViewport) {
        Vp_t *viewport = &gViewportOverride->vp;
        f32 width  = viewport->vscale[0] / 2.0f;
        f32 height = viewport->vscale[1] / 2.0f;
        f32 x = (viewport->vtrans[0] / 4.0f) - width / 2.0f;
        f32 y = SCREEN_HEIGHT - ((viewport->vtrans[1] / 4.0f) + height / 2.0f);

        f32 xDiff = screenWidth / SCREEN_WIDTH;
        f32 yDiff = screenHeight / SCREEN_HEIGHT;
        width *= xDiff;
        height *= yDiff;
        x = x * xDiff - 1;
        y = (screenHeight - y * yDiff) - height;

        out[0] = x + (out[0] * (width / screenWidth));
        out[1] = y + (out[1] * (height / screenHeight));
    }

    return true;
}

bool djui_hud_is_pause_menu_created(void) {
    return gDjuiPanelPauseCreated;
}

void djui_open_pause_menu(void) {
    if (!gDjuiPanelPauseCreated) {
        djui_panel_pause_create(NULL);
    }
}
