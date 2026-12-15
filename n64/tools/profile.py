#!/usr/bin/env python3
"""profile.py SYMBOLS LOG [SECTION_REGEX] [TOP] [FUNCTION]

Counts n64/src/profile.c's samples ("prof:" lines in the log) by function, most first: where the CPU
spends its time. SYMBOLS is `mips-linux-gnu-nm -n` of the ELF. With SECTION_REGEX, a new section starts
at each log line matching it and each is counted on its own (say "autoplay: to course" for each course of
the test build's tour); samples are logged 1024 at a time, so a section's edges are a second off. Under
each function, the functions its samples' return addresses are in, other than itself: for one that calls
none (memcpy, memset), its callers. With FUNCTION, its most sampled addresses too, for
`mips-linux-gnu-addr2line -e ELF`. PROFILE_TAG=d counts only the game thread's samples while it draws, but a player's Mario, m while it draws
that, g its others."""
import bisect
import os
import re
import sys

syms = []
for line in open(sys.argv[1]):
    parts = line.split()
    if len(parts) == 3 and parts[1] in "tTwW":
        syms.append((int(parts[0], 16) & 0xFFFFFFFF, parts[2]))
syms.sort()
addrs = [a for a, _ in syms]


def name(pc):
    i = bisect.bisect_right(addrs, pc) - 1
    return syms[i][1] if pc and i >= 0 else f"{pc:08x}"


marker = re.compile(sys.argv[3]) if len(sys.argv) > 3 and sys.argv[3] else None
top = int(sys.argv[4]) if len(sys.argv) > 4 else 25
within = sys.argv[5] if len(sys.argv) > 5 else None
sections = [["(start)", {}, {}, {}]]
for line in open(sys.argv[2], errors="replace"):
    if marker and marker.search(line):
        sections.append([line.strip(), {}, {}, {}])
    elif line.startswith("prof:"):
        counts, callers, pcs = sections[-1][1], sections[-1][2], sections[-1][3]
        for word in line.split()[1:]:
            pc, _, ra = word.partition(":")
            ra, _, tag = ra.partition(":")
            if os.environ.get("PROFILE_TAG") and tag != os.environ["PROFILE_TAG"]:
                continue
            n = name(int(pc, 16))
            counts[n] = counts.get(n, 0) + 1
            if n == within:
                pcs[pc] = pcs.get(pc, 0) + 1
            if ra:
                c = name(int(ra, 16))
                if c != n:
                    callers.setdefault(n, {})
                    callers[n][c] = callers[n].get(c, 0) + 1

for label, counts, callers, pcs in sections:
    total = sum(counts.values())
    if total == 0:
        continue
    print(f"== {label}: {total} samples")
    for n, c in sorted(counts.items(), key=lambda item: -item[1])[:top]:
        by = sorted(callers.get(n, {}).items(), key=lambda item: -item[1])[:3]
        print(f"{100 * c / total:5.1f}% {c:6} {n}" + ("   <- " + ", ".join(f"{f} {k}" for f, k in by) if by else ""))
    if pcs:
        print(f"   {within}'s addresses: " + " ".join(f"{pc}:{c}" for pc, c in sorted(pcs.items(), key=lambda item: -item[1])[:20]))
