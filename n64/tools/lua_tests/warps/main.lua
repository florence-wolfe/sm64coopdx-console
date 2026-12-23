-- name: Warp Test
-- description: warp_to_level on the console (N64_AUTOPLAY_DO=luamod), as coopdx's DynOS has it: to levels' areas and acts,
-- Mario at each one's entry as its level script has it, doing what one coming in by it does.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end

local m, np = gMarioStates[0], gNetworkPlayers[0]
-- each: the level, area and act; where its entry has him, how he's turned (degrees), his action; the course; his cap
local warps = {
    { "CCM's slide", LEVEL_CCM, 2, 0, -5836, 7465, -6143, 90, ACT_SPAWN_NO_SPIN_AIRBORNE, COURSE_CCM },
    { "BOB's act 6", LEVEL_BOB, 1, 6, -6558, 1000, 6464, 135, ACT_SPAWN_SPIN_AIRBORNE, COURSE_BOB },
    { "the castle's basement, out of its door", LEVEL_CASTLE, 3, 0, -1100, -1074, 1222, 0, ACT_WARP_DOOR_SPAWN, COURSE_NONE },
    { "PSS, which has no acts", LEVEL_PSS, 1, 1, 5632, 6751, -5631, 270, ACT_SPAWN_NO_SPIN_AIRBORNE, COURSE_PSS },
    { "COTMC, in its metal cap", LEVEL_COTMC, 1, 0, -4185, 1020, -47, 90, ACT_SPAWN_NO_SPIN_AIRBORNE, COURSE_COTMC, MARIO_METAL_CAP },
    { "the castle's grounds, where he starts", LEVEL_CASTLE_GROUNDS, 1, 0, -1328, 260, 4664, 180, ACT_IDLE, COURSE_NONE },
}
local EVERY = 12 -- frames each has

local frame, came, inits = 0, {}, 0
hook_event(HOOK_ON_LEVEL_INIT, function() inits = inits + 1 end)
hook_event(HOOK_ON_WARP, function(kind, level, area, node, arg)
    came[#came + 1] = { level = level, area = area, x = m.pos.x, y = m.pos.y, z = m.pos.z, yaw = m.faceAngle.y, action = m.action,
        flags = m.flags, inits = inits }
end)

local function there(what, w, c)
    check("a warp to " .. what, c ~= nil and c.level == w[2] and c.area == w[3], c and c.level)
    if c == nil then return end
    check("its entry", c.x == w[5] and c.y == w[6] and c.z == w[7] and (c.yaw - w[8] * 0x8000 // 180) % 0x10000 == 0,
        c.x .. " " .. c.y .. " " .. c.z .. " " .. c.yaw)
    check("what he does there", c.action == w[9] and (w[11] == nil or c.flags & w[11] ~= 0), c.action)
    check("the player's level, area, act and course", np.currLevelNum == w[2] and np.currAreaIndex == w[3] and np.currActNum == w[4]
        and np.currCourseNum == w[10], np.currLevelNum .. " " .. np.currAreaIndex .. " " .. np.currActNum .. " " .. np.currCourseNum)
end

hook_event(HOOK_UPDATE, function()
    frame = frame + 1
    local i, at = (frame - 3) // EVERY + 1, (frame - 3) % EVERY
    local w = warps[i]
    if w ~= nil and at == 0 then check("taken: " .. w[1], warp_to_level(w[2], w[3], w[4]), false) end
    if w ~= nil and at == EVERY - 1 then
        there(w[1], w, came[i])
        check("its level started once, its hook called once", #came == i and inits == i and came[i].inits == i, #came)
    end
    local last = 3 + #warps * EVERY
    if frame == last then
        check("no warp where there's no entry, or no level", not warp_to_level(LEVEL_SSL, 3, 1) and not warp_to_level(LEVEL_COUNT, 1, 0)
            and not warp_to_level(200, 1, 0), true)
    end
    if frame == last + 2 then
        check("and the player stays", #came == #warps, #came)
        warp_to_level(LEVEL_BITDW, 1, 0)
    end
    if frame == last + 3 then warp_to_level(LEVEL_BOB, 1, 1) end -- as the other's under way
    if frame == last + 3 + EVERY then
        local a, b = came[#came - 1], came[#came]
        check("one asked for as another's under way, after it", #came == #warps + 2 and a.level == LEVEL_BITDW and b.level == LEVEL_BOB
            and np.currLevelNum == LEVEL_BOB, #came)
    end
end)
