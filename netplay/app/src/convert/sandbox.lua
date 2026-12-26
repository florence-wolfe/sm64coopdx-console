-- What coopdx gives a mod's scripts, enough to run them as coopdx loads them (convert/lua.rs), and Character
-- Select's calls recorded: run with coopdx's function names, before coopdx's constants' script; returns what to run
-- after it, and what reports the characters found once the mods' scripts have run.
local names, snores = ...
local type, pairs, ipairs, setmetatable, tostring, tonumber, floor = type, pairs, ipairs, setmetatable, tostring, tonumber, math.floor

-- Anything: what each of coopdx's functions gives (but those below), its objects (gMarioStates...), and what a
-- mod gets of them, so its scripts run on. Its numbered entries are 0 to 15, a player's (ipairs ends).
local dummy
local function give_dummy() return dummy end
local mt = {
    __index = function(_, k)
        if type(k) == "number" and (k < 0 or k >= 16 or k ~= floor(k)) then return nil end
        return dummy
    end,
    __newindex = function() end,
    __call = give_dummy,
    __concat = function(a, b)
        if a == dummy then a = "" end
        if b == dummy then b = "" end
        return tostring(a) .. tostring(b)
    end,
    __len = function() return 0 end,
    __lt = function() return false end,
    __le = function() return false end,
    __tostring = function() return "" end,
    __pairs = function() return function() return nil end, nil, nil end,
    __metatable = false,
}
for _, e in ipairs({ "__add", "__sub", "__mul", "__div", "__mod", "__pow", "__unm", "__idiv", "__band", "__bor", "__bxor",
        "__shl", "__shr", "__bnot" }) do
    mt[e] = give_dummy
end
dummy = setmetatable({}, mt)

for _, name in ipairs(names) do
    _G[name] = give_dummy
end
print = function() end

-- Those whose results matter as the scripts load.
function get_time() return 0 end

