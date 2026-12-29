/* Levels from packs: a mod's level (its levels/NAME.lvl, the app's netplay/app/src/convert/level.rs makes it a
 * block), numbered from CUSTOM_LEVEL_NUM_START on in the order the packs have them (n64/src/characters.c). A warp
 * to one comes here from levels/scripts.c's script_exec_level_table, as a vanilla level's goes to its segment's
 * script: its block is read into the level region (REGION_07, where a vanilla level's data goes, n64/regions.h),
 * its pointers made to point there, and its level script run. Its collision has the cells it needs (coopdx's extended
 * bounds, src/engine/surface_load.h), more than vanilla's in the level region after its block, and its surfaces and
 * their nodes are in the memory it doesn't use (the rest of the level region, the regions of the segments it doesn't
 * load), then the heap's; a vanilla level's cells are vanilla's again (lvl_n64_vanilla_cells, the level table's first),
 * and its surfaces in what its segments leave of their regions, then the heap's (n64_vanilla_arena).
 * A level that loads the copies of the vanilla objects whose data is another level's (n64/segments/vanilla_objects.c,
 * segment 9) has them stand in for the originals (n64_vanilla_copy). */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sm64.h"
#include "macros.h"
#include "level_commands.h"
#include "game/area.h"
#include "game/memory.h"
#include "n64/regions.h"
#include "n64/src/characters.h"
#include "n64/src/hidden.h"
#include "engine/surface_load.h"
#include "engine/geo_layout.h"
#include "data/dynos.c.h"
#include "pc/lua/utils/smlua_level_utils.h"

void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */
s32 lvl_n64_custom_level_load(s16 arg, s32 unused);
s32 lvl_n64_vanilla_cells(s16 arg, s32 unused);

#define ALIGN16(val) (((val) + 0xF) & ~0xF)
void n64_models_forget(void *start, void *end); /* n64/src/models.c */

/* The originals the copies stand in for, each's copy (n64/segments/vanilla_objects.c's, the build's n64_copy_ names). */
#define COPY(type, name) extern const type name[], n64_copy_##name[];
#define COPIES(X) X(GeoLayout, geo_bitdw_000540) X(GeoLayout, bits_geo_000670) X(GeoLayout, ttc_geo_0002E0) \
                  X(GeoLayout, rr_geo_000860)
COPIES(COPY)
#undef COPY
#define COPY(type, name) { name, n64_copy_##name },
static const struct { const void *original, *copy; } sCopies[] = { COPIES(COPY) };
#undef COPY
static bool sCopiesLoaded; /* the level loaded loads them */
extern u32 gN64SegmentEnds[32]; /* n64/src/segments.c */
static bool sVanillaStarts; /* a vanilla level from the level table loads, its surfaces' memory not yet taken up */

const void *n64_vanilla_copy(const void *original) {
    for (u32 i = 0; sCopiesLoaded && i < ARRAY_COUNT(sCopies); i++) {
        if (sCopies[i].original == original) { return sCopies[i].copy; }
    }
    return original;
}

/* The level's script run as a vanilla level's (script_exec_level_table's EXECUTE then RETURN), its entry, EXECUTE's
 * last word (ENTRY_WORD), the one the warp goes to: written by lvl_n64_custom_level_load before it. */
#define ENTRY_WORD 5
LevelScript gN64CustomLevelScript[] = {
    CALL(/*arg*/ 0, /*func*/ lvl_n64_custom_level_load),
    EXECUTE(/*seg*/ 0x0E, NULL, NULL, NULL),
    RETURN(),
};

const struct N64LevelAsset *gN64PackLevel;
static u8 *sBlock, *sHeapBlock;            /* where its block is; in the heap, one that has a vanilla level's data in the level region */
static const struct N64LevelArea *sAreas;  /* what its areas have of their own, or NULL */
static s32 sAreaLoaded = -1;               /* the one whose is loaded */

bool n64_level_has(const void *data) {
    return gN64PackLevel != NULL && (u32) data - (u32) sBlock < gN64PackLevel->size;
}

/* A level's memory is another's: its block's, if the heap has it, too. */
static void level_gone(void) {
    void n64_letter_forget(void) __attribute__((long_call)); /* n64/src/letter.c */
    n64_letter_forget();
    gN64PackLevel = NULL;
    sAreas = NULL;
    sAreaLoaded = -1;
    free(sHeapBlock);
    sHeapBlock = NULL;
}

/* Before an area is loaded (src/game/area.c's load_area), what it has of its own, where the last one's was: once the RSP and RDP have
 * drawn the frames that had that. */
