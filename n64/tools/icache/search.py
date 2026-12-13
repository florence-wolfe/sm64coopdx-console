#!/usr/bin/env python3
"""search.py BUILD_DIR TRACES KB SECONDS [LIST]: looks for the order of the most used functions that, placed
first in the code, has the fewest instruction cache misses in traced frames, and writes it to LIST
(n64/hot_functions.ld, which n64/sm64.ld includes; the comment it starts with is kept).

BUILD_DIR is a build without the list (N64_HOT=0), and TRACES the directory with the traces of its frames
(trace.sh's), three of each course: the search counts the misses of the middle one, and the other two check
its order. The functions are LIST's, whose order the search starts from, and the most used ones, until the
most used KB of functions are in (128 for the list in use: the cache holds 16). Code that only some builds
have isn't listed, and the functions that are longer in some builds stay last, so that the others are at the
same addresses in every build.

Simulated annealing, a process a core, each for SECONDS (600 for the list in use; with 0, LIST's misses are
only printed). The misses are a mean over the rest of the code at several distances after the list, so that
the order doesn't count on where the rest is, which any change to the code moves. COURSES=even or odd searches
with every other course only: the other courses then tell what an order gives where it wasn't searched."""
import collections
import math
import multiprocessing
import os
import random
import re
import sys
import time

from icache import MS, Elf, Layout, Sim, decode

# Not listed: the test's code and the link's (Ares's or the cartridge's, by the build), and the idle thread's
# loop, which runs while the game waits.
UNLISTED_OBJECTS = ("n64/src/autoplay.o", "n64/src/link_ares.o", "n64/src/link_sc64.o")
UNLISTED = ("thread1_idle",)
# Last, in this order: the functions with code of the test's in them (#ifdef N64_AUTOPLAY).
LAST = ("allocate_object", "read_controller_inputs", "create_object", "clock_elapsed_ticks")
# Where the search has the rest of the code: right after the list, and a third and two thirds of the cache
# further.
PADS = (0, 5568, 11024)
# How many blocks before a measured frame the search simulates the cache from.
WARM = 32000
# The annealing's temperatures, first and last, in misses (of the ten frames searched with).
HOT, COLD = 40.0, 1.0


def uses(layout, traces):
    """The functions the measured frames ran, most used first: {name: 32-byte lines run, a frame}."""
    lines = collections.Counter()
    for t in range(len(traces.frames)):
        for j in range(3 * traces.marks[4 * t + 1], 3 * traces.marks[4 * t + 3], 3):
            section, offset, length = traces.spans[j:j + 3]
            if section < len(layout.addr) and layout.name[section]:
                lines[layout.name[section]] += (offset % 32 + length + 31) // 32
    return {n: c / len(traces.frames) for n, c in lines.most_common()}


def candidates(layout, used, kb, listed):
    """The functions to order: the listed ones, then those of the most used `kb` KB of functions."""
    unlisted = set(UNLISTED)
    for i, n in enumerate(layout.name):
        if n and layout.obj[i].endswith(UNLISTED_OBJECTS):
            unlisted.add(n)
    names = {n: None for n in listed if n in layout.by_name and n not in unlisted}
    size = 0
    for n in used:
        if size >= kb * 1024:
            break
        size += sum(layout.size[i] + 15 & ~15 for i in layout.by_name[n])
        if n not in unlisted:
            names[n] = None
    return list(names)


class Orders:
    """Functions placed first, in the orders tried: only their own addresses change."""

    def __init__(self, layout, traces, directory, names, pads=(0,)):
        self.sim = Sim(layout, traces, directory)
        self.start = layout.start
        self.sections = {n: [(i, layout.size[i] + 15 & ~15) for i in layout.by_name[n]] for n in names}
        self.bases = [self.sim.base(layout.place(names, pad)) for pad in pads]

    def misses(self, order):
        """Each frame's logic's and its drawing's, in turn: a mean over the pads."""
        at, a = [], self.start
        for n in order:
            for i, size in self.sections[n]:
                at.append((i, a))
                a += size
        runs = []
        for base in self.bases:
            for i, a in at:
                base[i] = a
            runs.append(self.sim.run(base))
        return [sum(v) / len(runs) for v in zip(*runs)]


