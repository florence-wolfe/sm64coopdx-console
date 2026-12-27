#!/usr/bin/env python3
"""vanilla_dls.py generate COOPDX DECOMP > n64/vanilla_dls.txt
vanilla_dls.py rewrite PATH IN OUT

coopdx changed the render state (combiner, geometry mode, render mode...) of display lists in many of
vanilla's models for its PC renderer: mostly a decal combine (the texture as is) made a modulating one (the
texture times the vertex's shade), which its renderer lights and fogs itself. On the RSP the shade's alpha
is the fog where a list fogs, 0 up close, so those draw nothing there (BOB's Chain Chomp gate), and a lit
list's textures come out shaded where vanilla's are flat. The console uses vanilla's display lists where
coopdx changed their state: n64/vanilla_dls.txt has them, made with `generate` from the decomp's sources
(coopdx's player characters, Mario and his cap, stay coopdx's, colored for each player: rdp_models.py
draws them for the RDP, their metal included). A texture such a display list uses that coopdx's file doesn't
have is loaded from the ROM's copy, as coopdx loads its others (ROM_ASSET_LOAD_TEXTURE, "// define:" lines).
`rewrite` writes IN, coopdx's file at PATH, to OUT with those display lists' bodies vanilla's. Where a decal is a
modulating combine of coopdx's, the light or the vertices' color that a mod sets for the world (n64/src/tint.c) reaches it
there: such a decal is n64/port.h's, which is a decal too, but for that."""
import os
import re
import sys

STATE = re.compile(r"gs(DPSetCombineMode|DPSetCombineLERP|SPSetGeometryMode|SPClearGeometryMode|DPSetRenderMode|"
                   r"DPSetCycleType|DPSetAlphaCompare|SPGeometryMode|DPSetTextureFilter|DPSetTexturePersp|"
                   r"DPSetEnvColor|DPSetPrimColor|SPFogPosition|SPFogFactor)\([^;]*?\)\s*,")
LIST = re.compile(r"((?:static\s+)?(?:const\s+)?Gfx\s+(\w+)\[\]\s*=\s*\{)(.*?)(\n\};)", re.S)
KEEP = ("actors/mario/", "actors/mario_cap/")
TABLE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "vanilla_dls.txt")


def lists(text):
    return {m.group(2): m.group(3) for m in LIST.finditer(text)}


def state(body):
    return [re.sub(r"\s+", "", m.group(0)) for m in STATE.finditer(body)]


def generate(coop, decomp):
    for root in ("actors", "levels"):
        for dirpath, _, files in sorted(os.walk(os.path.join(coop, root))):
            for f in sorted(files):
                if f != "model.inc.c":
                    continue
                path = os.path.relpath(os.path.join(dirpath, f), coop)
                vanilla = os.path.join(decomp, path)
                if not os.path.exists(vanilla):
                    continue
                ours = lists(open(os.path.join(coop, path), errors="replace").read())
                theirs = lists(open(vanilla, errors="replace").read())
                ourText = open(os.path.join(coop, path), errors="replace").read()
                theirText = open(vanilla, errors="replace").read()
                used = set()
                for name, body in ours.items():
                    if path.startswith(KEEP):
                        continue
                    if name in theirs and state(body) != state(theirs[name]):
                        print(f"// path: {path} {name}")
                        print(theirs[name].strip("\n"))
                        used |= set(re.findall(r"\w+", theirs[name]))
                for line in missing_textures(ourText, theirText, used):
                    print(f"// define: {path} {line}")


def missing_textures(ours, theirs, used):
    """ROM_ASSET_LOAD_TEXTURE lines for the textures among used that vanilla's file defines and coopdx's
    doesn't: each at its segment offset (the decomp's address comments) in the ROM block coopdx loads that
    file's other textures from."""
    block = re.search(r"ROM_ASSET_LOAD_TEXTURE\(\w+, \"[^\"]*\", (0x[0-9a-fA-F]+), (\d+),", ours)
    defs = list(re.finditer(r"// 0x0([0-9A-Fa-f]{7})\n(?:ALIGNED8 )?(?:static )?const Texture (\w+)\[\] = \{\n"
                            r"#include \"([^\"]+)\"", theirs))
    bits = {"4b": 4, "8b": 8, "16b": 16, "32b": 32}
    for i, m in enumerate(defs):
        offset, name, inc = int(m.group(1), 16) & 0xFFFFFF, m.group(2), m.group(3)
        if name not in used or re.search(r"\b" + name + r"\b\s*[\[,]", ours):
            continue
        # its size: as vanilla loads it, else up to the next texture
        load = re.search(r"gsDPLoadTextureBlock\(" + name + r", \w+, G_IM_SIZ_(\w+), (\d+), (\d+),", theirs)
        block_load = re.search(r"gsDPSetTextureImage\(\w+, G_IM_SIZ_(\w+), 1, " + name + r"\),(?:\s*gsDP\w+\([^)]*\),)*?"
                               r"\s*gsDPLoadBlock\(\w+, 0, 0, (\d+) \* (\d+) - 1,", theirs)
        if load:
            size = int(load.group(2)) * int(load.group(3)) * bits[load.group(1)] // 8
        elif block_load:
            size = int(block_load.group(2)) * int(block_load.group(3)) * bits[block_load.group(1)] // 8
        elif i + 1 < len(defs):
            size = (int(defs[i + 1].group(1), 16) & 0xFFFFFF) - offset
        else:
            sys.exit(f"{name}: no size")
        if not block:
            sys.exit(f"{name}: no ROM block")
        yield (f"ROM_ASSET_LOAD_TEXTURE({name}, \"{inc}\", {block.group(1)}, {block.group(2)}, "
               f"0x{offset:08x}, {size});")


def table():
    out, defines = {}, {}
    path = name = None
    for line in open(TABLE):
        if line.startswith("// path: "):
            path, name = line[len("// path: "):].split()
            out.setdefault(path, {})[name] = ""
        elif line.startswith("// define: "):
            where, what = line[len("// define: "):].split(" ", 1)
            defines.setdefault(where, []).append(what)
        else:
            out[path][name] += line
    return out, defines


def tinted(vanilla, coop):
    """vanilla, a display list's body, its decals those that the world's light or vertex color tints, if coop, coopdx's, has them modulated"""
    if "G_CC_MODULATE" not in coop:
        return vanilla
    before = re.split(r"gsSP(?:Vertex|DisplayList)\(", coop)[0]
    own = re.search(r"gsSPClearGeometryMode\([^)]*G_LIGHTING", before)
    return re.sub(r"\bG_CC_DECAL(RGBA?)\b", r"G_CC_DECAL\1_" + ("VERTEX" if own else "LIGHT"), vanilla)


def rewrite(path, text):
    """text, coopdx's file at path, with the display lists in the table vanilla's, and the textures they use
    that it doesn't have before its first display list."""
    lists_, defines = table()
    ours = lists_.get(path, {})
    def body(m):
        if m.group(2) not in ours:
            return m.group(0)
        return m.group(1) + "\n" + tinted(ours[m.group(2)].rstrip("\n"), m.group(3)) + m.group(4)
    text = LIST.sub(body, text)
    first = LIST.search(text)
    if defines.get(path) and first:
        text = text[:first.start()] + "".join(defines[path]) + "\n" + text[first.start():]
    return text


if __name__ == "__main__":
    if sys.argv[1] == "generate":
        generate(sys.argv[2], sys.argv[3])
    else:
        open(sys.argv[4], "w").write(rewrite(sys.argv[2], open(sys.argv[3]).read()))
