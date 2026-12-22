#!/usr/bin/env python3
"""lua_fields.py AUTOGEN OUT: coopdx's tables of its objects' fields for Lua (AUTOGEN, src/pc/lua/
smlua_cobject_autogen.c) as the console's structures have them: coopdx's generator writes each field's type as a PC's (a
pointer's number and a size 8 bytes, a vertex's place floats), and a read or write of another size than the field's would
take in or spoil what's beside it. After them, a check of each field's size and kind as the compiler has it, so that one
of a coopdx to come that isn't so stops the build."""
import re
import sys

CONSOLES = {
    ("Gfx", "w0"): "LVT_U32", ("Gfx", "w1"): "LVT_U32", ("Mod", "size"): "LVT_U32", ("Object", "bhvStack"): "LVT_U32",
    ("Vtx", "x"): "LVT_F32_S16", ("Vtx", "y"): "LVT_F32_S16", ("Vtx", "z"): "LVT_F32_S16",
}
SIZES = {"U8": 1, "S8": 1, "BOOL": 1, "U16": 2, "S16": 2, "F32_S16": 2, "U32": 4, "S32": 4, "F32": 4, "U64": 8}
ROW = re.compile(r'^(\s*\{ "(\w+)",\s*)(LVT_\w+)(,\s*offsetof\((.+?), (\w+)\),\s*\w+,\s*\w+(?:,\s*(\S+),\s*(sizeof\(.+?\)))?\s*\},?)\s*$')

CHECK = """
/* each field, as the compiler has it (n64/tools/lua_fields.py) */
#define IS_F32(x) _Generic((x), f32: 1, default: 0)
#define FIELD(type, field, size, first, f32s) \\
    _Static_assert(sizeof(((type *) 8)->field) == (size) && IS_F32(((type *) 8)->field first) == (f32s), \\
                   "Lua's " #type "." #field " isn't the console's (n64/tools/lua_fields.py)")
"""


def main():
    source, out = sys.argv[1:]
    lines, checks, fixed, struct, offsets = [], [], set(), None, 0
    for line in open(source):
        line = line.rstrip("\n")
        table = re.match(r"static struct LuaObjectField s(\w+)Fields\[", line)
        if table:
            struct = table[1]
        offsets += line.lstrip().startswith("{ ") and "offsetof(" in line
        m = ROW.match(line)
        if m:
            start, name, lvt, rest, ctype, field, count, size = m.groups()
            if (struct, name) in CONSOLES:
                lvt = CONSOLES[struct, name]
                fixed.add((struct, name))
                line = start + lvt + rest
            kind = lvt[4:]
            each = SIZES.get(kind, 4 if kind.endswith("_P") else None)
            if count and each and kind in SIZES:
                size = each
            bytes_ = f"({count}) * {size or each}" if count else each
            if bytes_ is not None:
                checks.append(f"FIELD({ctype}, {field}, {bytes_}, {'[0]' if count else ''}, {int(kind == 'F32')});")
        lines.append(line)
    assert fixed == set(CONSOLES), f"not there now: {set(CONSOLES) - fixed}"
    assert offsets == sum(1 for line in lines if ROW.match(line)), "a field's row this doesn't read"
    open(out, "w").write("\n".join(lines) + "\n" + CHECK + "\n".join(checks) + "\n")


main()
