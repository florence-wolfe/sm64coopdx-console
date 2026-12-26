#!/usr/bin/env python3
"""What a mod's compiled code takes for granted of the console's game (netplay/app/src/convert/typed.rs): its objects' fields,
each one's kind and place, and its functions that such code calls as C's, in n64/tools/lua_known.txt, which the app has in it.

lua_known.py probe FIELDS FUNCTIONS HAVE OUT.c: a C file whose assembly says what only the compiler knows: the places of
the fields (FIELDS, n64/tools/lua_fields.py's file) and what the functions give (FUNCTIONS, src/pc/lua/
smlua_functions_autogen.c, those the console has: HAVE, n64/tools/lua_functions.txt)
lua_known.py write FIELDS FUNCTIONS HAVE LOTS PROBE.s ELF LIST: LIST made of them (LOTS, src/pc/lua/smlua_cobject_autogen.h):
`make -f n64/Makefile lua_known`, after a build
lua_known.py table LIST CONSTANTS FIELDS FUNCTIONS HAVE OUT.c: the console's half: the functions, in LIST's order, their types and each field's
place checked by its compiler to be what LIST has, and N64_LUA_KNOWN, the number a mod's compiled code has of the LIST and
the CONSTANTS (src/pc/lua/smlua_constants_autogen.c) it was compiled with: with another, what's typed of it isn't run.

A function is one of those if what coopdx's generator wrote for it only takes its arguments, plain ones, each once, and
gives what it gives; and if nothing it calls, by the linked game's code, is Lua's: so it never runs a script, nor moves
Lua's stack, nor frees what a script holds."""
import re
import struct
import sys

PLAIN = {"BOOL": "bool", "U8": "u8", "S8": "s8", "U16": "u16", "S16": "s16", "U32": "u32", "S32": "s32", "F32": "f32", "F32_S16": "f32s16",
         "COBJECT": "in", "COBJECT_P": "to"}
C = {"bool": "bool", "u8": "u8", "s8": "s8", "u16": "u16", "s16": "s16", "u32": "u32", "s32": "s32", "int": "s32", "f32": "f32", "float": "f32"}
GIVES = ["void", "bool", "u8", "s8", "u16", "s16", "u32", "s32", "f32"]
ARRAYS = [("gMarioStates", "MARIOSTATE", "MAX_PLAYERS"), ("gNetworkPlayers", "NETWORKPLAYER", "MAX_PLAYERS")]
OBJECTS = [("gLakituState", "LAKITUSTATE"), ("gHudDisplay", "HUDDISPLAY"), ("gServerSettings", "SERVERSETTINGS"), ("gLevelValues", "LEVELVALUES")]
# Those coopdx binds by hand, and whose arguments aren't each a number, a string or an object: Lua's name, the C function
# (of the game's, or n64/src/lua_direct.h's), what it gives ("+": Lua's gives more after it), its arguments (`texture` what
# smlua_to_texture_info takes; `vec`, x, y and z; `vec&`, that are written back), and a flag of the game's for it to be left
# to Lua's. "math.sin": a library's.
F = "f32"
HAND = [
    ("n64_font_set", "n64_direct_font_set", "void", ["s8"], None),
    ("n64_font_print", "n64_direct_print", "void", ["str", F, F, F], "gN64HudModFont"),
    ("n64_font_print_interpolated", "n64_direct_print_from", "void", ["str"] + [F] * 6, "gN64HudModFont"),
    ("n64_font_measure", "n64_direct_measure", "f32+", ["str"], "gN64HudModFont"),
    ("djui_hud_print_text", "n64_direct_print", "void", ["str", F, F, F], None),
    ("djui_hud_print_text", "djui_hud_print_text", "void", ["str", F, F, F, F], None),
    ("djui_hud_print_text_interpolated", "n64_direct_print_from", "void", ["str"] + [F] * 6, None),
    ("djui_hud_print_text_interpolated", "djui_hud_print_text_interpolated", "void", ["str"] + [F] * 8, None),
    ("djui_hud_measure_text", "n64_direct_measure", "f32+", ["str"], None),
    ("djui_hud_render_texture", "djui_hud_render_texture", "void", ["texture"] + [F] * 4, None),
    ("djui_hud_render_texture_interpolated", "djui_hud_render_texture_interpolated", "void", ["texture"] + [F] * 8, None),
    ("djui_hud_render_texture_tile", "djui_hud_render_texture_tile", "void", ["texture"] + [F] * 4 + ["u32"] * 4, None),
    ("djui_hud_render_texture_tile_interpolated", "djui_hud_render_texture_tile_interpolated", "void", ["texture"] + [F] * 8 + ["u32"] * 4, None),
    ("djui_hud_world_pos_to_screen_pos", "djui_hud_world_pos_to_screen_pos", "bool", ["vec", "vec&"], None),
    ("vec3f_dist", "n64_direct_dist", F, ["vec", "vec"], None),
    ("vec3f_hdist", "n64_direct_hdist", F, ["vec", "vec"], None),
    ("math.sin", "laot_sin", "f64", ["f64"], None),
    ("math.cos", "laot_cos", "f64", ["f64"], None),
]
C_TYPES = {"str": "const char *", "texture": "struct TextureInfo *", "vec": "f32 *", "vec&": "f32 *", "f64": "double"}
# what the console's headers have otherwise than the PC's (n64/tools/lua_globals.py's)
OWN = ["MAX_PLAYERS", "PACKET_LENGTH", "MAX_RX_SEQ_IDS", "OBJECT_POOL_CAPACITY"]
# coopdx's of its own that only say something in the log, or look at what it has of the mods', or give the heap back what
# isn't running
HARMLESS = {"n64_lua_log", "n64smlua_mod_error", "smlua_mod_error", "smlua_logline", "n64smlua_logline", "n64_lua_code_release",
            "n64_lua_make_room"}  # (its error ends the function that calls)
