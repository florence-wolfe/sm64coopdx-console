-- The part of the BmFont library of coopdx mods (lib/bmfont-private.lua) that has the HUD's font functions take a mod's
-- own fonts too, as the console has it. The library puts a function of its own in the place of each, for any font; here
-- each is the game's (n64/src/mod_gfx.c's font_*), as quick as ever for a font of the game's, and only for one of a mod's
-- has its text laid out here.
local BmFontPrivate = {}

-- How wide `message` is in the font that's set, a mod's (0 with one of the game's), each of its characters given to
-- `draw`: its picture, how far along it is, how big it's drawn, which it is, 0 and what comes after `draw`
function BmFontPrivate._process_text(message, scale, draw, ...)
    local font = djui_hud_get_font()
    if type(font) ~= "table" then return 0 end
    local pictures, kerning = font.chars, font.kerningMap
    local space = pictures[32]
    space = (space and space.xadvance or (font.common.base or 0)) * scale

    local codes, count = {}, 0
    for _, code in utf8.codes(message) do
        count = count + 1
        codes[count] = code
    end
    local first, last, step = 1, count, 1
    if font.right_to_left then first, last, step = count, 1, -1 end

    local along, which, before = 0, 0, nil
    for i = first, last, step do
        local code = codes[i]
        which = which + 1
        if code == 32 then
            along = along + space
            before = nil
        else
            local picture = pictures[code]
            if not picture or picture.width == 0 then picture = pictures[63] end -- (a "?")
            if picture then
                local pairs_of = before and kerning[before]
                local closer = pairs_of and pairs_of[code]
                if closer then along = along + closer * scale end
                draw(picture, along, scale, which, 0, ...)
                along = along + picture.xadvance * scale
                before = code
            end
        end
    end
    return along
end

local function nothing() end

local function draw_one(picture, along, scale, _, _, x, y, texture)
    djui_hud_render_texture_tile(texture, x + along + picture.xoffset * scale, y + picture.yoffset * scale,
        scale * (picture.height / picture.width), scale, picture.x, picture.y, picture.width, picture.height)
end

n64_font_functions(
    function(message, x, y, scale)
        local font = djui_hud_get_font()
        BmFontPrivate._process_text(message, font.base_scale * scale, draw_one, x, y, font.texture)
    end,
    function(message)
        return BmFontPrivate._process_text(message, djui_hud_get_font().base_scale, nothing)
    end
)
djui_hud_set_font = n64_font_set
djui_hud_get_font = n64_font_get
djui_hud_print_text = n64_font_print
djui_hud_print_text_interpolated = n64_font_print_interpolated
djui_hud_measure_text = n64_font_measure

return BmFontPrivate
