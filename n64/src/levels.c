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
 * segment 9) has them stand in for the originals (n64_vanilla_copy): its objects' models, and their collision. */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include "sm64.h"
#include "level_commands.h"
#include "game/area.h"
#include "n64/regions.h"
#include "n64/src/characters.h"
#include "n64/src/hidden.h"
#include "engine/surface_load.h"
#include "engine/geo_layout.h"

void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */
s32 lvl_n64_custom_level_load(s16 arg, s32 unused);
s32 lvl_n64_vanilla_cells(s16 arg, s32 unused);

#define ALIGN16(val) (((val) + 0xF) & ~0xF)
void n64_models_forget(void *start, void *end); /* n64/src/models.c */

/* The originals the copies stand in for, each's copy (n64/segments/vanilla_objects.c's, the build's n64_copy_ names). */
#define COPY(type, name) extern const type name[], n64_copy_##name[];
#define COPIES(X) X(GeoLayout, geo_bitdw_000540) X(GeoLayout, bits_geo_000670) X(GeoLayout, ttc_geo_0002E0) \
                  X(GeoLayout, rr_geo_000860) X(Collision, bitdw_seg7_collision_0700F70C) \
                  X(Collision, wf_seg7_collision_rotating_platform) X(Collision, rr_seg7_collision_pendulum)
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

s32 lvl_n64_custom_level_load(UNUSED s16 arg, UNUSED s32 unused) {
    const struct N64LevelAsset *a = n64_level_asset(gCurrLevelNum);
    if (a == NULL) { n64_fatal("levels: a warp to a level no pack has", gCurrLevelNum, 0); }
    u32 need = ALIGN16(a->size + a->relocs * 4 + a->imports * 8);
    u32 cells = a->cells > 16 ? a->cells : 16, shift = a->cellShift >= 10 ? a->cellShift : 10;
    u32 cellBytes = cells > 16 ? 2 * cells * cells * sizeof(SpatialPartitionCell) : 0;
    if (need + cellBytes > REGION_08 - REGION_07) {
        n64_fatal("levels: a level and its cells bigger than the level region", gCurrLevelNum, need + cellBytes);
    }
    OSTime start = osGetTime();
    n64_block_load((u8 *) REGION_07, a->rom, a->size, a->relocs, a->imports, a->firstImport);
    osWritebackDCache((void *) REGION_07, a->size); /* for the RSP, which reads its display lists and textures */
    gN64CustomLevelScript[ENTRY_WORD] = (LevelScript) (REGION_07 + a->script);
    sVanillaStarts = false;
    sCopiesLoaded = a->segments >> 0x09 & 1;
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

s32 lvl_n64_vanilla_cells(UNUSED s16 arg, UNUSED s32 unused) {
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
    return 0;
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
