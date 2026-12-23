"""What the placing tools (place.py, dplace.py, paged.py) read of the frames trace.sh simulated, in build/icache: NAME.map, a
build's link map, and of each of its frames NAME-FRAME.syms (its functions' addresses, a mod's too, as they were then),
.itrace (the runs of code, each its start and end; a start of 0 between frames) and .dtrace (each word read or written)."""
import array
import bisect
import collections
import os
import random
import re
import subprocess
import time

import order

DIR = "build/icache"
HERE = os.path.dirname(os.path.abspath(__file__))
SETS = 512  # lines of either cache


def words(path):
    out = array.array("I")
    with open(path, "rb") as f:
        out.frombytes(f.read())
    return out


def library():
    """place.c, compiled as it's first needed"""
    import ctypes

    lib = os.path.join(DIR, "place.dylib")
    source = os.path.join(HERE, "place.c")
    if not os.path.exists(lib) or os.path.getmtime(lib) < os.path.getmtime(source):
        subprocess.check_call(["cc", "-O2", "-shared", "-fPIC", "-o", lib, source, "-lpthread"])
    c = ctypes.CDLL(os.path.abspath(lib))
    c.place_misses.restype = ctypes.c_double
    return c


class Code:
    """A trace's functions, and the runs of code its frames had: the game's functions named as order.py's places are, the
    paged and the mods' by their names"""

    def __init__(self, name):
        self.name = name
        self.map = f"{DIR}/{name.split('-')[0]}.map"
        listed = order.sections(self.map)["text"]
        low, high = listed[0][2], listed[-1][2] + listed[-1][3]
        found = [(at, at + size, order.key(section, obj)) for section, obj, at, size in listed]
        for line in open(f"{DIR}/{name}.syms"):
            start, end, function = line.rstrip("\n").split(" ", 2)
            if not low <= int(start, 16) < high:
                found.append((int(start, 16), int(end, 16), function))
        self.functions = sorted(found)
        self.starts = [f[0] for f in self.functions]
        w = words(f"{DIR}/{name}.itrace")
        self.runs = [(w[i], w[i + 1]) for i in range(0, len(w), 2) if w[i]]
        self.frames = max(1, len(w) // 2 - len(self.runs))

    def find(self, at):
        i = bisect.bisect_right(self.starts, at) - 1
        while i >= 0 and self.functions[i][1] <= at:
            i -= 1  # (inside none: a mod's code is in what was the heap)
        return self.functions[i] if i >= 0 else (at & ~31, (at & ~31) + 32, f"?{at >> 5:x}")

    def lines(self):
        """each access in time: (function, which of its lines of 32 bytes)"""
        known, last = {}, None
        for run in self.runs:
            if run not in known:
                known[run], at = [], run[0]
                while at < run[1]:
                    start, end, name = self.find(at)
                    end = min(end, run[1])
                    known[run] += [(name, i) for i in range((at - start) // 32, (end - start - 1) // 32 + 1)]
                    at = end
            for line in known[run]:
                if line != last:
                    yield line
                    last = line


def variables(path):
    """[(address, size, key)] of the map's variables, each a section of its own"""
    out, name, on = [], None, False
    for line in open(path):
        if re.match(r"\.(main|small|main\.noload|buffers\.noload)\b", line):
            on = True
        elif line[:1] == ".":
            on = False
        if not on:
            continue
        m = re.match(r" ([.](?:data|sdata|bss|sbss|rodata)\S*)\s*$", line)
        if m:
            name = m.group(1)
            continue
        m = re.match(r" ([.](?:data|sdata|bss|sbss|rodata)\S*)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
        if not m and name:
            m = re.match(r"\s+()0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
        if m and int(m.group(3), 16):
            out.append((int(m.group(2), 16) & 0xFFFFFFFF, int(m.group(3), 16), order.key(m.group(1) or name, m.group(4))))
        name = None
    return sorted(out)


class Data:
    """A trace's accesses: (variable, word in it), or (None, line of the cache) for what isn't one. All as if the game's stack
    were at STACK, by which places are (order.py)."""

    STACK = 0x1EA

    def __init__(self, name):
        self.name = name
        path = f"{DIR}/{name.split('-')[0]}.map"
        found = variables(path)
        starts = [v[0] for v in found]
        turn = self.STACK - (order.sections(path)["stack"][0] >> 4) & SETS - 1
        self.variables = {key: (at + turn * 16, size) for at, size, key in found}
        known, self.accesses = {}, []
        for word in words(f"{DIR}/{name}.dtrace")[::2]:
            word &= 0x1FFFFFFF
            if word not in known:
                at = word << 2
                if not 0x7F000000 <= at < 0x80000000:  # (the window code is paged at)
                    at |= 0x80000000
                i = bisect.bisect_right(starts, at + 3) - 1
                if i >= 0 and at < found[i][0] + found[i][1]:
                    known[word] = found[i][2], (at - (found[i][0] & ~3)) >> 2
                else:
                    known[word] = None, (at >> 4) + (turn if at >= 0x80000000 else 0)
            self.accesses.append(known[word])


class Places:
    """Things of some lines each, each at a place in a cache (its first line's), and what traced accesses to them miss there.
    accesses: [(thing, line of it, weight)], in time"""

    def __init__(self, accesses, start):
        import ctypes

        self.ctypes, self.lib = ctypes, library()
        ids, sequence, weights = {}, array.array("I"), array.array("f")
        last = None
        for thing, line, weight in accesses:
            n = ids.setdefault((thing, line), len(ids))
            if n != last:
                sequence.append(n)
                weights.append(weight)
                last = n
        self.count, self.lines, self.uses = len(ids), collections.defaultdict(dict), collections.Counter()
        for (thing, line), n in ids.items():
            self.lines[thing][line] = n
        by = [thing for thing, _ in ids]
        for n, weight in zip(sequence, weights):
            self.uses[by[n]] += weight
        u32, f32 = ctypes.c_uint32, ctypes.c_float
        self.kept = (u32 * len(sequence)).from_buffer(sequence), (f32 * len(weights)).from_buffer(weights)
        self.lib.place_init(*self.kept, len(sequence), self.count)
        self.at = {}
        for thing in self.lines:
            self.put(thing, start(thing))

    def put(self, thing, at):
        for line, n in self.lines[thing].items():
            self.lib.place_add((at + line) % SETS, n)
        self.at[thing] = at % SETS

    def take(self, thing):
        at = self.at.pop(thing)
        for line, n in self.lines[thing].items():
            self.lib.place_remove((at + line) % SETS, n)
        return at

    def misses(self):
        return sum(self.lib.place_misses(i) for i in range(SETS))

    def costs(self, thing):
        """for each place, how many more there'd be with it there (it's in none)"""
        lines = self.lines[thing]
        n = max(lines) + 1
        a = (self.ctypes.c_uint32 * n)(*[lines.get(i, self.count) for i in range(n)])
        out = (self.ctypes.c_double * SETS)()
        self.lib.place_costs(a, n, out, 8)
        return list(out)

    def improve(self, things, sizes=None, rounds=12):
        """each of `things` moved to its best place, in turn, until it's hardly better. sizes: {thing: (part, its lines)}, where
        no two of a part may have the same place"""
        sizes, taken = sizes or {}, collections.defaultdict(lambda: [False] * SETS)
        rnd, start = random.Random(1), time.time()
        turns = sorted(things, key=lambda t: -(sizes[t][1] if t in sizes else len(self.lines[t])))
        for thing in turns:
            if thing in sizes:
                self.take(thing)
        best = None
        for r in range(rounds):
            moved = 0
            for thing in turns:
                part, n = sizes.get(thing, (None, 0))
                old = self.take(thing) if thing in self.at else None
                if old is not None:
                    for i in range(n):
                        taken[part][(old + i) % SETS] = False
                costs = self.costs(thing)
                free = [p for p in range(SETS) if not any(taken[part][(p + i) % SETS] for i in range(n))]
                least = min(costs[p] for p in free)
                if old is None or old not in free or costs[old] > least + 1e-9:
                    old = rnd.choice([p for p in free if costs[p] <= least + 1e-9])
                    moved += 1
                self.put(thing, old)
                for i in range(n):
                    taken[part][(old + i) % SETS] = True
            now = self.misses()
            print(f"  round {r + 1}: {now:.0f} misses, {moved} moved, {time.time() - start:.0f} s", flush=True)
            if best is not None and now > best * 0.9995:
                break
            best = now
            rnd.shuffle(turns)


def arguments(args):
    """TRACE[*WEIGHT]...: [(name, weight)]"""
    split = [a.partition("*") for a in args]
    return [(name, float(weight or 1)) for name, _, weight in split]
