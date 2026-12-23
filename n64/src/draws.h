/* What a mod's function that only draws drew, drawn again in its place (n64/src/draws.c). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>

/* the HUD's functions it may call (netplay/app/src/convert/draws.rs's DRAWS), each noted by its arguments as one is */
enum {
    N64_DREW_RESOLUTION, N64_DREW_FILTER, N64_DREW_FONT, N64_DREW_COLOR, N64_DREW_ROTATION, N64_DREW_TEXT, N64_DREW_TEXTURE,
    N64_DREW_TILE, N64_DREW_RECT,
};
extern bool gN64DrawsNoted; /* one's running, and noted */
void n64_drew(u32 what, const void *of, const f32 *args, u32 count);
void n64_drew_no_more(void); /* it does something that can't be: it isn't drawn again */
#define N64_DREW(what, of, ...) \
    if (gN64DrawsNoted) { const f32 args[] = { __VA_ARGS__ }; n64_drew(what, of, args, sizeof(args) / sizeof(args[0])); }

/* what the HUD's set to (src/pc/djui/djui_hud_utils.c): as a sum, and all of it */
#define N64_HUD_STATE 16 /* words, at most */
u32 djui_hud_state(void);
void djui_hud_state_get(u32 *to);
void djui_hud_state_set(const u32 *from);
extern bool gN64HudModFont; /* its font is a mod's own (n64/src/mod_gfx.c's font_*) */

void n64_draws_stop(void);
