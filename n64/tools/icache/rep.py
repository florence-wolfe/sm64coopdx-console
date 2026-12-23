#!/usr/bin/env python3
"""rep.py TRACE top [N]: where the time of a traced frame goes (trace.sh), in ms: each function's own, the longest first: its
instructions, what it waited for of its code, of its data and to write data back, the slow instructions, uncached accesses.
rep.py TRACE tree FUNCTION [DEPTH] [LEAST]: what's under a function (a regular expression), those of LEAST ms or more.
rep.py TRACE under FUNCTION [N]: each function's own time in all that's under it, a call of it."""
import collections
import re
import sys

from traces import DIR

KINDS = ["instr", "code", "data", "back", "slow", "uncached"]


class Node:
    def __init__(self, name):
        self.name, self.calls, self.own, self.under = name, 0, [0] * len(KINDS), {}

    def add(self, calls, own):
        self.calls += calls
        self.own = [a + b for a, b in zip(self.own, own)]

    def total(self):
        out = list(self.own)
        for n in self.under.values():
            out = [a + b for a, b in zip(out, n.total())]
        return out

    def merge(self, other):
        self.add(other.calls, other.own)
        for name, n in other.under.items():
            self.under.setdefault(name, Node(name)).merge(n)

    def walk(self):
        yield self
        for n in self.under.values():
            yield from n.walk()

    def outermost(self, named):
        if named.search(self.name):
            yield self
        else:
            for n in self.under.values():
                yield from n.outermost(named)


def load(name):
    """its tree, and how many frames it's of"""
    f = open(f"{DIR}/{name}.tree")
    frames, stack = int(f.readline().split()[1]), []
    for line in f:
        depth, calls, *own, function = line.rstrip("\n").split(" ", 2 + len(KINDS))
        del stack[int(depth):]
        node = stack[-1].under.setdefault(function, Node(function)) if stack else Node(function)
        node.add(int(calls), [int(x) for x in own])
        stack.append(node)
    return stack[0], frames


def main():
    sys.setrecursionlimit(10000)
    name, how, *rest = sys.argv[1:]
    root, frames = load(name)

    def row(cycles, calls, what, by=frames):
        ms = [c / 93750 / by for c in [sum(cycles)] + cycles]
        print("  ".join(f"{x:6.3f}" for x in ms) + f"  {calls / by:7.1f}  {what}")

    print("  ".join(f"{k:>6}" for k in ["total"] + KINDS)[:55] + "    calls")
    if how == "top":
        own = collections.defaultdict(lambda: Node(""))
        for n in root.walk():
            own[n.name].add(n.calls, n.own)
        row(root.total(), 0, "all")
        for function, n in sorted(own.items(), key=lambda x: -sum(x[1].own))[:int(rest[0]) if rest else 40]:
            row(n.own, n.calls, function)
        return
    found = Node(rest[0])
    for n in root.outermost(re.compile(rest[0])):
        found.merge(n)
    if how == "tree":
        depth, least = int(rest[1]) if len(rest) > 1 else 4, float(rest[2]) if len(rest) > 2 else 0.1

        def show(n, d):
            if sum(n.total()) / 93750 / frames >= least:
                row(n.total(), n.calls, "  " * d + n.name)
                if d < depth:
                    for k in sorted(n.under.values(), key=lambda k: -sum(k.total())):
                        show(k, d + 1)

        show(found, 0)
    if how == "under" and found.calls:
        own = collections.defaultdict(lambda: Node(""))
        for n in found.walk():
            own[n.name].add(n.calls, n.own)
        row(found.total(), found.calls, "all", found.calls)
        for function, n in sorted(own.items(), key=lambda x: -sum(x[1].own))[:int(rest[1]) if len(rest) > 1 else 40]:
            row(n.own, n.calls, function, found.calls)


main()