LUA = re.compile(r"^(lua[A-Z]?_|luaopen|smlua_call_|n64smlua_call_|n64smlua_pcall|smlua_pcall|smlua_cobject_invalidate)")


def lots(path):
    """the objects' kinds: {name: number}"""
    out, at = {}, 0
    for line in open(path):
        m = re.match(r"\s*LOT_(\w+)(?:\s*=\s*(\d+))?,", line)
        if m:
            at = int(m[2]) if m[2] else at
            out[m[1]] = at
            at += 1
    return out


def fields(path):
    """each kind of object's fields: [(kind, [(name, type, offset's C, immutable, its kind)])]"""
    text = open(path).read()
    tables = {}
    for m in re.finditer(r"static struct LuaObjectField (s\w+Fields)\[\w+\] = \{\n(.*?)\n\};", text, re.S):
        rows = tables[m[1]] = []
        for line in m[2].split("\n"):
            if line.lstrip().startswith("//") or line in ("#ifndef VERSION_JP", "#endif"):
                continue  # (one coopdx's generator couldn't; and the console's is the US version's)
            r = re.match(r'\s*\{ "(\w+)",\s*LVT_(\w+)(.*?)\s*\},?$', line)
            assert r, line
            rest = re.match(r",\s*(offsetof\(.+?, \w+\)|sizeof\(\w+\) \* \d+),\s*(true|false),\s*LOT_(\w+)(?:,\s*(.+?),\s*sizeof\(.+?\))?$", r[3])
            plain = rest and r[2] in PLAIN and rest[4] in (None, "1")
            rows.append((r[1], PLAIN[r[2]], rest[1], rest[2] == "true", rest[3]) if plain else (r[1], None, None, None, None))
    out = [(m[1], tables[m[2]]) for m in re.finditer(r"\{ LOT_(\w+),\s*(s\w+Fields),", text)]
    assert len(out) == len(tables), f"{len(tables)} tables, {len(out)} used"
    return out


