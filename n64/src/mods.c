/* The built-in mods (n64/src/mods.h), and the hooks coopdx dispatches by hand (src/pc/lua/smlua_hooks.c):
 * none of the built-in mods uses those yet, so they call none. */
#include <ultra64.h>
#include "mods.h"

const struct BuiltinMod *const gBuiltinMods[] = {
    &gModFasterSwimming,
};
const u8 gBuiltinModCount = sizeof(gBuiltinMods) / sizeof(gBuiltinMods[0]);
u32 gBuiltinModsEnabled = 0;
STATIC_ASSERT(sizeof(gBuiltinMods) / sizeof(gBuiltinMods[0]) <= 32, "a bit each in gBuiltinModsEnabled");

bool smlua_call_event_hooks_HOOK_ON_HUD_RENDER(UNUSED void (*resetFunc)(void)) { return false; }
bool smlua_call_event_hooks_HOOK_ON_HUD_RENDER_BEHIND(UNUSED void (*resetFunc)(void)) { return false; }
bool smlua_call_event_hooks_HOOK_ON_NAMETAGS_RENDER(UNUSED s32 playerIndex, UNUSED Vec3f pos,
                                                    UNUSED const char **playerNameOverride) { return false; }
bool smlua_call_event_hooks_HOOK_ON_FIND_WALL_COLLISION(UNUSED f32 posX, UNUSED f32 posY, UNUSED f32 posZ,
                                                        UNUSED struct WallCollisionData *colData,
                                                        UNUSED s32 *numCollisions) { return false; }
bool smlua_call_event_hooks_HOOK_ON_FIND_CEIL(UNUSED f32 posX, UNUSED f32 posY, UNUSED f32 posZ,
                                              UNUSED struct Surface **pceil, UNUSED f32 *height) { return false; }
bool smlua_call_event_hooks_HOOK_ON_FIND_FLOOR(UNUSED f32 posX, UNUSED f32 posY, UNUSED f32 posZ,
                                               UNUSED struct Surface **pfloor, UNUSED f32 *height) { return false; }
bool smlua_call_event_hooks_HOOK_ON_FIND_WATER_LEVEL(UNUSED f32 x, UNUSED f32 z, UNUSED f32 *waterLevel) {
    return false;
}
bool smlua_call_event_hooks_HOOK_ON_FIND_POISON_GAS_LEVEL(UNUSED f32 x, UNUSED f32 z, UNUSED f32 *gasLevel) {
    return false;
}
bool smlua_call_event_hooks_HOOK_ON_FIND_SURFACE_ON_RAY(UNUSED Vec3f orig, UNUSED Vec3f dir,
                                                        UNUSED struct Surface **hit_surface, UNUSED Vec3f hit_pos) {
    return false;
}
