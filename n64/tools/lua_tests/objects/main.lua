-- name: Object Test
-- description: the game's objects as a mod has them on the console (N64_AUTOPLAY_DO=luamod); each field's read and write
-- is compared with coopdx's own by the test itself (n64/src/lua_fields.c).

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, wanted) check(what, got == wanted, got) end

define_custom_obj_fields({ oTestCount = "u32", oTestSigned = "s32", oTestFloat = "f32" })

-- enough of Lua's garbage for its collector to go round, some objects of the game's looked at meanwhile
local function collect()
    for i = 1, 20000 do
        local t = { i }
        if i % 500 == 0 then t[2] = gMarioStates[0].marioObj.header.gfx.angle end
    end
end

hook_event(HOOK_ON_MODS_LOADED, function()
    local m = gMarioStates[0]
    local o = m.marioObj

    -- the same thing is the same object, as a table's key too, and stays so while the collector runs
    local seen = { [m] = "player", [o] = "object", [m.pos] = "place" }
    is("a player's object, twice", m.marioObj, o)
    is("an object as a table's key", seen[gMarioStates[0].marioObj], "object")
    collect()
    is("its key once Lua has collected", seen[gMarioStates[0].marioObj], "object")
    is("a place's in it", seen[gMarioStates[0].pos], "place")
    is("what an object holds of its own", o.header.gfx.scale, o.header.gfx.scale)
    check("two angles side by side are two", m.faceAngle ~= m.angleVel, m.angleVel)

    -- what a field gives, by its type
    is("a float's type", math.type(m.forwardVel), "float")
    is("an integer's type", math.type(m.action), "integer")
    is("a string", type(gNetworkPlayers[0].name), "string")
    m.heldObj = o
    is("an object written", m.heldObj, o)
    m.heldObj = nil
    is("and none", m.heldObj, nil)
    m.health = 1000.75
    is("a number with a fraction, in an integer's", m.health, 1000)
    m.health = 0x880
    m.action = 0x80000001
    is("an unsigned one", m.action, 0x80000001)
    m.action = ACT_IDLE
    for i = 1, 3 do m.pos.y = m.pos.y + 0.5 end
    m.pos.y = m.pos.y - 1.5
    local key = "forwardVel"
    m[key] = 3
    is("a field by a name that isn't in the code", m[key], m.forwardVel)
    m.forwardVel = 0

    -- C functions' arguments and results, those that aren't plain too
    is("a boolean for a number", sins(true), sins(1))
    is("a fraction for an integer", sins(-0x4000 + 0.5), sins(-0x3FFF))
    is("an integer of more than 32 bits", approach_f32(1 << 40, 0, 0, 1 << 41), 0)
    is("no object", obj_has_behavior_id(nil, id_bhvMario), 0)
    is("a function that gives nothing", (print("lua: (nothing)")), nil)
    local from, to, word = string.find("one two", "(t%w+)")
    is("one that gives three", from * 100 + to * 10 + #word, 573)
    is("all it gives, to another", select("#", string.find("one two", "(t%w+)")), 3)
    local words = 0
    for w in string.gmatch("a b c", "%a") do words = words + 1 end
    is("one that has a state of its own", words, 3)
    check("an error in one, caught", not pcall(string.rep), "none")
    is("and the next call", math.floor(2.5), 2)

    -- a mod's own fields, each object's
    local a = spawn_non_sync_object(id_bhvStaticObject, E_MODEL_NONE, 0, 5000, 0, nil)
    local b = spawn_non_sync_object(id_bhvStaticObject, E_MODEL_NONE, 0, 5000, 0, nil)
    a.oTestCount, a.oTestSigned, a.oTestFloat = 0xFFFFFFFF, -5, 1.25
    b.oTestCount, b.oTestSigned, b.oTestFloat = 7, 6, 5
    is("its own field, u32", a.oTestCount, 0xFFFFFFFF)
    is("s32", a.oTestSigned, -5)
    is("f32", a.oTestFloat, 1.25)
    is("another object's", b.oTestCount * 100 + b.oTestSigned * 10 + b.oTestFloat, 765)
    for i = 1, 10 do a.oTestSigned = a.oTestSigned + 1 end
    is("counted up", a.oTestSigned, 5)
    a.oTimer, a.oAction = 12, 3
    is("beside the game's", a.oTimer + a.oAction + a.oTestSigned, 20)
    obj_mark_for_deletion(a)
    obj_mark_for_deletion(b)
    collect()
    is("every one ran", m.marioObj, o)
end)

-- vanilla's objects' animations, a mod's own object's in any level: BOB's own, and those of objects that aren't in it
local names = { "bobomb_seg8_anims_0802396C", "penguin_seg5_anims_05008B74", "bowser_seg6_anims_06057690", "toad_seg6_anims_0600FB58",
    "butterfly_seg3_anims_030056B0", "castle_grounds_seg7_anims_flags", "yoshi_seg5_anims_05024100" }
local id_bhvAnimated = hook_behavior(nil, OBJ_LIST_LEVEL, true, function(o) o.oFlags = OBJ_FLAG_UPDATE_GFX_POS_AND_ANGLE end, function(o)
    local at = o.oAction -- (its own count)
    o.oAction = at + 1
    local name = names[at // 4 + 1]
    if name == nil then
        obj_mark_for_deletion(o)
    elseif at % 4 == 0 then
        o.oAnimations = gObjectAnimations[name]
        cur_obj_init_animation(0)
    elseif at % 4 == 3 then
        local info = o.header.gfx.animInfo
        check(name .. " goes on", info.curAnim ~= nil and info.curAnim.loopEnd > 0 and info.animFrame > 0, info.animFrame)
    end
end, "bhvAnimated")
local updates = 0
hook_event(HOOK_UPDATE, function()
    updates = updates + 1
    if updates == 10 then
        local m = gMarioStates[0]
        spawn_non_sync_object(id_bhvAnimated, E_MODEL_GOOMBA, m.pos.x + 300, m.pos.y, m.pos.z, nil)
    end
end)
