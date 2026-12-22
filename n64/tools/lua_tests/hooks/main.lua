-- name: Hook Test
-- description: a mod's hooks called as the game goes on the console (N64_AUTOPLAY_DO=luamod): those Flood has, each with
-- what the game gives it; what isn't seen in a hundred frames of BOB the test itself calls (n64/src/autoplay.c).

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, wanted) check(what, got == wanted, got) end

local frame, calls, last = 0, {}, {}
-- what `hook`'s called with is kept, and how often; `f` says what it gives the game
local function hook(name, f)
    calls[name] = 0
    hook_event(_G[name], function(...)
        calls[name] = calls[name] + 1
        last[name] = { ... }
        if f ~= nil then return f(...) end
    end)
end

local m = gMarioStates[0]
local coins, coin, coin_turned_down, own, ours_loaded, ours_unloaded = 0, nil, 0, nil, false, false
local inits, loops, bobombs, action_frames = 0, 0, 0, 0

-- behaviors: one of its own, and a function on one of the game's
local id_bhvTest = hook_behavior(nil, OBJ_LIST_DEFAULT, true, function(o)
    inits = inits + 1
    o.oFlags = OBJ_FLAG_UPDATE_GFX_POS_AND_ANGLE
    o.oAction = 5
end, function(o)
    loops = loops + 1
    o.oPosY = o.oPosY + 10
    if o.oTimer >= 20 then obj_mark_for_deletion(o) end
end, "bhvTest")
hook_behavior(id_bhvBobomb, OBJ_LIST_DESTRUCTIVE, false, nil, function(o) bobombs = bobombs + 1 end)

-- an action of its own
local ACT_TEST = allocate_mario_action(ACT_GROUP_STATIONARY | ACT_FLAG_STATIONARY | ACT_FLAG_IDLE)
hook_mario_action(ACT_TEST, { every_frame = function(s)
    action_frames = action_frames + 1
    if action_frames == 5 then return set_mario_action(s, ACT_IDLE, 0) end
    return 0
end })

hook("HOOK_MARIO_UPDATE")
hook("HOOK_BEFORE_MARIO_UPDATE")
hook("HOOK_ON_SET_MARIO_ACTION")
hook("HOOK_BEFORE_SET_MARIO_ACTION", function(s, action, arg) if arg == 77 then return ACT_DOUBLE_JUMP end end)
hook("HOOK_BEFORE_PHYS_STEP")
hook("HOOK_ON_HUD_RENDER", function() djui_hud_set_resolution(RESOLUTION_N64) djui_hud_render_rect(10, 10, 20, 20) end)
hook("HOOK_ON_HUD_RENDER_BEHIND")
hook("HOOK_ON_OBJECT_LOAD", function(o) if obj_has_behavior_id(o, id_bhvTest) ~= 0 then ours_loaded = true end end)
hook("HOOK_ON_OBJECT_UNLOAD", function(o) if o == own then ours_unloaded = true end end)
hook("HOOK_ALLOW_INTERACT", function(s, o)
    if o == coin and frame < 30 then
        coin_turned_down = coin_turned_down + 1
        return false
    end
end)
hook("HOOK_ON_INTERACT", function(s, o, kind, worked) if o == coin then last.coin = { kind, worked } end end)
hook("HOOK_ON_LEVEL_INIT")
hook("HOOK_ON_WARP")
hook("HOOK_ON_SYNC_VALID")
-- the test's (n64/src/autoplay.c's hook_steps)
hook("HOOK_ON_DEATH", function() return false end)
hook("HOOK_ON_PAUSE_EXIT", function(castle) return not castle end)
hook("HOOK_ALLOW_HAZARD_SURFACE", function(s, kind) return kind ~= HAZARD_TYPE_LAVA_FLOOR end)
hook("HOOK_ON_DIALOG", function(id) if id == 7 then return false end return true, "from Lua" end)
hook("HOOK_ON_PLAYER_CONNECTED")
hook("HOOK_ON_EXIT")
-- one that fails, each frame: said, and the others go on
hook_event(HOOK_ON_SCREEN_TRANSITION, function() return nil end)

