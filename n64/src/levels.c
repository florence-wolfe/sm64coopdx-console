/* Levels from packs: a mod's level (its levels/NAME.lvl, the app's netplay/app/src/convert/level.rs makes it a
 * block), numbered from CUSTOM_LEVEL_NUM_START on in the order the packs have them (n64/src/characters.c). A warp
 * to one comes here from levels/scripts.c's script_exec_level_table, as a vanilla level's goes to its segment's
 * script: its block is read into the level region (REGION_07, where a vanilla level's data goes, n64/regions.h),
 * its pointers made to point there, and its level script run. Its collision has the cells it needs (coopdx's extended
 * bounds, src/engine/surface_load.h), more than vanilla's in the level region after its block, and its surfaces and
 * their nodes are in the memory it doesn't use (the rest of the level region, the regions of the segments it doesn't
 * load), then the heap's; a vanilla level's are vanilla's again (lvl_n64_vanilla_cells, the level table's first). */
#include <ultra64.h>
#include <stdio.h>
#include "sm64.h"
#include "level_commands.h"
#include "game/area.h"
#include "n64/regions.h"
#include "n64/src/characters.h"
#include "engine/surface_load.h"

void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */
s32 lvl_n64_custom_level_load(s16 arg, s32 unused);
s32 lvl_n64_vanilla_cells(s16 arg, s32 unused);

#define ALIGN16(val) (((val) + 0xF) & ~0xF)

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
    n64_surface_arena(spans, count);
    printf("levels: %s (level %d) loaded, %u KB in %u us; %u cells a side of %u (%u KB); %u KB lent its surfaces\n",
           a->name, gCurrLevelNum, need / 1024, (u32) ((osGetTime() - start) * 64 / 3000) /* the CPU count: 46.875 MHz */,
           cells, 1u << shift, cellBytes / 1024, lent / 1024);
    return 0;
}

s32 lvl_n64_vanilla_cells(UNUSED s16 arg, UNUSED s32 unused) {
    if (gN64Cells != 16 || gN64CellShift != 10) { n64_surface_cells(16, 10, NULL, NULL); }
    n64_surface_arena(NULL, 0); /* its surfaces each from the heap, as vanilla's */
    return 0;
}