def split(frames):
    """The traced frames in three: the ones the search counts (the middle one of each course's three; of
    every other course with COURSES), the others of their courses, and the other courses'."""
    frames, which = sorted(frames), os.environ.get("COURSES")
    courses = range(len(frames) // 3)
    mine = [c for c in courses if which is None or c % 2 == (which == "odd")]
    return (
        {frames[3 * c + 1] for c in mine},
        {frames[3 * c + k] for c in mine for k in (0, 2)},
        {frames[3 * c + k] for c in courses if c not in mine for k in range(3)},
    )


def anneal(args):
    layout, traces, directory, names, last, seconds, seed = args
    orders = Orders(layout, traces, directory, names + last, PADS)
    rnd = random.Random(seed)
    cur, n = list(names), len(names)
    if seed % 4 == 3:  # one in four starts elsewhere
        head = cur[:40]
        rnd.shuffle(head)
        cur[:40] = head
    cost = sum(orders.misses(cur + last))
    best, best_cost = list(cur), cost
    start, tried = time.time(), 0
    while True:
        if tried % 16 == 0:
            elapsed = time.time() - start
            if elapsed >= seconds:
                break
            temperature = HOT * (COLD / HOT) ** (elapsed / seconds)
        tried += 1
        new, k = list(cur), rnd.random()
        if k < 0.35:  # two change places
            i, j = rnd.randrange(n), rnd.randrange(n)
            new[i], new[j] = new[j], new[i]
        elif k < 0.55:  # two neighbours do
            i = rnd.randrange(n - 1)
            new[i], new[i + 1] = new[i + 1], new[i]
        elif k < 0.85:  # one moves
            x = new.pop(rnd.randrange(n))
            new.insert(rnd.randrange(n), x)
        else:  # a few in a row move
            i, m = rnd.randrange(n), rnd.randrange(2, 8)
            block = new[i:i + m]
            del new[i:i + m]
            j = rnd.randrange(len(new) + 1)
            new[j:j] = block
        d = sum(orders.misses(new + last)) - cost
        if d <= 0 or rnd.random() < math.exp(-d / temperature):
            cur, cost = new, cost + d
            if cost < best_cost:
                best, best_cost = list(cur), cost
    return best_cost, best, tried, seed


if __name__ == "__main__":
    build, directory, kb, seconds = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    here = os.path.dirname(os.path.abspath(__file__))
    path = sys.argv[5] if len(sys.argv) > 5 else os.path.join(here, "../../hot_functions.ld")
    layout = Layout(os.path.join(build, "sm64coopdx.us.map"))
    traces, kinds = decode(Elf(os.path.join(build, "sm64coopdx.us.elf")), layout, directory)
    count = len(traces.frames)
    if count == 0 or count % 3:
        sys.exit(f"search.py: {count} traced frames in {directory}: three of each course")
    print(f"{count} traced frames, {sum(kinds.values())} blocks ({kinds['unknown']} with an end that isn't known)")
    sets = split(traces.frames)

    text = open(path).read() if os.path.exists(path) else ""
    m = re.search(r"^[ \t]*\*\(\.text\.", text, re.M)
    comment = text[:m.start()] if m else text
    used = uses(layout, traces)
    names = candidates(layout, used, kb, re.findall(r"\*\(\.text\.(\S+)\);", text))
    last = [n for n in LAST if n in names]
    names = [n for n in names if n not in last]
    size = sum(layout.size[i] + 15 & ~15 for n in names + last for i in layout.by_name[n])
    share = sum(used.get(n, 0) for n in names + last) / sum(used.values())
    print(f"{len(names) + len(last)} functions to place first ({len(last)} of them last), {size / 1024:.1f} KB: "
          f"{100 * share:.0f}% of the cache lines run in the code that can be placed")

    def ms(misses):
        return sum(misses) / count * MS

    sim = Sim(layout, traces, directory)
    none = sim.run(sim.base(layout.place([])))
    print(f"ms a frame   none first: logic {ms(none[0::2]):.3f} draw {ms(none[1::2]):.3f}")
    linked = Orders(layout, traces, directory, names + last)
    moved = Orders(layout, traces, directory, names + last, [16 * 53 * k for k in range(1, 19)])

    def show(label, order):
        """An order's misses in all the traced frames: as linked, and with the rest of the code elsewhere."""
        a, b = linked.misses(order), moved.misses(order)
        parts = [sum(b[2 * t] + b[2 * t + 1] for t in range(count) if traces.frames[t] in frames)
                 / max(1, len(frames)) * MS for frames in sets]
        print(f"{label:12s} as linked: logic {ms(a[0::2]):.3f} draw {ms(a[1::2]):.3f}; "
              f"with the rest elsewhere {ms(b):.3f}: the frames searched with {parts[0]:.3f}, "
              f"their courses' others {parts[1]:.3f}" + (f", other courses {parts[2]:.3f}" if sets[2] else ""),
              flush=True)

    show("start", names + last)
    if seconds == 0:
        sys.exit()
    cores = os.cpu_count()
    middle = traces.part(sets[0], WARM)
    runs = [(layout, middle, directory, names, last, seconds, seed) for seed in range(cores)]
    with multiprocessing.Pool(cores) as pool:
        results = pool.map(anneal, runs)
    for cost, order, tried, seed in sorted(results):
        show(f"seed {seed}", order + last)
        print(f"    {tried} orders tried")
    open(path, "w").write(comment + "".join(f"        *(.text.{n});\n" for n in min(results)[1] + last))
