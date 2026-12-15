#include <ultra64.h>
#include "sm64.h"
#include "geo_commands.h"
#include "make_const_nonconst.h"
#include "custom0.h"

#include "error_model/geo.inc.c" // custom toad_cap
#ifndef TARGET_N64 // on the console, in the characters' blocks (n64/characters/)
#include "luigi_cap/geo.inc.c" // custom luigi_cap
#include "toad_cap/geo.inc.c" // custom toad_cap
#endif
