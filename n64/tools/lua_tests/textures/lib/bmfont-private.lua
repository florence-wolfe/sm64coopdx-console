-- A stand-in for the part of coopdx mods' BmFont library that the console has its own of: the app knows it by these two,
-- and puts the console's (netplay/app/src/convert/bmfont_private.lua) in its place, which main.lua tests.
local BmFontPrivate = {}

function BmFontPrivate._process_text(message, scale, onGlyph, ...)
    error("the library's own, not the console's")
end

local builtin_djui_hud_measure_text = djui_hud_measure_text

return BmFontPrivate
