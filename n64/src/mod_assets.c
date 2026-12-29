/* The textures, models and collisions of the Lua mods that are on, known to Lua, DJUI and the game by their rows'
 * addresses, in the paged window. They stay in the cartridge until they're used.
 * A texture, which the app made cells of (netplay/app/src/convert/textures.rs; Flood's 90 are 408 KB): a cell,
 * 2 KB, or a palette is read into the heap when it's first drawn, 0.4 ms, and given back a second or two after it last was.
 * A model (netplay/app/src/convert/models.rs), a block as a character's: read and linked when an object first has it in
 * a level, and kept as long as the level's models.
 * A collision is in the mod's paged data, where the game reads it.
 * The vanilla textures that mods ask for by name (GAME_TEXTURES) are in the game's own paged segment, as the ones the
 * game draws are in segments that not every level loads. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "laotmod.h"
#include "characters.h"
#include "data/dynos.c.h"
#include "game/characters.h"
#include "pc/rom_assets.h"
#include "mod_assets.h"
#include "hud_kept.h"
#include "n64/regions.h"

void n64_models_forget(void *start, void *end); /* n64/src/models.c */

#define ALIGN16(val) (((val) + 0xF) & ~0xF)
#define MAX_MODS_ON 16 /* n64/src/lua_calls.c's: 4, and those of characters' moves */
#define CELLS 96
_Static_assert(CELLS <= 32 * ARRAY_COUNT(gN64CellsUsed), "a bit for each cell");
#define KEPT 60 /* frames since it was drawn */
#define DRAWN 3 /* frames the RSP may still be reading it */
#define CELL_BYTES 2048
#define PALETTE_BYTES 512

#define MODELS 32
#define TRY_AGAIN 30 /* frames until a model there was no room for is tried again */

#define PAGED __attribute__((section(".paged.mod_textures")))
PAGED ROM_ASSET_LOAD_TEXTURE(n64_mod_sand, "levels/ssl/2.rgba16.inc.c", 0x003e76b0, 82641, 0x00001000, 2048);
PAGED ROM_ASSET_LOAD_TEXTURE(n64_mod_waterbox, "textures/segment2/segment2.11C58.rgba16.inc.c", 0x00108a40, 48390, 0x00014ab8, 2048);
PAGED ROM_ASSET_LOAD_TEXTURE(n64_mod_water, "textures/water/jrb_textures.02800.rgba16.inc.c", 0x00334b30, 35798, 0x00002800, 4096);
/* the health meter's, which are always there (actors/common1.c) */
extern Texture texture_power_meter_left_side[], texture_power_meter_right_side[], texture_power_meter_full[], texture_power_meter_seven_segments[],
    texture_power_meter_six_segments[], texture_power_meter_five_segments[], texture_power_meter_four_segments[],
    texture_power_meter_three_segments[], texture_power_meter_two_segments[], texture_power_meter_one_segments[];
#define GAME_TEXTURE(name, texels, w, h) { name, w, h, w, h, LAOT_GAME, 32, 32, (u32) texels }
#define GAME_METER(name, part, h) GAME_TEXTURE(name, texture_power_meter_ ## part, 32, h)
static struct laot_Texture sGame[] __attribute__((section(".mod_textures"))) = { /* by their names, in order (never written: with the texels) */
    /* Character Select's own meter, by its names: the game's, whose pie has a thin rim besides */
    GAME_METER("char_select_custom_meter_left", left_side, 64), GAME_METER("char_select_custom_meter_pie1", one_segments, 32),
    GAME_METER("char_select_custom_meter_pie2", two_segments, 32), GAME_METER("char_select_custom_meter_pie3", three_segments, 32),
    GAME_METER("char_select_custom_meter_pie4", four_segments, 32), GAME_METER("char_select_custom_meter_pie5", five_segments, 32),
    GAME_METER("char_select_custom_meter_pie6", six_segments, 32), GAME_METER("char_select_custom_meter_pie7", seven_segments, 32),
    GAME_METER("char_select_custom_meter_pie8", full, 32), GAME_METER("char_select_custom_meter_right", right_side, 64),
    GAME_TEXTURE("ssl_pyramid_sand", n64_mod_sand, 32, 32),
    GAME_METER("texture_power_meter_five_segments", five_segments, 32), GAME_METER("texture_power_meter_four_segments", four_segments, 32),
    GAME_METER("texture_power_meter_full", full, 32), GAME_METER("texture_power_meter_left_side", left_side, 64),
    GAME_METER("texture_power_meter_one_segments", one_segments, 32), GAME_METER("texture_power_meter_right_side", right_side, 64),
    GAME_METER("texture_power_meter_seven_segments", seven_segments, 32), GAME_METER("texture_power_meter_six_segments", six_segments, 32),
    GAME_METER("texture_power_meter_three_segments", three_segments, 32), GAME_METER("texture_power_meter_two_segments", two_segments, 32),
    GAME_TEXTURE("texture_waterbox_water", n64_mod_waterbox, 32, 32), GAME_TEXTURE("water_09002800", n64_mod_water, 64, 32),
};

