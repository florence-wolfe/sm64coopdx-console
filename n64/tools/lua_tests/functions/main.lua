-- name: Function Test
-- description: coopdx's functions for Lua, called on the console (N64_AUTOPLAY_DO=luamod): what each gives.

-- as the console's own tests log theirs (n64/src/autoplay.c, read by n64/tools/checks.py)
local function check(what, ok, got)
    local n = math.type(tonumber(got)) and math.floor(tonumber(got)) or 0
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (" .. n .. ")")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, wanted) check(what, got == wanted, got) end
local function near(what, got, wanted, by)
    check(what, type(got) == "number" and math.abs(got - wanted) <= (by or 0.001), got)
end
local function vec(x, y, z) return { x = x, y = y, z = z } end
local function vec_near(what, v, x, y, z)
    check(what, math.abs(v.x - x) + math.abs(v.y - y) + math.abs(v.z - z) < 0.01, v.x)
    if math.abs(v.x - x) + math.abs(v.y - y) + math.abs(v.z - z) >= 0.01 then print("lua: ", v.x, v.y, v.z) end
end

-- numbers
near("sins", sins(0x4000), 1)
near("coss", coss(0x8000), -1)
is("atan2s", atan2s(1, 1), 0x2000)
is("degrees_to_sm64", degrees_to_sm64(90), 0x4000)
near("sm64_to_radians", sm64_to_radians(0x4000), math.pi / 2)
is("approach_f32 up", approach_f32(0, 10, 3, 4), 3)
is("approach_f32 down", approach_f32(0, -10, 3, 4), -4)
is("approach_f32_symmetric", approach_f32_symmetric(0, 10, 4), 4)
is("approach_f32_asymptotic", approach_f32_asymptotic(0, 10, 0.5), 5)
is("approach_s16_asymptotic", approach_s16_asymptotic(0, 100, 4), 25)

-- vectors, Lua's tables as coopdx's functions write them
local v = vec(1, 2, 3)
vec_near("vec3f_copy", vec3f_copy(vec(0, 0, 0), v), 1, 2, 3)
vec3f_add(v, vec(10, 20, 30))
vec_near("vec3f_add writes its table", v, 11, 22, 33)
vec3f_sub(v, vec(1, 2, 3))
vec_near("vec3f_sub", v, 10, 20, 30)
near("vec3f_dist", vec3f_dist(vec(0, 0, 0), vec(3, 4, 0)), 5)
near("vec3f_hdist", vec3f_hdist(vec(0, 9, 0), vec(3, 0, 4)), 5)
v = vec(0, 0, 100)
vec3f_rotate_zxy(v, vec(0, 0x4000, 0))
vec_near("vec3f_rotate_zxy, a quarter turn", v, 100, 0, 0)
is("calculate_yaw", calculate_yaw(vec(0, 0, 0), vec(100, 0, 0)), 0x4000)
is("calculate_pitch", calculate_pitch(vec(0, 0, 0), vec(0, 100, 100)), 0x2000)

-- matrices, sixteen numbers which coopdx's functions write under two names each: into each kind of table that a script may give them for it,
-- again and again, and into the game's own; against the same done here
do
    local names, letters = {}, "abcdefghijklmnop"
    for i = 0, 15 do names[i] = "m" .. i // 4 .. i % 4 end
    local function product(a, b)
        local out = {}
        for i = 0, 15 do
            local row, column = i // 4 * 4, i % 4
            out[i] = a[names[row]] * b[names[column]] + a[names[row + 1]] * b[names[4 + column]] + a[names[row + 2]] * b[names[8 + column]]
            if row == 12 then out[i] = out[i] + b[names[12 + column]] end
            if column == 3 then out[i] = row == 12 and 1 or 0 end
        end
        return out
    end
    local function apart(m, wanted)
        local most = 0
        for i = 0, 15 do
            local one, other = m[names[i]], m[letters:sub(i + 1, i + 1)]
            if type(one) ~= "number" or one ~= other then return 1000 + i end
            most = math.max(most, math.abs(one - wanted[i]))
        end
        return most
    end
    local function turned(i)
        local c, s = coss(i * 0x900), sins(i * 0x900)
        return { m00 = c, m01 = 0, m02 = -s, m03 = 0, m10 = 0, m11 = 1, m12 = 0, m13 = 0, m20 = s, m21 = 0, m22 = c, m23 = 0, m30 = i, m31 = 2, m32 = -0.5, m33 = 1 }
    end
    local function whole() return { m00 = 1, m01 = 0, m02 = 0, m03 = 0, m10 = 0, m11 = 1, m12 = 0, m13 = 0, m20 = 0, m21 = 0, m22 = 1, m23 = 0, m30 = 0, m31 = 0, m32 = 0, m33 = 1 } end
    local function listed() local t = {} for i = 0, 15 do t[names[i]] = i end return t end
    local kept, more, written = whole(), whole(), 0
    more.name, more[1] = "more", "one"
    local kinds = {
        { "a table of constants", whole }, { "one made name by name", listed }, { "one written before", function() return kept end },
        { "one with more in it", function() return more end }, { "one worked out", function() return turned(3) end },
        { "one with a metatable", function() return setmetatable(whole(), { __newindex = function(t, k, v) written = written + 1 rawset(t, k, v) end }) end },
        { "the game's own", function() return gMatStack[1] end },
    }
    local was = whole()
    mtxf_copy(was, gMatStack[1])
    for _, kind in ipairs(kinds) do
        local most, count = 0, 0
        for i = 1, 5 do
            local out, a, b = kind[2](), turned(i), turned(i * 7)
            if i == 4 then mtxf_copy(gMatStack[2], a) a = gMatStack[2] end
            mtxf_mul(out, a, b)
            most = math.max(most, apart(out, product(a, b)))
            if type(out) == "table" then for _ in pairs(out) do count = count + 1 end end
        end
        check("mtxf_mul into " .. kind[1], most < 0.001, most * 1000)
        is("its names", count, type(kind[2]()) ~= "table" and 0 or kind[1]:find("more") and 170 or 160)
    end
    is("a metatable's __newindex, for the names it hadn't", written, 80)
    is("one with more in it has that still", more.name .. more[1], "moreone")
    mtxf_copy(gMatStack[1], was)
    local out, again = whole(), whole()
    mtxf_inverse(out, turned(5))
    mtxf_mul(again, turned(5), out)
    local unit = {} for i = 0, 15 do unit[i] = i % 5 == 0 and 1 or 0 end
    check("mtxf_inverse", apart(again, unit) < 0.001, apart(again, unit) * 1000)
