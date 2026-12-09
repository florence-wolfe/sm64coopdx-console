#!/usr/bin/env python3
"""dltris.py OURS_LOG OURS_SYMS VANILLA_LOG VANILLA_SYMS LEVEL PREFIX: a course's lists with the most triangles
in each build (n64/src/dlcount.c's "dl tris:" lines), named and set side by side, per frame. PREFIX names the
level's symbols (ddd, bob), which in vanilla share their segmented addresses with every other level's."""
import bisect, collections, re, sys

def load_syms(path):
    by_addr = collections.defaultdict(list)
    for line in open(path):
        p = line.split()
        if len(p) == 3:
            by_addr[int(p[0], 16) & 0xFFFFFFFF].append(p[2])
    keys = sorted(by_addr)
    return by_addr, keys

def namer(path, prefix):
    by_addr, keys = load_syms(path)
    def name(a):
        for cand in (a, a | 0x80000000):
            i = bisect.bisect_right(keys, cand) - 1
            if i >= 0 and cand - keys[i] < 0x1000:
                names = by_addr[keys[i]]
                pick = next((n for n in names if n.startswith(prefix)), names[0])
                return pick + (f"+{cand - keys[i]:x}" if cand != keys[i] else "")
        return f"{a:08x}"
    return name

def load(log, name, level):
    rows, frames, on = {}, 0, False
    for line in open(log, errors="replace"):
        line = line.replace("\0", "")
        m = re.match(r"dl top: level (-?\d+), (\d+) frames", line)
        if m:
            on = int(m.group(1)) == level and int(m.group(2)) > 20
            if on: frames = int(m.group(2))
            continue
        m = re.match(r"dl tris: list (\d+): tris (\d+), calls (\d+), state (\d+), loads (\d+)", line)
        if m and on:
            dl, tr, ca, st, lo = map(int, m.groups())
            rows[name(dl) if dl != 1 else "root"] = (tr / frames, ca / frames, st / frames)
    return rows

level, prefix = int(sys.argv[5]), sys.argv[6]
ours = load(sys.argv[1], namer(sys.argv[2], prefix), level)
van = load(sys.argv[3], namer(sys.argv[4], prefix), level)
print(f"{'list':<44} {'tris ours':>9} {'vanilla':>8}   {'calls ours':>10} {'vanilla':>8}")
for n in sorted(set(ours) | set(van), key=lambda n: -max(ours.get(n, (0,))[0], van.get(n, (0,))[0])):
    o, v = ours.get(n, (0, 0, 0)), van.get(n, (0, 0, 0))
    print(f"{n[:44]:<44} {o[0]:>9.1f} {v[0]:>8.1f}   {o[1]:>10.2f} {v[1]:>8.2f}")
print(f"{'top 30 total':<44} {sum(r[0] for r in ours.values()):>9.1f} {sum(r[0] for r in van.values()):>8.1f}")
