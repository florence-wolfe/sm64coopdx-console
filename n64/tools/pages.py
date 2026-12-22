#!/usr/bin/env python3
"""pages.py SYMBOLS LOG [FROM_REGEX]: what code and data paged in from the cartridge (n64/src/paging.c) a frame uses, by a
build with N64_PAGES=1: how many 4 KB pages, the game's (coopdx's Lua among them) and each mod's; how few frames of RAM
would keep them, if the page used longest ago goes; and the pages most frames use, with what's in them. SYMBOLS is
`mips-linux-gnu-nm -n` of the ELF; frames count from the log's first line that has FROM_REGEX."""
import bisect
import collections
import re
import sys

BASE, PAGE = 0x7F000000, 0x1000
syms = []
for line in open(sys.argv[1]):
    p = line.split()
    if len(p) == 3 and p[1] in "tTrRdD" and BASE <= int(p[0], 16) & 0xFFFFFFFF < 0x80000000:
        syms.append(((int(p[0], 16) & 0xFFFFFFFF) - BASE, p[2]))
syms.sort()
at = [a for a, _ in syms]
game_end = next(a for a, n in syms if n == "_pagedSegmentEnd")
started = len(sys.argv) < 4
frames = []
first = collections.defaultdict(collections.Counter)  # what read or ran a page first in a frame
every = sorted((int(p[0], 16) & 0xFFFFFFFF, p[2]) for p in map(str.split, open(sys.argv[1])) if len(p) == 3 and p[1] in "tTwW")


def name(pc):
    i = bisect.bisect_right(every, (pc, "~")) - 1
    return every[i][1] if pc < BASE + PAGE * 0x1000 or pc >= 0x80000000 else "?"


for line in open(sys.argv[2], errors="replace"):
    started = started or re.search(sys.argv[3], line) is not None
    m = re.match(r"pages: \d+:((?: [0-9a-f]+/[0-9a-f]+)+)$", line.strip())
    if m and started:
        frames.append([int(x.split("/")[0], 16) for x in m[1].split()])
        for x in m[1].split():
            page, pc = (int(v, 16) for v in x.split("/"))
            first[page][name(pc)] += 1
print(f"{len(frames)} frames that used any")
if not frames:
    sys.exit()
last_game = game_end // PAGE


def mean(xs):
    return sum(xs) / len(xs)


game = [[p for p in f if p <= last_game] for f in frames]
mods = [[p for p in f if p > last_game] for f in frames]
print(f"pages a frame: {mean([len(f) for f in frames]):.0f} (most {max(len(f) for f in frames)}): "
      f"the game's {mean([len(f) for f in game]):.0f}, mods' {mean([len(f) for f in mods]):.0f}; "
      f"8 KB pairs {mean([len({p // 2 for p in f}) for f in frames]):.0f}")
for room in (40, 48, 56, 64, 80, 96, 128, 160):
    lru, misses = collections.OrderedDict(), 0
    for f in frames:
        for p in f:
            if p in lru:
                lru.move_to_end(p)
            else:
                misses += 1
                lru[p] = None
                if len(lru) > room:
                    lru.popitem(last=False)
    print(f"  {room:4} pages ({room * 4} KB): {misses / len(frames):6.1f} copied a frame, at least")
count = collections.Counter(p for f in frames for p in f)
print("the game's pages, by the frames that use them:")
for p, n in sorted(count.items(), key=lambda x: (-x[1], x[0])):
    if p > last_game or n < len(frames) / 10:
        continue
    i = max(bisect.bisect_right(at, p * PAGE) - 1, 0)
    inside = [s for a, s in syms[i:bisect.bisect_left(at, (p + 1) * PAGE)]]
    print(f"  {100 * n // len(frames):3}% {p:4x} {', '.join(f'{f} {c}' for f, c in first[p].most_common(2))}: {', '.join(inside)[:110]}")
print("mods' pages:", " ".join(f"{p:x}:{100 * n // len(frames)}%" for p, n in sorted(count.items()) if p > last_game))
