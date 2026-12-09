"""dlsum.py OURS_LOG VANILLA_LOG: per course, the dl: lines' averages (n64/src/dlcount.c), this port / vanilla."""
import re, sys
def load(path):
    rows, level, prev, cur = {}, None, None, None
    for line in open(path, errors="replace"):
        line = line.replace("\0", "")
        m = re.match(r"dl: per frame: commands (\d+), vertices (\d+), vtx (\d+), tris (\d+), mtx (\d+), popmtx (\d+), movemem (\d+), calls (\d+); level (\d+)", line)
        if m:
            v = list(map(int, m.groups()))
            lv = v.pop()
            cur = (lv, v, lv != prev)
            prev = lv
            continue
        m = re.match(r"dl: per frame: texture (\d+), othermode (\d+), geometry (\d+), combine (\d+), loads (\d+), tmem bytes (\d+), settile (\d+), pipesync (\d+), colors (\d+), moveword (\d+)", line)
        if m and cur:
            lv, v, first = cur
            if not first:
                rows.setdefault(lv, []).append(v + list(map(int, m.groups())))
            cur = None
    return {lv: [sum(c) / len(rs) for c in zip(*rs)] for lv, rs in rows.items()}
names = ["commands", "vertices", "vtx", "tris", "mtx", "popmtx", "movemem", "calls", "texture", "othermode", "geometry",
         "combine", "loads", "tmem bytes", "settile", "pipesync", "colors", "moveword"]
ours, van = load(sys.argv[1]), load(sys.argv[2])
courses = [lv for lv in (9, 24, 5, 22, 23, 36, 17, 6) if lv in ours and lv in van]
print(f"{'':>11}" + "".join(f"{lv:>14}" for lv in courses))
for i, n in enumerate(names):
    print(f"{n:>11}" + "".join(f"{ours[lv][i]:>7.0f}/{van[lv][i]:<6.0f}" for lv in courses))
