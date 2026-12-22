-- name: Music Test
-- description: a mod's own music on the console (N64_AUTOPLAY_DO=luamod): sequences in the place of the game's by their
-- numbers, each with its bank; the console's side (n64/src/autoplay.c's music_steps) looks at the notes that play: which
-- samples, how high, and that none are left; and the level's own once the mod's off.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, wanted) check(what, got == wanted, got) end

testErrors = 3 -- in frame 10's: a sequence there isn't, a bank and a number the game hasn't
smlua_audio_utils_replace_sequence(100, 42, 90, "song")
smlua_audio_utils_replace_sequence(101, 42, 80, "large")

local loads = 0
hook_event(HOOK_ON_SEQ_LOAD, function(player, seq, async)
    loads = loads + 1
    if seq == 102 then return 101 end
end)

local frames = 0
hook_event(HOOK_UPDATE, function()
    if gMarioStates[0].marioObj == nil then return end
    frames = frames + 1
    -- (what music_steps looks for, by the frames after the mod's on)
    if frames == 10 then
        smlua_audio_utils_replace_sequence(100, 42, 90, "no-such-song")
        smlua_audio_utils_replace_sequence(100, 40, 90, "song")
        smlua_audio_utils_replace_sequence(128, 42, 90, "song")
    end
    if frames == 20 then play_music(SEQ_PLAYER_LEVEL, 100, 0) end
    if frames == 27 then
        is("as loud as it's asked to be", get_current_background_music_default_volume(), 90)
        sequence_player_set_tempo(SEQ_PLAYER_LEVEL, 9800)
        is("its tempo set", sequence_player_get_tempo(SEQ_PLAYER_LEVEL), 9800)
    end
    if frames == 30 then play_music(SEQ_PLAYER_ENV, 102, 0) end
    if frames == 38 then is("each load is the hook's to change", loads, 2) end
    if frames == 40 then smlua_audio_utils_replace_sequence(100, 17, 90, "other") end
    if frames == 50 then play_music(SEQ_PLAYER_LEVEL, 100, 0) end
    if frames == 60 then set_background_music(0, SEQ_LEVEL_WATER, 0) end
    if frames == 70 then set_background_music(0, 100, 0) end
end)
