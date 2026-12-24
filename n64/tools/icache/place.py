#!/usr/bin/env python3
"""place.py OUT TRACE[*WEIGHT]...: where in the instruction cache each of the game's functions is best, for the frames traced
(trace.sh), written to OUT (n64/code_places.txt), those used most first. Each function is moved to where it, and what it's
in the way of, miss least, till that's hardly any less. The paged functions and the mods' stay where they were."""
import re
import sys

from traces import Code, Places, arguments

MISS = 48 / 93750  # ms
# a test's, the link's of the kind of build, and what runs when nothing does
NOT = re.compile(r"n64/src/(autoplay|link_ares|link_sc64|profile|paging_test|rdp_try|restart)\.o:|thread1_idle")

if __name__ == "__main__":
    out, args = sys.argv[1], arguments(sys.argv[2:])
    traces = [Code(name) for name, _ in args]
    starts, game = {}, set()
    for trace in traces:
        for start, _, name in trace.functions:
            starts.setdefault(name, start // 32)
            if start >= 0x80000000 and re.search(r"\.[oa]:", name) and not NOT.search(name):
                game.add(name)

    def accesses(chosen):
        for trace, (_, weight) in chosen:
            for name, line in trace.lines():
                yield name, line, weight / trace.frames

    places = Places(accesses(zip(traces, args)), lambda name: starts.get(name, int(name[1:], 16) if name[0] == "?" else 0))
    print(f"{len(places.lines)} functions, {places.count * 32 // 1024} KB; now {places.misses() * MISS:.2f} ms, all together")
    placed = [name for name in places.lines if name in game]
    places.improve(placed)
    print(f"placed: {places.misses() * MISS:.2f} ms")
    with open(out, "w") as f:
        f.write(
            "# Where in the instruction cache each function of the game's is best (in 32 bytes, of 16 KB), for n64/tools/icache/order.py: found\n"
            "# by n64/tools/icache/place.py from frames of vanilla's levels and Flood's, with one player and more, as the console ran them.\n"
            "# Those used most first.\n"
        )
        for name in sorted(placed, key=lambda name: -places.uses[name]):
            f.write(f"{places.at[name]:03x} {name}\n")
