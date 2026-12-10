/* HORSE (n64/src/mods/horse.c): what the file select and the lobby ask of it. */
#pragma once
#include <stdbool.h>
#include "types.h"
#include "game/save_file.h"

/* The file the file select's HORSE button starts, as the lobby passes it on (n64/src/lobby.c): a HORSE game,
 * played in file A's place on a save of its own. */
#define N64_HORSE_FILE (NUM_SAVE_FILES + 1)

/* the host's word: A to Z, not terminated at its full length (8) */
const char *n64_horse_word(void);
bool n64_horse_button(void);
void n64_horse_begin(void);
void n64_horse_end(void);
