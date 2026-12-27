#!/usr/bin/env python3
"""names.py SYMS OUT: for n64sim's PROFILE (step.sh), OUT.syms: the functions of the console whose RAM is OUT.ram, its ROM's (SYMS,
the build's `nm -n`) and those of its mods' scripts as they lie then (snap.py's). Prints where a frame begins, and where it's
said which thread runs, for n64sim to read."""
import struct
import sys

from snap import mods_functions


def main():
    syms, out = sys.argv[1:]
    named, functions = {}, {}
    for line in open(syms):
        fields = line.split()
        if len(fields) != 3:
            continue
        at, kind, name = int(fields[0], 16) & 0xFFFFFFFF, fields[1], fields[2]
        named.setdefault(name, at)
        if kind in "tTwW" and not name.startswith((".L", "$", "__compound")):
            functions[at] = name
    ends = {0x8: named["__n64_text_end"], 0x7: named["_pagedSegmentEnd"]}
    starts = sorted(at for at in functions if at < ends.get(at >> 28, 0))
    listed = [(at, min(end, ends[at >> 28]), functions[at]) for at, end in zip(starts, starts[1:] + [1 << 32])]
    ram = open(f"{out}.ram", "rb").read()
    if struct.unpack_from(">I", ram, named["gLuaState"] & 0x7FFFFF)[0]:
        listed += [(at, end, name.replace(" ", "_")) for at, end, name in mods_functions(ram, named)]
    listed.append((0x80000000, 0x80000400, "(vectors)"))
    with open(f"{out}.syms", "w") as f:
        f.write("".join(f"{at:x} {end:x} {name}\n" for at, end, name in sorted(listed)))
    print(f"{named['n64_frame_begin']:x} {named['__osThreadTail_fix'] + 0x10:x}")


main()
