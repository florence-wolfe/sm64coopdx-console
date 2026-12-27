-- Character Select's functions, under their names, for the scripts of the characters made for it, on the console: which has its
-- own menu for them, and draws, colors and voices them by itself (their packs), so what's for that does nothing here. What's left
-- is what a character's scripts do: its moves, its animations and its health meter. The console (n64/src/moves.c) runs this
-- once, before the first mod with characters (lua_c.rs puts it in each one's pack), with what it has for it; and calls `changed`
-- as a player becomes another character, or switches its moves on or off.
local console = ...
local type, tonumber, tostring, pairs, ipairs, concat, insert = type, tonumber, tostring, pairs, ipairs, table.concat, table.insert

local function nothing() end

-- The characters by their numbers, coopdx's first; each with its costumes from 1, itself. A mod may read and change them.
local characters, moves, animations = {}, {}, {}

local function rgb(color)
    if type(color) ~= "string" then return type(color) == "table" and color or nil end
    return { r = tonumber(color:sub(1, 2), 16), g = tonumber(color:sub(3, 4), 16), b = tonumber(color:sub(5, 6), 16) }
end

local PLAIN = { name = "Untitled", description = "No description has been provided", credit = "Unknown", color = { r = 255, g = 255, b = 255 },
    model = E_MODEL_ERROR_MODEL, baseChar = CT_MARIO, lifeIcon = "?", starIcon = gTextures.star, camScale = 1 }
local plain = { __index = PLAIN }

-- a costume with what's given of it, the rest as `of` has it
local function costume(of, name, description, credit, color, model, base, icon, scale)
    if type(description) == "table" then description = concat(description, " ") end
    if type(icon) == "string" then icon = icon:sub(1, 1) end
    if model == E_MODEL_ERROR_MODEL then model = nil end
    local c = setmetatable({
        name = name or of.name, description = description or of.description, credit = credit or of.credit, color = rgb(color) or of.color,
        model = model or of.model, ogModel = of.ogModel or model or of.model, baseChar = base or of.baseChar, lifeIcon = icon or of.lifeIcon,
    }, plain)
    if of.healthMeter then c.healthMeter = of.healthMeter end
    if scale then c.camScale = scale end
    return c
end

local function add(n, first)
    characters[n] = { saveName = (first.name .. "_" .. first.credit):gsub("[^%w%-_.]", "_"), nickname = first.name, currAlt = 1, hasMoveset = false, category = "All", first }
    moves[n] = {}
    return n
end
for n, own in ipairs({ { "Mario", E_MODEL_MARIO }, { "Luigi", E_MODEL_LUIGI }, { "Toad", E_MODEL_TOAD_PLAYER }, { "Waluigi", E_MODEL_WALUIGI }, { "Wario", E_MODEL_WARIO } }) do
    add(n - 1, costume(PLAIN, own[1], nil, "Nintendo", nil, own[2], n - 1))
end

-- Its players: what Character Select sends of each, as the console has it.
local gCSPlayers = {}
for i = 0, MAX_PLAYERS - 1 do
    gCSPlayers[i] = { index = network_global_index_from_local(i), saveName = characters[0].saveName, currAlt = 1, presetPalette = 0, offset = 0,
        baseChar = CT_MARIO, modelId = E_MODEL_MARIO, prevModelId = E_MODEL_MARIO, isUpdating = false, movesetToggle = false, modelEditOffset = 0, inMenu = false }
end
local numbers, on_change = {}, {}
for i = 0, MAX_PLAYERS - 1 do numbers[i] = 0 end

-- what a player's model has of its own, for the console: animations by theirs (each a table by the animation it's instead of), and
-- whether the player here has a health meter
local function shown(i)
    local c = characters[numbers[i]][gCSPlayers[i].currAlt]
    local own = gCSPlayers[i].movesetToggle and animations[c.model] or nil
    console.animations(i, own and own[1], own and own[2], own and own[3])
    if i == 0 then console.meter(gCSPlayers[0].movesetToggle and c.healthMeter ~= nil) end
end
local function shown_all(n)
    for i = 0, MAX_PLAYERS - 1 do
        if n == nil or numbers[i] == n then shown(i) end
    end
end

-- Player i is the character that the mods have added with this model and name (a longer one than 31 bytes cut), or coopdx's `own`,
-- its moves on or not: its number.
function console.changed(i, on, own, model, name)
    local n, k = own, 1
    for c = 5, model and #characters or 0 do
        for a, costume in ipairs(characters[c]) do
            local named = costume.name == name or #name >= 28 and costume.name:sub(1, #name) == name
            if (costume.ogModel == model or costume.model == model) and (n == own or named) then n, k = c, a end
        end
    end
    local was, p, c = numbers[i], gCSPlayers[i], characters[n]
    numbers[i] = n
    c.currAlt = k
    p.saveName, p.currAlt, p.baseChar, p.modelId, p.movesetToggle = c.saveName, k, c[k].baseChar, c[k].model, on
    shown(i)
    if i == 0 and n ~= was then
        for _, f in ipairs(on_change) do f(was, n) end
    end
    return n
end