end

-- tables and text
local deep = { a = { 1 } }
is("table_copy, its tables the same", table_copy(deep).a, deep.a)
is("a copy as a metatable", setmetatable({}, table_copy({ __index = { a = 5 } })).a, 5)
v = vec(3, 0, 4)
vec3f_normalize(v)
vec_near("vec3f_normalize", v, 0.6, 0, 0.8)
v = vec(0, 0, 0)
vec3f_cross(v, vec(1, 0, 0), vec(0, 1, 0))
vec_near("vec3f_cross", v, 0, 0, 1)
near("vec3f_dot", vec3f_dot(vec(1, 2, 3), vec(4, 5, 6)), 32)
is("radians_to_sm64", radians_to_sm64(math.pi / 2), 0x4000)
is("abs_angle_diff", abs_angle_diff(0x7000, -0x7000), 0x2000)
local random = random_float()
check("random_float", random >= 0 and random < 1, random * 1000)
local copy = table_deepcopy(deep)
check("table_deepcopy, its tables copied", copy.a ~= deep.a and copy.a[1] == 1, copy.a[1])
is("get_uncolored_string", get_uncolored_string("\\#ff0000\\red"), "red")
is("return_self", return_self(5), 5)

-- the game and its players
local m = gMarioStates[0]
is("network_is_server", network_is_server(), true)
is("network_is_moderator", network_is_moderator(), false)
is("network_local_index_from_global", network_local_index_from_global(gNetworkPlayers[0].globalIndex), 0)
is("network_global_index_from_local", network_global_index_from_local(0), gNetworkPlayers[0].globalIndex)
check("is_player_active", is_player_active(m) ~= 0, is_player_active(m))
is("network_get_player_text_color_string", network_get_player_text_color_string(0):sub(1, 2), "\\#")
network_player_set_description(gNetworkPlayers[0], "tested", 1, 2, 3, 255)
is("network_player_set_description", gNetworkPlayers[0].description, "tested")
network_player_set_description(gNetworkPlayers[0], "", 0, 0, 0, 0)
is("get_level_course_num", get_level_course_num(LEVEL_BOB), COURSE_BOB)
is("get_level_name", get_level_name(COURSE_BOB, LEVEL_BOB, 1), "Bob-Omb Battlefield")
is("get_star_name", get_star_name(COURSE_BOB, 1), "Big Bob-Omb On The Summit")
is("get_level_name_ascii in capitals", get_level_name_ascii(COURSE_BOB, LEVEL_BOB, 1, 1), "BOB-OMB BATTLEFIELD")
check("get_global_timer", get_global_timer() > 0, get_global_timer())
check("get_time", math.type(get_time()) == "integer" and get_time() >= 0, get_time())
is("get_date_and_time", get_date_and_time().year, 126)
is("get_dialog_id, none", get_dialog_id(), -1)
check("clock_is_date", clock_is_date(get_date_and_time().month + 1, get_date_and_time().day), 0)
check("get_current_save_file_num", get_current_save_file_num() >= 1 and get_current_save_file_num() <= 4, get_current_save_file_num())
is("network_player_connected_count", network_player_connected_count(), 1)
is("network_player_from_global_index", network_player_from_global_index(gNetworkPlayers[0].globalIndex), gNetworkPlayers[0])
is("network_discord_id_from_local_index", network_discord_id_from_local_index(0), "0")
is("get_coopnet_id", get_coopnet_id(0), "-1")
is("network_check_singleplayer_pause", network_check_singleplayer_pause(), false)
is("is_game_paused", is_game_paused(), false)
is("is_transition_playing", type(is_transition_playing()), "boolean")
is("djui_is_chatbox_open, no chat", djui_is_chatbox_open(), false)
djui_console_toggle()
is("djui_console_is_open, no console", djui_console_is_open(), false)
is("djui_language_get", djui_language_get("PLAYER_LIST", "NAME"), "name")
is("djui_language_get of none", djui_language_get("PLAYER_LIST", "NOTHING"), "NOTHING")
is("djui_menu_get_theme", type(djui_menu_get_theme().interactables.textColor.r), "number")
check("djui_menu_get_font", djui_menu_get_font() == FONT_NORMAL or djui_menu_get_font() == FONT_ALIASED, djui_menu_get_font())
set_window_title("no window here")
reset_window_title()
is("djui_set_popup_disabled_override, as Lua started", djui_is_popup_disabled(), false) -- (set below: undone as it stops)
djui_set_popup_disabled_override(true)
is("djui_set_popup_disabled_override", djui_is_popup_disabled(), true)
djui_reset_popup_disabled_override()
is("get_active_mod", get_active_mod().name, "Function Test")
is("get_behavior_name_from_id", get_behavior_name_from_id(id_bhvMario), "bhvMario")
set_volume_level(64)
near("set_volume_level", get_volume_level(), 64, 0.5)
set_volume_level(127)

