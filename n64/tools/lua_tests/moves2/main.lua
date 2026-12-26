-- name: [CS] Moves Test 2
-- description: another mod's character for the linked test of characters' own moves (N64_AUTOPLAY_DO=moveslink; moves/make.py makes its
-- actors): it drops things, by numbers that every console has to have for them, though each loads the mods as their players come.
if not _G.charSelectExists then return end

local cs = _G.charSelect
local E_MODEL_DROPPER, E_MODEL_DROP = smlua_model_util_get_id("test_dropper_geo"), smlua_model_util_get_id("test_drop_geo")
local CT_DROPPER = cs.character_add("Test Dropper", { "It drops." }, "the console", { r = 200, g = 0, b = 200 }, E_MODEL_DROPPER, CT_WARIO, "D")

dropperUpdates, dropperRemote, dropperDrops, dropperWrong = 0, 0, 0, 0
local since = 0

local ACT_TEST_SPIN = allocate_mario_action(ACT_GROUP_AIRBORNE | ACT_FLAG_AIR)
hook_mario_action(ACT_TEST_SPIN, function(m) common_air_action_step(m, ACT_JUMP_LAND, CHAR_ANIM_SINGLE_JUMP, 0) end)

local function drop_init(o)
    o.oFlags = OBJ_FLAG_UPDATE_GFX_POS_AND_ANGLE
    network_init_object(o, true, nil)
end
local function drop_loop(o)
    if o.oTimer == 1 then
        dropperDrops = dropperDrops + 1
        if obj_has_model_extended(o, E_MODEL_DROP) == 0 then dropperWrong = dropperWrong + 1 end
    end
    if o.oTimer > 45 then obj_mark_for_deletion(o) end
end
local id_bhvTestDrop = hook_behavior(nil, OBJ_LIST_DEFAULT, true, drop_init, drop_loop, "bhvTestDrop")
dropperAction, dropperBehavior, dropperModel = ACT_TEST_SPIN, id_bhvTestDrop, E_MODEL_DROP

cs.character_hook_moveset(CT_DROPPER, HOOK_MARIO_UPDATE, function(m)
    dropperUpdates = dropperUpdates + 1
    local table = gPlayerSyncTable[m.playerIndex]
    if m.playerIndex == 0 then
        table.drop = E_MODEL_DROP
        since = since + 1
        if since % 60 == 0 then spawn_sync_object(id_bhvTestDrop, E_MODEL_DROP, m.pos.x, m.pos.y + 100, m.pos.z, nil) end
    else
        dropperRemote = dropperRemote + 1
        if table.drop ~= nil and table.drop ~= E_MODEL_DROP then dropperWrong = dropperWrong + 1 end -- (as mods send their numbers themselves)
    end
end)
