"""The instruction cache's misses in traced frames, for search.py: the code a trace's blocks ran, the code's
sections (a link map's) and where each is with some functions first, and the cache itself (sim.c).

The cache is Ares's (v148, ares/n64/cpu): 16 KB in lines of 32 bytes, each line at one place in it, and a
miss takes 48 of the CPU's 93.75 million cycles a second.

A trace (trace.py's) has the addresses of the blocks Ares stepped through. What its recompiler does
(ares/n64/cpu/recompiler.cpp), and so what a step of its debug server is: a block is compiled from its start
to the delay slot of the first j or jr, or the end of its 4 KB page; it is left at a call (jal, jalr), at
that last jump, at a conditional branch to somewhere outside it, and at any conditional branch once the
clock has reached the next event's (the budget: often none, and then every conditional branch ends the
step). So from a block's start P and the next one's Q, the code run is known but for the branches passed
inside the block while there was budget: P to the first branch, call or jump if that explains Q, and
otherwise up to the last instruction of the block that does (more code than was run, never less than a path
to Q needs)."""
import array
import bisect
import collections
import ctypes
import os
import re
import struct
import subprocess
import sys

MS = 48 / 93750  # a miss, in milliseconds
VECTOR = 0x80000180  # the exception handler: where an interrupt goes


class Elf:
    """A build's ELF (big-endian, 32 bits): word(address) of what it loads, symbols ({name: address}), and
    entries, the addresses that have a name."""

    def __init__(self, path):
        d = open(path, "rb").read()
        shoff = struct.unpack(">I", d[0x20:0x24])[0]
        shentsize, shnum = struct.unpack(">HH", d[0x2E:0x32])
        # each section's name, type, flags, address, offset, size and link
        heads = [struct.unpack(">7I", d[shoff + i * shentsize:][:28]) for i in range(shnum)]
        self.loaded = sorted(
            (addr, addr + size, d[off:off + size])
            for _, kind, flags, addr, off, size, _ in heads
            if kind == 1 and flags & 2 and size and addr >= 0x80000000
        )
        self.symbols = {}
        self.entries = set()
        for _, kind, _, _, off, size, link in heads:
            if kind != 2:  # the symbol table
                continue
            strings = d[heads[link][4]:heads[link][4] + heads[link][5]]
            for o in range(off, off + size, 16):
                name, value, _, info, _, section = struct.unpack(">IIIBBH", d[o:o + 16])
                if info & 15 < 3 and 0 < section < 0xFF00:  # a function, data or a label, in a section
                    self.symbols[strings[name:strings.index(b"\0", name)].decode()] = value
                    self.entries.add(value)

    def word(self, address):
        for lo, hi, data in self.loaded:
            if lo <= address < hi:
                return struct.unpack(">I", data[address - lo:address - lo + 4])[0]
        return None


def flow(w, pc):
    """Where an instruction can send the CPU: None, or (kind, target), the kind "b" a conditional branch,
    "c" jal, "C" jalr, "j" j, "r" jr, "x" eret, syscall or break."""
    op = w >> 26
    if op == 2:
        return ("j", (pc + 4 & 0xF0000000) | (w & 0x3FFFFFF) << 2)
    if op == 3:
        return ("c", (pc + 4 & 0xF0000000) | (w & 0x3FFFFFF) << 2)
    if op == 0:
        fn = w & 0x3F
        return ("r", None) if fn == 8 else ("C", None) if fn == 9 else ("x", None) if fn in (12, 13) else None
    target = (pc + 4 + ((((w & 0xFFFF) ^ 0x8000) - 0x8000) << 2)) & 0xFFFFFFFF
    if op == 1:
        return ("b", target) if (w >> 16 & 0x1F) in (0, 1, 2, 3, 16, 17, 18, 19) else None
    if op in (4, 5, 6, 7, 20, 21, 22, 23) or op == 17 and (w >> 21 & 0x1F) == 8:
        return ("b", target)
    if w == 0x42000018:
        return ("x", None)
    return None


