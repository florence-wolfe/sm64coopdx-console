-- name: Mode Test
-- description: a game mode, on the console (N64_AUTOPLAY_DO=luamod): once it's off the player is where a game starts, with his own stars
-- (n64/src/autoplay.c's leaves_steps).
-- incompatible: gamemode

testErrors = 0
gLevelValues.entryLevel = LEVEL_WF

local frame = 0
hook_event(HOOK_UPDATE, function()
    frame = frame + 1
    if frame == 20 then gMarioStates[0].numStars = 120 end
end)
