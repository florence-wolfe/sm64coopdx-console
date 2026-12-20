/* Copies of the vanilla objects a pack's level (n64/src/levels.c) may place whose data is another level's: their
 * models, the collision their behaviors give them, and the textures they read from their level's texture bin. A
 * pack's level has the level region for its own data, so these are a segment of their own, in the texture bins'
 * region (segment 9), which a pack's level doesn't otherwise load; the build gives their symbols n64_copy_ before the
 * originals' (n64/Makefile), and n64/src/levels.c has the copies stand in for the originals while a level that loads
 * them is loaded. Flood Expanded's: BitDW's and BitS's seesaws (on the seesaw behavior's first collision, BitDW's),
 * TTC's rotating hexagon (on the rotating platform behavior's first, WF's) and RR's swinging platform. */
#include <ultra64.h>
#include "sm64.h"
#include "geo_commands.h"
#include "surface_terrains.h"
#include "make_const_nonconst.h"
#include "pc/rom_assets.h"

/* the textures (bin/sky.c, bin/machine.c) */
ROM_ASSET_LOAD_TEXTURE(sky_09000800, "textures/sky/rr_textures.00800.rgba16.inc.c", 0x0033d710, 14883, 0x00000800, 2048);
ROM_ASSET_LOAD_TEXTURE(sky_09001000, "textures/sky/rr_textures.01000.rgba16.inc.c", 0x0033d710, 14883, 0x00001000, 2048);
ROM_ASSET_LOAD_TEXTURE(sky_09007000, "textures/sky/rr_textures.07000.rgba16.inc.c", 0x0033d710, 14883, 0x00007000, 2048);
ROM_ASSET_LOAD_TEXTURE(sky_09007800, "textures/sky/rr_textures.07800.rgba16.inc.c", 0x0033d710, 14883, 0x00007800, 2048);
ROM_ASSET_LOAD_TEXTURE(machine_09001000, "textures/machine/ttc_textures.01000.rgba16.inc.c", 0x0034e760, 12786, 0x00001000, 2048);
ROM_ASSET_LOAD_TEXTURE(machine_09003800, "textures/machine/ttc_textures.03800.rgba16.inc.c", 0x0034e760, 12786, 0x00003800, 2048);

#include "levels/bitdw/seesaw_platform/model.inc.c"
#include "levels/bitdw/seesaw_platform/geo.inc.c"
#include "levels/bitdw/seesaw_platform/collision.inc.c"
#include "levels/bits/areas/1/26/model.inc.c"
#include "levels/bits/areas/1/26/geo.inc.c"
#include "levels/ttc/rotating_hexagon/model.inc.c"
#include "levels/ttc/rotating_hexagon/geo.inc.c"
#include "levels/wf/rotating_platform/collision.inc.c"
#include "levels/rr/swinging_platform/model.inc.c"
#include "levels/rr/swinging_platform/geo.inc.c"
#include "levels/rr/swinging_platform/collision.inc.c"
