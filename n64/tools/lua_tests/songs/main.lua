-- name: Song Test
-- description: whole songs on the console (N64_AUTOPLAY_DO=luamod): a stream of 22 seconds, played from its middle, round to its
-- start, round where its loop points say, faster; and on again, through a level's load, paused, and to its end; and where it
-- says it is meanwhile. Beside it for a while, a stereo one, from its start and from its middle. The console's side (n64/src/autoplay.c's song_steps) listens to which of its tones the sound chip is
-- sent, and looks at the sound engine's note.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end

local song = audio_stream_load("song.ogg") -- 1000 Hz for a second, 1500 until second 21, 2000 to its end
check("a stream of 22 seconds", song ~= nil and song.isStream, song)
audio_stream_set_volume_channel(song, 2) -- (coopdx's MOD_AUDIO_CHANNEL_SFX)
audio_stream_set_loop_points(song, 0, 0)
check("it doesn't go round of itself", not audio_stream_get_looping(song), true)
check("and plays as fast as its file", audio_stream_get_frequency(song) == 1, audio_stream_get_frequency(song))

local sides = audio_stream_load("sides.mp3") -- its left side 2500 Hz, its right 3000
check("a stereo one of 6 seconds", sides ~= nil and sides.isStream, sides)
audio_stream_set_volume_channel(sides, 2)

local frames, asked, at = 0, 0, 0
local function goes_on(from) asked, at = from, frames end
-- where it is now, if it's gone on from there `faster` times as fast since: within three frames
local function there(what, faster)
    local wanted, is = asked + (frames - at) / 30 * (faster or 1), audio_stream_get_position(song)
    check(what, math.abs(is - wanted) < 0.1 * (faster or 1), is .. ", not " .. wanted)
end

local function first()
    if frames == 12 then
        check("it's at its start", audio_stream_get_position(song) == 0, audio_stream_get_position(song))
        audio_stream_set_looping(song, true)
        check("it's to go round", audio_stream_get_looping(song), false)
        audio_stream_play(song, true, 1)
        goes_on(0)
    end
    if frames == 21 then there("where it is as it plays") end
    if frames == 22 then
        audio_stream_set_position(song, 20.6)
        goes_on(20.6)
        check("where it's asked to go on from, at once", math.abs(audio_stream_get_position(song) - 20.6) < 0.001, audio_stream_get_position(song))
    end
    if frames == 30 then there("on from its middle") end
    if frames == 50 then there("near its end") end
    if frames == 71 then
        asked = asked - 22
        there("round to its start")
    end
    if frames == 72 then -- (its file's samples, 44100 a second)
        audio_stream_set_loop_points(song, 44100 * 21 + 4410, 44100 * 21 + 4410 + 11025) -- (21.1 to 21.35)
        audio_stream_set_position(song, 21.2)
    end
    if frames > 76 and frames < 104 then
        local is = audio_stream_get_position(song)
        if is < 21.09 or is > 21.36 then check("round where its loop points say", false, is) end
    end
    if frames == 104 then
        check("round where its loop points say", true)
        audio_stream_set_frequency(song, 1.25)
        check("faster", audio_stream_get_frequency(song) == 1.25, audio_stream_get_frequency(song))
    end
end

local before, loads = 0, 0
hook_event(HOOK_ON_LEVEL_INIT, function() loads = loads + 1 end)
local function again()
    local is = audio_stream_get_position(song)
    if frames == 12 then
        audio_stream_play(song, false, 1)
        audio_stream_set_position(song, 10) -- (its start isn't heard)
        loads = 0
    end
    if frames == 30 then warp_to_level(LEVEL_CCM, 1, 1) end
    if frames > 13 and frames <= 70 then -- each frame it's where it was, or up to 3 frames further on
        if is < before or is > before + 0.11 then check("on through a level's load", false, before .. ", then " .. is) end
    end
    if frames == 70 then
        check("on through a level's load", loads == 1 and is > 11 and is < 12.1, loads .. " loads, " .. is)
        audio_stream_pause(song)
        before = is
    end
    if frames == 75 then
        check("paused, it's where it was", math.abs(is - before) < 0.001, is)
        audio_stream_play(song, false, 1)
    end
    if frames == 78 then
        check("played again, it starts anew", is < 0.2, is)
        audio_stream_set_position(song, 21.5)
    end
    if frames == 99 then check("at its end, once it's there", math.abs(is - 22) < 0.01, is) end
    if frames <= 70 then before = is end
end

local second = mod_storage_load("again") ~= nil -- (the test has it off and on again)
if second then mod_storage_remove("again") else mod_storage_save("again", "1") end
hook_event(HOOK_UPDATE, function()
    if gMarioStates[0].marioObj == nil or song == nil then return end
    frames = frames + 1
    local starts = second and 50 or 80
    if frames == starts then
        audio_stream_play(sides, true, 1)
        if second then audio_stream_set_position(sides, 3) end
    end
    if frames == starts + 10 then
        local is, from = audio_stream_get_position(sides), second and 3 or 0
        check("where a stereo one is", is > from + 0.2 and is < from + 0.4, is)
    end
    if frames == starts + 12 then audio_stream_stop(sides) end
    if second then again() else first() end
end)
