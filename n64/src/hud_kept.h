/* A mod's HUD drawn from the lists its elements made before, while they stay as they were (n64/src/hud_kept.c). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>

#define N64_HUD_KEY 13 /* words: all that an element's commands come from */

/* where the last text in the console's small fonts ended (n64/src/djui_gfx.c): in what was asked for, its top, and in pixels */
extern struct N64TextEnd { f32 asked, top; s32 x; } gN64TextEnd;
s32 n64_djui_goes_on(f32 left, f32 top);

/* An element about to be drawn, by its key, its place in the table by the first words of it and what it draws: whether it's
 * drawn already, from its list (and `end`, if it isn't NULL, as it left it). If not, it's drawn now, and n64_hud_drawn called
 * after it. */
bool n64_hud_again(const u32 *key, u32 what, struct N64TextEnd *end);
void n64_hud_drawn(void);
/* between the two: it'll be kept as it's drawn now, so it's worth the CPU's time to have the RDP draw it sooner (n64/src/djui_gfx.c's lines) */
extern bool gN64HudStays;
/* one that's never kept is drawn next: FALSE */
bool n64_hud_none(void);
/* a frame's begun */
void n64_hud_kept_update(void);

/* The commands from `from` to the display list's head kept, with what they point to of the frame's pool, from `pool` down:
 * a list of its own, NULL if it's more than `most` bytes or there's no room; and one that isn't drawn any more, given back
 * once the RSP is done with it */
Gfx *n64_hud_keep(const Gfx *from, const u8 *pool, u32 most);
void n64_hud_let_go(Gfx *list);

/* While a function that only draws does, for a list of its own of all it draws (n64/src/draws.c): its elements are in that,
 * none of them drawn by a list of theirs, which may go before it. And the cells of mods' textures it draws, a bit each */
extern bool gN64HudWhole;
#define N64_CELLS_USED 3 /* words of them: 96, as n64/src/mod_assets.c's CELLS */
extern u32 gN64CellsUsed[N64_CELLS_USED];

/* the cells of mods' textures (n64/src/mod_assets.c) drawn since `count` was 0 */
#define N64_CELLS_DRAWN 6
extern struct N64CellsDrawn { u32 count; u8 cells[N64_CELLS_DRAWN]; } gN64CellsDrawn;
void n64_mod_texture_drawn(u32 cell); /* one is this frame, by a list */
