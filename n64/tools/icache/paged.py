#!/usr/bin/env python3
"""paged.py OUT TRACE...: the order of coopdx's functions for Lua, which are paged in from the cartridge (n64/src/paging.c),
written to OUT (n64/lua_paged_functions.ld, but for its end, placed by hand): those that most of the traces have first, so that
what frames run is on as few pages as it takes."""
import bisect
import collections
import re
import sys

from traces import DIR, words

HEAD = """/* coopdx's functions for Lua and those of Lua's libraries (paged in from the cartridge, n64/sm64.ld) that frames with a mod
 * like Flood run, those that most frames do first: where their files have them, a frame's 40 KB lay on 35 pages of 4 KB.
 * From frames of its rounds as the console ran them (n64/tools/icache/paged.py). A name that isn't there places nothing. */
"""
BY_HAND = "        /* and those that other mods' frames have"


def paged(path):
    out, name, on = [], None, False
    for line in open(path):
        if line.startswith(".paged "):
            on = True
        elif on and line[:1].strip():
            break
        if not on:
            continue
        m = re.match(r" ([.]text\S*)\s*$", line)
        if m:
            name = m.group(1)
            continue
        m = re.match(r" ([.]text\S*)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
        if not m and name:
            m = re.match(r"\s+()0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
        if m and int(m.group(3), 16) and "libgoddard" not in m.group(4):
            at = int(m.group(2), 16) & 0xFFFFFFFF
            out.append((at, at + int(m.group(3), 16), re.sub("^build/[^/]*/", "", m.group(4)), m.group(1) or name))
        name = None
    return sorted(out)


if __name__ == "__main__":
    out, names = sys.argv[1], sys.argv[2:]
    seen, first = collections.Counter(), {}
    for name in names:
        functions = paged(f"{DIR}/{name.split('-')[0]}.map")
        starts, ran = [f[0] for f in functions], set()
        w = words(f"{DIR}/{name}.itrace")
        for start in w[::2]:
            i = bisect.bisect_right(starts, start) - 1
            if 0x7F000000 <= start < 0x80000000 and i >= 0 and start < functions[i][1]:
                ran.add(functions[i][2:])
                first.setdefault(functions[i][2:], len(first))
        seen.update(ran)
    old = open(out).read()
    listed = sorted(seen, key=lambda f: (-seen[f], first[f]))
    with open(out, "w") as f:
        f.write(HEAD + "".join(f"        *{obj}({section});\n" for obj, section in listed) + old[old.index(BY_HAND):])
    print(len(listed), "functions,", sum(1 for f in listed if seen[f] == len(names)), "in all of the traces")
