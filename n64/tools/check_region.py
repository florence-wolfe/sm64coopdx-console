#!/usr/bin/env python3
"""check_region.py REGIONS_H SEGMENT.elf

Fails if an asset segment (n64/asset.ld) runs past its region (n64/regions.h): the region its data
starts at ends where the next one starts."""
import re
import struct
import sys


def data_section(path):
    elf = open(path, "rb").read()
    shoff, = struct.unpack_from(">I", elf, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", elf, 0x2E)
    header = lambda i: struct.unpack_from(">10I", elf, shoff + i * shentsize)
    names = header(shstrndx)[4]
    for i in range(shnum):
        name, _, _, addr, _, size = header(i)[:6]
        if elf[names + name:elf.index(b"\0", names + name)] == b".data":
            return addr, size
    sys.exit(f"{path}: no .data")


def main():
    starts = sorted(int(a, 16) for a in re.findall(r"^#define REGIONS?_\w+ +0x([0-9A-Fa-f]+)", open(sys.argv[1]).read(), re.M))
    addr, size = data_section(sys.argv[2])
    if addr not in starts[:-1]:
        sys.exit(f"{sys.argv[2]}: at {addr:#x}, which isn't a region's start")
    end = starts[starts.index(addr) + 1]
    if addr + size > end:
        sys.exit(f"{sys.argv[2]}: {size:#x} bytes, but its region (n64/regions.h) has {end - addr:#x}")


main()
