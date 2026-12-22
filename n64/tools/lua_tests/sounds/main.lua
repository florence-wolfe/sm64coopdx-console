-- name: Sound Test
-- description: a mod's own sounds on the console (N64_AUTOPLAY_DO=luamod): found by their files' names, samples and streams,
-- and what they give; the console's side (n64/src/autoplay.c's sound_steps) listens to what the sound chip is sent for each
-- tone's part of it: as loud as asked, to the right, stopped, three at once, and none once the mod's off.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, wanted) check(what, got == wanted, got) end

testErrors = 3 -- in frame 20's (n64/src/autoplay.c's luamod_steps)

local tone = audio_sample_load("tone-1000.ogg")
local short = audio_sample_load("tone-3000.aiff")
local others = { audio_sample_load("tone-1500.ogg"), audio_sample_load("tone-2000.mp3") }
local stream = audio_stream_load("tone-2500.ogg")
local unread = audio_sample_load("unread.mp3")
check("a sample by its file's name", tone ~= nil and tone.loaded, tone)
is("no stream", tone and tone.isStream, false)
is("the same each time", audio_sample_load("tone-1000.ogg"), tone)
check("a stream", stream ~= nil and stream.isStream, stream)
check("one that can't be read, silent", unread ~= nil and unread.loaded, unread)
if stream ~= nil then
    audio_stream_set_volume_channel(stream, 2) -- (coopdx's MOD_AUDIO_CHANNEL_SFX)
    audio_stream_set_looping(stream, false)
end

local frames = 0
local function ahead(right) -- a place 100 units before the camera, or to its right
    local yaw = calculate_yaw(gLakituState.pos, gLakituState.focus)
    local a = right and yaw - 0x4000 or yaw
    return { x = gLakituState.pos.x + 100 * sins(a), y = gLakituState.pos.y, z = gLakituState.pos.z + 100 * coss(a) }
end
hook_event(HOOK_UPDATE, function()
    if gMarioStates[0].marioObj == nil or tone == nil then return end
    frames = frames + 1
    if frames == 20 then
        is("one there isn't", audio_sample_load("no-such-sound.ogg"), nil)
        is("a sample's no stream", audio_stream_load("tone-1000.ogg"), nil)
        audio_stream_play(tone, true, 1)
        audio_sample_play(unread, ahead(), 1)
    end
    -- (what sound_steps listens for, by the frames after the mod's on)
    if frames == 30 then audio_sample_play(tone, ahead(), 1) end
    if frames == 42 then audio_sample_stop(tone) end
    if frames == 50 then audio_sample_play(tone, ahead(true), 0.5) end
    if frames == 62 then audio_sample_stop(tone) end
    if frames == 66 then audio_stream_play(stream, true, 1) end
    if frames == 68 then audio_stream_play(stream, true, 1) end -- again from its start, not twice
    if frames == 76 then audio_stream_set_volume(stream, 0.5) end
    if frames == 84 then audio_stream_stop(stream) end
    if frames == 88 then -- four at once: the first gives way
        audio_sample_play(tone, ahead(), 1)
        audio_sample_play(others[1], ahead(), 1)
        audio_sample_play(others[2], ahead(), 1)
        audio_sample_play(short, ahead(), 1)
    end
    if frames == 104 then audio_sample_play(tone, ahead(), 1) end -- and on as the mod's turned off
end)
