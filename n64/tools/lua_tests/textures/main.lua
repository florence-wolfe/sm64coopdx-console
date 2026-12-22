-- name: Texture Test
-- description: a mod's own textures on the console (N64_AUTOPLAY_DO=luamod): found by their names, with the size their mod
-- has them in, and drawn whole, a part, turned, big ones and masks, in the picture that fb.py takes of it.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, wanted) check(what, got == wanted, got) end

testErrors = 1 -- the name there isn't (n64/src/autoplay.c's luamod_steps)

local corners, big, circle = get_texture_info("test_corners"), get_texture_info("test_big"), get_texture_info("test_circle")
is("a texture's name", corners and corners.name, "test_corners")
is("its width", corners.width, 64)
is("a big one's, as its mod has it", big.width, 256)
is("its height", big.height, 256)
is("a mask", circle.name, "test_circle")

local frames, drawn = 0, 0
hook_event(HOOK_ON_HUD_RENDER, function()
    frames = frames + 1
    djui_hud_set_resolution(RESOLUTION_N64)
    djui_hud_set_filter(FILTER_NEAREST)
    djui_hud_set_color(255, 255, 255, 255)
    djui_hud_render_texture(corners, 16, 60, 1, 1)
    djui_hud_render_texture_tile(corners, 96, 60, 1, 1, 32, 0, 32, 64) -- its right half
    djui_hud_set_rotation(0x2000, 0.5, 0.5)
    djui_hud_render_texture(corners, 176, 60, 0.7, 0.7)
    djui_hud_set_rotation(0, 0, 0)
    djui_hud_render_texture(big, 16, 140, 0.25, 0.25)
    djui_hud_render_texture_tile(big, 96, 140, 0.5, 0.5, 128, 128, 128, 128)
    djui_hud_set_color(255, 128, 0, 255)
    djui_hud_render_texture(circle, 176, 140, 1, 1)
    djui_hud_set_color(255, 255, 255, 128)
    djui_hud_render_texture(corners, 248, 140, 1, 1) -- half seen through
    drawn = drawn + 1
    if frames == 30 then is("one there isn't", get_texture_info("test_nothing"), nil) end
    if frames == 60 then check("drawn each frame", drawn == frames, drawn) end
end)
