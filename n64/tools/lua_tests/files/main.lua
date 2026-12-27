-- name: File Test
-- description: coopdx's mod_fs and mod_storage on the console (N64_AUTOPLAY_DO=luamod): what a mod writes in its files, and
-- keeps by name, is what it reads, and it's there the next time it's on.

local function check(what, ok, got)
    print("autoplay: check " .. what .. ": " .. (ok and "ok" or "FAIL") .. " (0)")
    if not ok then print("lua: " .. what .. " gave " .. tostring(got)) end
end
local function is(what, got, want) check(what, got == want, got) end

-- each: its kind, what's written, what's read
local integers = {
    { INT_TYPE_U8, 0, 0 }, { INT_TYPE_U8, 255, 255 }, { INT_TYPE_U8, 300, 44 }, { INT_TYPE_S8, -128, -128 }, { INT_TYPE_S8, 200, -56 },
    { INT_TYPE_U16, 65535, 65535 }, { INT_TYPE_S16, -2, -2 }, { INT_TYPE_S16, 40000, -25536 }, { INT_TYPE_U32, 2000000000, 2000000000 },
    { INT_TYPE_S32, -2000000000, -2000000000 }, { INT_TYPE_U64, 1234567890, 1234567890 }, { INT_TYPE_S64, -1234567890, -1234567890 },
}
local bytes = 5 * 1 + 3 * 2 + 2 * 4 + 2 * 8
local long = string.rep("a long one, ", 40)

