/* What a mod's typed functions call in the place of a function of coopdx's for Lua (n64/src/lua_direct.h). */
#include <ultra64.h>
#include "types.h"
#include "engine/math_util.h"
#include "pc/djui/djui_hud_utils.h"
#include "hud_kept.h"
#include "draws.h"
#include "lua_direct.h"

/* n64_font_set of one of the game's fonts (n64/src/mod_gfx.c) */
void n64_direct_font_set(s8 font) {
    gN64HudModFont = false;
    djui_hud_set_font(font);
}
/* a text with one scale for both ways */
void n64_direct_print(const char *text, f32 x, f32 y, f32 scale) {
    djui_hud_print_text(text, x, y, scale, scale);
}
void n64_direct_print_from(const char *text, f32 prevX, f32 prevY, f32 prevScale, f32 x, f32 y, f32 scale) {
    djui_hud_print_text_interpolated(text, prevX, prevY, prevScale, prevScale, x, y, scale, scale);
}
/* its width: its height is what Lua's gives besides */
f32 n64_direct_measure(const char *text) {
    f32 width, height;
    djui_hud_measure_text(text, &width, &height);
    return width;
}
/* (the game's are inline) */
f32 n64_direct_dist(Vec3f a, Vec3f b) {
    return vec3f_dist(a, b);
}
f32 n64_direct_hdist(Vec3f a, Vec3f b) {
    return vec3f_hdist(a, b);
}
