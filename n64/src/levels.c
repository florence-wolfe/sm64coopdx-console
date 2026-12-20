/* Levels from packs: a mod's level (its levels/NAME.lvl, the app's netplay/app/src/convert/level.rs makes it a
 * block), numbered from CUSTOM_LEVEL_NUM_START on in the order the packs have them (n64/src/characters.c). A warp
 * to one comes here from levels/scripts.c's script_exec_level_table, as a vanilla level's goes to its segment's
 * script: its block is read into the level region (REGION_07, where a vanilla level's data goes, n64/regions.h),
 * its pointers made to point there, and its level script run. */
#include <ultra64.h>
#include <stdio.h>
#include "sm64.h"
#include "level_commands.h"
#include "game/area.h"
#include "n64/regions.h"
#include "n64/src/characters.h"

void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */
s32 lvl_n64_custom_level_load(s16 arg, s32 unused);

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
    if (need > REGION_08 - REGION_07) { n64_fatal("levels: a level bigger than the level region", gCurrLevelNum, need); }
    OSTime start = osGetTime();
    n64_block_load((u8 *) REGION_07, a->rom, a->size, a->relocs, a->imports, a->firstImport);
    osWritebackDCache((void *) REGION_07, a->size); /* for the RSP, which reads its display lists and textures */
    gN64CustomLevelScript[ENTRY_WORD] = (LevelScript) (REGION_07 + a->script);
    printf("levels: %s (level %d) loaded, %u KB in %u us\n", a->name, gCurrLevelNum, need / 1024,
           (u32) ((osGetTime() - start) * 64 / 3000) /* the CPU count: 46.875 MHz */);
    return 0;
}
