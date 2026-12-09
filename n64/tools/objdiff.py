#!/usr/bin/env python3
"""objdiff.py OURS_LOG OURS_SYMS VANILLA_LOG VANILLA_SYMS [LEVEL...]: each course's objects about 300 frames in
(n64/src/dlcount.c's "objs:" lines), by behavior, this port / vanilla: how many, how many drawn, how many far
away; the behaviors whose counts differ first."""
import re, sys

def syms(path):
    out = {}
    for line in open(path):
        p = line.split()
        if len(p) == 3 and p[2].startswith("bhv"):
            out[int(p[0], 16) & 0xFFFFFFFF] = p[2]
    return out

def load(log, names, vanilla):
    levels, cur, base = {}, None, 0
    for line in open(log, errors="replace"):
        line = line.replace("\0", "")
        m = re.match(r"objs: level (-?\d+), frame (\d+), behaviors' segment base (\d+)", line)
        if m:
            lv = int(m.group(1))
            base = int(m.group(3))
            cur = None if lv in levels else levels.setdefault(lv, {})
            continue
        m = re.match(r"objs: bhv (\d+): (\d+), drawn (\d+), far (\d+)", line)
        if m and cur is not None:
            a = int(m.group(1))
            if vanilla:
                a = a - base + 0x13000000
            cur[names.get(a, f"{a:08x}")] = tuple(map(int, m.groups()[1:]))
    return levels

ours = load(sys.argv[1], syms(sys.argv[2]), False)
van = load(sys.argv[3], syms(sys.argv[4]), True)
levels = [int(a) for a in sys.argv[5:]] or [lv for lv in ours if lv in van]
for lv in levels:
    o, v = ours.get(lv, {}), van.get(lv, {})
    to = sum(c[0] for c in o.values()); tv = sum(c[0] for c in v.values())
    do = sum(c[1] for c in o.values()); dv = sum(c[1] for c in v.values())
    print(f"== level {lv}: {to} objects ({do} drawn) / vanilla {tv} ({dv} drawn)")
    rows = []
    for b in set(o) | set(v):
        co, cv = o.get(b, (0, 0, 0)), v.get(b, (0, 0, 0))
        if co != cv:
            rows.append((co[0] - cv[0] + co[1] - cv[1], b, co, cv))
    for d, b, co, cv in sorted(rows, key=lambda r: -abs(r[0]))[:18]:
        print(f"  {b:<36} {co[0]:>3} ({co[1]:>3} drawn, {co[2]:>3} far) / {cv[0]:>3} ({cv[1]:>3} drawn, {cv[2]:>3} far)")
