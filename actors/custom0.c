#include <ultra64.h>
#include "sm64.h"
#include "surface_terrains.h"
#include "geo_commands.h"
#include "make_const_nonconst.h"

// error_model
#include "error_model/model.inc.c"

#ifndef TARGET_N64 // on the console, in the characters' blocks (n64/characters/)
// luigi_cap
#include "luigi_cap/model.inc.c"

// toad_cap
#include "toad_cap/model.inc.c"
#endif