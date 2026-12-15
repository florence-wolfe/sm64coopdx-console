"""bench.py LOG [--measured]: per level, the averages of the log's 60-frame windows (the first after a load
skipped): fps, the CPU's logic and drawing, the RSP's time and the RSP and RDP's, and the RDP's counters;
then, for a log that has them (n64/src/stages.h), the stages within the logic and drawing, the network's and
the sound thread's (and the Marios' drawing, and how many a frame were in view, for a log with them). --measured: only the windows wholly within the fps test's measured frames
(N64_AUTOPLAY_DO=fps, n64/src/autoplay.c: "measuring" to its result)."""
import re, sys
measured = "--measured" in sys.argv[2:]
rows, level, skip, last, staged_row, inside = {}, None, False, None, None, False
for line in open(sys.argv[1], errors="replace"):
    line = line.replace("\0", "")
    if line.startswith("long frame"):
        skip = True
    if re.match(r"autoplay: fps level \d+: measuring", line):
        inside, skip = True, True  # the window going on has frames from before
    elif re.match(r"autoplay: fps level \d+: \d+ frames", line):
        inside = False
    m = re.match(r"frames: (\d+) us/frame: logic (\d+), draw (\d+)(?:, net (\d+))?.*rsp\+rdp (\d+) \(rsp (\d+)\).*level (\d+) area (\d+)", line)
    if m:
        f, lo, dr, n, g, r, lv, ar = (int(x or 0) for x in m.groups())
        last = staged_row = None
        if lv != level: level, skip = lv, True
        if skip: skip = False; continue
        if measured and not inside: continue
        last = [f, lo, dr, r, g, 0, 0, 0, 0, n] + [None] * 9 + [0, 0.0]
        continue
    m = re.match(r"rcp: us/frame: rdp clock (\d+), pipe (\d+), tmem (\d+), buffer (\d+)", line)
    if m and last is not None:
        last[5:9] = map(int, m.groups())
        rows.setdefault(level, []).append(last)
        staged_row, last = last, None
        continue
    m = re.match(r"stages: us/frame: objects (\d+) \(terrain (\d+), collisions (\d+), marios (\d+)\), camera (\d+); "
                 r"scene (\d+) \(shadows (\d+)(?:, marios (\d+), (\d+\.\d) drawn(?:, [\d.]+ again)?)?\), djui (\d+); sound (\d+)", line)
    if m and staged_row is not None:
        g = m.groups()
        staged_row[10:19] = map(int, g[:7] + g[9:])
        staged_row[19:21] = [int(g[7] or 0), float(g[8] or 0)]
        staged_row = None
print(f"{'level':>5} {'secs':>4} {'fps':>5} {'logic':>6} {'draw':>6} {'rsp':>6} {'rsp+rdp':>7} {'clock':>6} {'pipe':>6} {'tmem':>6} {'buffer':>6}")
for lv, rs in rows.items():
    a = [sum(r[i] for r in rs) / len(rs) for i in range(9)]
    print(f"{lv:>5} {len(rs):>4} {1e6 / a[0]:>5.1f} {a[1]:>6.0f} {a[2]:>6.0f} {a[3]:>6.0f} {a[4]:>7.0f} {a[5]:>6.0f} {a[6]:>6.0f} {a[7]:>6.0f} {a[8]:>6.0f}")
staged = {lv: [r for r in rs if r[10] is not None] for lv, rs in rows.items()}
if any(staged.values()):
    # logic's rest: the level script's but the objects and camera; drawing's: the scene graph's and DJUI's
    print()
    print(f"{'level':>5} {'net':>5} {'objs':>5} {'terr':>5} {'coll':>5} {'mario':>5} {'cam':>5} {'logic+':>6} "
          f"{'scene':>5} {'shad':>5} {'mdraw':>5} {'drawn':>5} {'djui':>5} {'draw+':>5} {'sound':>5}")
    for lv, rs in staged.items():
        if not rs: continue
        a = [sum(r[i] for r in rs) / len(rs) for i in range(21)]
        print(f"{lv:>5} {a[9]:>5.0f} {a[10]:>5.0f} {a[11]:>5.0f} {a[12]:>5.0f} {a[13]:>5.0f} {a[14]:>5.0f} "
              f"{a[1] - a[10] - a[14]:>6.0f} {a[15]:>5.0f} {a[16]:>5.0f} {a[19]:>5.0f} {a[20]:>5.1f} {a[17]:>5.0f} "
              f"{a[2] - a[15] - a[17]:>5.0f} {a[18]:>5.0f}")
