/* Functions of coopdx's and the font library's for Lua as a mod's typed functions call them, C's (n64/tools/lua_known.py's
 * HAND): those whose own take their arguments otherwise than one for one (n64/src/lua_direct.c). */
#pragma once
#include "types.h"

void n64_direct_font_set(s8 font);
void n64_direct_print(const char *text, f32 x, f32 y, f32 scale);
void n64_direct_print_from(const char *text, f32 prevX, f32 prevY, f32 prevScale, f32 x, f32 y, f32 scale);
f32 n64_direct_measure(const char *text);
f32 n64_direct_dist(Vec3f a, Vec3f b);
f32 n64_direct_hdist(Vec3f a, Vec3f b);
double laot_sin(double x); /* n64/lua/laotlib.c */
double laot_cos(double x);