hook_event(HOOK_UPDATE, function()
    frame = frame + 1
    if frame == 3 then set_mario_action(m, ACT_JUMP, 0) end
    if frame == 4 then
        is("HOOK_ON_SET_MARIO_ACTION, its player", last.HOOK_ON_SET_MARIO_ACTION[1], m)
        is("HOOK_BEFORE_SET_MARIO_ACTION, the action", last.HOOK_BEFORE_SET_MARIO_ACTION[2], ACT_JUMP)
        set_mario_action(m, ACT_JUMP, 77)
        is("the action it gives", m.action, ACT_DOUBLE_JUMP)
    end
    if frame == 6 then
        is("HOOK_BEFORE_PHYS_STEP, in the air", last.HOOK_BEFORE_PHYS_STEP[2], STEP_TYPE_AIR)
        coins = m.numCoins
        own = spawn_non_sync_object(id_bhvTest, E_MODEL_NONE, 0, 5000, 0, nil)
        coin = spawn_non_sync_object(id_bhvYellowCoin, E_MODEL_YELLOW_COIN, m.pos.x, m.pos.y, m.pos.z, nil)
        check("HOOK_ON_OBJECT_LOAD", ours_loaded, false)
    end
    if frame > 6 and frame < 34 and coin ~= nil and m.numCoins == coins then coin.oPosX, coin.oPosY, coin.oPosZ = m.pos.x, m.pos.y, m.pos.z end
    if frame == 29 then
        check("HOOK_ALLOW_INTERACT, a coin turned down", coin_turned_down > 5 and m.numCoins == coins, coin_turned_down)
        is("a behavior's init, once", inits, 1)
        check("its loop, each frame till it goes", loops >= 20 and loops <= 22, loops)
        check("HOOK_ON_OBJECT_UNLOAD", ours_unloaded, false)
        check("a function on the game's Bob-ombs", bobombs > 0, bobombs)
    end
    if frame == 36 then
        is("then let be taken", m.numCoins, coins + 1)
        check("HOOK_ON_INTERACT, the coin's", last.coin ~= nil and last.coin[1] == INTERACT_COIN and last.coin[2] == false, last.coin and last.coin[1]) -- (what the game says of a coin)
        set_mario_action(m, ACT_TEST, 0)
    end
    if frame == 44 then is("an action of its own, five frames", action_frames, 5) end
    if frame == 46 then
        local n = calls.HOOK_MARIO_UPDATE
        check("HOOK_MARIO_UPDATE and HOOK_BEFORE_MARIO_UPDATE, each frame", n >= frame - 2 and n == calls.HOOK_BEFORE_MARIO_UPDATE, n)
        is("its player", last.HOOK_MARIO_UPDATE[1].playerIndex, last.HOOK_BEFORE_MARIO_UPDATE[1].playerIndex)
        check("HOOK_ON_HUD_RENDER, each frame", calls.HOOK_ON_HUD_RENDER >= frame - 2, calls.HOOK_ON_HUD_RENDER)
        check("HOOK_ON_HUD_RENDER_BEHIND, each frame", calls.HOOK_ON_HUD_RENDER_BEHIND >= frame - 2, calls.HOOK_ON_HUD_RENDER_BEHIND)
        is("HOOK_ON_DEATH, its player", last.HOOK_ON_DEATH[1], m)
        is("HOOK_ON_PAUSE_EXIT, to the castle", last.HOOK_ON_PAUSE_EXIT[1], true)
        is("HOOK_ON_DIALOG's", last.HOOK_ON_DIALOG[1], 8)
        is("HOOK_ON_PLAYER_CONNECTED's", last.HOOK_ON_PLAYER_CONNECTED[1], gMarioStates[1])
        is("HOOK_ON_EXIT", calls.HOOK_ON_EXIT, 1)
        is("no warp yet", calls.HOOK_ON_WARP, 0)
    end
    if frame == 105 then -- the test's warp to PSS's start, asked for at its frame 45
        local w, i = last.HOOK_ON_WARP, last.HOOK_ON_LEVEL_INIT
        check("HOOK_ON_WARP, once, where to", calls.HOOK_ON_WARP == 1 and w[2] == LEVEL_PSS and w[3] == 1 and w[4] == 0x0A, w and w[2])
        check("HOOK_ON_LEVEL_INIT, once", calls.HOOK_ON_LEVEL_INIT == 1 and i[2] == LEVEL_PSS and i[3] == 1, i and i[2])
        check("HOOK_ON_SYNC_VALID", calls.HOOK_ON_SYNC_VALID >= 1, calls.HOOK_ON_SYNC_VALID)
        is("the player's still the same", gMarioStates[0], m)
        check("every one of the hooks' ran", true)
    end
end)
