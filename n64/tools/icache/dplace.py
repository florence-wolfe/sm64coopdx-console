#!/usr/bin/env python3
"""dplace.py OUT TRACE[*WEIGHT]...: where in the data cache each of the game's variables is best, for the frames traced
(trace.sh), written to OUT (n64/data_places.txt). The small ones used together share a line; then each variable, or line of
them, is moved to where it, and what it's in the way of, miss least. The stacks and the frame's lists stay where they were, and
so do the biggest (the objects), whose places are written too, for the next build to have them there. What has no place, a variable
that's hardly used, the heap's and the levels' data, is elsewhere in the next build and in another game: so for each stretch of a
trace it's somewhere else by chance. (Taken as it was, the frames traced missed 5% less, and another build's 2% more.)"""
import collections
import random
import re
import sys

from traces import SETS, Data, Places, arguments

MISS = 40 / 93750  # ms
NOT = re.compile(r"src/buffers/|[.](str|cst)\d")
MOST = 0x8000  # bytes, of one that's moved
STRETCH = 50000  # accesses
SMALL = [".sdata", ".sbss"]  # $gp's, which reaches 64 KB


def part(key):
    return next((p for p in SMALL if f":{p}" in key), None)


def groups(traces, window=160, near=8):
    """The variables of up to 8 bytes that are used close to each other, up to a line's 16 together: {variable: (one of its
    group's, its place in the line)}"""
    together, size = collections.Counter(), {}
    for t in traces:
        last = collections.OrderedDict()
        for n, (key, _) in enumerate(t.accesses):
            if key is None or t.variables[key][1] > 8 or ".rodata" in key:
                continue
            size[key] = t.variables[key][1]
            for other in list(last)[-near:]:
                if other != key and n - last[other] < window:
                    together[tuple(sorted((key, other)))] += 1
            last.pop(key, None)
            last[key] = n
            if len(last) > 40:
                last.popitem(last=False)
    kind = lambda key: re.search(r":\.(s?bss|s?data)", key).group(1)
    on = lambda key: 8 if size[key] == 8 else 4 if size[key] > 2 else size[key]
    room = lambda keys: sum((size[k] + on(k) - 1) // on(k) * on(k) for k in keys)
    of, members = {k: k for k in size}, {k: [k] for k in size}
    for (a, b), times in together.most_common():
        a, b = of[a], of[b]
        if times < 2 or a == b or kind(a) != kind(b) or room(members[a]) + room(members[b]) > 16:
            continue
        members[a] += members.pop(b)
        for k in members[a]:
            of[k] = a
    out = {}
    for group, keys in members.items():
        at = 0
        for k in sorted(keys, key=lambda k: -on(k)):
            at = (at + on(k) - 1) // on(k) * on(k)
            out[k] = group, at
            at += size[k]
    return out


if __name__ == "__main__":
    out, args = sys.argv[1], arguments(sys.argv[2:])
    traces = [Data(name) for name, _ in args]
    line_of, start, size = groups(traces), {}, {}
    for t in traces:
        for key, (at, bytes_) in t.variables.items():
            start.setdefault(key, at >> 4)
            size[key] = bytes_

    of = lambda key: line_of[key][0] if key in line_of else key
    uses, weights = collections.Counter(), sum(weight for _, weight in args)
    for t, (_, weight) in zip(traces, args):
        for key, times in collections.Counter(key for key, _ in t.accesses if key).items():
            uses[of(key)] += weight * times
    lines = lambda key: 1 if key in line_of else (size[key] + 15) // 16
    # (one of .bss that's hardly used would leave more empty than it saves: there's little to put between them)
    moved = [k for k in uses if not NOT.search(k) and (":.bss" not in k or uses[k] > 60 * weights)]
    stay = {k for k in moved if size[k] > MOST}
    moved = [k for k in moved if k not in stay]
    for p in SMALL:  # the most used of each of the small parts, up to three quarters of the cache: the rest go after them
        have = 0
        for k in sorted((k for k in moved if part(k) == p), key=lambda k: -uses[k] / lines(k)):
            have += lines(k)
            if have > SETS * 3 // 4:
                moved.remove(k)
    fixed = stay | set(moved) | {k for k in uses if "src/buffers/" in k}

    def accesses():
        chance = random.Random(1)
        for t, (_, weight) in zip(traces, args):
            for n, (key, at) in enumerate(t.accesses):
                if n % STRETCH == 0:
                    by = chance.randrange(SETS), t.name, n
                one = of(key) if key else None
                if one in fixed:
                    yield (one, 0 if key in line_of else at >> 2, weight)
                else:
                    yield ((start[key] + (at >> 2) if key else at, by), 0, weight)

    places = Places(accesses(), lambda thing: start[thing] if isinstance(thing, str) else thing[0] + thing[1][0])
    print(f"{len(moved)} to place, {len(stay)} big ones as they are, {len(line_of)} small variables in {len({g for g, _ in line_of.values()})} lines; now {places.misses() * MISS:.2f} ms, all together")
    places.improve(moved, {k: (part(k), lines(k)) for k in moved if part(k)})
    print(f"placed: {places.misses() * MISS:.2f} ms")
    chosen = set(moved)
    listed = {k: f"{places.at[group]:03x}.{at:x}" for k, (group, at) in line_of.items() if group in chosen}
    listed |= {k: f"{places.at[k]:03x}" for k in [*moved, *stay] if k not in line_of}
    with open(out, "w") as f:
        f.write(
            "# Where in the data cache each variable of the game's is best (in 16 bytes, of 8 KB), for n64/tools/icache/order.py; those of a few\n"
            "# bytes that are used together in one line, each's place in it after a point. Found by n64/tools/icache/dplace.py from the same\n"
            f"# frames as code_places.txt.\n{Data.STACK:03x} stack\n"
        )
        f.write("".join(f"{at} {k}\n" for k, at in sorted(listed.items())))