void n64_level_area(s32 index) {
    const struct N64LevelArea *a = sAreas;
    if (a == NULL || index == sAreaLoaded) { return; }
    while (a->area != (u32) index) {
        if (a->area == N64_NONE) { return; }
        a++;
    }
    bool n64_drawn_all_sent(void); /* n64/src/characters.c */
    for (u32 i = 0; sAreaLoaded >= 0 && i < 10 && !n64_drawn_all_sent(); i++) {}
    if (a->size != 0) {
        u8 *at = sBlock + ALIGN16(gN64PackLevel->size);
        n64_block_load(at, gN64PackLevel->rom + a->rom, a->size, a->relocs, a->imports, gN64PackLevel->firstImport);
        osWritebackDCache(at, a->size);
        n64_hidden_level(true);
    }
    if (a->skybox != NULL) { load_segment_decompress(0x0A, a->skybox, NULL); }
    sAreaLoaded = index;
    printf("levels: area %d's own: %u KB, %s\n", index, a->size / 1024, a->skybox != NULL ? "a skybox" : "the level's skybox");
}

s32 lvl_n64_custom_level_load(UNUSED s16 arg, UNUSED s32 unused) {
    const struct N64LevelAsset *a = n64_level_asset(gCurrLevelNum);
    if (a == NULL) { n64_fatal("levels: a warp to a level no pack has", gCurrLevelNum, 0); }
    u32 need = ALIGN16(a->size + a->relocs * 4 + a->imports * 8);
    u32 cells = a->cells > 16 ? a->cells : 16, shift = a->cellShift >= 10 ? a->cellShift : 10;
    u32 cellBytes = cells > 16 ? 2 * cells * cells * sizeof(SpatialPartitionCell) : 0;
    bool scenery = a->segments >> 0x07 & 1; /* a vanilla level's, which its script loads */
    level_gone();
    OSTime start = osGetTime();
    if (scenery) {
        sBlock = sHeapBlock = malloc(need);
        if (sBlock == NULL) { n64_fatal("levels: no room in the heap for a level's block", gCurrLevelNum, need); }
    } else {
        sBlock = (u8 *) REGION_07;
    }
    if (!scenery && need > REGION_08 - REGION_07) { n64_fatal("levels: a level bigger than the level region", gCurrLevelNum, need); }
    n64_block_load(sBlock, a->rom, a->size, a->relocs, a->imports, a->firstImport);
    osWritebackDCache(sBlock, a->size); /* for the RSP, which reads its display lists and textures */
    static struct N64LevelAsset sRow; /* (the packs' list may be made again while it's there) */
    sRow = *a;
    gN64PackLevel = &sRow;
    if (a->areas != N64_NONE) {
        sAreas = (const struct N64LevelArea *) (sBlock + a->areas);
        for (const struct N64LevelArea *own = sAreas; own->area != N64_NONE; own++) {
            need = MAX(need, ALIGN16(a->size) + ALIGN16(own->size + own->relocs * 4 + own->imports * 8));
        }
    }
    if (!scenery && need + cellBytes > REGION_08 - REGION_07) {
        n64_fatal("levels: a level and its cells bigger than the level region", gCurrLevelNum, need + cellBytes);
    }
    gN64CustomLevelScript[ENTRY_WORD] = (LevelScript) (sBlock + a->script);
    sCopiesLoaded = !scenery && a->segments >> 0x09 & 1;
    sVanillaStarts = scenery; /* (its surfaces then in what the segments it loads leave of their regions, as a vanilla level's) */
    if (scenery) {
        n64_surface_cells(16, 10, NULL, NULL);
        n64_surface_arena(NULL, 0, 0);
        memset(gN64SegmentEnds, 0, sizeof(gN64SegmentEnds));
        n64_hidden_level(false);
        printf("levels: %s (level %d) loaded, %u KB in the heap in %u us\n", a->name, gCurrLevelNum, need / 1024,
               (u32) ((osGetTime() - start) * 64 / 3000));
        return 0;
    }
    SpatialPartitionCell *cellsAt = cells > 16 ? (SpatialPartitionCell *) (REGION_07 + need) : NULL;
    n64_surface_cells(cells, shift, cellsAt, cells > 16 ? cellsAt + cells * cells : NULL);
    /* the memory it lends its surfaces: the level region's rest, the regions of the segments it doesn't load */
    static const struct { u8 segment; u32 start, end; } sLent[] = {
        { 0x05, REGION_05, REGION_06 }, { 0x06, REGION_06, REGION_07 }, { 0x09, REGION_09, REGION_0A },
        { 0x0A, REGION_0A, REGION_0B }, { 0x0B, REGION_0B, REGION_1A },
    };
    u8 *spans[ARRAY_COUNT(sLent) + 1][2] = { { (u8 *) REGION_07 + need + cellBytes, (u8 *) REGION_08 } };
    u32 count = 1, lent = REGION_08 - (REGION_07 + need + cellBytes);
    for (u32 i = 0; i < ARRAY_COUNT(sLent); i++) {
        if (a->segments >> sLent[i].segment & 1) { continue; }
        spans[count][0] = (u8 *) sLent[i].start;
        spans[count++][1] = (u8 *) sLent[i].end;
        lent += sLent[i].end - sLent[i].start;
    }
    n64_surface_arena(spans, count, a->surfaces);
    n64_hidden_level(true);
    printf("levels: %s (level %d) loaded, %u KB in %u us; %u cells a side of %u (%u KB); %u KB lent its surfaces\n",
           a->name, gCurrLevelNum, need / 1024, (u32) ((osGetTime() - start) * 64 / 3000) /* the CPU count: 46.875 MHz */,
           cells, 1u << shift, cellBytes / 1024, lent / 1024);
    return 0;
}