is("get_local_discord_id", get_local_discord_id(), "0")
check("allocate_mario_action", allocate_mario_action(ACT_GROUP_AIRBORNE | ACT_FLAG_AIR) & ACT_FLAG_CUSTOM_ACTION ~= 0, 0)
is("camera_config_is_free_cam_enabled", camera_config_is_free_cam_enabled(), false)
camera_config_enable_free_cam(true)
camera_config_enable_collisions(false)
camera_config_set_x_sensitivity(5)
is("camera_config, no free camera", camera_config_is_free_cam_enabled(), false)
is("camera_config_get_x_sensitivity", camera_config_get_x_sensitivity(), 100)
is("camera_config_is_mouse_look_enabled", camera_config_is_mouse_look_enabled(), false)
is("djui_is_playerlist_open", djui_is_playerlist_open(), false)
is("djui_attempting_to_open_playerlist", djui_attempting_to_open_playerlist(), false)
local tempo = sequence_player_get_tempo(SEQ_PLAYER_LEVEL)
sequence_player_set_tempo(SEQ_PLAYER_LEVEL, tempo + 10)
is("sequence_player_set_tempo", sequence_player_get_tempo(SEQ_PLAYER_LEVEL), tempo + 10)
sequence_player_set_tempo(SEQ_PLAYER_LEVEL, tempo)

-- a player's colors
local np = gNetworkPlayers[0]
local shirt = network_player_get_palette_color(np, SHIRT)
network_player_set_override_palette_color(np, SHIRT, { r = 1, g = 2, b = 3 })
local other = network_player_get_override_palette_color(np, SHIRT)
is("network_player_set_override_palette_color", other.r + other.g * 256 + other.b * 65536, 1 + 2 * 256 + 3 * 65536)
network_player_reset_override_palette(np)
is("network_player_reset_override_palette", network_player_get_override_palette_color(np, SHIRT).g, shirt.g)

-- the HUD's numbers, the time stopped, the sky
local coins = hud_get_value(HUD_DISPLAY_COINS)
hud_set_value(HUD_DISPLAY_COINS, 77)
is("hud_set_value", hud_get_value(HUD_DISPLAY_COINS), 77)
hud_set_value(HUD_DISPLAY_COINS, coins)
hud_hide()
is("hud_is_hidden", hud_is_hidden(), true)
hud_show()
is("hud_show", hud_is_hidden(), false)
enable_time_stop()
is("enable_time_stop", get_time_stop_flags() & TIME_STOP_ENABLED, TIME_STOP_ENABLED)
clear_time_stop_flags(TIME_STOP_ENABLED)
is("clear_time_stop_flags", get_time_stop_flags() & TIME_STOP_ENABLED, 0)
is("the sky's color as Lua started", get_skybox_color(0), 255) -- (set here: undone as it stops)
set_skybox_color(0, 10)
is("set_skybox_color", get_skybox_color(0), 10)
is("the pause menu as Lua started", is_pause_menu_hidden(), false)
set_pause_menu_hidden(true)
is("get_vertex_color, no such colors", get_vertex_color(0) + get_fog_color(1) + get_lighting_color(2), 3 * 255)
is("get_fog_intensity", get_fog_intensity(), 1)
is("le_is_enabled, no such lights", le_is_enabled(), false)
is("le_add_light, none", le_add_light(0, 0, 0, 1, 2, 3, 100, 1), -1)