local function numbers_read(when, file)
    local right, last = 0, nil
    for _, n in ipairs(integers) do
        last = file:read_integer(n[1])
        if last == n[3] then right = right + 1 end
    end
    is("integers of each kind" .. when, right, #integers)
    check("a float" .. when, file:read_number(FLOAT_TYPE_F32) == -1.25 and math.abs(file:read_number(FLOAT_TYPE_F32) - 0.1) < 1e-7)
    check("a double" .. when, file:read_number(FLOAT_TYPE_F64) == 1 / 3)
    local yes, no = file:read_bool(), file:read_bool()
    check("true and false" .. when, yes == true and no == false, yes)
    check("strings" .. when, file:read_string() == "one" and file:read_string() == "" and file:read_string() == long)
    is("a number after them" .. when, file:read_integer(INT_TYPE_U16), 4660)
    check("and the end" .. when, file:is_eof(), file.offset)
end

-- its files, as they were saved the last time
local fs, runs = mod_fs_get(), 0
if fs ~= nil then
    local text, file = mod_fs_get_file(fs, "text.json"), mod_fs_get_file(fs, "numbers.bin")
    check("a text file as it was saved", text ~= nil and text.isText and text:read_string() == '{"a": [1, 2]}', text and text.size)
    if file ~= nil then numbers_read(", as they were saved", file) end
    runs = fs:get_file("runs.bin"):read_integer(INT_TYPE_U32)
    is("as many files as were saved", fs.numFiles, 3)
    check("cleared", fs:clear() and fs.numFiles == 0 and fs.totalSize == 0, fs.numFiles)
    mod_fs_hide_errors(true)
    is("a file cleared isn't one", file:rewind(), false)
    is("nor there", fs:get_file("numbers.bin"), nil)
    mod_fs_hide_errors(false)
else
    fs = mod_fs_create()
    check("files made", fs ~= nil and mod_fs_get() == fs, fs)
end
testRuns = runs + 1

local file = fs:create_file("numbers.bin", false)
for _, n in ipairs(integers) do file:write_integer(n[2], n[1]) end
file:write_number(-1.25, FLOAT_TYPE_F32)
file:write_number(0.1, FLOAT_TYPE_F32)
file:write_number(1 / 3, FLOAT_TYPE_F64)
file:write_bool(true)
file:write_bool(false)
check("strings written", file:write_string("one") and file:write_string("") and file:write_string(long), false)
file:write_integer(0x1234, INT_TYPE_U16)
is("its size", file.size, bytes + 4 + 4 + 8 + 2 + 4 + 1 + #long + 1 + 2)
file:rewind()
numbers_read("", file)

local text = mod_fs_create_file(fs, "text.json", true)
text:write_string('{"a": [1, 2]')
text:write_string("}")
text:rewind()
is("a text file whole", text:read_string(), '{"a": [1, 2]}')
text:rewind()
check("its first ones erased", text:erase(6) and text:read_string() == "[1, 2]}" and text.size == 7, text.size)
text:rewind()
check("all of it erased", text:erase(text.size) and text.size == 0 and text:is_eof(), text.size)
text:write_string('{"a": [1, 2]}')

-- lines, bytes, places in them; files moved, copied and gone
local lines = fs:create_file("lines.txt", true)
check("lines written", lines:write_line("first") and lines:write_line("") and lines:write_string("last"), lines.size)
lines:rewind()
check("read", lines:read_line() == "first" and lines:read_line() == "" and lines:read_line() == "last" and lines:is_eof(), lines.offset)
check("moved", fs:move_file("lines.txt", "moved.txt", false) and fs:get_file("lines.txt") == nil and fs:get_file("moved.txt") == lines, fs.numFiles)
local blob = fs:create_file("blob.bin", false)
blob:write_bytes("\0one\0two\255")
blob:fill(65, 3)
blob:seek(1, FILE_SEEK_SET)
is("bytes, zeros too", blob:read_bytes(8), "one\0two\255")
is("filled", blob:read_bytes(3), "AAA")
blob:seek(-4, FILE_SEEK_END)
is("from its end", blob:read_integer(INT_TYPE_U8), 255)
blob:seek(-1, FILE_SEEK_CUR)
is("from there", blob.offset, 8)
check("copied over another", fs:copy_file("blob.bin", "moved.txt", true) and fs:get_file("moved.txt").size == 12 and not fs:get_file("moved.txt").isText, fs.numFiles)
is("a file's name", fs:get_filename(fs.numFiles - 1), "moved.txt")
check("set", blob:set_text_mode(true) and blob.isText and blob:set_public(true) and blob:set_compression(1), 0)
check("gone", fs:delete_file("blob.bin") and fs:delete_file("moved.txt") and fs:get_file("blob.bin") == nil, fs.numFiles)
is("no error", mod_fs_get_last_error(), nil)

mod_fs_hide_errors(true)
is("no file to move", fs:move_file("nowhere", "there", true), false)
is("no such file, said", type(mod_fs_get_last_error()), "string")
is("no number in a text file", text:write_integer(1, INT_TYPE_U8), false)
is("no such kind", file:write_integer(1, 8), false)
is("nothing past the end", file:read_string(), nil)
is("no two of a name", fs:create_file("text.json", true), nil)
is("no other mod's", mod_fs_get("another-mod"), nil)
mod_fs_hide_errors(false)

fs:create_file("runs.bin", false):write_integer(testRuns, INT_TYPE_U32)
is("what all of them take", fs.totalSize, file.size + text.size + 4)
local file_size = file.size
check("saved", fs:save(), false)
check("as saved", mod_fs_exists() and mod_fs_reload():get_file("numbers.bin").size == file_size, 0)

-- what it keeps by name: as it was left, then changed
local function kept() local n = 0 for _ in pairs(mod_storage_load_all() or {}) do n = n + 1 end return n end
is("kept by name", tonumber(mod_storage_load("runs") or "0"), runs)
is("all that was", kept(), runs > 0 and 5 or 0)
if runs > 0 then
    is("a text of it", mod_storage_load("a text"), "x = [1], " .. long)
    check("numbers of it", mod_storage_load_integer("integer") == -1234567 and math.abs(mod_storage_load_number("number") - 0.25) < 1e-6 and mod_storage_load_bool("bool"), 0)
end
check("kept", mod_storage_save("runs", tostring(testRuns)) and mod_storage_save("a text", "x = [1], " .. long) and mod_storage_save_integer("integer", -1234567)
    and mod_storage_save_number("number", 0.25) and mod_storage_save_bool("bool", true), 0)
is("in place of what it was", mod_storage_load("runs"), tostring(testRuns))
check("one there, one not", mod_storage_exists("runs") and not mod_storage_exists("Runs"), 0)
is("none, and what's given for it", mod_storage_load("nothing", "this"), "this")
is("none", mod_storage_load("nothing"), nil)
check("not kept: no name, no text, an end of line, an =", not (mod_storage_save("", "a") or mod_storage_save("a", "") or mod_storage_save("a", "b\nc") or mod_storage_save("a=b", "c")), 0)
local most = string.rep("ab", 511) .. "yz" -- (the most there can be: on a PC its last is where the text ends)
check("the most in one but its last, as on PC", mod_storage_save("most", most) and mod_storage_load("most") == most:sub(1, 1023)
    and mod_storage_load_all().most == most and not mod_storage_save("most", most .. "a") and mod_storage_remove("most"), #(mod_storage_load("most") or ""))
check("spaces about a name", mod_storage_save(" one more ", "1") and mod_storage_load("one more") == "1", 0)
check("taken away", mod_storage_remove("one more") and not mod_storage_remove("one more") and mod_storage_load("one more") == nil, 0)
is("as many as there were", kept(), 5)
testErrors = 0
