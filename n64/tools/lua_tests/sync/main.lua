-- name: Sync Test
-- description: what a mod shares on the console: its sync tables' every kind of value and its messages. Alone
-- (N64_AUTOPLAY_DO=luamod), what they are here; with consoles linked (N64_AUTOPLAY_DO=luasync), that each has what the
-- others set, one that joins later too, and all of it again when the host has switched the mod off and on.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, wanted) check(what, got == wanted, got) end

local g = gGlobalSyncTable
local COUNTS, BURST = 200, 100
local t, done_at = 0, nil
local late = false       -- joined with the test under way: the others' messages gone by, and not waited for
local hooked, last_clock, order = 0, 0, true
local clock_at, still = 0, 0 -- the frame the host's clock last changed in here, and the most it hasn't as it went
local heard, told, bytes = {}, {}, {}
syncDone = 0             -- read by the test (n64/src/autoplay.c's luasync_steps)
testErrors = 0
syncFrames = 0           -- the frames it's had: none in the menus

gServerSettings.bubbleDeath = 0 -- the game's as long as it's on, on each console: the host has it on (luasync_steps)

-- as the script loads: each console sets these itself, and none is sent
g.start = 5
g.clock = 0
g.gone = 3
g.tree = {}
g.tree.branch = {}
g.tree.branch.leaf = 1
g.burst = {}
for i = 0, MAX_PLAYERS - 1 do
    gPlayerSyncTable[i].count = 0
    gPlayerSyncTable[i].mine = -1
end
is("a field set as the script loads", g.start, 5)
is("one in a table in a table", g.tree.branch.leaf, 1)
is("one that isn't there", g.nothing, nil)
is("a player's field", gPlayerSyncTable[1].mine, -1)
check("the players' tables aren't set themselves", not pcall(function() gPlayerSyncTable[0] = 5 end))
is("nor changed by that", gPlayerSyncTable[0].mine, -1)

hook_on_sync_table_change(g, "clock", "a tag", function(tag, old, new)
    if order and not (tag == "a tag" and old == last_clock and new >= old) then
        order = false
        print("lua: the hook out of turn: " .. tostring(tag) .. ", " .. tostring(old) .. " to " .. tostring(new) .. ", last " .. last_clock)
    end
    if new ~= old then hooked, clock_at = hooked + 1, t end -- (coopdx's is called with what's there too, as a player asks for them all)
    last_clock = new
end)

local function global(i) return network_global_index_from_local(i) end
local function players()
    local all, there = 0, true
    for i = 0, MAX_PLAYERS - 1 do
        if gNetworkPlayers[i].connected then
            all = all + 1
            there = there and gNetworkPlayers[i].currLevelNum == LEVEL_BOB
        end
    end
    return all, there
end

hook_event(HOOK_ON_PACKET_RECEIVE, function(data)
    local from = data.to_one and told or heard
    from[data.from] = (from[data.from] or 0) + 1
    check("a message whole", data.text == "all of \"it\"" and data.number == -2.5 and data.yes == true and data.no == false
          and data[7] == 1 << 40, data.text)
end)
hook_event(HOOK_ON_PACKET_BYTESTRING_RECEIVE, function(data)
    bytes[string.byte(data, 1)] = data:sub(2)
end)
local function message(to_one)
    return { from = global(0), to_one = to_one, text = "all of \"it\"", number = -2.5, yes = true, no = false, [7] = 1 << 40 }
end

-- alone: what changes here, and its hook
local function alone()
    if t == 10 then
        g.clock = 1
        g.clock = 1
        is("a field changed", g.clock, 1)
        is("its hook called once, the same value again not a change", hooked, 1)
        g.gone = nil
        is("a field gone", g.gone, nil)
        for i = 1, BURST do g.burst[i] = i * i end
        is("a table's hundredth", g.burst[BURST], BURST * BURST)
        network_send(true, message(false))
        -- what isn't let: an error in the log each (testErrors: how many, for n64/src/autoplay.c), and coopdx's popup;
        -- so only here, where consoles linked have none
        g.full = { 1 }
        is("a table with something in it isn't shared", g.full, nil)
        g.tree = 5
        is("a shared table isn't replaced", type(g.tree), "table")
        testErrors = 2
    end
end

local function host()
    if t == 5 then
        g.integer = 12345678901
        g.float = -1.25
        g.text = "hello, \xE2\x98\x85"
        g.yes = true
        g.no = false
        g.tree.branch.leaf = 7
        g.tree.twig = {}
        g.tree.twig[3] = "three"
    end
    if t >= 50 and t < 50 + COUNTS then g.clock = g.clock + 1 end
    if t == 100 then
        for i = 1, MAX_PLAYERS - 1 do
            if gNetworkPlayers[i].connected then network_send_to(i, true, message(true)) end
        end
    end
    if t == 120 then
        for i = 1, BURST do g.burst[i] = i * i end
    end
    if t == 300 then g.gone = nil end
    if t >= 350 and not g.done then
        local all = true
        for i = 1, MAX_PLAYERS - 1 do
            local s = gPlayerSyncTable[i]
            if gNetworkPlayers[i].connected and s.mine ~= -1 and not s.late and s.count < COUNTS then all = false end
        end
        if all or t > 1200 then g.done = true end
    end
end

local function look()
    is("the host's integer", g.integer, 12345678901)
    is("its float", g.float, -1.25)
    is("its text", g.text, "hello, \xE2\x98\x85")
    is("its true", g.yes, true)
    is("its false", g.no, false)
    if late then -- (coopdx sends one that joins the fields there are: one gone is as its script set it)
        is("its field that's gone, as loaded", g.gone, 3)
    else
        is("its field that's gone", g.gone, nil)
    end
    is("its field in tables", g.tree.branch.leaf, 7)
    is("a table made in the game", g.tree.twig ~= nil and g.tree.twig[3], "three")
    is("its field set each frame", g.clock, COUNTS)
    local right = 0
    for i = 1, BURST do if g.burst[i] == i * i then right = right + 1 end end
    is("its hundred at once", right, BURST)
    is("a guest's field of them", g.guest, 77)
    for i = 0, MAX_PLAYERS - 1 do
        if gNetworkPlayers[i].connected and (i == 0 or gPlayerSyncTable[i].mine ~= -1) then
            local s, who = gPlayerSyncTable[i], i == 0 and "its own" or "player " .. global(i) .. "'s"
            is(who .. " fields", s.mine, 100 + global(i))
            is(who .. " name", s.name, "p" .. global(i))
            if not s.late then is(who .. " set each frame", s.count, COUNTS) end
            if i > 0 and not late and not s.late then
                is(who .. " message", heard[global(i)], 1)
                is(who .. " bytes", bytes[global(i)], "a\0b")
            end
        end
    end
    if not late then
        if not network_is_server() then
            is("the host's message to one", told[0], 1)
            -- (a second away, with RELAY_DELAY_MS=600: more on the way than it's sent, and the others' too)
            check("the host's clock seen as it goes, all of theirs going each frame", still < 90, still)
        end
        check("the changes' hook: each after the last", order and last_clock == COUNTS, last_clock)
        if network_is_server() then is("and every one", hooked, COUNTS) end
    end
end

-- as a game starts, its first frame's own update comes before all else, as on PC: mods get ready in it
local first
for _, hook in ipairs({ "HOOK_BEFORE_MARIO_UPDATE", "HOOK_MARIO_UPDATE", "HOOK_ON_LEVEL_INIT", "HOOK_ON_HUD_RENDER" }) do
    hook_event(_G[hook], function() first = first or hook end)
end
hook_event(HOOK_UPDATE, function()
    if syncFrames == 0 then is("a game's first hook", first, nil) end
    syncFrames = syncFrames + 1
    local count, there = players()
    if t == 0 and not there then return end
    t = t + 1
    if count == 1 then return alone() end
    if t == 30 and not network_is_server() and g.clock > 100 then -- (they start within a second of each other, else)
        late = true
        gPlayerSyncTable[0].late = true
        print("lua: joined late, the host's clock at " .. g.clock)
    end
    if network_is_server() then host() end
    if t == 35 then
        gPlayerSyncTable[0].mine = 100 + global(0)
        gPlayerSyncTable[0].name = "p" .. global(0)
    end
    if g.clock > 0 and g.clock < COUNTS then still = math.max(still, t - clock_at) end
    if not late then
        if t >= 50 and t < 50 + COUNTS then gPlayerSyncTable[0].count = gPlayerSyncTable[0].count + 1 end
        if t == 100 then
            network_send(true, message(false))
            network_send_bytestring(true, string.char(global(0)) .. "a\0b")
            djui_popup_create_global("To all, from " .. global(0), 1) -- (n64/src/autoplay.c's luasync_steps looks for each other's)
        end
        if t == 150 and global(0) == 1 then g.guest = 77 end
    end
    if g.done and done_at == nil then done_at = t end
    if done_at ~= nil and t == done_at + 90 then
        look()
        syncDone = 1
    end
end)
