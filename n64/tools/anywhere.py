#!/usr/bin/env python3
"""anywhere.py OUT.c OUT.h: what vanilla's objects collide with and the paths that they go, in any level. On PC all of it is in memory; here
it's in the segments of the levels that have such objects, and of the actors' groups, and a mod puts them anywhere: a ROM hack's level has
its own data where a vanilla one's is, and an object of a mod's own may be given any shape there is. So the game's code has copies of
them that stay in the cartridge (n64/Makefile, n64/sm64.ld), whose names OUT.h gives it for the originals': each in every level, and each at
an address of its own, which mods compare them by (the originals of two levels may have the same one). Each file as it is, but of a level's
areas' ground only what its objects collide with (the painting in the castle's basement)."""
import glob
import os
import re
import sys

builtin = open("data/dynos_mgr_builtin.cpp").read()
table = builtin[builtin.index("sDynosBuiltinCols[] = {"):]
names = set(re.findall(r"define_builtin\w*\((\w+)", table[:table.index("\n};")]))
names |= set(re.findall(r"\(Trajectory\*\) (\w+_seg7_\w+)", open("src/game/hardcoded.c").read()))
objects = "".join(open(p, errors="replace").read() for p in glob.glob("src/game/behaviors/*.inc.c"))
files, copied, lines = [], [], []
for source in sorted(glob.glob("levels/*/leveldata.c") + glob.glob("actors/*.c")):
    if source in ("actors/common1.c", "actors/group0.c"):
        continue  # always there
    for path in re.findall(r'^#include "([^"]+/(?:collision|trajectory)\.inc\.c)"', open(source).read(), re.M):
        path = path if path.startswith("levels/") else "actors/" + path
        if path in files:
            continue
        its = [n for n in re.findall(r"(?:ROM_ASSET_LOAD_COLLISION\(|^const Collision |^const Trajectory )(\w+)", open(path).read(), re.M) if n in names]
        if re.search(r"areas/\d+/collision", path):
            of = {n: l for n, l in re.findall(r"^(?=ROM_ASSET_LOAD_COLLISION\((\w+))(.*;)", open(path).read(), re.M) if n in its and re.search(rf"\b{n}\b", objects)}
            lines += of.values()
            copied += of
        elif its:
            files.append(path)
            copied += its
with open(sys.argv[1], "w") as out:
    out.write("/* made by n64/tools/anywhere.py */\n#include <ultra64.h>\n#include \"sm64.h\"\n#include \"surface_terrains.h\"\n#include \"level_misc_macros.h\"\n#include \"pc/rom_assets.h\"\n")
    out.writelines(f'#include "{f}"\n' for f in files)
    out.writelines(l + "\n" for l in lines)
text = "/* made by n64/tools/anywhere.py */\n" + "".join(f"#define {n} n64_any_{n}\n" for n in copied)
if not os.path.exists(sys.argv[2]) or open(sys.argv[2]).read() != text:
    open(sys.argv[2], "w").write(text)
