-- The UV scroll library of coopdx mods (lib/uv-scroll.lua), as the console has it: the same function, its work the
-- game's own (n64/src/mod_gfx.c's scroll_*). The library's Lua keeps tables for each vertex and triangle of a list, 270 KB
-- for a flood's 537 vertices, and goes through all of them each frame, which gives the same places again unless the
-- callback's answers change.
local UvScroll = {}

function UvScroll.hook_scrolling_function(gfx_name, callback)
    return n64_uv_scroll(gfx_name, callback)
end

hook_event(HOOK_UPDATE, function() n64_uv_scroll_update() end)

return UvScroll
