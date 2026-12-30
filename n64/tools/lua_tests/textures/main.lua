-- name: Texture Test
-- description: a mod's own textures on the console (N64_AUTOPLAY_DO=luamod): found by their names, with the size their mod
-- has them in, and drawn whole, a part, turned, big ones and masks, in the picture that fb.py takes of it; and a model and
-- collision of its own, a platform that Mario stands on; and a sign, whose material and triangles its Lua changes; and
-- animations of its own, a flag's and Mario's, which he has as the mod is turned off (luamod_steps looks what he has then).

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, wanted) check(what, got == wanted, got) end

testErrors = 3 -- the texture's name there isn't, the animation's, and one's that's taken (n64/src/autoplay.c's luamod_steps)

local corners, big, circle = get_texture_info("test_corners"), get_texture_info("test_big"), get_texture_info("test_circle")
is("a texture's name", corners and corners.name, "test_corners")
is("its width", corners.width, 64)
is("a big one's, as its mod has it", big.width, 256)
is("its height", big.height, 256)
is("a mask", circle.name, "test_circle")

-- a font of its own, by the BmFont library: the HUD's font functions take it, and the game's again after
local BmFontPrivate = require("/lib/bmfont-private")
local font = { texture = circle, base_scale = 0.5, common = { base = 6 }, kerningMap = { [65] = { [66] = -2 } }, chars = {
    [65] = { x = 0, y = 0, width = 8, height = 16, xoffset = 1, yoffset = 2, xadvance = 10 },
    [66] = { x = 8, y = 0, width = 8, height = 16, xoffset = 0, yoffset = 0, xadvance = 12 },
} }
djui_hud_set_font(FONT_TINY)
local width, height = djui_hud_measure_text("AB")
check("the game's font, as wide and high as ever", width > 0 and height > 0, width)
djui_hud_set_font(font)
is("the font that's set, a mod's", djui_hud_get_font(), font)
is("a text's width in it: a space, two letters closer together", djui_hud_measure_text("A AB"), (10 + 6 + 10 - 2 + 12) * 0.5)
is("one that isn't a text's", djui_hud_measure_text(5), 0)
local glyphs = {}
BmFontPrivate._process_text("BAB", 2, function(picture, along, scale, which, _, more) glyphs[which] = picture.x .. " " .. along .. " " .. scale .. more end, "!")
is("its letters, each where it goes", table.concat(glyphs, ", "), "8 0 2!, 0 24 2!, 8 40 2!")
djui_hud_set_font(FONT_TINY)
is("the game's again", djui_hud_get_font(), FONT_TINY)
is("as wide as before", djui_hud_measure_text("AB"), width)

