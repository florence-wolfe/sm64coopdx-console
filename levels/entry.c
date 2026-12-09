#include <ultra64.h>
#include "sm64.h"
#include "segment_symbols.h"
#include "level_commands.h"

#include "levels/menu/header.h"
#include "levels/scripts.h"

// #include "levels/intro/header.h"

#include "make_const_nonconst.h"

extern const LevelScript level_intro_splash_screen[];
#ifdef TARGET_N64
// The console's: vanilla's title screen and file select, which are its lobby (n64/PORT.md), unless a test
// build starts in the castle grounds (n64/src/n64_main.c), as coopdx does after its own menu.
s32 lvl_n64_menus(s16 arg, s32 unused);
extern const LevelScript level_script_entry_game[];
const LevelScript level_script_entry[] = {
    CALL(/*arg*/ 0, /*func*/ lvl_n64_menus),
    JUMP_IF(/*op*/ OP_EQ, /*arg*/ 0, level_script_entry_game),
    INIT_LEVEL(),
    SLEEP(/*frames*/ 2),
    BLACKOUT(/*active*/ FALSE),
    SET_REG(/*value*/ 0),
    EXECUTE(/*seg*/ 0x14, /*script*/ _introSegmentRomStart, /*scriptEnd*/ _introSegmentRomEnd, /*entry*/ level_intro_splash_screen),
    JUMP(/*target*/ level_script_entry),
};
const LevelScript level_script_entry_game[] = {
    SET_REG(/*value*/ LEVEL_CASTLE_GROUNDS),
    EXECUTE(/*seg*/ 0x14, /*script*/ _introSegmentRomStart, /*scriptEnd*/ _introSegmentRomEnd, /*entry*/ level_main_scripts_entry),
    JUMP(level_script_entry),
};
#else
const LevelScript level_script_entry[] = {
#if 1
    SET_REG(/*value*/ LEVEL_CASTLE_GROUNDS),
    EXECUTE(/*seg*/ 0x14, /*script*/ _introSegmentRomStart, /*scriptEnd*/ _introSegmentRomEnd, /*entry*/ level_main_scripts_entry),
    JUMP(level_script_entry),
#else
    // old behavior (intro)
    INIT_LEVEL(),
    SLEEP(/*frames*/ 2),
    BLACKOUT(/*active*/ FALSE),
    SET_REG(/*value*/ 0),
    EXECUTE(/*seg*/ 0x14, /*script*/ _introSegmentRomStart, /*scriptEnd*/ _introSegmentRomEnd, /*entry*/ level_intro_splash_screen),
    JUMP(/*target*/ level_script_entry),
#endif
};
#endif