static struct N64ModAssets sMods[MAX_MODS_ON];
static u32 sCount;
/* The mods' models that are drawn for the game's of their names (coopdx's data/dynos_mgr_actor.cpp), by its geo layouts */
static struct { const void *of; const struct laot_Model *model; } *sInstead;
static u32 sInsteadCount;
/* The textures asked for lately, by their names and by their rows: those a mod draws with each frame, whose lists are paged
 * in from the cartridge (n64/src/paging.c), a page for a few bytes */
static struct { struct TextureInfo info; char name[28]; } sNamed[8];
static struct TextureInfo sRows[16];
static struct { const struct laot_Texture *of; u8 *data; u32 drawn; u16 cell; } sCells[CELLS];
static u8 sWhere[64]; /* the one each was in last, by a hash of them: most are still */
/* the level's, and those Lua has lists of (kept); of none: one of a mod's that's off, the level's until it goes */
static struct { const struct laot_Model *of; u8 *data; u32 bytes; bool kept; } sModels[MODELS];
static u32 sModelCount, sNoRoom;
static u32 sFrame = KEPT;

static void find_instead(void) {
    sInsteadCount = 0;
    for (u32 i = 0; i < sCount; i++) {
        for (u32 k = 0; k < sMods[i].mod->model_count; k++) {
            const struct laot_Model *m = &sMods[i].mod->models[k];
            const struct N64Builtin *of = n64_builtin(m->name);
            if (of == NULL || of->kind != N64_BUILTIN_ACTOR || of->address == NULL) { continue; }
            void *more = realloc(sInstead, (sInsteadCount + 1) * sizeof(*sInstead));
            if (more == NULL) { return; }
            sInstead = more;
            sInstead[sInsteadCount].of = of->address;
            sInstead[sInsteadCount++].model = m;
        }
    }
    if (sInsteadCount == 0) {
        free(sInstead);
        sInstead = NULL;
    }
}

/* As an object's given its model: a mod's, if it has one of its name. It's the same model to the game, by its geo layout. */
void dynos_actor_override(UNUSED struct Object *obj, void **child) {
    if (sInsteadCount == 0 || child == NULL || *child == NULL) { return; }
    const void *of = ((struct GraphNode *) *child)->georef;
    for (u32 i = sInsteadCount; of != NULL && i-- != 0;) { /* (the last mod's, as there) */
        if (sInstead[i].of != of) { continue; }
        u32 id = 0;
        struct GraphNode *node = dynos_model_load_geo(&id, MODEL_POOL_SESSION, (void *) sInstead[i].model, true);
        if (node == NULL) { return; }
        node->georef = of;
        *child = node;
        return;
    }
}