const LevelScript *n64_custom_level_script(void) {
    return (const LevelScript *) gN64CustomLevelScript[ENTRY_WORD];
}

/* The level table's first (levels/scripts.c): whether the level to go to is a pack's */
s32 lvl_n64_vanilla_cells(UNUSED s16 arg, UNUSED s32 unused) {
    level_gone();
    n64_hidden_level(false);
    if (gN64Cells != 16 || gN64CellShift != 10) { n64_surface_cells(16, 10, NULL, NULL); }
    n64_surface_arena(NULL, 0, 0);
    memset(gN64SegmentEnds, 0, sizeof(gN64SegmentEnds));
    sVanillaStarts = true;
    /* the copies' models forgotten as their segment goes (a texture bin, or the next level's surfaces, in its place) */
    if (sCopiesLoaded) {
        n64_models_forget((void *) REGION_09, (void *) REGION_0A);
        sCopiesLoaded = FALSE;
    }
    return n64_level_asset(gCurrLevelNum) != NULL || gCurrLevelNum >= CUSTOM_LEVEL_NUM_START;
}

/* ---- the moving textures of a pack's level that its mod's Lua names (coopdx's data/dynos_mgr_movtexqc.cpp) ----
 *
 * Registered as its scripts load, each for an area of a level; what a name is of is there with the level. */
static struct { char *name; s16 level, area, type; } *sQuads;
static u32 sQuadCount;

void dynos_movtexqc_register(const char *name, s16 level, s16 area, s16 type) {
    for (u32 i = 0; i < sQuadCount; i++) {
        if (sQuads[i].level == level && sQuads[i].area == area && sQuads[i].type == type) { return; }
    }
    void *more = sQuadCount % 16 == 0 ? realloc(sQuads, (sQuadCount + 16) * sizeof(*sQuads)) : sQuads;
    char *its = more != NULL ? strdup(name) : NULL;
    if (more != NULL) { sQuads = more; }
    if (its == NULL) { return; }
    sQuads[sQuadCount].name = its;
    sQuads[sQuadCount].level = level;
    sQuads[sQuadCount].area = area;
    sQuads[sQuadCount++].type = type;
}

/* as the mods end */
void n64_quads_forget(void) {
    while (sQuadCount != 0) { free(sQuads[--sQuadCount].name); }
    free(sQuads);
    sQuads = NULL;
}

static const struct N64LevelQuads *its_quads(void) {
    return gN64PackLevel != NULL && gN64PackLevel->quads != N64_NONE ? (const struct N64LevelQuads *) (sBlock + gN64PackLevel->quads) : NULL;
}

struct MovtexQuadCollection *dynos_movtexqc_get_from_id(u32 id) {
    for (u32 i = 0; i < sQuadCount; i++) {
        if (sQuads[i].level != gCurrLevelNum || sQuads[i].area != gCurrAreaIndex || sQuads[i].type != (s16) (id & 0xF)) { continue; }
        for (const struct N64LevelQuads *q = its_quads(); q != NULL && q->name != NULL; q++) {
            if (strcmp(q->name, sQuads[i].name) == 0) { return q->quads; }
        }
        return NULL;
    }
    return NULL;
}

struct MovtexQuadCollection *dynos_movtexqc_get_from_index(s32 index) {
    const struct N64LevelQuads *q = its_quads();
    for (; q != NULL && q->name != NULL && index > 0; index--) { q++; }
    return q != NULL && index == 0 ? q->quads : NULL;
}

/* As a level's surfaces' pools are made, its segments loaded: a vanilla level's from what they leave of their regions, 640
 * KB in the castle, 390 in BOB. Not the level region's: the act select, between levels,
 * loads its own there, the last level's surfaces still in the game's lists. */
void n64_vanilla_arena(void) {
    if (!sVanillaStarts) { return; } /* (a pack's level, which has said; the title screen's and file select's: the heap's) */
    sVanillaStarts = false;
    static const struct { u8 segment; u32 start, end; } sLeft[] = {
        { 0x06, REGION_06, REGION_07 }, { 0x05, REGION_05, REGION_06 }, { 0x0A, REGION_0A, REGION_0B }, { 0x09, REGION_09, REGION_0A },
    };
    u8 *spans[ARRAY_COUNT(sLeft)][2];
    for (u32 i = 0; i < ARRAY_COUNT(sLeft); i++) {
        u32 end = gN64SegmentEnds[sLeft[i].segment];
        spans[i][0] = (u8 *) ALIGN16(end != 0 ? end : sLeft[i].start);
        spans[i][1] = (u8 *) sLeft[i].end;
    }
    n64_surface_arena(spans, ARRAY_COUNT(sLeft), 0);
}
