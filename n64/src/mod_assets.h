/* What a pack's Lua mod draws (its laot_Mod's lists, n64/lua/laotmod.h), read from the cartridge as it's used
 * (n64/src/mod_assets.c). */
#pragma once
#include <PR/ultratypes.h>
#include <stdbool.h>

struct laot_Mod;
struct laot_Texture;

/* The mods Lua has on now and where each one's assets are in the ROM (n64/src/lua_calls.c); none: 0 of them */
void n64_mod_assets_on(const struct laot_Mod *const *mods, const u32 *roms, u32 count);
/* each frame: what hasn't been used for a while given back to the heap */
void n64_mod_assets_update(void);

/* Whether a texture DJUI is given is a mod's (its row, in the paged window, where none of the game's are) */
static inline bool n64_is_mod_texture(const void *texture) {
    return (u32) texture >> 24 == 0x7F;
}
/* a texture's cell in RAM, or its palette, for the frame being drawn; NULL: no room for it */
#define N64_PALETTE 0xFFFF
const u8 *n64_mod_texture_cell(const struct laot_Texture *t, u32 cell);
