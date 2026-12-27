-- name: Leaves Test
-- description: a mod that changes what a mod can of the game's own, on the console (N64_AUTOPLAY_DO=luamod): all of it is as it was once the
-- mod's off (n64/src/autoplay.c's leaves_steps).

testErrors = 0
gServerSettings.playerInteractions = PLAYER_INTERACTIONS_PVP
gServerSettings.playerKnockbackStrength = 60
gServerSettings.stayInLevelAfterStar = 2
gServerSettings.skipIntro = 1
gServerSettings.bubbleDeath = 0
gServerSettings.nametags = 0
gServerSettings.enablePlayerList = 0
gServerSettings.enablePlayersInLevelDisplay = 0
gNametagsSettings.showHealth = true
gNametagsSettings.showSelfTag = true
gLevelValues.entryLevel = LEVEL_WF

-- one that nothing ends but the mod
local ACT_FOREVER = allocate_mario_action(ACT_GROUP_AIRBORNE | ACT_FLAG_AIR)
hook_mario_action(ACT_FOREVER, function(m) end)

local frame = 0
hook_event(HOOK_UPDATE, function()
    frame = frame + 1
    if frame == 20 then
        gNetworkPlayers[0].overrideModelIndex = CT_LUIGI
        network_player_set_override_palette_color(gNetworkPlayers[0], PANTS, { r = 1, g = 2, b = 3 })
        gFirstPersonCamera.forceYaw = true
        stop_background_music(get_current_background_music()) -- (as one with songs of its own does)
        set_mario_action(gMarioStates[0], ACT_FOREVER, 0)
    elseif frame == 40 then
        obj_set_model_extended(gMarioStates[0].marioObj, E_MODEL_GOOMBA)
    elseif frame == 60 then -- (as a menu does)
        enable_time_stop_including_mario()
    end
end)