class Blocks:
    """Where a trace's blocks ended."""

    def __init__(self, elf):
        self.elf = elf
        self.windows = {}

    def window(self, p):
        """The code Ares compiles from p: (its end, [(address, kind, target)] of its branches, its calls and
        its last jump)."""
        w = self.windows.get(p)
        if w:
            return w
        a, events = p, []
        while True:
            ins = self.elf.word(a)
            if ins is None:  # not the ELF's: the exception vector's four instructions
                w = (max(a, p + 16), events)
                break
            f = flow(ins, a)
            if f:
                events.append((a, f[0], f[1]))
                if f[0] in "jrx":
                    w = (a + (4 if f[0] == "x" else 8), events)
                    break
            a += 4
            if a & 0xFFF == 0:
                w = (a, events)
                break
        self.windows[p] = w
        return w

    def end(self, p, q):
        """Where the block at p ended for the next one to be at q, and how that is known: by the block's
        "first" branch, call or jump, a "later" one, its "page"'s end, an "interrupt", a "return", or
        "unknown"."""
        end, events = self.window(p)
        if not events:
            return end, "page" if q == end else "interrupt" if q == VECTOR else "unknown"
        a, kind, target = events[0]
        if kind == "b" and q in (target, a + 8) or kind in "cj" and q == target:
            return a + 8, "first"
        if kind in "cC" and q == VECTOR:
            return a + 8, "interrupt"
        if kind == "C" and q in self.elf.entries:
            return a + 8, "first"
        if kind in "rx":
            return end, "first"
        # branches were passed: the last instruction that can have led to q
        last = None
        for a, kind, target in events:
            if kind == "b" and q in (target, a + 8) or kind in "cj" and q == target:
                last = a + 8
            elif kind == "C" and q in self.elf.entries and last is None:
                last = a + 8
        if last:
            return last, "later"
        if q == end:
            return end, "page"
        if events[-1][1] == "r":
            return end, "return"
        if q == VECTOR:
            return end, "interrupt"
        return end, "unknown"


