-- Long lists of small tables, or of plain values (n64/lua/lrows.c), and all that a script can do with them, by chance: the console's Lua and
-- Lua's own say the same. SEED, KIND and STEPS are put before it. (Of a list with holes '#' is any of its ends, and which comes of the table's inner
-- sizes: what isn't there isn't set to nil here, which the console's does nothing for.)
local seed = SEED
local function random(n)
    seed = (seed * 1103515245 + 12345) % 2147483648
    return seed // 65536 % n
end
local rowKinds = {
    function(i) return { i, i * 2, random(1000) } end,
    function(i) return { x = i * 0.5, y = random(100), z = -i } end,
    function(i) return { i, i / 3, 2.0 ^ 40 * i, 1 << 40, -0.0, i % 7 == 0, nil, 8, 1e-320, 1e300 * i, 0x7FFFFFFF, -0x80000000, 0x80000000 } end,
    function(i) return { "name" .. random(50), i, note = "one of more than forty characters, a long string, " .. random(3), on = i % 2 == 0 } end,
    function(i) return { i % 3 == 0 and i or i + 0.5, random(2) == 0 and "s" or false, big = i * 123456789123, [2.5] = i, [true] = 1 } end,
    function(i) local t = { a = i } t.b = i % 256 t.c = i * 65537 t[1] = 5 return t end,
    function(i) return random(20) == 0 and { i, y = 2 } or { x = i, y = 2 } end,
    function(i) return random(40) == 0 and { i, { i } } or { i, 1 } end,
    function(i) return random(30) == 0 and setmetatable({ i }, { __index = { more = i } }) or { i } end,
    function(i) return {} end,
    function(i) return { [i] = i } end,
    function(i) return i end,
    function(i) return i * 1.25 end,
    function(i) return "s" .. i % 300 end,
    function(i) return i % 5 == 0 end,
    function(i) return i % 2 == 0 and i or "x" .. i end,
    function(i) return random(50) == 0 and { i } or i end,
    -- a ghost's: whole numbers, and between each two of them their mean, big ones too, and columns with one that's too much for that
    function(i)
        if i % 2 == 0 then return { i * 10, 0x0C400201 + i, -i, 7, i, i, i, i, random(40) == 0 and 1 << 40 or i } end
        return { (i * 20 + 5) / 2, 0x0C400201 + i / 4, -i / 2, 7.0, i % 9 == 0 and -0.0 or i, i / 16384, i % 5 == 0 and i / 32768 or 0.0, i % 11 == 0 and 2^30 or -2^29,
            random(60) == 0 and (random(2) == 0 and 1 / 0 or 5e-324) or 1.5 }
    end,
    function(i) return i % 3 == 0 and i or i / 8 end,
    -- names made as it runs, which nothing else has after a while
    function(i) return { ["name " .. (i - 1) // 32] = i, "text " .. i // 50 } end,
}
local new = rowKinds[KIND]
local count = 0
local function row()
    count = count + 1
    return new(count)
end

local function sorted(t)
    local keys = {}
    for k in pairs(t) do keys[#keys + 1] = k end
    table.sort(keys, function(a, b)
        if math.type(a) and math.type(b) then return a < b end
        return type(a) .. tostring(a) < type(b) .. tostring(b)
    end)
    return keys
end
local function show(v)
    if type(v) ~= "table" then return (math.type(v) or type(v)) .. ":" .. tostring(v) end
    local s = {}
    for _, k in ipairs(sorted(v)) do s[#s + 1] = tostring(k) .. "=" .. show(v[k]) end
    return "{" .. table.concat(s, ",") .. "}" .. (v.more or "")
end
-- in the order that 'next' has them, which is to be the same after a table was packed as before
local function order(v)
    if type(v) ~= "table" then return "" end
    local s = {}
    for k, x in next, v do s[#s + 1] = tostring(k) .. "=" .. tostring(x):gsub("^table.*", "") end
    return #v .. ";" .. table.concat(s, ",")
end
local function digest(s, h)
    for i = 1, #s do h = (h * 31 + s:byte(i)) % 1000000007 end
    return h
end
local function whole(t)
    local h = 7
    for i = 1, #t do h = digest(show(t[i]), h) end
    return h
end

local list = {}
local gap = false -- a list with holes: '#' is any end of it, by the places of its names if it has some, which two Luas have otherwise
local held, weakly, weakkeys, orders = {}, setmetatable({}, { __mode = "v" }), setmetatable({}, { __mode = "k" }), {}
local said = {}
local function say(...)
    local s = table.pack(...)
    for i = 1, s.n do s[i] = tostring(s[i]) end
    said[#said + 1] = table.concat(s, " ")
end
local function some() return random(#list) + 1 end
local function forget() held, orders = {}, {} end -- (what's held of rows is by their places, which some of these change)

local kept
local ops = {
    function() for _ = 1, random(40) do list[#list + 1] = row() end end,
    function() for _ = 1, random(40) do table.insert(list, row()) end end,
    function() for _ = 1, random(6) do local v = row() list[#list + 1] = v if type(v) == "table" then v.late = count end end end,
    function() local i = some() say("at", i, show(list[i])) end,
    function() local a, b = some(), some() say(show(list[a]), show(list[b]), rawequal(list[a], list[b]) == (a == b) or type(list[a]) ~= "table") end,
    function() local i = some() local v = list[i] if type(v) == "table" then v[1] = random(9) say(show(list[i])) else list[i] = row() end end,
    function() local i = some() local v = list[i] if type(v) == "table" then v.added = "new" .. i end end,
    function() list[some()] = row() end,
    function() for _ = 1, random(40) do if #list > 0 then list[#list] = nil end end forget() say("now", #list) end,
    function() for _ = 1, random(3) do if #list > 0 then table.remove(list) end end forget() say("then", #list) end,
    function() for _ = 1, random(4) do if #list > 0 then say(show(table.remove(list, some()))) end end forget() end,
    function() for _ = 1, random(3) == 0 and 70 or 8 do if #list > 1 then table.remove(list, 1) end end forget() say("from the front", #list, show(list[1])) end,
    function() local n = 0 for i, v in pairs(list) do if math.type(i) == "integer" and i > 0 and i % 7 == 3 and i <= #list then table.remove(list, i) n = n + i end end forget() say("as it goes", n, #list) end,
    function() local i = some() for _ = 1, 40 do if i < #list then table.remove(list, i) end end forget() say("a hole filled", #list) end,
    function() if random(4) == 0 then table.insert(list, some(), row()) forget() end end,
    function() local i = some() held[i] = list[i] orders[i] = order(list[i]) end,
    function() for i, v in pairs(held) do say(i, rawequal(v, list[i]) or v ~= v) if type(v) == "table" then v.touched = i break end end end,
    function() local i = some() if type(list[i]) == "table" then weakly[i] = list[i] weakkeys[list[i]] = i end end,
    function() local t, i = setmetatable({}, { __mode = "v" }), some() for k = 0, 9 do t[k + 1] = list[i + k] end collectgarbage() for k, v in ipairs(t) do if not rawequal(v, list[i + k - 1]) and v == v then say("gone", k) end end say("weak", #t) end,
    function() for i, v in pairs(weakly) do if not rawequal(v, list[i]) then weakly[i] = nil end end end,
    function() local n = 0 for i, v in ipairs(list) do n = n + #tostring(i) + (type(v) == "table" and #v or 1) end say("sum", n) end,
    function() local n, last = 0, 0 for k, v in pairs(list) do n = n + 1 if math.type(k) == "integer" and k > 0 then last = (last + k * k) % 65521 end end say("pairs", n, last, #list) end,
    function() local h = 0 for i = 1, #list do local v = list[i] h = (h * 3 + (type(v) == "table" and type(v[1]) == "number" and math.floor(v[1] % 1000) or i)) % 65521 end say("read", h) end,
    function() if list.name == nil then local s = {} for k in pairs(list) do s[#s + 1] = k end say("in order", #s, digest(table.concat(s, ","), 7)) end end,
    function() if random(3) > 0 or gap then return end list.name = "a list" list[-1] = count list[0.5] = "half" say(list.name, list[-1], list[0.5], list[0], list.none, rawlen(list)) end,
    function() local i = some() list[i] = list[i] say(#list, select("#", table.unpack(list, i, math.min(i + 40, #list)))) end,
    function() if random(5) == 0 and list.name == nil then local n = #list list[n + 2 + random(5)] = row() say("a gap") gap = true if random(3) > 0 then for k in pairs(list) do if type(k) == "number" and k > #list then list[k] = nil end end end forget() end end,
    function()
        if random(6) == 0 then
            table.sort(list, function(a, b) return tostring(type(a) == "table" and show(a) or a) < tostring(type(b) == "table" and show(b) or b) end)
            forget()
        end
    end,
    function() local i = some() local v = list[i] kept = function() return v, i end end,
    function() if kept then local v, i = kept() say("upvalue", rawequal(v, list[i]) or show(v)) kept = nil end end,
    function() if random(12) == 0 then list, gap = {}, false forget() for _ = 1, 40 + random(60) do list[#list + 1] = row() end end end,
    function() if random(3) == 0 then local i, j = some(), some() list[i] = list[j] forget() if type(list[i]) == "table" and random(2) == 0 then list[i].twice = i say(show(list[j])) end end end,
    function() if random(12) == 0 then for i = 1, #list // 2 do list[i] = nil end say("halved", next(list) ~= nil, list[#list] == nil) local t = {} for _, k in ipairs(sorted(list)) do t[#t + 1] = list[k] end list, gap = t, false forget() end end,
    function() for i in pairs(orders) do if type(list[i]) == "table" then local o = order(list[i]) say("order", o == orders[i] or list[i].added ~= nil or list[i].touched ~= nil or list[i].twice ~= nil or list[i].late ~= nil or list[i][1] ~= nil) end end end,
    function() say(whole(list), #list) end,
    function() for _ = 1, random(60) do collectgarbage("step", 0) end end, -- some of a cycle: it goes on later, or is given up
    function() -- for a while nothing but what's being finalized has it
        if random(4) > 0 then return end
        local had
        local holder = setmetatable({ list }, { __gc = function(o) had = o[1] end })
        list = {}
        forget()
        for _ = 1, random(60) do collectgarbage("step", 0) end
        holder = nil
        collectgarbage()
        say("finalized", had ~= nil)
        list = had
    end,
}
for _ = 1, 100 + SEED % 3 * 250 do list[#list + 1] = row() end
for step = 1, STEPS do
    if #list == 0 then list[1] = row() end
    ops[random(#ops) + 1]()
    if random(4) == 0 then collectgarbage() end
    if #said > 200 then
        local h = 7
        for _, s in ipairs(said) do h = digest(s, h) end
        print(step, #list, h, said[#said])
        said = {}
    end
    if #list > 1500 then for i = #list, 700, -1 do list[i] = nil end forget() end
end
for _, s in ipairs(said) do print(s) end
print(#list, whole(list))
