/* coopdx's Waluigi, a block of its own that the console loads into its character pool when a player picks it
 * (n64/src/characters.c, n64/characters/coopdx.json): its body's and caps' models, as the console draws them
 * ($(BUILD_DIR)/n64gen/actors, n64/tools/rdp_models.py), and their geo layouts (waluigi_geo.c, compiled on their
 * own, as their headers declare the models' display lists otherwise than the models do). */
#include <ultra64.h>
#include "sm64.h"
#include "make_const_nonconst.h"

#include "waluigi/model.inc.c"
#include "waluigi_cap/model.inc.c"
