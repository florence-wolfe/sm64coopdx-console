#!/usr/bin/env python3
"""object_anims.py OUT.c: the animations of vanilla's objects for those of mods (coopdx's gObjectAnimations), copies that stay in the
cartridge (n64/Makefile, n64/sm64.ld): each list that src/pc/lua/utils/smlua_anim_utils.c has in it, with what it has, from the file
that defines it, and coopdx's own table of them."""
import glob
import os
import re
import sys

source = open("src/pc/lua/utils/smlua_anim_utils.c").read()
table = re.search(r"^struct GlobalObjectAnimations gGlobalObjectAnimations = \{.*?^\};\n", source, re.M | re.S)[0]
where = {}
for path in glob.glob("actors/**/*.inc.c", recursive=True) + glob.glob("levels/**/anim*.inc.c", recursive=True):
    for name in re.findall(r"^const struct AnimationTable (\w+)", open(path).read(), re.M):
        where[name] = path
files = []
for name in re.findall(r"&(\w+)", table):
    data = os.path.join(os.path.dirname(where[name]), "data.inc.c")
    files += [f for f in (data, where[name]) if f not in files and os.path.exists(f)]
with open(sys.argv[1], "w") as out:
    out.write("/* made by n64/tools/object_anims.py */\n#include <ultra64.h>\n#include \"sm64.h\"\n#include \"pc/rom_assets.h\"\n#include \"pc/lua/utils/smlua_anim_utils.h\"\n")
    out.writelines(f'#include "{f}"\n' for f in files)
    out.write(table)