class Layout:
    """The code's input sections, from the link map of a build without the list of functions to place first
    (N64_HOT=0), where they are in the linker's own order: each function's (.text.NAME) and, of what isn't
    compiled with -ffunction-sections, each file's (.text). addr, size, name (the function's, or None) and
    obj of each, by_name ({function: its sections}: static functions share names) and start, the address of
    the first. The boot code's section, before them, stays where it is and isn't one."""

    def __init__(self, path):
        sections, name, inside = [], None, False
        for line in open(path):
            if line.startswith(".main "):
                inside = True
                continue
            if not inside:
                continue
            if "__n64_text_end" in line:
                break
            if re.match(r" \*\(\.text\.", line):
                sys.exit(f"{path}: a build with the list (n64/hot_functions.ld): build with N64_HOT=0")
            m = re.match(r" (\.text\S*)\s*$", line)
            if m:  # a long name: the rest is on the next line
                name = m.group(1)
                continue
            m = re.match(r" (\.text\S*)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
            if not m and name:
                m = re.match(r"\s+()0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
            if m:
                if int(m.group(3), 16):
                    sections.append((int(m.group(2), 16) & 0xFFFFFFFF, int(m.group(3), 16), m.group(1) or name,
                                     m.group(4)))
                name = None
        sections.sort()
        if not sections or not sections[0][3].endswith("n64/asm/entry.o"):
            sys.exit(f"{path}: the code doesn't start with n64/asm/entry.o's")
        del sections[0]
        self.addr = [s[0] for s in sections]
        self.size = [s[1] for s in sections]
        self.name = [s[2][6:] if s[2].startswith(".text.") else None for s in sections]
        self.obj = [s[3] for s in sections]
        self.start = self.addr[0]
        self.by_name = collections.defaultdict(list)
        for i, n in enumerate(self.name):
            if n:
                self.by_name[n].append(i)
        if self.place([]) != dict(enumerate(self.addr)):
            sys.exit(f"{path}: its sections aren't where place() has them")

    def find(self, address):
        """An address of the map's build as (section, offset in it). Code outside the sections stays where
        it is: (the section after the last, the address)."""
        i = bisect.bisect_right(self.addr, address) - 1
        if i >= 0 and address < self.addr[i] + self.size[i]:
            return i, address - self.addr[i]
        return len(self.addr), address

    def place(self, names, pad=0):
        """{section: address} with the functions `names` first, in that order, as n64/sm64.ld places them
        (SUBALIGN(16)), and `pad` bytes left free after them."""
        at, a = {}, self.start
        for n in names:
            for i in self.by_name.get(n, ()):
                at[i] = a
                a += self.size[i] + 15 & ~15
        a += pad
        for i in range(len(self.addr)):
            if i not in at:
                at[i] = a
                a += self.size[i] + 15 & ~15
        return at


class Traces:
    """Traced frames, as sim.c takes them: frames, their numbers; spans, three numbers for each block that
    ran (Layout.find()'s section and offset, and its length); marks, four for each frame's trace (the
    spans it starts at, its measured frame does, that frame's drawing does, and its end)."""

    def __init__(self, frames, spans, marks):
        self.frames, self.spans, self.marks = frames, spans, marks

    def part(self, frames, warm):
        """Those of the frames, each from `warm` blocks before its measured frame: the cache then holds
        nearly what the whole frame before leaves in it."""
        spans, marks = array.array("I"), array.array("i")
        for t, frame in enumerate(self.frames):
            if frame in frames:
                first, measured, drawing, end = self.marks[4 * t:4 * t + 4]
                first = max(first, measured - warm)
                shift = len(spans) // 3 - first
                spans.extend(self.spans[3 * first:3 * end])
                marks.extend((first + shift, measured + shift, drawing + shift, end + shift))
        return Traces([f for f in self.frames if f in frames], spans, marks)


def decode(elf, layout, directory):
    """The traces in a directory (FRAME.bin, trace.py's) as Traces, and how each block's end was known
    (Blocks.end()'s kinds, counted). A trace starts a frame before the one it is of, which starts at
    n64_frame_begin the second time and draws from render_game."""
    begin, draw = elf.symbols["n64_frame_begin"], elf.symbols["render_game"]
    blocks, kinds = Blocks(elf), collections.Counter()
    frames = sorted(int(f[:-4]) for f in os.listdir(directory) if f.endswith(".bin"))
    spans, marks = array.array("I"), array.array("i")
    for frame in frames:
        pcs = array.array("I")
        pcs.frombytes(open(os.path.join(directory, f"{frame}.bin"), "rb").read())
        first = len(spans) // 3
        for i in range(len(pcs) - 1):  # the last block left out: where it went isn't known
            end, kind = blocks.end(pcs[i], pcs[i + 1])
            kinds[kind] += 1
            spans.extend((*layout.find(pcs[i]), end - pcs[i]))
        measured = [i for i, p in enumerate(pcs) if p == begin][1]
        drawing = next(i for i in range(measured, len(pcs)) if pcs[i] == draw)
        marks.extend((first, first + measured, first + drawing, len(spans) // 3))
    return Traces(frames, spans, marks), kinds


class Sim:
    """The cache over traced frames. sim.c is compiled into `directory` (the traces': a build's, not the
    repository's)."""

    def __init__(self, layout, traces, directory):
        source = os.path.join(os.path.dirname(os.path.abspath(__file__)), "sim.c")
        lib = os.path.join(os.path.abspath(directory), "sim.so")
        if not os.path.exists(lib) or os.path.getmtime(lib) < os.path.getmtime(source):
            subprocess.run(["cc", "-O2", "-shared", "-fPIC", "-o", lib, source], check=True)
        self.lib = ctypes.CDLL(lib)
        self.count = len(traces.frames)
        self.spans = (ctypes.c_uint32 * len(traces.spans)).from_buffer(traces.spans)
        self.marks = (ctypes.c_int32 * len(traces.marks)).from_buffer(traces.marks)
        self.sections = len(layout.addr)

    def base(self, at):
        """The sections' addresses as run() takes them, from Layout.place()'s."""
        base = (ctypes.c_uint32 * (self.sections + 1))()  # and the one after the last, at 0 (Layout.find())
        for i, a in at.items():
            base[i] = a
        return base

    def run(self, base):
        """The misses of each frame's logic and of its drawing, in turn."""
        out = (ctypes.c_int32 * (2 * self.count))()
        self.lib.sim(self.spans, self.marks, self.count, base, out)
        return list(out)
