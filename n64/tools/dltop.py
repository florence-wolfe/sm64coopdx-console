"""dltop.py LOG SYMS LEVEL: n64/src/dlcount.c's "dl top:" table for LEVEL, its lists named from SYMS, per frame."""
import bisect, re, sys
syms = []
for line in open(sys.argv[2]):
    p = line.split()
    if len(p) == 3 and p[1] in "tTdDrRbB":
        syms.append((int(p[0], 16) & 0xFFFFFFFF, p[2]))
syms.sort(); keys = [a for a, _ in syms]
def name(a):
    for cand in (a, a | 0x80000000):
        i = bisect.bisect_right(keys, cand) - 1
        if i >= 0 and cand - syms[i][0] < 0x2000:
            return f"{syms[i][1]}+{cand - syms[i][0]:x}"
    return f"{a:08x}"
level, frames, on = int(sys.argv[3]), 0, False
for line in open(sys.argv[1], errors="replace"):
    line = line.replace("\0", "")
    m = re.match(r"dl top: level (-?\d+), (\d+) frames", line)
    if m:
        on = int(m.group(1)) == level and int(m.group(2)) > 20
        frames = int(m.group(2))
        if on: print(f"level {level}: {frames} frames counted")
        continue
    if not on: continue
    m = re.match(r"dl top: list (\d+): state (\d+), tris (\d+), loads (\d+), calls (\d+)", line)
    if m:
        dl, st, tr, lo, ca = map(int, m.groups())
        print(f"  state {st / frames:6.1f}  tris {tr / frames:6.1f}  loads {lo / frames:5.1f}  calls {ca / frames:5.1f}  {'root' if dl == 1 else name(dl)}")
    m = re.match(r"dl top: the rest: state (\d+), calls (\d+)", line)
    if m:
        print(f"  the rest: state {int(m.group(1)) / frames:.1f}, calls {int(m.group(2)) / frames:.1f}"); on = False