def functions(path, have):
    """[(name, its C declaration or None, how it's given to Lua, [each argument's kind])]"""
    text = open(path).read()
    bodies = {m[1]: m[2] for m in re.finditer(r"\nint smlua_func_(\w+)\([^)]*\) \{\n(.*?)\n\}\n", text, re.S)}
    out = []
    for name in [l.strip() for l in open(have) if l.strip() and not l.startswith("#")]:
        body = bodies.get(name)
        if body is None:
            continue
        top = re.search(r"if \(top != (\d+)\)", body)
        extern = re.search(rf"\n    (extern [^;\n]*\b{name}\([^;\n]*\);)", body)
        body = re.sub(r"\n    extern [^;\n]*;", "", re.sub(r"\n\s*if \(!gSmLuaConvertSuccess\) \{[^\n]*\}", "", body))
        params, names = [], []
        for line in body.split("\n"):
            m = re.match(r"    ((?:struct |enum |const )?\w+ ?\*?) ?(\w+) = (?:\([^)]*\) ?)?smlua_to_(\w+)\(L, (\d+)(?:, LOT_(\w+))?\);$", line)
            if not m:
                continue
            ctype, var, how, i, lot = m[1].strip(), m[2], m[3], int(m[4]), m[5]
            kind = None
            if how == "integer" and (C.get(ctype) or ctype.startswith("enum ")):
                kind = C.get(ctype, "s32")
            elif how == "number" and C.get(ctype) == "f32":
                kind = "f32"
            elif how == "boolean" and ctype == "bool":
                kind = "bool"
            elif how == "string" and ctype.replace(" ", "") == "constchar*":
                kind = "str"
            elif how == "cobject":
                kind = lot
            if kind in (None, "f32" if how == "integer" else None) or i != len(params) + 1:
                break
            params.append(kind)
            names.append(var)
        if len(params) != (int(top[1]) if top else 0):
            continue
        call = rf"{re.escape(name)}\({re.escape(', '.join(names))}\)"
        m = re.search(rf"\n    (?:lua_push(\w+)\(L, {call}\);|smlua_push_object\(L, LOT_(\w+), {call}, NULL\);|()({call});)\n+    return 1;$", body.rstrip())
        # (its name once: nothing else is done with it)
        if m and len(re.findall(rf"\b{re.escape(name)}\(", body)) == 1 and m[1] != "string":
            out.append((name, extern and extern[1], m[2] or m[1] or "void", params))
    return out


def includes(*paths):
    return [l.rstrip() for path in paths for l in open(path) if l.startswith("#include")]


def probe(path, functions_c, have, out):
    lines = [*includes(path, functions_c), "", "const unsigned int known_offsets[] = {"]
    for lot, rows in fields(path):
        lines += [f"    {row[2]}," for row in rows if row[1]]
    lines += ["};", "#define IS(f, t) __builtin_types_compatible_p(__typeof__(f), t)", "const unsigned int known_functions[] = {"]
    decls = []
    for i, (name, extern, how, params) in enumerate(functions(functions_c, have)):
        if extern:
            decls.append(extern)
        args = ", ".join("0" for _ in params)
        lines += [f"#ifdef {name}", "    99,", "#else",
                  "    " + " : ".join(f"IS({name}({args}), {t}) ? {k}" for k, t in enumerate(GIVES)) + f" : IS({name}({args}), int) ? 7 : 98,", "#endif"]
    lines += ["};", "const unsigned int known_sizes[] = {"]
    lines += [f"    sizeof({name}[0]), {count}," for name, _, count in ARRAYS] + [f"    {name}," for name in OWN] + ["};"]
    at = lines.index("")
    open(out, "w").write("\n".join(lines[:at] + decls + lines[at:]) + "\n")


