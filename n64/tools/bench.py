"""bench.py LOG: per level, the averages of the log's 60-frame windows (the first after a load skipped):
fps, the CPU's logic and drawing, the RSP's time and the RSP and RDP's, and the RDP's counters."""
import re, sys
rows, level, skip, last = {}, None, False, None
for line in open(sys.argv[1], errors="replace"):
    line = line.replace("\0", "")
    if line.startswith("long frame"):
        skip = True
    m = re.match(r"frames: (\d+) us/frame: logic (\d+), draw (\d+).*rsp\+rdp (\d+) \(rsp (\d+)\).*level (\d+) area (\d+)", line)
    if m:
        f, lo, dr, g, r, lv, ar = map(int, m.groups())
        last = None
        if lv != level: level, skip = lv, True
        if skip: skip = False; continue
        last = [f, lo, dr, r, g, 0, 0, 0, 0]
        continue
    m = re.match(r"rcp: us/frame: rdp clock (\d+), pipe (\d+), tmem (\d+), buffer (\d+)", line)
    if m and last is not None:
        last[5:9] = map(int, m.groups())
        rows.setdefault(level, []).append(last)
        last = None
print(f"{'level':>5} {'secs':>4} {'fps':>5} {'logic':>6} {'draw':>6} {'rsp':>6} {'rsp+rdp':>7} {'clock':>6} {'pipe':>6} {'tmem':>6} {'buffer':>6}")
for lv, rs in rows.items():
    a = [sum(r[i] for r in rs) / len(rs) for i in range(9)]
    print(f"{lv:>5} {len(rs):>4} {1e6 / a[0]:>5.1f} {a[1]:>6.0f} {a[2]:>6.0f} {a[3]:>6.0f} {a[4]:>7.0f} {a[5]:>6.0f} {a[6]:>6.0f} {a[7]:>6.0f} {a[8]:>6.0f}")
