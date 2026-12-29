#!/usr/bin/env python3
"""builtin_names.py ANYWHERE.h OUT.c: what a mod's level may have of the game's, by its name: what coopdx's DynOS finds by theirs
(data/dynos_mgr_builtin.cpp's tables and the behaviors), and the segments vanilla's levels load for their own (the app's build.rs has
them from the same scripts). In the names' order, how many there are first; they stay in the cartridge (n64/sm64.ld). Those that
ANYWHERE.h (n64/tools/anywhere.py's) has copies of are the copies."""
import glob
import re
import sys

builtin = open("data/dynos_mgr_builtin.cpp").read()
kinds = {}
names = set(re.findall(r"BHV_ENTRY\((bhv\w+)\)", open("data/behavior_table.c").read()))
for table in ("ScriptPtrs", "Actors", "LvlMacros", "LvlGeos", "Cols", "Funcs"):
    body = builtin[builtin.index(f"sDynosBuiltin{table}[] = {{"):]
    its = set(re.findall(r"define_builtin\w*\((\w+)", body[:body.index("\n};")])) - {"_ptr"}
    names |= its
    kinds |= dict.fromkeys(its, {"Actors": 1, "Cols": 2}.get(table, 0)) # (N64_BUILTIN_*)
for path in glob.glob("levels/*/script.c"):
    for segment, name in re.findall(r"LOAD_MIO0\w*\(\s*/\*seg\*/ 0x(\w\w), (_\w+)SegmentRomStart", open(path).read()):
        if segment in ("07", "09", "0A", "0B"):
            names |= {name + "SegmentRomStart", name + "SegmentRomEnd"}
names = sorted(names)
copies = dict(re.findall(r"#define (\w+) (\w+)", open(sys.argv[1]).read()))
with open(sys.argv[2], "w") as out:
    out.write("/* made by n64/tools/builtin_names.py */\n#include <ultra64.h>\n#include \"sm64.h\"\n#include \"n64/src/characters.h\"\n")
    # (by the assembler's names, whatever each is; weak: the console leaves some of coopdx's out)
    out.writelines(f'extern u8 name_{i}[] __asm__("{copies.get(n, n)}") __attribute__((weak));\n' for i, n in enumerate(names))
    out.write(f"const struct N64Builtin gN64Builtins[] = {{\n    {{ NULL, (void *) {len(names)} }},\n")
    out.writelines(f'    {{ "{n}", name_{i}, {kinds.get(n, 0)} }},\n' for i, n in enumerate(names))
    out.write("};\n")