local models, model_ids = {}, {}
local MODEL_BASE = 0x10000 -- past coopdx's own models' ids (E_MODEL_*)
function smlua_model_util_get_id(name)
    if type(name) ~= "string" then return dummy end
    if not model_ids[name] then
        models[#models + 1] = name
        model_ids[name] = MODEL_BASE + #models
    end
    return model_ids[name]
end

local textures = setmetatable({}, { __mode = "k" })
function get_texture_info(name)
    if type(name) ~= "string" then return nil end
    local t = { name = name, width = 16, height = 16, bitSize = 16, texture = dummy }
    textures[t] = name
    return t
end

-- What its scripts give the characters to do: moves by a character's number, animations by its model; and whether they do
-- anything else than their voices themselves, which can be any of its characters'. Actions and objects alone are those' that they
-- give moves, if there are any.
local moved, animated, does, acts = {}, {}, false, false
for _, name in ipairs({ "hook_mario_action", "hook_behavior" }) do
    _G[name] = function() acts = true return dummy end
end

-- the sounds they play themselves
local played = {}
for _, name in ipairs({ "audio_sample_load", "audio_stream_load" }) do
    _G[name] = function(file)
        if type(file) == "string" then played[#played + 1] = file end
        return dummy
    end
end

local loaded_hooks = {}
local MODS_LOADED, MARIO_UPDATE, CHARACTER_SOUND
function hook_event(hook, fn)
    if type(fn) ~= "function" then return end
    if hook == MODS_LOADED then
        loaded_hooks[#loaded_hooks + 1] = fn
    elseif hook ~= CHARACTER_SOUND and not (hook == MARIO_UPDATE and snores(fn)) then
        does = true
    end
end

function table_copy(t)
    local c = {}
    for k, v in pairs(t) do c[k] = v end
    return c
end

local function deepcopy(t, seen)
    if type(t) ~= "table" then return t end
    if seen[t] then return seen[t] end
    local c = {}
    seen[t] = c
    for k, v in pairs(t) do c[deepcopy(k, seen)] = deepcopy(v, seen) end
    return c
end
function table_deepcopy(t) return deepcopy(t, {}) end

-- Character Select (as its API documentation has it, v1.17): its characters, numbered after its five, each with
-- its costumes; caps, voices and palettes by model.
local chars, caps, voices, palettes = {}, {}, {}, {}
local FIRST = 5
local cs = {}
local function char(n) return type(n) == "number" and chars[n - FIRST] or nil end
function cs.character_add(name, description, credit, color, model, base, icon)
    chars[#chars + 1] = { name = name, model = model, base = base, icon = icon, costumes = {} }
    return FIRST + #chars
end
function cs.character_edit(n, name, description, credit, color, model, base, icon)
    local c = char(n)
    if not c then return end
    c.name, c.model, c.base, c.icon = name or c.name, model or c.model, base or c.base, icon or c.icon
end
function cs.character_add_costume(n, name, description, credit, color, model, base, icon)
    local c = char(n)
    if not c then return nil end
    c.costumes[#c.costumes + 1] = { name = name, model = model, base = base, icon = icon }
    return #c.costumes + 1 -- the character itself is its first
end
function cs.character_edit_costume(n, alt, name, description, credit, color, model, base, icon)
    local c = char(n)
    local k = c and type(alt) == "number" and c.costumes[alt - 1]
    if not k then return cs.character_edit(alt == 1 and n or nil, name, description, credit, color, model, base, icon) end
    k.name, k.model, k.base, k.icon = name or k.name, model or k.model, base or k.base, icon or k.icon
end
function cs.character_add_caps(model, t)
    if model ~= nil and type(t) == "table" then caps[model] = t end
end
function cs.character_add_voice(model, t)
    if model ~= nil and type(t) == "table" then voices[model] = t end
end
function cs.character_add_palette_preset(model, t) -- its first is its default
    if model ~= nil and type(t) == "table" and palettes[model] == nil then palettes[model] = t end
end
function cs.version_get() return "v1.17" end
function cs.version_get_full() return { api = 1, major = 17, minor = 0, indev = false } end
function cs.character_get_voice() return nil end
function cs.character_hook_moveset(n, _, fn)
    if type(n) == "number" and type(fn) == "function" then moved[n] = true end
end
function cs.character_add_animations(model, ...)
    for _, t in pairs({ ... }) do
        if model ~= nil and type(t) == "table" then animated[model] = true end
    end
end
function cs.character_add_health_meter(n, meter)
    if type(n) == "number" and meter ~= nil then moved[n] = true end
end
function cs.character_add_costume_health_meter(n, _, meter) cs.character_add_health_meter(n, meter) end
cs.voice = { sound = give_dummy, snore = give_dummy }
for _, name in ipairs({ "character_add_celebration_star",
        "character_add_graffiti", "character_set_category", "character_get_current_number",
        "character_get_number_from_string", "character_set_nickname", "character_get_nickname", "character_get_caps",
        "character_add_costume_course_texture", "character_add_course_texture",
        "character_add_model_replacement", "character_add_texture_replacement", "character_add_sequence_replacement",
        "character_add_sound_replacement", "character_add_peach_custom", "character_add_ending_toad_model",
        "character_get_animations", "character_get_current_table", "character_get_full_table",
        "character_get_current_costume", "character_set_current_number", "character_get_current_palette",
        "character_get_current_palette_number", "character_get_number_from_model", "character_get_life_icon",
        "character_render_life_icon", "character_render_life_icon_interpolated", "character_get_star_icon",
        "character_render_star_icon", "character_render_star_icon_interpolated", "character_get_health_meter",
        "character_render_health_meter", "character_render_health_meter_interpolated", "character_set_locked",
        "character_replace_dialog", "header_set_texture", "is_menu_open", "set_menu_open", "get_menu_color",
        "hud_hide_element", "hud_show_element", "hud_get_element", "is_options_open", "credit_add", "restrict_palettes",
        "restrict_movesets", "are_palettes_restricted", "are_movesets_restricted", "add_option", "get_option",
        "get_options_status", "set_options_status", "dialog_set_replace_name", "update_preset_palette",
        "hook_allow_menu_open", "hook_render_in_menu", "hook_on_character_change", "hook_on_save_data_reset",
        "config_character_sounds", "character_get_moveset", "character_add_moveset_tutorial",
        "character_is_vanilla", "character_add_menu_instrumental", "character_get_graffiti", "char_meter_render" }) do
    cs[name] = give_dummy
end
for _, name in ipairs({ "optionTableRef", "controller", "gCSPlayers", "CUTSCENE_CS_MENU", "CS_ANIM_MENU" }) do
    cs[name] = dummy
end

local sounds, parts = {}, {}

-- After coopdx's constants' script: its objects, and Character Select.
local function after_constants()
    MODS_LOADED, MARIO_UPDATE, CHARACTER_SOUND = HOOK_ON_MODS_LOADED, HOOK_MARIO_UPDATE, HOOK_CHARACTER_SOUND
    for k, v in pairs(_G) do
        if type(k) == "string" and k:sub(1, 11) == "CHAR_SOUND_" and k ~= "CHAR_SOUND_MAX" then sounds[v] = k:sub(12) end
    end
    for i, part in ipairs({ "PANTS", "SHIRT", "GLOVES", "SHOES", "HAIR", "SKIN", "CAP", "EMBLEM" }) do parts[i] = _G[part] end
    for _, name in ipairs({ "gMarioStates", "gNetworkPlayers", "gCharacters", "gControllers", "gMatStack", "gMatStackPrev",
            "gTextures", "gObjectAnimations", "gPaintingValues", "gGlobalObjectCollisionData", "gLevelValues",
            "gBehaviorValues", "gFirstPersonCamera", "gLakituState", "gServerSettings", "gNametagsSettings", "gHudDisplay" }) do
        _G[name] = dummy
    end
    gActiveMods = {}
    charSelectExists = true
    charSelect = cs
end

local function color(v)
    if type(v) == "string" then
        local s = v:gsub("^#", "")
        return #s == 6 and tonumber(s, 16) or nil
    elseif type(v) == "table" and tonumber(v.r) and tonumber(v.g) and tonumber(v.b) then
        return floor(tonumber(v.r)) % 256 * 65536 + floor(tonumber(v.g)) % 256 * 256 + floor(tonumber(v.b)) % 256
    end
end

local function model_name(id) return type(id) == "number" and models[id - MODEL_BASE] or nil end

-- The characters (each costume one of its own), with what each has, by names; coopdx's own that it gives moves; and those sounds.
local function report()
    local out, own = {}, {}
    for n = 0, FIRST - 1 do
        if moved[n] then own[#own + 1] = n end
    end
    local function one(n, name, model, base, icon, of)
        if type(name) ~= "string" then return end
        local r = { name = name, model = model_name(model), base = tonumber(base) or 0, icon = textures[icon] or nil, costume_of = of,
            moves = does or moved[n] or animated[model] or (acts and next(moved) == nil) }
        local c = caps[model]
        if type(c) == "table" then
            r.caps = { model_name(c.normal), model_name(c.metal), model_name(c.wing), model_name(c.metalWing) }
        end
        local v = voices[model]
        if type(v) == "table" then
            r.voices = {}
            for k, files in pairs(v) do
                local kind = sounds[k]
                local list = {}
                if type(files) == "string" then list[1] = files end
                if type(files) == "table" then
                    for _, f in ipairs(files) do
                        if type(f) == "string" then list[#list + 1] = f end
                    end
                end
                if kind and #list > 0 then r.voices[#r.voices + 1] = { kind, list } end
            end
        end
        local p = palettes[model]
        if type(p) == "table" then
            local rgb, whole = {}, true
            for i, part in ipairs(parts) do rgb[i] = color(p[part]) end
            rgb[8] = rgb[8] or rgb[7] -- an emblem's, which not every pack gives: its cap's
            for i = 1, 8 do whole = whole and rgb[i] ~= nil end
            if whole then r.palette = rgb end
        end
        out[#out + 1] = r
    end
    for n, c in ipairs(chars) do
        one(FIRST + n, c.name, c.model, c.base, c.icon)
        for _, k in ipairs(c.costumes) do
            one(FIRST + n, k.name or c.name, k.model or c.model, k.base or c.base, k.icon or c.icon, c.name)
        end
    end
    return out, own, played
end

return after_constants, loaded_hooks, report
