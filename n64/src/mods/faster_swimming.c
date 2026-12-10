/* coopdx's Faster Swimming (mods/faster-swimming.lua): everyone swims twice as fast. */
#include <ultra64.h>
#include "sm64.h"
#include "n64/src/mods.h"

static bool before_phys_step(struct MarioState *m, UNUSED s32 stepType, UNUSED u32 stepArg,
                             UNUSED s32 *stepResultOverride) {
    if (!(m->action & ACT_FLAG_SWIMMING)) { return false; }
    m->vel[0] *= 2.0f;
    m->vel[2] *= 2.0f;
    if (m->action != ACT_WATER_PLUNGE && m->action != ACT_BACKWARD_WATER_KB && m->action != ACT_FORWARD_WATER_KB
        && m->action != ACT_DROWNING) {
        m->vel[1] *= 2.0f;
    }
    return false;
}

const struct BuiltinMod gModFasterSwimming = {
    .name = "Faster Swimming",
    .description = "Everyone swims faster.",
    .hooks = { .HOOK_BEFORE_PHYS_STEP = before_phys_step },
};
