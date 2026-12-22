-- name: Speed Test
-- description: what a mod's reads and writes of the game's objects cost on the console (N64_AUTOPLAY_DO=luamod's log).

local COUNT = 2000
local clock = clock_elapsed_f64
local empty = 0

-- one of `f`'s COUNT turns, in microseconds, less an empty loop's
local function time(what, f)
    f(10) -- its pages in, and what it uses looked up
    local start = clock()
    f(COUNT)
    local us = (clock() - start) * 1000000 / COUNT -- (the clock is in seconds)
    if what == nil then
        empty = us
    else
        print(string.format("lua: speed %-34s %6.1f us", what, us - empty))
    end
end

hook_event(HOOK_ON_MODS_LOADED, function()
    local m, o, t = gMarioStates[0], gMarioStates[0].marioObj, { x = 1, y = { x = 1 } }
    local pos, np, x = m.pos, gNetworkPlayers[0], 0
    time(nil, function(n) for i = 1, n do end end)
    time("t.x", function(n) for i = 1, n do x = t.x end end)
    time("t.x = 1", function(n) for i = 1, n do t.x = 1 end end)
    time("a Lua function's call", function(n) local f = function(a) return a end for i = 1, n do x = f(i) end end)
    time("sins(i)", function(n) for i = 1, n do x = sins(i) end end)
    local sins, find_floor_height = sins, find_floor_height
    time("sins(1), a local's", function(n) for i = 1, n do x = sins(1) end end)
    time("approach_f32(x, 10, 1, 1)", function(n) local f = approach_f32 for i = 1, n do x = f(0, 10, 1, 1) end end)
    time("math.floor(1.5)", function(n) local f = math.floor for i = 1, n do x = f(1.5) end end)
    time("is_player_active(m)", function(n) local f = is_player_active for i = 1, n do x = f(m) end end)
    time("m.action", function(n) for i = 1, n do x = m.action end end)
    time("m.forwardVel", function(n) for i = 1, n do x = m.forwardVel end end)
    time("m.forwardVel = 0", function(n) for i = 1, n do m.forwardVel = 0 end end)
    time("m.pos", function(n) for i = 1, n do x = m.pos end end)
    time("pos.x", function(n) for i = 1, n do x = pos.x end end)
    time("gMarioStates[0].pos.x", function(n) for i = 1, n do x = gMarioStates[0].pos.x end end)
    time("m.marioObj", function(n) for i = 1, n do x = m.marioObj end end)
    time("o.oPosX", function(n) for i = 1, n do x = o.oPosX end end)
    time("o.oTimer", function(n) for i = 1, n do x = o.oTimer end end)
    time("o.oTimer = o.oTimer", function(n) for i = 1, n do o.oTimer = o.oTimer end end)
    time("o.header.gfx.scale.x", function(n) for i = 1, n do x = o.header.gfx.scale.x end end)
    time("o.behavior", function(n) for i = 1, n do x = o.behavior end end)
    time("np.connected", function(n) for i = 1, n do x = np.connected end end)
    time("np.name", function(n) for i = 1, n do x = np.name end end)
    time("m.controller.buttonDown", function(n) for i = 1, n do x = m.controller.buttonDown end end)
    time("gLakituState.pos.x", function(n) for i = 1, n do x = gLakituState.pos.x end end)
    time("gGlobalSyncTable.x", function(n) for i = 1, n do x = gGlobalSyncTable.x end end)
    time("gPlayerSyncTable[0].x", function(n) for i = 1, n do x = gPlayerSyncTable[0].x end end)
    gGlobalSyncTable.x = 1
    time("gGlobalSyncTable.x = 1, as it is", function(n) for i = 1, n do gGlobalSyncTable.x = 1 end end)
    time("gGlobalSyncTable.x = i", function(n) for i = 1, n do gGlobalSyncTable.x = i end end)
end)
