-- name: Draws Test
-- description: a function that only draws isn't run each frame on the console (N64_AUTOPLAY_DO=luamod), what it drew is
-- drawn again (n64/src/draws.c; which do is the app's to find: netplay/app/src/convert/draws.rs): while it draws all where
-- it did, but for its texts, and what it calls is what it was.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end

local STILL, MOVING, CONSOLE_S_REPLACED, OTHER_ARGUMENTS, STILL_AGAIN, OWN_REPLACED, DONE = 1, 2, 3, 4, 5, 6, 7
local EVERY = 17 -- frames of each (the test turns it off after 110)
-- (it isn't called in the first of them, by which what it drew before is drawn again no more, however long it was to be: 6 frames
-- to 30, by what it took, which is 6 to 8 ms here with the sound's work in between)
phase = STILL

-- (long enough to tell from its picture drawn again by the time it takes: 3 ms and more, that 2 at most, with the sound's work in
-- between; and no longer, or it's drawn again for more frames)
local SLOW = 0.0025
local function work()
    local n = 0
    for i = 1, 250 do n = (n * 31 + i) % 1009 end
    return n
end
-- (Lua has a name of more than 40 letters once for each that says it: what's kept of this one mustn't go with the others)
function draw_a_box_by_a_name_of_more_than_40_letters(x, y) djui_hud_render_rect(x, y, 10, 10) end
local function draw_rows(count)
    djui_hud_set_resolution(RESOLUTION_N64)
    djui_hud_set_font(FONT_TINY)
    local x = phase == MOVING and 21 + get_global_timer() % 50 or 20 -- (never where it was)
    local rows = {}
    for i = 1, count do table.insert(rows, { text = "row " .. i .. ": " .. work(), y = 50 + 20 * i }) end
    for _, row in ipairs(rows) do
        draw_a_box_by_a_name_of_more_than_40_letters(x, row.y)
        local text = row.text .. ", " .. string.rep("i", get_global_timer() % 4)
        djui_hud_print_text(text, x + 14, row.y, 0.5)
        djui_hud_print_text("!", x + 14 + djui_hud_measure_text(text) * 0.5, row.y, 0.5) -- goes on after it, wherever it ends
    end
end
local function draw_two() draw_rows(2) end
function draw_all(count)
    djui_hud_set_color(255, 255, 255, 255)
    draw_rows(count)
end

local frame, began, slow, frames = 0, 0, {}, {}
hook_event(HOOK_ON_HUD_RENDER, function() began = clock_elapsed_f64() end)
local calls = 0
hook_event(HOOK_ON_HUD_RENDER, function()
    if frame % EVERY == 0 then return end
    calls = calls + 1
    draw_two()
end)
hook_event(HOOK_ON_HUD_RENDER, function()
    local took = clock_elapsed_f64() - began
    if phase ~= DONE and frame % EVERY ~= 0 then
        slow[phase] = (slow[phase] or 0) + (took > SLOW and 1 or 0)
        frames[phase] = (frames[phase] or 0) + 1
    end
end)
-- one with an argument, another each frame: it's run then
local other_slow = 0
hook_event(HOOK_ON_HUD_RENDER, function()
    if phase ~= OTHER_ARGUMENTS then return end
    local t = clock_elapsed_f64()
    draw_all(1 + frame % 3)
    if clock_elapsed_f64() - t > SLOW / 2 then other_slow = other_slow + 1 end
end)

local rect, rects, boxes = djui_hud_render_rect, 0, 0
hook_event(HOOK_UPDATE, function()
    frame = frame + 1
    phase = math.min(DONE, 1 + frame // EVERY)
    for i = 1, 600 do local _ = string.rep("x", 41 + i % 32) end -- (Lua collects a few times in each phase, and something else is where that was)
    if frame % EVERY == 0 then
        -- by names the app can't see: it takes each for what it was
        if phase == CONSOLE_S_REPLACED then
            _G["djui_hud_render_" .. "rect"] = function(...)
                rects = rects + 1
                rect(...)
            end
        elseif phase == OTHER_ARGUMENTS then
            _G["djui_hud_render_" .. "rect"] = rect
        elseif phase == OWN_REPLACED then
            _ENV["draw_a_box_by_a_name_of_more" .. "_than_40_letters"] = function(x, y)
                boxes = boxes + 1
                rect(x, y, 10, 10)
            end
        end
    end
    if frame == EVERY * (DONE - 1) + 1 then
        local s = function(p) return slow[p] .. " of " .. frames[p] end
        -- (three frames till it's known to be, one for its list, and one in six from then on)
        check("what's still but for its texts is run a few frames, then one in six at most", slow[STILL] >= 1 and slow[STILL] <= 6, s(STILL))
        check("what moves is run each frame", slow[MOVING] == frames[MOVING], s(MOVING))
        check("one that calls another of the console's functions now is run each frame", slow[CONSOLE_S_REPLACED] == frames[CONSOLE_S_REPLACED], s(CONSOLE_S_REPLACED))
        check("and all that does is done", rects >= 2 * (EVERY - 1), rects)
        check("one with other arguments is run each frame", other_slow == EVERY, other_slow)
        check("one that calls what it did is drawn again", slow[STILL_AGAIN] >= 1 and slow[STILL_AGAIN] <= 6, s(STILL_AGAIN))
        check("one that calls another of its mod's is run each frame", slow[OWN_REPLACED] == frames[OWN_REPLACED], s(OWN_REPLACED))
        check("and all that does is done too", boxes >= 2 * (EVERY - 1), boxes)
        check("each called but in the first frame of each", calls == (DONE - 1) * (EVERY - 1), calls)
    end
end)