def words(path):
    """a compiled probe's arrays"""
    out, now = {}, None
    for line in open(path):
        m = re.match(r"(\w+):", line)
        now = out.setdefault(m[1], []) if m else now
        m = re.match(r"\s*\.(word|space|zero)\s+(\d+)", line)
        if m and now is not None:
            now.extend([int(m[2])] if m[1] == "word" else [0] * (int(m[2]) // 4))
    return out


def lua_free(path, names):
    """of `names`, those whose code and all it calls has none of Lua's (LUA); None for one whose code isn't there"""
    elf = open(path, "rb").read()
    shoff, = struct.unpack_from(">I", elf, 32)
    size, count = struct.unpack_from(">HH", elf, 46)
    sections = [struct.unpack_from(">10I", elf, shoff + size * i) for i in range(count)]
    symbols = next(s for s in sections if s[1] == 2)
    strings = sections[symbols[6]][4]
    code, places, colds = {}, {}, {}
    for o in range(symbols[4], symbols[4] + symbols[5], 16):
        n, value, length, info, _, section = struct.unpack_from(">IIIBBH", elf, o)
        if info & 15 == 2 and length and 0 < section < count:
            name = elf[strings + n:elf.index(b"\0", strings + n)].decode()
            code[value] = (name, length, sections[section][4] + value - sections[section][3])
            places.setdefault(name, value)
            if name.endswith(".cold"):  # (a function's part that's rarely run, which it branches to: n64/tools/icache)
                colds.setdefault(name[:-5], []).append(value)
    calls = {}

    def called(a):
        if a not in calls:
            _, length, o = code[a]
            out, regs = set(), {}
            for i, w in enumerate(struct.unpack_from(f">{length // 4}I", elf, o)):
                op, rs, rt, low = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
                if op in (2, 3):
                    out.add((a + 4 * i) & 0xF0000000 | (w & 0x3FFFFFF) << 2)
                elif op == 15:
                    regs[rt] = low << 16
                elif op == 9 and rs in regs:
                    regs[rt] = regs[rs] + low - (low >> 15 << 16) & 0xFFFFFFFF
                elif op == 0 and w & 63 in (8, 9):
                    out.add(regs.get(rs))
                elif op == 0:
                    regs.pop(w >> 11 & 31, None)
                elif 8 <= op < 40:
                    regs.pop(rt, None)
            calls[a] = [t for t in out if t in code] + colds.get(code[a][0], [])
        return calls[a]

    out = {}
    for name in names:
        a = places.get(name)
        seen, todo, free = {a}, [a] if a else [], True
        while todo:
            for t in called(todo.pop()):
                if t not in seen and code[t][0] not in HARMLESS:
                    seen.add(t)
                    todo.append(t)
                    free = free and not LUA.match(code[t][0])
        out[name] = free if a else None
    return out


def write(fields_c, functions_c, have, lots_h, probe_s, elf, listed):
    number, known = lots(lots_h), words(probe_s)
    lines = ["# made by n64/tools/lua_known.py (make -f n64/Makefile lua_known): the console's objects for Lua and the functions a mod's compiled code calls as C's",
             "# object NUMBER NAME, then its fields: NAME KIND PLACE [an object's kind] [! can't be written]; or NAME alone, for coopdx's own ways only"]
    offsets = iter(known["known_offsets"])
    for lot, rows in fields(fields_c):
        lines.append(f"object {number[lot]} {lot}")
        for name, kind, _, immutable, of in rows:
            lines.append(f" {name}" + (f" {kind} {next(offsets)}" + (f" {number[of]}" if of != "NONE" else "") + (" !" if immutable else "") if kind else ""))
    assert next(offsets, None) is None
    all_ = functions(functions_c, have)
    free = lua_free(elf, [f[0] for f in all_] + [f[1] for f in HAND])
    lines.append("# function NAME WHAT-IT-GIVES ITS-ARGUMENTS (an object's kind its number) [unless FLAG]; flag NAME: a flag of the game's")
    left = []
    for (name, _, how, params), gives in zip(all_, known["known_functions"]):
        if gives >= 98 and how not in number or gives == 99 or not free[name]:
            left.append(name)
            continue
        assert how in number or how == {"void": "void", "bool": "boolean", "f32": "number"}.get(GIVES[gives], "integer"), (name, how, GIVES[gives])
        lines.append(" ".join(["function", name, str(number.get(how, "") or GIVES[gives]), *(str(number.get(p, p)) for p in params)]))
    for name, function, gives, params, unless in HAND:
        # (one that isn't in the last build has nothing of Lua's to be found in it, nor is it looked at)
        assert free[function] is not False, f"{function} calls Lua's"
        lines.append(" ".join(["function", name, gives, *params, *(["unless", unless] if unless else [])]))
    lines += [f"flag {name}" for name in sorted({f[4] for f in HAND if f[4]})]
    sizes = known["known_sizes"]
    lines.append("# array NAME its-objects'-kind HOW-MANY their-size; one NAME kind: the game's own objects; own NAME VALUE: constants that are the console's own")
    lines += [f"array {name} {number[lot]} {sizes[2 * i + 1]} {sizes[2 * i]}" for i, (name, lot, _) in enumerate(ARRAYS)]
    lines += [f"one {name} {number[lot]}" for name, lot in OBJECTS]
    lines += [f"own {name} {v}" for name, v in zip(OWN, sizes[2 * len(ARRAYS):])]
    open(listed, "w").write("\n".join(lines) + "\n")
    print(f"{listed}: {sum(l.startswith(' ') for l in lines)} fields, {sum(l.startswith('function') for l in lines)} functions; not these, which call Lua's or are macros: {' '.join(left)}")


def fnv(*paths):
    """FNV-1a of the files, their carriage returns left out (a checkout's on Windows)"""
    h = 0x811C9DC5
    for path in paths:
        for b in open(path, "rb").read().replace(b"\r", b""):
            h = (h ^ b) * 0x01000193 & 0xFFFFFFFF
    return h


def table(listed, constants, fields_c, functions_c, have, out):
    lines = ["/* Generated by n64/tools/lua_known.py. */", *includes(fields_c, functions_c), '#include "n64/src/lua_host.h"', '#include "n64/src/lua_direct.h"',
             '#include "n64/src/hud_kept.h"', '#include "n64/src/draws.h"', f"const u32 gN64LuaKnown = {fnv(listed, constants):#x};",
             '#define SAME(what, is) _Static_assert(is, "Lua\'s " what " isn\'t n64/tools/lua_known.txt\'s: make -f n64/Makefile lua_known")',
             "#define IS(f, t) __builtin_types_compatible_p(__typeof__(f), t)"]
    exprs = {(lot, row[0]): row[2] for lot, rows in fields(fields_c) for row in rows if row[1]}
    found = {f[0]: f for f in functions(functions_c, have)}
    hand = {(name, tuple(params)): (function, gives) for name, function, gives, params, _ in HAND}
    lot, entries, checks = None, [], []
    for line in open(listed):
        w = line.split()
        if line.startswith("#"):
            continue
        if line.startswith(" "):
            if len(w) > 1:
                checks.append(f'SAME("{lot}.{w[0]}", ({exprs.pop((lot, w[0]))}) == {w[2]});')
        elif w[0] == "object":
            lot = w[2]
        elif w[0] == "function" and (w[1], tuple(w[3:w.index("unless")] if "unless" in w else w[3:])) in hand:
            params = w[3:w.index("unless")] if "unless" in w else w[3:]
            function, gives = hand[w[1], tuple(params)]
            types = ", ".join(C_TYPES.get(p, p) for p in params)
            gives = C_TYPES.get(gives, gives.strip("+"))
            checks.append(f'SAME("{w[1]}", __builtin_types_compatible_p(__typeof__(&{function}), {gives} (*)({types})));')
            entries.append(f"(const void *) {function}")
        elif w[0] == "flag":
            checks.append(f'SAME("{w[1]}", IS({w[1]}, bool));')
            entries.append(f"&{w[1]}")
        elif w[0] == "function":
            _, extern, _, params = found[w[1]]
            if extern:
                lines.append(extern)
            if w[2] in GIVES:
                call = f"{w[1]}({', '.join('0' for _ in params)})"
                checks.append(f'SAME("{w[1]}", IS({call}, {w[2]})' + (f" || IS({call}, int)" if w[2] == "s32" else "") + ");")
            entries.append(f"(const void *) {w[1]}")
        elif w[0] == "array":
            count = next(c for name, _, c in ARRAYS if name == w[1])
            checks.append(f'SAME("{w[1]}", sizeof({w[1]}[0]) == {w[4]} && {count} == {w[3]});')
            entries.append(w[1])
        elif w[0] == "one":
            entries.append(f"&{w[1]}")
        elif w[0] == "own":
            checks.append(f'SAME("{w[1]}", {w[1]} == {w[2]});')
    assert not exprs, f"{listed} hasn't {list(exprs)[:5]}: make -f n64/Makefile lua_known"
    lines += checks + ["", "/* the functions, the arrays and the objects, in its order */", "const void *const gN64LuaNatives[] = {"]
    lines += [f"    {e}," for e in entries] + ["};", "const u32 gN64LuaNativeCount = ARRAY_COUNT(gN64LuaNatives);", ""]
    open(out, "w").write("\n".join(lines))


def main():
    mode, *a = sys.argv[1:]
    {"probe": probe, "write": write, "table": table}[mode](*a)


main()