void n64_mod_assets_on(const struct N64ModAssets *mods, u32 count) {
    if (count == 0) { /* (what the level still draws is there until it goes; a mod on again has its models as they were made) */
        for (u32 i = 0; i < sCount; i++) {
            n64_models_forget((void *) sMods[i].mod->models, (void *) (sMods[i].mod->models + sMods[i].mod->model_count));
        }
        for (u32 i = 0; i < sModelCount; i++) {
            sModels[i].of = NULL;
            sModels[i].kept = false;
        }
        n64_mod_gfx_off();
    }
    bzero(sNamed, sizeof(sNamed));
    bzero(sRows, sizeof(sRows));
    sCount = MIN(count, MAX_MODS_ON);
    for (u32 i = 0; i < sCount; i++) { sMods[i] = mods[i]; }
    find_instead();
}

static void let_go(u32 i) {
    free(sCells[i].data);
    sCells[i].data = NULL;
    sCells[i].of = NULL;
}

void n64_mod_textures_forget(const void *from) {
    for (u32 i = 0; i < CELLS; i++) {
        if ((const void *) sCells[i].of >= from) { let_go(i); }
    }
}

void n64_mod_assets_update(void) {
    sFrame++;
    if (sFrame % 32 == 0) { n64_mod_gfx_update(); }
    for (u32 i = sFrame % 8; i < CELLS; i += 8) { /* (an eighth of them a frame) */
        if (sCells[i].of != NULL && sFrame - sCells[i].drawn > KEPT) { let_go(i); }
    }
}

/* where a texture's palette or cells are in the ROM; 0: it's no mod's that's on */
static u32 rom_of(const struct laot_Texture *t) {
    for (u32 i = 0; i < sCount; i++) {
        const struct laot_Mod *mod = sMods[i].mod;
        if (t >= mod->textures && t < mod->textures + mod->texture_count) { return sMods[i].rom + t->at; }
    }
    return 0;
}

/* one drawn this frame, by the element of the HUD being drawn too (n64/src/hud_kept.c) */
static const u8 *drawn(u32 i) {
    gN64CellsUsed[i / 32] |= 1u << i % 32;
    if (gN64CellsDrawn.count < N64_CELLS_DRAWN) { gN64CellsDrawn.cells[gN64CellsDrawn.count] = i; }
    gN64CellsDrawn.count++;
    sCells[i].drawn = sFrame;
    return sCells[i].data;
}

