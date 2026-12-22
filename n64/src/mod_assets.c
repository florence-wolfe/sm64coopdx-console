/* The textures of the Lua mods that are on, which the app made cells of (netplay/app/src/convert/textures.rs). They stay
 * in the cartridge (Flood's 90 are 408 KB): a cell, 2 KB, or a palette is read into the heap when it's first
 * drawn, 0.4 ms, and given back once it hasn't been for KEPT frames, or for another when CELLS are kept. A texture is known
 * to Lua and DJUI by its row's address, in the paged window. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "laotmod.h"
#include "characters.h"
#include "mod_assets.h"

#define MAX_MODS_ON 4
#define CELLS 96
#define KEPT 60 /* frames since it was drawn */
#define DRAWN 3 /* frames the RSP may still be reading it */
#define CELL_BYTES 2048
#define PALETTE_BYTES 512

static const struct laot_Mod *sMods[MAX_MODS_ON];
static u32 sRoms[MAX_MODS_ON], sCount;
static struct { const struct laot_Texture *of; u8 *data; u32 drawn; u16 cell; } sCells[CELLS];
static u32 sFrame = KEPT;

void n64_mod_assets_on(const struct laot_Mod *const *mods, const u32 *roms, u32 count) {
    sCount = MIN(count, MAX_MODS_ON);
    for (u32 i = 0; i < sCount; i++) {
        sMods[i] = mods[i];
        sRoms[i] = roms[i];
    }
}

static void let_go(u32 i) {
    free(sCells[i].data);
    sCells[i].data = NULL;
    sCells[i].of = NULL;
}

void n64_mod_assets_update(void) {
    sFrame++;
    for (u32 i = 0; i < CELLS; i++) {
        if (sCells[i].of != NULL && sFrame - sCells[i].drawn > KEPT) { let_go(i); }
    }
}

/* where a texture's palette or cells are in the ROM; 0: it's no mod's that's on */
static u32 rom_of(const struct laot_Texture *t) {
    for (u32 i = 0; i < sCount; i++) {
        if (t >= sMods[i]->textures && t < sMods[i]->textures + sMods[i]->texture_count) { return sRoms[i] + t->at; }
    }
    return 0;
}

const u8 *n64_mod_texture_cell(const struct laot_Texture *t, u32 cell) {
    u32 take = CELLS;
    for (u32 i = 0; i < CELLS; i++) {
        if (sCells[i].of == t && sCells[i].cell == cell) {
            sCells[i].drawn = sFrame;
            return sCells[i].data;
        }
        /* a free place, else the one drawn longest ago */
        if (sCells[i].of == NULL) {
            take = i;
        } else if (sFrame - sCells[i].drawn > DRAWN
                   && (take == CELLS || (sCells[take].of != NULL && sCells[i].drawn < sCells[take].drawn))) {
            take = i;
        }
    }
    u32 rom = rom_of(t), bytes = CELL_BYTES;
    if (rom == 0 || take == CELLS) { return NULL; }
    if (sCells[take].of != NULL) { let_go(take); }
    if (cell == N64_PALETTE) {
        bytes = PALETTE_BYTES;
    } else {
        u32 texels = t->cell_w * t->cell_h;
        bytes = t->kind == LAOT_MASK4 ? texels / 2 : texels;
        rom += (t->kind == LAOT_PICTURE ? PALETTE_BYTES : 0) + cell * bytes;
    }
    if ((sCells[take].data = malloc(bytes)) == NULL) { return NULL; }
    n64_rom_read(sCells[take].data, rom, bytes);
    sCells[take].of = t;
    sCells[take].cell = cell;
    sCells[take].drawn = sFrame;
    return sCells[take].data;
}

/* ---- by their names, as coopdx's DynOS has them for Lua (get_texture_info) ---- */

static void info_of(const struct laot_Texture *t, struct TextureInfo *info) {
    *info = (struct TextureInfo) { .texture = (const Texture *) t, .name = t->name, .width = t->width, .height = t->height,
                                   .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_32b };
}

bool dynos_texture_get(const char *name, struct TextureInfo *info) {
    for (u32 i = 0; i < sCount; i++) {
        u32 low = 0, high = sMods[i]->texture_count;
        while (low < high) {
            u32 middle = (low + high) / 2;
            s32 order = strcmp(sMods[i]->textures[middle].name, name);
            if (order == 0) {
                info_of(&sMods[i]->textures[middle], info);
                return true;
            }
            if (order < 0) { low = middle + 1; } else { high = middle; }
        }
    }
    return false;
}

/* what Lua gives back of it, its row */
bool dynos_texture_get_from_data(const Texture *tex, struct TextureInfo *info) {
    if (!n64_is_mod_texture(tex) || rom_of((const struct laot_Texture *) tex) == 0) { return false; }
    info_of((const struct laot_Texture *) tex, info);
    return true;
}