-- texts: the names and dialogs of the game's, replaced and back, and as the game has them when Lua starts
is("a course's name as Lua started", get_level_name(COURSE_WF, LEVEL_WF, 1), "Whomp's Fortress") -- (replaced below, and left)
is("a dialog as Lua started", smlua_text_utils_dialog_is_replaced(DIALOG_001), false)
check("smlua_text_utils_dialog_get", smlua_text_utils_dialog_get(DIALOG_000).text:sub(1, 3) == "Wow", #smlua_text_utils_dialog_get(DIALOG_000).text)
smlua_text_utils_dialog_replace(DIALOG_000, 1, 3, 30, 200, "Hello\nthere")
local dialog = smlua_text_utils_dialog_get(DIALOG_000)
check("smlua_text_utils_dialog_replace", dialog.text == "Hello\nthere" and dialog.linesPerBox == 3 and dialog.leftOffset == 30 and dialog.width == 200, dialog.linesPerBox)
is("smlua_text_utils_dialog_is_replaced", smlua_text_utils_dialog_is_replaced(DIALOG_000), true)
smlua_text_utils_dialog_restore(DIALOG_000)
check("smlua_text_utils_dialog_restore", not smlua_text_utils_dialog_is_replaced(DIALOG_000) and smlua_text_utils_dialog_get(DIALOG_000).text:sub(1, 3) == "Wow", 0)
smlua_text_utils_dialog_replace(DIALOG_001, 1, 3, 30, 200, "left so")
local new = smlua_text_utils_allocate_dialog()
smlua_text_utils_dialog_replace(new, 1, 4, 30, 200, "one more")
check("smlua_text_utils_allocate_dialog", new >= DIALOG_COUNT and smlua_text_utils_dialog_get(new).text == "one more", new)
is("smlua_text_utils_course_name_get, the game's", smlua_text_utils_course_name_get(COURSE_BOB):sub(4), "BOB-OMB BATTLEFIELD")
is("smlua_text_utils_course_name_mod_index, nobody's", smlua_text_utils_course_name_mod_index(COURSE_BOB), -1)
smlua_text_utils_course_name_replace(COURSE_BOB, "TESTING GROUND")
is("smlua_text_utils_course_name_replace", smlua_text_utils_course_name_get(COURSE_BOB), "TESTING GROUND")
is("in the game", get_level_name(COURSE_BOB, LEVEL_BOB, 1), "Testing Ground")
is("smlua_text_utils_course_name_mod_index", smlua_text_utils_course_name_mod_index(COURSE_BOB), get_active_mod().index)
smlua_text_utils_course_name_reset(COURSE_BOB)
is("smlua_text_utils_course_name_reset", get_level_name(COURSE_BOB, LEVEL_BOB, 1), "Bob-Omb Battlefield")
smlua_text_utils_act_name_replace(COURSE_BOB, 1, "FIRST ONE")
is("smlua_text_utils_act_name_replace", get_star_name(COURSE_BOB, 1), "First One")
smlua_text_utils_act_name_reset(COURSE_BOB, 1)
is("smlua_text_utils_act_name_reset", get_star_name(COURSE_BOB, 1), "Big Bob-Omb On The Summit")
smlua_text_utils_act_name_replace(COURSE_BITDW, 7, "a name the game has no place for")
is("an act's the game has no place for", smlua_text_utils_act_name_get(COURSE_BITDW, 7), "a name the game has no place for")
smlua_text_utils_course_acts_replace(COURSE_WF, " 2 FORT", "A", "B", "C", "D", "E", "F")
check("smlua_text_utils_course_acts_replace", get_level_name(COURSE_WF, LEVEL_WF, 1) == "Fort" and get_star_name(COURSE_WF, 6) == "F", 0)
local secrets = smlua_text_utils_castle_secret_stars_get()
smlua_text_utils_castle_secret_stars_replace("SECRETS")
is("smlua_text_utils_castle_secret_stars_replace", smlua_text_utils_castle_secret_stars_get(), "SECRETS")
smlua_text_utils_castle_secret_stars_reset()
is("and back", smlua_text_utils_castle_secret_stars_get(), secrets)
smlua_text_utils_extra_text_replace(0, "EXTRA")
is("smlua_text_utils_extra_text_replace", smlua_text_utils_extra_text_get(0), "EXTRA")

-- levels' scripts and collision: the one the player is in, whole; of another, what isn't in its own data
local areas, king, macros, chomps = 0, nil, 0, 0
level_script_parse(LEVEL_BOB, function(area, object, ids, args, models)
    if area then areas = areas + 1 end
    if object and object.behavior == id_bhvKingBobomb then king = object end
    if object and object.behavior == id_bhvChainChompGate then chomps = chomps + 1 end
    for i, id in pairs(ids or {}) do
        if id == id_bhvGoombaTripletSpawner and args[i] and models[i] then macros = macros + 1 end
    end
end)
is("level_script_parse, areas", areas, 1)
check("an object", king ~= nil and king.posX == 1636 and king.posY == 4242 and king.posZ == -5567 and king.yaw == -26760, king and king.yaw)
is("another's", chomps, 1)
check("macro objects", macros > 0, macros)
areas = 0
level_script_parse(LEVEL_CCM, function(area, object, ids)
    if area then areas = areas + 1 elseif not (object or ids) then areas = areas + 100 end
end)
is("another level's areas", areas, 2)
is("level_is_vanilla_level", level_is_vanilla_level(LEVEL_BOB), true)
local types = smlua_collision_util_find_surface_types(smlua_collision_util_get_level_collision(LEVEL_BOB, 1))
local walls = false
for _, t in pairs(types) do walls = walls or t == SURFACE_NOT_SLIPPERY end
check("smlua_collision_util_find_surface_types", walls and #types > 3, #types)
is("another level's collision, which isn't here", smlua_collision_util_get_level_collision(LEVEL_CCM, 1), nil)
is("nor its types", smlua_collision_util_find_surface_types(nil), nil)
check("area_get_warp_node", area_get_warp_node(0x0A) ~= nil and area_get_warp_node(0x77) == nil, 0)

-- ground a mod makes
local x, z = m.pos.x // 1, m.pos.z // 1
local ground = smlua_collision_add_surface(false, SURFACE_DEFAULT, vec(x - 500, 7000, z - 500), vec(x, 7000, z + 500), vec(x + 500, 7000, z - 500))
check("smlua_collision_add_surface", ground ~= nil, 0)
if ground ~= nil then
    near("found under one", find_floor_height(x, 7100, z), 7000)
    is("collision_find_floor", collision_find_floor(x, 7100, z).type, SURFACE_DEFAULT)
    smlua_collision_move_surface(ground, vec(x - 500, 7200, z - 500), vec(x, 7200, z + 500), vec(x + 500, 7200, z - 500))
    near("smlua_collision_move_surface", find_floor_height(x, 7300, z), 7200)
    smlua_collision_delete_surface(ground)
    check("smlua_collision_delete_surface", find_floor_height(x, 7300, z) < 7000, find_floor_height(x, 7300, z))
end
check("find_ceil_height, none", find_ceil_height(x, 9000, z) >= 9000, find_ceil_height(x, 9000, z))
is("surface_is_quicksand", surface_is_quicksand(collision_find_floor(m.pos.x, m.pos.y + 100, m.pos.z)), false)
is("find_water_level's as get_water_level's", type(find_water_level(x, z)), "number")

-- vertices of its own
local vertices = vtx_create("function_test_vtx", 3)
vtx_get_vertex(vertices, 2).y = 7
check("vtx_create", vtx_get_count(vertices) == 3 and vtx_get_next_vertex(vtx_get_next_vertex(vertices)).y == 7 and vtx_get_vertex(vertices, 3) == nil, vtx_get_count(vertices))
is("vtx_get_name", vtx_get_name(vertices), "function_test_vtx")
is("vtx_get_from_name", vtx_get_from_name("function_test_vtx"), vertices)
local more = vtx_create("function_test_vtx_2", 3)
vtx_copy(more, vertices, 3)
is("vtx_copy", vtx_get_vertex(more, 2).y, 7)
vtx_delete(vertices)
is("vtx_delete", vtx_get_from_name("function_test_vtx"), nil)
local list = gfx_create("function_test_gfx", 2)
is("gfx_get_name", gfx_get_name(list), "function_test_gfx")
gfx_delete_all()
is("gfx_delete_all", gfx_get_from_name("function_test_gfx"), nil)
check("smlua_audio_utils_allocate_sequence", smlua_audio_utils_allocate_sequence() > SEQ_COUNT, smlua_audio_utils_allocate_sequence())

-- Mario
local action = m.action
mario_set_forward_vel(m, 20)
near("mario_set_forward_vel", m.forwardVel, 20)
mario_set_forward_vel(m, 0)
set_mario_action(m, ACT_JUMP, 0)
is("set_mario_action", m.action, ACT_JUMP)
set_mario_action(m, ACT_IDLE, 0)
is("and back", m.action, ACT_IDLE)
mario_drop_held_object(m)
set_mario_animation(m, MARIO_ANIM_CROUCHING)
is("set_mario_animation", m.marioObj.header.gfx.animInfo.animID, MARIO_ANIM_CROUCHING)
check("get_mario_vanilla_animation", get_mario_vanilla_animation(MARIO_ANIM_CROUCHING).loopEnd > 0, get_mario_vanilla_animation(MARIO_ANIM_CROUCHING).loopEnd)
check("perform_ground_step", perform_ground_step(m) <= GROUND_STEP_HIT_WALL, 0)
is("mario_floor_is_slippery", type(mario_floor_is_slippery(m)), "number")
update_all_mario_stars()
m.forwardVel, m.squishTimer = 20, 5
init_single_mario(m) -- where he starts, up in the air
is("init_single_mario", m.forwardVel + m.squishTimer, 0)
set_mario_action(m, ACT_IDLE, 0)
local camera = m.area.camera
local mode = camera.mode
set_camera_mode(camera, CAMERA_MODE_CLOSE, 1)
is("set_camera_mode", camera.mode, CAMERA_MODE_CLOSE)
set_camera_mode(camera, mode, 1)
is("and back to its own", camera.mode, mode)
reset_camera(camera)
skip_camera_interpolation()
near("find_floor_height", find_floor_height(m.pos.x, m.pos.y + 100, m.pos.z), m.floorHeight, 1)
local ray = collision_find_surface_on_ray(m.pos.x, m.pos.y + 100, m.pos.z, 0, -3000, 0)
check("collision_find_surface_on_ray", ray.surface ~= nil, 0)
near("where it hits", ray.hitPos.y, m.floorHeight, 2)

-- objects (once the mods are loaded: coopdx spawns none before)
hook_event(HOOK_ON_MODS_LOADED, function()
local o = m.marioObj
is("obj_get_first", obj_get_first(OBJ_LIST_PLAYER), o)
is("obj_get_first_with_behavior_id", obj_get_first_with_behavior_id(id_bhvMario), o)
is("obj_has_behavior_id", obj_has_behavior_id(o, id_bhvMario), 1)
is("obj_get_next, the next player's", obj_get_next(o), gMarioStates[1].marioObj)
is("obj_get_next_with_same_behavior_id", obj_get_next_with_same_behavior_id(o), gMarioStates[1].marioObj)
local set = false
local box = spawn_non_sync_object(id_bhvStaticObject, E_MODEL_BREAKABLE_BOX, 100, 5000, -200, function(b)
    b.oBehParams2ndByte = 7
    set = true
end)
check("spawn_non_sync_object", box ~= nil and set, box and box.oBehParams2ndByte or 0)
if box ~= nil then
    vec_near("where it was put", vec(box.oPosX, box.oPosY, box.oPosZ), 100, 5000, -200)
    is("its setup function's field", box.oBehParams2ndByte, 7)
    obj_scale(box, 2.5)
    near("obj_scale", box.header.gfx.scale.x, 2.5)
    obj_set_hitbox_radius_and_height(box, 60, 80)
    near("obj_set_hitbox_radius_and_height", box.hitboxRadius + box.hitboxHeight, 140)
    obj_set_pos(box, 0, 5000, 0)
    near("dist_between_object_and_point", dist_between_object_and_point(box, 0, 5000, 300), 300)
    box.oForwardVel, box.oMoveAngleYaw = 10, 0x4000
    obj_move_xyz_using_fvel_and_yaw(box)
    near("obj_move_xyz_using_fvel_and_yaw", box.oPosX, 10)
    box.oForwardVel, box.oMoveAnglePitch = 10, 0x4000
    obj_compute_vel_from_move_pitch(10)
    is("nearest_mario_state_to_object", nearest_mario_state_to_object(box), m)
    is("obj_get_nearest_object_with_behavior_id", obj_get_nearest_object_with_behavior_id(o, id_bhvStaticObject) ~= nil, true)
    local other = spawn_non_sync_object(id_bhvStaticObject, E_MODEL_NONE, 0, 5000, 0, nil)
    obj_set_hitbox_radius_and_height(other, 60, 80)
    is("obj_check_hitbox_overlap", obj_check_hitbox_overlap(box, other), true)
    obj_set_pos(other, 3000, 5000, 0)
    is("and not, apart", obj_check_hitbox_overlap(box, other), false)
    near("dist_between_objects", dist_between_objects(box, other), 2990, 1)
    obj_set_pos(box, 0, 5000, 0)
    box.oMoveAngleYaw = 0
    obj_rotate_towards_point(box, vec(100, 5000, 0), 0, 0, 1, 1)
    is("obj_rotate_towards_point", box.oMoveAngleYaw, 0x4000)
    is("obj_get_model_id_extended", obj_get_model_id_extended(box), E_MODEL_BREAKABLE_BOX)
    obj_set_model_extended(box, E_MODEL_1UP)
    is("obj_has_model_extended", obj_has_model_extended(box, E_MODEL_1UP), 1)
    is("get_id_from_behavior", get_id_from_behavior(box.behavior), id_bhvStaticObject)
    obj_set_face_angle(box, 1, 2, 3)
    is("obj_set_face_angle", box.oFaceAnglePitch + box.oFaceAngleYaw + box.oFaceAngleRoll, 6)
    obj_copy_pos_and_angle(other, box)
    is("obj_copy_pos_and_angle", other.oPosX, box.oPosX)
    is("obj_angle_to_object", type(obj_angle_to_object(box, m.marioObj)), "number")
    is("obj_count_objects_with_behavior_id", obj_count_objects_with_behavior_id(id_bhvMario), MAX_PLAYERS)
    obj_skip_interpolation(box)
    local synced = spawn_sync_object(id_bhvStaticObject, E_MODEL_NONE, 0, 5000, 0, nil)
    check("spawn_sync_object, its id", synced ~= nil and synced.oSyncID ~= 0, synced and synced.oSyncID or 0)
    if synced ~= nil then obj_mark_for_deletion(synced) end
    obj_mark_for_deletion(box)
    obj_mark_for_deletion(other)
    is("obj_mark_for_deletion", box.activeFlags, ACTIVE_FLAG_DEACTIVATED)
end
check("every one of the objects' ran", true, 0)
end)

-- the HUD's state (what it draws: hooks')
djui_hud_set_resolution(RESOLUTION_N64)
is("djui_hud_get_resolution", djui_hud_get_resolution(), RESOLUTION_N64)
is("djui_hud_get_screen_height", djui_hud_get_screen_height(), 240)
is("djui_hud_get_screen_width", djui_hud_get_screen_width(), 312) -- (what the console's video shows of its 320)
djui_hud_set_resolution(RESOLUTION_DJUI) -- (a 640x480 window's on PC)
is("djui_hud_get_screen_height, DJUI's units", djui_hud_get_screen_height(), 1080)
is("djui_hud_get_screen_width, DJUI's units", djui_hud_get_screen_width(), 1404)
djui_hud_set_resolution(RESOLUTION_N64)
djui_hud_set_mouse_locked(false)
is("djui_hud_get_raw_mouse_x, no mouse", djui_hud_get_raw_mouse_x() + djui_hud_get_raw_mouse_y(), 0)
djui_hud_reset_scissor()
djui_hud_set_rotation_interpolated(0, 0.5, 0.5, 0x1000, 0.5, 0.5)
djui_hud_set_color(10, 20, 30, 40)
local c = djui_hud_get_color()
is("djui_hud_get_color", c.r + c.g * 256 + c.b * 65536 + c.a * 16777216, 10 + 20 * 256 + 30 * 65536 + 40 * 16777216)
djui_hud_reset_color()
is("djui_hud_reset_color", djui_hud_get_color().r, 255)
djui_hud_set_filter(FILTER_LINEAR)
is("djui_hud_get_filter", djui_hud_get_filter(), FILTER_LINEAR)
djui_hud_set_filter(FILTER_NEAREST)
djui_hud_set_rotation(0x2000, 0.5, 0.5)
is("djui_hud_get_rotation", (djui_hud_get_rotation()), 0x2000)
djui_hud_set_rotation(0, 0, 0)

-- what's heard and seen: that they run
play_sound(SOUND_MENU_CLICK_FILE_SELECT, gGlobalSoundSource)
play_sound_with_freq_scale(SOUND_MENU_CLICK_FILE_SELECT, gGlobalSoundSource, 1.5)
stop_sound(SOUND_MENU_CLICK_FILE_SELECT, gGlobalSoundSource)
play_mario_jump_sound(m)
play_sound_cbutton_up()
play_sound_cbutton_down()
play_puzzle_jingle()
play_course_clear()
play_star_fanfare()
play_peachs_jingle()
play_cap_music(4 << 8 | SEQ_EVENT_POWERUP)
stop_cap_music()
play_cutscene(m.area.camera)
set_override_envfx(ENVFX_MODE_NONE)
is("set_override_envfx", type(get_envfx()), "number")
play_race_fanfare()
fade_volume_scale(SEQ_PLAYER_LEVEL, 64, 10)
fade_volume_scale(SEQ_PLAYER_LEVEL, 127, 10)
check("get_current_background_music_default_volume", get_current_background_music_default_volume() >= 0, 0)
seq_player_fade_out(SEQ_PLAYER_LEVEL, 10)
play_music(SEQ_PLAYER_LEVEL, 4 << 8 | SEQ_LEVEL_GRASS, 0)
set_background_music(0, SEQ_LEVEL_GRASS, 0)
play_transition(WARP_TRANSITION_FADE_FROM_COLOR, 10, 0, 0, 0)
djui_popup_create("Function Test", 1)
djui_popup_create_global("Function Test, to all", 1)
djui_chat_message_create("no chat here")
log_to_console("Function Test", CONSOLE_MESSAGE_INFO)
disable_time_stop()
set_ttc_speed_setting(TTC_SPEED_SLOW)
set_override_near(100)
set_override_far(20000)
camera_freeze()
camera_unfreeze()
set_override_fov(50)
set_override_fov(0)
check("every one ran", true, 0)

-- the save: the file's other copy, the player's left alone (which the console's own test checks)
save_file_set_using_backup_slot(true)
save_file_erase_current_backup_save()
is("the backup slot, erased", save_file_get_flags(), 0)
save_file_set_flags(SAVE_FLAG_HAVE_WING_CAP)
is("save_file_set_flags", save_file_get_flags() & SAVE_FLAG_HAVE_WING_CAP, SAVE_FLAG_HAVE_WING_CAP)
is("save_file_get_using_backup_slot", save_file_get_using_backup_slot(), true)
save_file_clear_flags(SAVE_FLAG_HAVE_WING_CAP)
is("save_file_clear_flags", save_file_get_flags() & SAVE_FLAG_HAVE_WING_CAP, 0)
local slot = get_current_save_file_num() - 1
save_file_set_star_flags(slot, COURSE_CCM - 1, 5)
is("save_file_set_star_flags", save_file_get_total_star_count(slot, COURSE_MIN - 1, COURSE_MAX - 1), 2)
save_file_remove_star_flags(slot, COURSE_CCM - 1, 1)
is("save_file_remove_star_flags", save_file_get_star_flags(slot, COURSE_CCM - 1), 4)
save_file_set_course_coin_score(slot, COURSE_CCM - 1, 50)
is("save_file_set_course_coin_score", save_file_get_course_coin_score(slot, COURSE_CCM - 1), 50)
save_file_do_save(slot, 1)
save_file_erase(slot) -- (that copy only)
is("save_file_erase", save_file_get_total_star_count(slot, COURSE_MIN - 1, COURSE_MAX - 1), 0)
-- and the player's own, which is as it was after all of this
save_file_set_using_backup_slot(false)
local own = save_file_get_total_star_count(slot, COURSE_MIN - 1, COURSE_MAX - 1)
save_file_set_star_flags(slot, COURSE_CCM - 1, 7)
save_file_remove_star_flags(slot, COURSE_BOB - 1, 1)
save_file_clear_flags(0xFFFFFFFF)
save_file_set_course_coin_score(slot, COURSE_BOB - 1, 99)
save_file_erase(slot)
is("the player's own file left alone", save_file_get_total_star_count(slot, COURSE_MIN - 1, COURSE_MAX - 1), own)
save_file_do_save(slot, 1)

-- _G with a metatable of a mod's own, as Extra Characters gives it Character Select's functions: coopdx's names, which on the
-- console are in the cartridge until they're used, are _G's own as on PC, and come first
do
    local function behind() return from_behind end -- (kept where it was found last)
    is("_G has no metatable", getmetatable(_G), nil)
    is("a name that's nowhere", behind(), nil)
    local theirs = { from_behind = 5, LEVEL_WMOTR = "no", get_star_collection_dialog = "no" }
    local own = { __index = theirs }
    is("one given it", setmetatable(_G, own), _G)
    is("it's that one", getmetatable(_G), own)
    is("a name that it has", behind(), 5)
    is("a script's other", from_behind, 5)
    is("and _G's", _G.from_behind, 5)
    is("rawget has none", rawget(_G, "from_behind"), nil)
    is("a constant of coopdx's comes first", LEVEL_WMOTR ~= "no" and math.type(LEVEL_WMOTR), "integer")
    is("and a function", type(get_star_collection_dialog), "function")
    is("and through _G", type(_G.get_star_collection_dialog), "function")
    theirs.from_behind = 6
    is("one that's changed", behind(), 6)
    theirs.new_behind = 7
    is("a new one", new_behind, 7)
    _G.from_behind = 8
    is("one of _G's own over it", behind(), 8)
    from_behind = 9
    is("the script's own over that", behind(), 9)
    from_behind = nil
    is("_G's again", behind(), 8)
    _G.from_behind = nil
    is("and the first", behind(), 6)
    theirs.from_behind = nil
    is("and nowhere", behind(), nil)
    setmetatable(_G, { __index = setmetatable({}, { __index = { from_behind = 10 } }) })
    is("two behind", behind(), 10)
    setmetatable(_G, { __index = function(t, name) return t == _G and name .. "?" end })
    is("a function's", behind(), "from_behind?")
    is("each name", another_behind, "another_behind?")
    is("not coopdx's", math.type(COURSE_WMOTR), "integer")
    local set = nil
    setmetatable(_G, { __newindex = function(t, name, value) set = name rawset(t, name, value) end })
    is("nothing behind", behind(), nil)
    _G.from_behind = 11
    is("its __newindex", set, "from_behind")
    is("what that sets", behind(), 11)
    _G.from_behind = nil
    setmetatable(_G, nil)
    is("none again", getmetatable(_G), nil)
    is("nowhere again", behind(), nil)
    is("coopdx's still there", math.type(COURSE_TOTWC), "integer")
end
