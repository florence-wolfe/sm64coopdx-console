/* What's hidden in a pack's level isn't drawn (n64/src/hidden.c). */
#pragma once
#include <ultra64.h>
#include "types.h"
void n64_hidden_level(bool pack);
void n64_hidden_waited(u32 count);
void n64_hidden_camera(Mat4 camera, s16 turn, Vec3f from, const Vp *viewport, f32 fov, f32 aspect, f32 near, f32 far);
void n64_hidden_list(const void *drawn, Mat4 matrix);
void n64_hidden_depths(void);
enum Hidden { HIDDEN_NONE, HIDDEN_BUT, HIDDEN_ALL };
enum Hidden n64_hidden_sea(const Gfx *list, const Mtx *matrix, s32 part[4]);
#define N64_HIDDEN_SKY 7 /* the commands its list begins with */
void n64_hidden_sky(Gfx *first, u32 color);