const u8 *n64_mod_texture_cell(const struct laot_Texture *t, u32 cell) {
    u32 take = CELLS;
    u8 *where = &sWhere[((u32) t / sizeof(*t) + cell) % ARRAY_COUNT(sWhere)];
    if (sCells[*where].of == t && sCells[*where].cell == cell) { return drawn(*where); }
    for (u32 i = 0; i < CELLS; i++) {
        if (sCells[i].of == t && sCells[i].cell == cell) {
            *where = i;
            return drawn(i);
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
    if ((rom == 0 && t->kind != LAOT_GAME) || take == CELLS) { return NULL; }
    if (sCells[take].of != NULL) { let_go(take); }
    if (cell == N64_PALETTE) {
        bytes = PALETTE_BYTES;
    } else {
        u32 texels = t->cell_w * t->cell_h;
        bytes = t->kind == LAOT_MASK4 ? texels / 2 : t->kind == LAOT_GAME ? texels * 2 : texels;
        rom += (t->kind == LAOT_PICTURE ? PALETTE_BYTES : 0) + cell * bytes;
    }
    if ((sCells[take].data = malloc(bytes)) == NULL) { return NULL; }
    if (t->kind == LAOT_GAME) {
        u32 row = t->cell_w * 2, columns = t->w / t->cell_w;
        const u8 *from = (const u8 *) t->at + cell / columns * columns * bytes + cell % columns * row;
        for (u32 y = 0; y < t->cell_h; y++) { memcpy(sCells[take].data + y * row, from + y * columns * row, row); }
    } else {
        n64_rom_read(sCells[take].data, rom, bytes);
    }
    *where = take;
    sCells[take].of = t;
    sCells[take].cell = cell;
    return drawn(take);
}

void n64_mod_texture_drawn(u32 cell) {
    sCells[cell].drawn = sFrame;
    gN64CellsUsed[cell / 32] |= 1u << cell % 32;
}

s32 n64_mod_texel(const struct laot_Texture *t, u32 x, u32 y) {
    static const struct laot_Texture *sOf; /* the last one's cell and palette, looked for again each frame and row */
    static u32 sCell, sRow, sAt;
    static const u8 *sData, *sPalette;
    u32 columns = (t->w + t->cell_w - 1) / t->cell_w, cell = y / t->cell_h * columns + x / t->cell_w;
    if (sOf != t || sCell != cell || sRow != y || sAt != sFrame) {
        sPalette = t->kind == LAOT_PICTURE ? n64_mod_texture_cell(t, N64_PALETTE) : NULL;
        sData = n64_mod_texture_cell(t, cell);
        if (sData == NULL || (t->kind == LAOT_PICTURE && sPalette == NULL)) {
            sOf = NULL;
            return -1;
        }
        sOf = t, sCell = cell, sRow = y, sAt = sFrame;
    }
    u32 i = y % t->cell_h * t->cell_w + x % t->cell_w;
    switch (t->kind) {
        case LAOT_PICTURE: return ((const u16 *) sPalette)[sData[i]];
        case LAOT_GAME: return ((const u16 *) sData)[i];
        case LAOT_MASK: return sData[i] >= 128 ? 0xFFFF : 0;
        default: return sData[i / 2] >> (i % 2 ? 0 : 4) & 8 ? 0xFFFF : 0;
    }
}

void *n64_mod_model_geo(void *asset) {
    const struct laot_Model *m = asset;
    const struct N64ModAssets *of = NULL;
    if (!n64_is_mod_texture(asset)) { return asset; }
    for (u32 i = 0; i < sModelCount; i++) {
        if (sModels[i].of == m) { return sModels[i].data + m->geo; }
    }
    for (u32 i = 0; i < sCount; i++) {
        if (m >= sMods[i].mod->models && m < sMods[i].mod->models + sMods[i].mod->model_count) { of = &sMods[i]; }
    }
    if (of == NULL || sModelCount == MODELS || sFrame < sNoRoom) { return NULL; }
    u32 bytes = m->size + m->relocs * 4 + m->imports * 8;
    u8 *data = malloc(ALIGN16(bytes));
    if (data == NULL) {
        printf("mods: no room for %s (%u bytes)\n", m->name, bytes);
        sNoRoom = sFrame + TRY_AGAIN;
        return NULL;
    }
    n64_block_load(data, of->rom + m->at, m->size, m->relocs, m->imports, of->firstImport);
    osWritebackDCache(data, m->size); /* for the RSP */
    sModels[sModelCount].of = m;
    sModels[sModelCount].kept = false;
    sModels[sModelCount].bytes = ALIGN16(bytes);
    sModels[sModelCount++].data = data;
    return data + m->geo;
}

void n64_mod_models_free(void) {
    u32 kept = 0;
    for (u32 i = 0; i < sModelCount; i++) {
        if (sModels[i].kept) { sModels[kept++] = sModels[i]; } else { free(sModels[i].data); }
    }
    sModelCount = kept;
    sNoRoom = 0;
    n64_mod_gfx_level_gone();
}

#ifdef N64_AUTOPLAY
u32 n64_mod_models_waiting(void) {
    u32 bytes = 0;
    for (u32 i = 0; i < sModelCount; i++) {
        if (sModels[i].of == NULL) { bytes += sModels[i].bytes + 32; }
    }
    return bytes;
}
#endif

u32 n64_mod_model_rest(const void *p) {
    for (u32 i = 0; i < sModelCount; i++) {
        u32 at = (const u8 *) p - sModels[i].data;
        if (sModels[i].of != NULL && at < sModels[i].of->size) { return sModels[i].of->size - at; }
    }
    return 0;
}

u32 n64_mod_list_rest(const Gfx *gfx) {
    for (u32 i = 0; i < sModelCount; i++) {
        u32 at = (const u8 *) gfx - sModels[i].data;
        if (sModels[i].of == NULL || at >= sModels[i].of->size) { continue; }
        for (u32 k = 0; k < sCount; k++) {
            const struct laot_List *l = sMods[k].mod->lists;
            for (u32 n = sMods[k].mod->list_count; n != 0; n--, l++) {
                if (l->model == sModels[i].of && at >= l->at && at < l->at + l->length * sizeof(Gfx)) {
                    return l->length - (at - l->at) / sizeof(Gfx);
                }
            }
        }
    }
    return 0;
}

/* a Lua geo function's name, which its geo layout has in its block, and whose it is (geo_process_lua_function) */
bool dynos_actor_get_mod_index_and_token(UNUSED struct GraphNode *graphNode, u32 token, s32 *modIndex, s32 *modFileIndex,
                                         const char **name) {
    for (u32 i = 0; i < sModelCount; i++) {
        const struct laot_Model *m = sModels[i].of;
        if (m == NULL || token - (u32) sModels[i].data >= m->size) { continue; }
        for (u32 k = 0; k < sCount; k++) {
            if (m < sMods[k].mod->models || m >= sMods[k].mod->models + sMods[k].mod->model_count) { continue; }
            *modIndex = k;
            *modFileIndex = 0;
            *name = (const char *) token;
            return true;
        }
    }
    return false;
}

/* ---- by their names, as coopdx's DynOS has them for Lua ---- */

/* one of the mods' rows by the name each starts with, in their order */
static const void *find(const void *rows, u32 count, u32 size, const char *name) {
    u32 low = 0, high = count;
    while (low < high) {
        u32 middle = (low + high) / 2;
        const char *const *row = (const void *) ((const u8 *) rows + middle * size);
        s32 order = strcmp(*row, name);
        if (order == 0) { return row; }
        if (order < 0) { low = middle + 1; } else { high = middle; }
    }
    return NULL;
}
#define FIND(rows, count, name) find(rows, count, sizeof(*(rows)), name)

/* a mod's model; or one of its characters', in their own packs: its name's place in the mod's list of them */
const void *dynos_geolayout_get(const char *name) {
    for (u32 i = 0; i < sCount; i++) {
        const void *model = FIND(sMods[i].mod->models, sMods[i].mod->model_count, name);
        if (model != NULL) { return model; }
        for (u32 k = 0; k < sMods[i].mod->character_count; k++) {
            const struct laot_Character *c = &sMods[i].mod->characters[k];
            for (u32 g = 0; g < ARRAY_COUNT(c->geos); g++) {
                if (c->geos[g] != NULL && strcmp(c->geos[g], name) == 0) { return &c->geos[g]; }
            }
        }
    }
    return NULL;
}

const struct laot_Model *n64_mod_model(u32 i, const char *name, const struct N64ModAssets **of) {
    if (i >= sCount) { return NULL; }
    *of = &sMods[i];
    return FIND(sMods[i].mod->models, sMods[i].mod->model_count, name);
}

/* such a place's model: the character's, loaded if it wasn't (Mario's if it can't be); 0: another asset */
u32 n64_mod_character_model(const void *asset) {
    if (!n64_is_mod_texture(asset)) { return 0; }
    for (u32 i = 0; i < sCount; i++) {
        const struct laot_Character *first = sMods[i].mod->characters;
        u32 k = ((u32) asset - (u32) first) / sizeof(*first);
        if (asset < (const void *) first || k >= sMods[i].mod->character_count) { continue; }
        const struct Character *c = &gCharacters[n64_character_use(n64_character_of_pack(first[k].pack))];
        const u32 ids[] = { c->modelId, c->capModelId, c->capMetalModelId, c->capWingModelId, c->capMetalWingModelId };
        return ids[((const char *const *) asset - first[k].geos) % ARRAY_COUNT(ids)];
    }
    return 0;
}

Gfx *n64_mod_list(const char *name, u32 *length) {
    for (u32 i = 0; i < sCount; i++) {
        const struct laot_List *l = FIND(sMods[i].mod->lists, sMods[i].mod->list_count, name);
        if (l == NULL || n64_mod_model_geo((void *) l->model) == NULL) { continue; }
        for (u32 k = 0; k < sModelCount; k++) {
            if (sModels[k].of != l->model) { continue; }
            sModels[k].kept = true;
            *length = l->length;
            return (Gfx *) (sModels[k].data + l->at);
        }
    }
    return NULL;
}

Collision *dynos_collision_get(const char *name) {
    for (u32 i = 0; i < sCount; i++) {
        const struct laot_Collision *c = FIND(sMods[i].mod->collisions, sMods[i].mod->collision_count, name);
        if (c != NULL) { return (Collision *) c->words; }
    }
    /* one of the game's: what its objects have (n64/tools/anywhere.py); a level's ground is only there with its level */
    const struct N64Builtin *its = n64_builtin(name);
    if (its == NULL || its->kind != N64_BUILTIN_COLLISION || (u32) its->address - REGION_07 < REGION_08 - REGION_07) { return NULL; }
    return its->address;
}

Trajectory *dynos_level_get_trajectory(const char *name) {
    for (u32 i = 0; i < sCount; i++) {
        const struct laot_Trajectory *t = FIND(sMods[i].mod->trajectories, sMods[i].mod->trajectory_count, name);
        if (t != NULL) { return (Trajectory *) t->words; }
    }
    return NULL;
}

static bool ends_as(const char *path, const char *name) {
    u32 length = strlen(path), end = strlen(name);
    return end <= length && strcmp(path + length - end, name) == 0;
}

const struct laot_Sound *n64_mod_sound(const char *name, u32 *rom) {
    for (u32 i = 0; i < sCount; i++) {
        for (u32 k = 0; k < sMods[i].mod->sound_count; k++) {
            const struct laot_Sound *s = &sMods[i].mod->sounds[k];
            if (!ends_as(s->name, name)) { continue; }
            *rom = sMods[i].rom + s->at;
            return s;
        }
    }
    return NULL;
}

const struct laot_Music *n64_mod_music(const char *name, u32 *rom) {
    for (u32 i = 0; i < sCount; i++) {
        for (u32 k = 0; k < sMods[i].mod->music_count; k++) {
            const struct laot_Music *m = &sMods[i].mod->music[k];
            if (!ends_as(m->name, name)) { continue; }
            *rom = sMods[i].rom + m->at;
            return m;
        }
    }
    return NULL;
}

static void info_of(const struct laot_Texture *t, struct TextureInfo *info) {
    *info = (struct TextureInfo) { .texture = (const Texture *) t, .name = t->name, .width = t->width, .height = t->height,
                                   .format = G_IM_FMT_RGBA, .size = G_IM_SIZ_32b };
}

bool dynos_texture_get(const char *name, struct TextureInfo *info) {
    u32 length = strlen(name), at = (length * 31 + name[length / 2] * 7 + name[MAX(length, 1) - 1]) % ARRAY_COUNT(sNamed);
    if (length != 0 && strcmp(sNamed[at].name, name) == 0) {
        *info = sNamed[at].info;
        return true;
    }
    const struct laot_Texture *t = NULL;
    for (u32 i = 0; t == NULL && i < sCount; i++) { t = FIND(sMods[i].mod->textures, sMods[i].mod->texture_count, name); }
    if (t == NULL) { t = FIND(sGame, ARRAY_COUNT(sGame), name); }
    if (t == NULL) { return false; }
    info_of(t, info);
    if (length < sizeof(sNamed[at].name)) {
        strcpy(sNamed[at].name, name);
        sNamed[at].info = *info;
    }
    return true;
}

/* what Lua gives back of it, its row */
bool dynos_texture_get_from_data(const Texture *tex, struct TextureInfo *info) {
    const struct laot_Texture *t = (const struct laot_Texture *) tex;
    struct TextureInfo *known = &sRows[(u32) tex / sizeof(*t) % ARRAY_COUNT(sRows)];
    if (known->texture != tex || tex == NULL) {
        if (!n64_is_mod_texture(tex) || (rom_of(t) == 0 && (t < sGame || t >= sGame + ARRAY_COUNT(sGame)))) { return false; }
        info_of(t, known);
    }
    *info = *known;
    return true;
}
