/* What a pack's Lua mod draws and stands on (its laot_Mod's lists, n64/lua/laotmod.h), read from the cartridge as it's used
 * (n64/src/mod_assets.c). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>

struct laot_Mod;
struct laot_Texture;
struct laot_Sound;
struct laot_Music;

/* A mod, where its assets are in the ROM, and its pack's first name of the game's (n64/src/characters.c's sImports) */
struct N64ModAssets {
    const struct laot_Mod *mod;
    u32 rom;
    u16 firstImport;
};
/* The mods Lua has on now (n64/src/lua_calls.c); none: 0 of them */
void n64_mod_assets_on(const struct N64ModAssets *mods, u32 count);
/* each frame: what hasn't been used for a while given back to the heap */
void n64_mod_assets_update(void);

/* Whether a texture DJUI is given is a mod's (its row, in the paged window, where none of the game's are) */
static inline bool n64_is_mod_texture(const void *texture) {
    return (u32) texture >> 24 == 0x7F;
}
/* a texture's cell in RAM, or its palette, for the frame being drawn; NULL: no room for it */
#define N64_PALETTE 0xFFFF
const u8 *n64_mod_texture_cell(const struct laot_Texture *t, u32 cell);
/* those of textures whose rows are from `from` on given back, the frames that drew them drawn: another mod's will be there */
void n64_mod_textures_forget(const void *from);

/* The geo layout of a model Lua found by its name (dynos_geolayout_get gives its row), its block read into the heap if
 * it isn't there; any other asset itself. NULL: no room for it. */
void *n64_mod_model_geo(void *asset);
/* and that of a character's, by its row (dynos_geolayout_get's too): its model's id; 0: another asset */
u32 n64_mod_character_model(const void *asset);
/* the i-th mod's model by its name, and where that mod's are (n64/src/moves.c reads its characters' shapes itself); NULL: none */
struct laot_Model;
const struct laot_Model *n64_mod_model(u32 i, const char *name, const struct N64ModAssets **of);
/* the level's models are gone (n64/src/models.c), and so their blocks */
void n64_mod_models_free(void);

/* For the lists Lua changes (n64/src/mod_gfx.c): a model's list by its name, its model loaded until the mods on change;
 * the commands from one in it to its end (0: none of theirs); the bytes from a place in a model to its end */
Gfx *n64_mod_list(const char *name, u32 *length);
u32 n64_mod_list_rest(const Gfx *gfx);
u32 n64_mod_model_rest(const void *p);
/* a sound of a mod's, its file's name ending as `name` does, and its samples' place in the ROM; NULL: none */
const struct laot_Sound *n64_mod_sound(const char *name, u32 *rom);
/* and a sequence, its file's place in the ROM */
const struct laot_Music *n64_mod_music(const char *name, u32 *rom);
/* a texture's texel, RGBA16; less than 0: no room to read it */
s32 n64_mod_texel(const struct laot_Texture *t, u32 x, u32 y);

u32 n64_mod_models_waiting(void); /* the heap that models of mods that are off have until the level goes */

/* (n64/src/mod_gfx.c's, which is paged: called long) */
#define PAGED_CALL __attribute__((long_call))
PAGED_CALL void n64_mod_gfx_off(void);
PAGED_CALL u32 n64_mod_gfx_waiting(void);
PAGED_CALL void n64_mod_gfx_level_gone(void);
PAGED_CALL void n64_mod_gfx_update(void); /* every 32 frames */