local frames, drawn = 0, 0
hook_event(HOOK_ON_HUD_RENDER, function()
    frames = frames + 1
    djui_hud_set_resolution(RESOLUTION_N64)
    djui_hud_set_filter(FILTER_NEAREST)
    djui_hud_set_color(255, 255, 255, 255)
    djui_hud_set_font(FONT_NORMAL)
    djui_hud_set_text_color(255, 0, 0, 255)
    djui_hud_print_text("red", 16, 44, 0.5)
    djui_hud_reset_text_color()
    djui_hud_render_texture(corners, 16, 60, 1, 1) -- in its own colors, whatever the last text's was
    djui_hud_set_font(font)
    djui_hud_print_text("AB A", 16, 130, 1)
    djui_hud_print_text_interpolated("BA", 0, 0, 1, 60, 130, 1)
    djui_hud_set_font(FONT_NORMAL)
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

local E_MODEL_PLATFORM = smlua_model_util_get_id("test_platform_geo")
local COL_PLATFORM = smlua_collision_util_get("test_platform_collision")
check("a model's id, one of the mod's own", E_MODEL_PLATFORM > E_MODEL_MAX - 1, E_MODEL_PLATFORM)
is("the same each time", smlua_model_util_get_id("test_platform_geo"), E_MODEL_PLATFORM)
check("a collision, by its file's name", COL_PLATFORM ~= nil, COL_PLATFORM)

local id_bhvTestPlatform = hook_behavior(nil, OBJ_LIST_SURFACE, true, function(o)
    o.oFlags = OBJ_FLAG_UPDATE_GFX_POS_AND_ANGLE
    o.collisionData = COL_PLATFORM
    o.oCollisionDistance = 1000
end, function(o) load_object_collision_model() end, "bhvTestPlatform")

local platform, updates = nil, 0
hook_event(HOOK_UPDATE, function()
    local m = gMarioStates[0]
    if m.marioObj == nil then return end
    updates = updates + 1
    if updates == 5 then
        platform = spawn_non_sync_object(id_bhvTestPlatform, E_MODEL_PLATFORM, m.pos.x, math.floor(m.pos.y) - 40, m.pos.z, nil) -- (its corners are at whole numbers)
        check("an object with it", platform ~= nil, platform)
        check("its model there", platform.header.gfx.sharedChild ~= nil, nil)
        m.pos.y = m.pos.y + 300
        set_mario_action(m, ACT_FREEFALL, 0)
    end
    if updates == 50 then
        is("Mario on it", m.floor and m.floor.object, platform)
        is("as high as it is", m.pos.y, platform.oPosY + 100)
        is("standing", m.action & ACT_FLAG_AIR, 0)
    end
end)

-- the sign: as it's drawn, its material a copy with another picture, as Flood's floods have theirs
local E_MODEL_SIGN = smlua_model_util_get_id("test_sign_geo")
local UvScroll = require("/lib/uv-scroll")
local material, length = gfx_get_from_name("mat_test_sign")
local triangles = gfx_get_from_name("test_sign_tri")
check("a list by its name, before its model is drawn", material ~= nil and triangles ~= nil, material)
is("its commands, as coopdx has them", length, 11)
is("and by its pointer", gfx_get_length(material), 11)
is("its texture's image where coopdx has it", gfx_get_op(gfx_get_command(material, 5)), G_SETTIMG)
is("none past its end", gfx_get_command(material, 11), nil)
is("a list there isn't", gfx_get_from_name("no_such_list"), nil)

-- commands that a list of its own is given, by the names of the macros that make them
local commands = gfx_create("test_commands", 5)
local function command(i, ...)
    local cmd = gfx_get_command(commands, i)
    gfx_set_command(cmd, ...)
    return cmd
end
is("a list's command, a color", gfx_get_op(command(0, "gsDPSetPrimColor(%i, %i, %i, %i, %i, %i)", 0, 0, 10, 20, 30, 40)), G_SETPRIMCOLOR)
is("its numbers in it", gfx_get_command(commands, 0).w1, 10 << 24 | 20 << 16 | 30 << 8 | 40)
is("another", gfx_get_op(command(1, "gsDPSetEnvColor(1, 2, 3, %i)", 4)), G_SETENVCOLOR)
is("with its own numbers and one of Lua's", gfx_get_command(commands, 1).w1, 0x01020304)
is("a combine, by its inputs' names", gfx_get_op(command(2, "gsDPSetCombineLERP(0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0, 0, 0, 0, TEXEL0)")), G_SETCOMBINE)
is("a texture's as it is", gfx_get_command(commands, 2).w1, 0xFFFCF279)
is("one whose inputs are colors and an alpha", command(2, "gsDPSetCombineLERP(PRIMITIVE, ENVIRONMENT, TEXEL0_ALPHA, ENVIRONMENT, 1, 0, SHADE, 0, 0, 0, 0, COMBINED, 0, 0, 0, COMBINED)").w0, 0xFC3469FF)
is("a list called", gfx_get_display_list(command(3, "gsSPDisplayList(%g)", triangles)), triangles)
gfx_delete(commands)

local signs, images = 0, 0
function test_sign_geo(node, stack)
    signs = signs + 1
    local made = gfx_get_from_name("test_sign_made")
    if made == nil then
        check("the object drawn", geo_get_current_object() ~= nil, nil)
        made = gfx_create("test_sign_made", gfx_get_length(material))
        gfx_copy(made, material, gfx_get_length(material))
        gfx_parse(made, function(cmd, op)
            if op == G_SETTIMG then
                images = images + 1
                gfx_set_command(cmd, "gsDPSetTextureImage(%i, %i, %i, %t)", 0, 2, 16, corners.texture)
            end
        end)
    end
    cast_graph_node(node.next).displayList = made
end

-- its triangles' texture coordinates, two panels' apart: scaled, and each panel's brought back near 0
local scale = 2
check("a list scrolled", UvScroll.hook_scrolling_function("test_sign_tri", function(vtx, made, now)
    now[1], now[2] = made[1] * scale, made[2] * scale
end), nil)
is("one there isn't", UvScroll.hook_scrolling_function("no_such_list", function() end), false)
local vertices = gfx_get_vertex_buffer(gfx_get_command(triangles, 1))
is("its vertices", gfx_get_vertex_count(gfx_get_command(triangles, 1)), 8)
local places = { { 0, 0 }, { 1024, 0 }, { 1024, 1024 }, { 0, 1024 }, { 9000, -9000 }, { 10000, -9000 }, { 10000, -8000 }, { 9000, -8000 } }
local function scrolled(what)
    local wrong = nil
    for i, p in ipairs(places) do
        local first = i <= 4 and 1 or 5
        local v = vtx_get_vertex(vertices, i - 1)
        local got = { v.tu, v.tv }
        for k = 1, 2 do
            local wanted = p[k] * scale - 8191 * ((places[first][k] + places[first + 2][k]) * scale // 16382)
            if got[k] ~= wanted then wrong = i .. ": " .. got[k] .. ", not " .. wanted end
        end
    end
    is(what, wrong, nil)
end

hook_event(HOOK_UPDATE, function()
    local m = gMarioStates[0]
    if m.marioObj == nil then return end
    if updates == 10 then
        spawn_non_sync_object(id_bhvStaticObject, E_MODEL_SIGN, m.pos.x, platform.oPosY + 130, m.pos.z - 500, nil)
        scrolled("its texture coordinates scaled")
        scale = 3
    end
    if updates == 12 then scrolled("and again once the callback's are others") end
    if updates == 40 then
        check("its Lua called as it's drawn", signs > 10, signs)
        is("the images it set", images, 1)
    end
end)

-- a flag that waves, 8 frames: its first half turns one way and its other the other
local E_MODEL_FLAG = smlua_model_util_get_id("test_flag_geo")
local wave = { 0 }
for part = 1, 2 do
    for frame = 0, 7 do wave[#wave + 1] = math.floor(math.sin(frame * math.pi / 4) * 0x2000) * (part == 1 and 1 or -2) end
end
smlua_anim_util_register_animation("test_wave", 0, 0, 0, 0, 8, wave,
    { 1, 0, 1, 0, 1, 0, --[[the first half's]] 1, 0, 8, 1, 1, 0, --[[the other's]] 1, 0, 8, 9, 1, 0 })
-- Mario's, 4 frames: as high as he stands, his arms and legs as they're made, his body turning
local spin = { 0, 189, 0, 0x4000, 0x8000, 0xC000 }
local parts = { 1, 0, 1, 1, 1, 0, 1, 0, 4, 2, 1, 0 }
for _ = 1, 19 * 3 do parts[#parts + 1] = 1; parts[#parts + 1] = 0 end
smlua_anim_util_register_animation("test_spin", 0, 189, 0, 0, 4, spin, parts)

-- and one whose numbers are written out, which stay in the cartridge: moved k to the side, 10 k up and k back in its frame k
smlua_anim_util_register_animation("test_moved", 0, 0, 0, 0, 4,
    { 0, 4, 8, 12, 16, 40, 80, 120, 160, 65536 - 4, 65536 - 8, 65536 - 12, 65536 - 16, 0, 0, 0, 0 },
    { 4, 1, 4, 5, 4, 9, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0 })

-- the hooks of a model's nodes that a mod marks: the flag's second half, which is drawn in its first's limb
local TEST_MARK, before, drawn_, children, far = 77, 0, 0, 0, nil
hook_event(HOOK_BEFORE_GEO_PROCESS, function(node, stack) if node.hookProcess == TEST_MARK then before = before + 1 end end)
hook_event(HOOK_ON_GEO_PROCESS, function(node, stack)
    if node.hookProcess ~= TEST_MARK then return end
    drawn_ = drawn_ + 1
    far = gMatStack[stack].m30 ~= nil
end)
hook_event(HOOK_ON_GEO_PROCESS_CHILDREN, function(node, stack) if node.hookProcess == TEST_MARK + 1 then children = children + 1 end end)

local flag, seen, others, moved = nil, {}, 0, 0
hook_event(HOOK_UPDATE, function()
    local m = gMarioStates[0]
    if m.marioObj == nil then return end
    if updates == 10 then
        flag = spawn_non_sync_object(id_bhvStaticObject, E_MODEL_FLAG, m.pos.x + 550, platform.oPosY + 130, m.pos.z, nil)
        is("no animation yet", flag.header.gfx.animInfo.curAnim, nil)
        smlua_anim_util_set_animation(flag, "test_wave")
        local anim = flag.header.gfx.animInfo.curAnim
        check("an animation of the mod's own", anim ~= nil, anim)
        is("its frames", anim and anim.loopEnd, 8)
        is("its values", anim and anim.valuesLength, 17)
        is("its parts'", anim and anim.indexLength, 18)
        smlua_anim_util_set_animation(flag, "no_such_animation")
        is("one there isn't changes nothing", flag.header.gfx.animInfo.curAnim, anim)
    end
    if updates == 12 then
        local first = flag.header.gfx.sharedChild.children
        first.hookProcess = TEST_MARK + 1
        first.children.hookProcess = TEST_MARK
    end
    if updates == 32 then
        check("a marked node's hooks, before it's drawn", before >= 18, before)
        is("and after", drawn_, before)
        is("one for those in a marked one", children, before)
        is("with where it is", far, true)
        -- where Mario's parts are, as he was last drawn
        local head, feet = gVec3fZero(), m.marioObj.header.gfx.pos
        is("where a part of Mario's is", get_mario_anim_part_pos(m, MARIO_ANIM_PART_HEAD, head), true)
        local high = head.y - feet.y
        check("his head above his feet", high > 60 and high < 250 and math.abs(head.x - feet.x) < 150, high)
        local hand = get_hand_foot_pos_y(m, 0) - feet.y
        check("his hand between them", hand > 20 and hand < high and math.abs(get_hand_foot_pos_x(m, 0) - feet.x) < 150, hand)
    end
    if updates > 10 and updates <= 40 then
        local frame = flag.header.gfx.animInfo.animFrame
        if frame >= 0 and frame < 8 then seen[frame] = true else others = others + 1 end
    end
    if updates == 40 then
        is("each of its frames drawn", #seen, 7) -- (and 0)
        is("none past its end", others, 0)
    end
    if updates == 50 then smlua_anim_util_register_animation("test_spin", 0, 0, 0, 0, 99, { 0 }, { 1, 0 }) end
    if updates > 52 then smlua_anim_util_set_animation(m.marioObj, "test_spin") end
    if updates == 60 then
        local anim = m.marioObj.header.gfx.animInfo.curAnim
        is("Mario's, one of the mod's", anim and anim.loopEnd, 4)
        is("the first of its name", anim and anim.valuesLength, 6)
    end
    if updates > 60 and updates <= 68 then
        smlua_anim_util_set_animation(m.marioObj, "test_moved")
        local by = { x = 0, y = 0, z = 0 }
        find_mario_anim_flags_and_translation(m.marioObj, 0, by)
        if by.x >= 1 and by.x <= 4 and by.y == 10 * by.x and by.z == -by.x then moved = moved + 1 end
    end
    if updates == 68 then
        is("one of numbers written out, its frames", moved, 8)
        is("and how many", m.marioObj.header.gfx.animInfo.curAnim.valuesLength, 17)
        is("and its parts'", m.marioObj.header.gfx.animInfo.curAnim.indexLength, 20)
    end
end)
