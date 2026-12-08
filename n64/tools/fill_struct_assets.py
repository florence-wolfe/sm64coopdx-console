#!/usr/bin/env python3
"""fill_struct_assets.py BASEROM IN.c OUT.c

coopdx's Mario animation and demo converters (tools/mario_anims_converter.py, demo_data_converter.py)
write one struct, gMarioAnims or gDemoInputs, whose arrays are {0} placeholders, then a
ROM_ASSET_LOAD_MARIO_ANIM or ROM_ASSET_LOAD_DEMO line per array that the PC game fills from the ROM at
startup. This fills each placeholder from the ROM instead (in order: the k-th {0} of the initializer is
the k-th array member) and drops those lines."""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
from rom_assets import asset_data  # noqa: E402

STRUCT = re.compile(r"struct (\w+) \{\n(.*?)\n\} (\w+) = \{\n(.*?)\n\};", re.S)
MEMBER = re.compile(r"^(u8|u16|s16) (\w+)\[(\d+)\];$", re.M)
LOAD = re.compile(r"ROM_ASSET_LOAD_(?:MARIO_ANIM|DEMO)\(\s*\w+\s*,\s*\w+\.(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*\);\n?")


def values(kind, data):
    if kind == "u8":
        return ",".join(str(b) for b in data)
    fmt = ">%dH" if kind == "u16" else ">%dh"
    return ",".join(str(v) for v in struct.unpack(fmt % (len(data) // 2), data[:len(data) // 2 * 2]))


def main():
    rom = open(sys.argv[1], "rb").read()
    text = open(sys.argv[2]).read()
    loads = {m[0]: m[1:] for m in LOAD.findall(text)}
    match = STRUCT.search(text)
    body, init = match.group(2), match.group(4)
    pieces = init.split("{0}")
    members = MEMBER.findall(body)
    if len(pieces) - 1 != len(members):
        sys.exit(f"{len(pieces) - 1} placeholders for {len(members)} array members")
    out = [pieces[0]]
    for (kind, name, count), rest in zip(members, pieces[1:]):
        if name in loads:
            out.append("{" + values(kind, asset_data(rom, *loads[name], name)) + "}")
        else:
            out.append("{0}")
        out.append(rest)
    text = text[:match.start(4)] + "".join(out) + text[match.end(4):]
    open(sys.argv[3], "w").write(LOAD.sub("", text))


main()