-- Its health meter, drawn where the game has its own: by a function of the mod's, or of its textures, two halves and what's left (its
-- own are the game's, n64/src/mod_assets.c)
local METER = { label = { left = get_texture_info("char_select_custom_meter_left"), right = get_texture_info("char_select_custom_meter_right") }, pie = {} }
for i = 1, 8 do METER.pie[i] = get_texture_info("char_select_custom_meter_pie" .. i) end
local function part(t, x, y, width, height)
    if t then djui_hud_render_texture(t, x, y, width / t.width, height / t.height) end
end
function console.draw_meter(health, x, y, width, height)
    local meter = characters[numbers[0]][gCSPlayers[0].currAlt].healthMeter
    if type(meter) == "function" then return meter(0, health, x, y, width, height, x, y, width, height) end
    part(meter.label.left, x, y, width / 2, height)
    part(meter.label.right, x + width * 31 / 64, y, width / 2, height)
    if health >= 0x100 then part(meter.pie[health >> 8], x + width * 15 / 64, y + height / 4, width / 2, height / 2) end
end

local cs = {}

function cs.character_add(name, description, credit, color, model, base, icon, scale)
    if type(name) ~= "string" then name = PLAIN.name end
    if type(credit) ~= "string" then credit = PLAIN.credit end
    local n = add(#characters + 1, costume(PLAIN, name, description, credit, color, model, base, icon, scale))
    local id = "CT_" .. name:upper():gsub(" ", "_")
    if _G[id] == nil then _G[id] = n end
    return n
end
function cs.character_add_costume(n, ...)
    local c = characters[n]
    if not c then return nil end
    c[#c + 1] = costume(c[1], ...)
    if c[#c].model ~= c[1].model then c[#c].ogModel = c[#c].model end
    return #c
end
function cs.character_edit_costume(n, k, ...)
    local c = characters[n]
    if not c or not c[k] then return end
    c[k] = costume(c[k], ...)
    for i = 0, MAX_PLAYERS - 1 do
        if numbers[i] == n and gCSPlayers[i].currAlt == k and gCSPlayers[i].modelId ~= c[k].model then
            gCSPlayers[i].modelId = c[k].model
            console.model(i, c[k].model ~= c[k].ogModel and c[k].model or nil)
            shown(i)
        end
    end
end
function cs.character_edit(n, ...) return cs.character_edit_costume(n, characters[n] and characters[n].currAlt or 1, ...) end
function cs.character_set_nickname(n, name) if characters[n] then characters[n].nickname = name end end
function cs.character_get_nickname(n) return characters[n] and characters[n].nickname end
function cs.character_set_category(n, name) if characters[n] and name then characters[n].category = characters[n].category .. "_" .. name end end
function cs.character_add_costume_health_meter(n, k, meter)
    if not characters[n] or not characters[n][k] then return end
    if type(meter) == "table" then -- what it leaves out is Character Select's own
        local label, pie = meter.label or {}, {}
        for i = 1, 8 do pie[i] = meter.pie and meter.pie[i] or METER.pie[i] end
        meter = { label = { left = label.left or METER.label.left, right = label.right or METER.label.right }, pie = pie }
    end
    characters[n][k].healthMeter = meter
    shown_all(n)
end
function cs.character_add_health_meter(n, meter) return cs.character_add_costume_health_meter(n, 1, meter) end
function cs.character_add_animations(model, anims, eyes, hands)
    if model == nil then return end
    animations[model] = { anims, eyes, hands }
    shown_all()
end
function cs.character_get_animations(model)
    local a = animations[model]
    return a and { anims = a[1], eyes = a[2], hands = a[3] }
end
function cs.character_hook_moveset(n, hook, f)
    if not characters[n] or type(f) ~= "function" then return end
    moves[n][hook] = f
    characters[n].hasMoveset = true
    console.hook(n, hook, f)
end
function cs.character_get_moveset(n) return moves[n] end

function cs.character_get_current_number(i) return numbers[i or 0] end
cs.character_get_current_model_number = cs.character_get_current_number
function cs.character_get_current_costume(i) return gCSPlayers[i or 0].currAlt end
function cs.character_get_current_table(n, k) return characters[n or numbers[0]][k or 1] end
function cs.character_get_full_table() return characters end
function cs.character_get_current_palette_number(i) return gCSPlayers[i or 0].presetPalette end
function cs.character_is_vanilla(n) return (n or numbers[0]) < 5 end
local function find(what)
    for n = 0, #characters do
        for _, c in ipairs(characters[n]) do
            if what(c) then return n end
        end
    end
end
function cs.character_get_number_from_string(name) return find(function(c) return c.name == name or c.name:gsub(" ", "_") == name end) end
function cs.character_get_number_from_model(model) return find(function(c) return c.model == model or c.ogModel == model end) end

-- icons and meters, which other mods draw too: the icon as the console's own HUD has it
function cs.character_get_life_icon(i) return gMarioStates[i or 0].character.hudHeadTexture end
function cs.character_render_life_icon(i, x, y, scale) djui_hud_render_texture(cs.character_get_life_icon(i), x, y, scale, scale) end
function cs.character_render_life_icon_interpolated(i, x0, y0, scale0, x, y, scale)
    djui_hud_render_texture_interpolated(cs.character_get_life_icon(i), x0, y0, scale0, scale0, x, y, scale, scale)
end
function cs.character_get_star_icon() return gTextures.star end
function cs.character_render_star_icon(_, x, y, scale) djui_hud_render_texture(gTextures.star, x, y, scale, scale) end
function cs.character_render_star_icon_interpolated(_, x0, y0, scale0, x, y, scale)
    djui_hud_render_texture_interpolated(gTextures.star, x0, y0, scale0, scale0, x, y, scale, scale)
end
function cs.character_get_health_meter(i) return characters[numbers[i or 0]][gCSPlayers[i or 0].currAlt].healthMeter end
function cs.character_render_health_meter(_, health, x, y, width, height) hud_render_power_meter(health, x, y, width, height) end
function cs.character_render_health_meter_interpolated(_, health, x0, y0, w0, h0, x, y, w, h) hud_render_power_meter_interpolated(health, x0, y0, w0, h0, x, y, w, h) end

local function hud(f)
    return function(flag)
        hud_set_value(HUD_DISPLAY_FLAGS, f(hud_get_value(HUD_DISPLAY_FLAGS), flag))
        return true
    end
end
cs.hud_hide_element = hud(function(flags, flag) return flags & ~flag end)
cs.hud_show_element = hud(function(flags, flag) return flags | flag end)
function cs.hud_get_element(flag) return hud_get_value(HUD_DISPLAY_FLAGS) & flag ~= 0 end

-- its options, those of its own by their names; a mod's are each a row of that mod's menu (n64/src/mod_menu.c), which goes to the next as
-- it's pressed: with what it's at, or why it's locked, as `console.options` has them all when the menu opens
local options = {}
cs.optionTableRef = setmetatable({}, { __index = function(_, name) return name end })
local function option_named(o)
    local locked = o.lock and o.lock() or nil
    if o.row then update_mod_menu_element_name(o.row, o.name .. ": " .. tostring(locked or o.toggleNames[o.toggle + 1] or o.toggle)) end
    return locked == nil
end
function console.options()
    for _, o in ipairs(options) do option_named(o) end
end
function cs.add_option(name, default, most, names, description, save)
    local o = { name = type(name) == "string" and name or "Unknown Toggle", toggleDefault = tonumber(default) or 0, toggleMax = tonumber(most) or 1,
        toggleNames = type(names) == "table" and names or { "Off", "On" }, description = type(description) == "table" and description or { "" } }
    local saved = save ~= false and "option " .. o.name:gsub("[^%w%-_.]", "_")
    o.toggle = saved and tonumber(mod_storage_load(saved)) or o.toggleDefault
    o.row = console.option(o.name, concat(o.description, " "), function()
        if not option_named(o) then return end
        o.toggle = (o.toggle + 1) % (o.toggleMax + 1)
        if saved then mod_storage_save(saved, tostring(o.toggle)) end
        option_named(o)
    end)
    options[#options + 1] = o
    return #options
end
function cs.get_option(n) return options[n] end
function cs.get_options_status(n)
    if n == "localMoveset" then return gCSPlayers[0].movesetToggle and 1 or 0 end
    return options[n] and options[n].toggle or 0
end
function cs.set_options_status(n, to) if options[n] then options[n].toggle = to end end
function cs.are_movesets_restricted() return console.restricted() end
function cs.restrict_movesets(on) if network_is_server() then console.restrict(on ~= false) end end
function cs.are_palettes_restricted() return false end

function cs.version_get() return "v1.17" end
function cs.version_get_full() return { api = 1, major = 17, minor = 0, indev = false } end
function cs.is_menu_open() return false end
function cs.is_options_open() return false end
function cs.get_menu_color() return PLAIN.color end
function cs.hook_on_character_change(f) if type(f) == "function" then insert(on_change, f) end end
cs.voice = { sound = nothing, snore = nothing }
cs.controller, cs.gCSPlayers = gMarioStates[0].controller, gCSPlayers
cs.CUTSCENE_CS_MENU, cs.CS_ANIM_MENU = 0xFA, CHAR_ANIM_MAX + 1

for _, name in ipairs({ "character_add_voice", "character_get_voice", "character_add_caps", "character_get_caps", "character_add_palette_preset",
    "character_get_current_palette", "character_add_celebration_star", "character_add_model_replacement", "character_add_texture_replacement",
    "character_add_sequence_replacement", "character_add_sound_replacement", "character_add_peach_custom", "character_add_ending_toad_model",
    "character_add_course_texture", "character_add_costume_course_texture", "character_set_current_number", "character_set_locked",
    "character_replace_dialog", "character_add_menu_instrumental", "character_add_graffiti", "character_get_graffiti", "character_add_moveset_tutorial",
    "header_set_texture", "set_menu_open", "credit_add", "restrict_palettes", "dialog_set_replace_name", "update_preset_palette",
    "hook_allow_menu_open", "hook_render_in_menu", "hook_on_save_data_reset", "config_character_sounds" }) do
    cs[name] = nothing
end

charSelectExists, charSelect = true, cs
