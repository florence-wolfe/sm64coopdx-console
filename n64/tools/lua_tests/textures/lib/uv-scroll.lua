-- A stand-in for coopdx mods' UV scroll library: the app knows that one by these two functions, and gives the console its
-- own in its place (netplay/app/src/convert/uv_scroll.lua), which main.lua tests.
local UvScroll = {}

local function group_vertices_into_chunks(triangles) return {} end

function UvScroll.hook_scrolling_function(gfx_name, callback)
    error("the library's own, not the console's")
end

return UvScroll
