-- name: Apart Test
-- description: a mod that's on while characters' moves are loaded in the time the game's frames have left (N64_AUTOPLAY_DO=movesapart): it's called as
-- ever meanwhile, and what it has is as it left it. What's counted here n64/src/autoplay.c's movesapart_steps looks at.
apartUpdates, apartWrong, apartHooks, apartMarios = 0, 0, 0, 0
local kept = {}
local function check(ok) if not ok then apartWrong = apartWrong + 1 end end

local function sum(...)
    local total = 0
    for _, n in ipairs({ ... }) do total = total + n end
    return total
end

local function update()
    apartUpdates = apartUpdates + 1
    -- tables that come and go, texts made and looked for, enough of both to have the collector go on
    local made = {}
    for i = 1, 40 do made[i] = { n = i, text = "text " .. (apartUpdates + i) } end
    local total = 0
    for i, v in ipairs(made) do
        total = total + v.n
        check(v.text == "text " .. (apartUpdates + i))
    end
    check(total == 820 and sum(1, 2, 3, total) == 826)
    kept[apartUpdates % 64 + 1] = made
    for _, v in pairs(kept) do check(v[7].n == 7 and #v == 40) end
    local names = {}
    for _, v in ipairs(made) do names[v.text] = v end
    check(names["text " .. (apartUpdates + 9)].n == 9)
    -- and more hooked as it goes
    if apartUpdates % 40 == 0 and apartHooks < 8 then
        apartHooks = apartHooks + 1
        hook_event(HOOK_ON_LEVEL_INIT, function() end)
    end
end
hook_event(HOOK_UPDATE, update)
hook_event(HOOK_MARIO_UPDATE, function(m)
    apartMarios = apartMarios + 1
    check(m.playerIndex >= 0 and gMarioStates[m.playerIndex].pos.x == m.pos.x)
end)
