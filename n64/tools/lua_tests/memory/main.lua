-- name: Memory Test
-- description: a mod that wants more memory than there is, on the console (N64_AUTOPLAY_DO=luamod): however it asks, that ends with
-- an error, "not enough memory", as on PC, and the game, whose own code doesn't look whether there was room, goes on.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end

-- again and again, until it has an error: how often, and which
local function until_none(f)
    local count = 0
    local ok, why = pcall(function()
        while count < 100000 do
            f(count)
            count = count + 1
        end
    end)
    return count, not ok and why:find("not enough memory") ~= nil, why
end

testErrors = 22 -- (two of each of the frames 4 to 14)
local long = string.rep("x", 40000)
-- each table kept has a string of its own: a long list of numbers alone is packed (n64/lua/lrows.h), of which there'd be room for so many
-- that the frame takes seconds
local function own(i) return string.rep("-", 400) .. i end
local kept, frame, went, failed = {}, 0, 0, 0
local ways = {
    { "tables", 1000, function(i) kept[i + 1] = { x = i, y = i, z = own(i) } end },
    { "a string as long as all before it", 5, function(i) kept[1] = (kept[1] or "a string") .. (kept[1] or "") end },
    { "functions, each with a string", 1000, function(i)
        local name = "function " .. i
        kept[i + 1] = function() return name end
    end },
    { "a command's description, which the game's code keeps", 5, function(i)
        update_chat_command_description("a_command", string.rep("-", 20000 * (i + 1)))
    end },
}
hook_chat_command("a_command", "- Does nothing", function() return true end)

local count, right, why
hook_event(HOOK_UPDATE, function()
    frame = frame + 1
    local at, way = frame % 8, ways[frame // 8 - 2] -- (from frame 24)
    if frame == 2 then
        count = until_none(ways[1][3])
    elseif frame == 3 then -- (the game's own, whoever has it made)
        djui_popup_create("With none left for a mod", 1)
    elseif frame >= 4 and frame <= 14 then -- with none left, each frame's own asks for more, which nothing here catches
        failed = failed + 1
        until_none(function(i) kept[#kept + 1] = { own(i) } end)
        kept[#kept + 1] = long .. frame
        failed = failed - 1000
    elseif frame == 16 then
        kept = {}
    elseif way ~= nil and at == 0 then
        count, right, why = until_none(way[3])
    elseif way ~= nil and at == 4 then -- (the game has had some frames with none left)
        kept = {}
    elseif way ~= nil and at == 7 then
        check("no room for more " .. way[1], count >= way[2] and right, count .. " " .. tostring(why))
    elseif frame == 60 then -- (what's let go is looked for every tenth frame at most: not asked for sooner)
        check("the frames that asked for more ended there", failed == 11, failed)
        check("frames gone on", went >= 50, went)
        update_chat_command_description("a_command", "- Does nothing")
    end
end)
hook_event(HOOK_MARIO_UPDATE, function(m)
    if m.playerIndex == 0 then went = went + 1 end
end)
