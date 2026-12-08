#!/usr/bin/env python3
"""vanilla_dls.py generate COOPDX DECOMP > n64/vanilla_dls.txt
vanilla_dls.py rewrite PATH IN OUT

coopdx changed the render state (combiner, geometry mode, render mode...) of display lists in many of
vanilla's models for its PC renderer: mostly a decal combine (the texture as is) made a modulating one (the
texture times the vertex's shade), which its renderer lights and fogs itself. On the RSP the shade's alpha
is the fog where a list fogs, 0 up close, so those draw nothing there (BOB's Chain Chomp gate), and a lit
list's textures come out shaded where vanilla's are flat. The console uses vanilla's display lists where
coopdx changed their state: n64/vanilla_dls.txt has them, made with `generate` from the decomp's sources
(coopdx's player characters, Mario and his cap, stay coopdx's: rdp_models.py draws them for the RDP).
`rewrite` writes IN, coopdx's file at PATH, to OUT with those display lists' bodies vanilla's."""
import os
import re
import sys

STATE = re.compile(r"gs(DPSetCombineMode|DPSetCombineLERP|SPSetGeometryMode|SPClearGeometryMode|DPSetRenderMode|"
                   r"DPSetCycleType|DPSetAlphaCompare|SPGeometryMode|DPSetTextureFilter|DPSetTexturePersp|"
                   r"DPSetEnvColor|DPSetPrimColor|SPFogPosition|SPFogFactor)\([^;]*?\)\s*,")
LIST = re.compile(r"((?:static\s+)?const\s+Gfx\s+(\w+)\[\]\s*=\s*\{)(.*?)(\n\};)", re.S)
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
                if path.startswith(KEEP) or not os.path.exists(vanilla):
                    continue
                ours = lists(open(os.path.join(coop, path), errors="replace").read())
                theirs = lists(open(vanilla, errors="replace").read())
                for name, body in ours.items():
                    if name in theirs and state(body) != state(theirs[name]):
                        print(f"// path: {path} {name}")
                        print(theirs[name].strip("\n"))


def table():
    out = {}
    path = name = None
    for line in open(TABLE):
        if line.startswith("// path: "):
            path, name = line[len("// path: "):].split()
            out.setdefault(path, {})[name] = ""
        else:
            out[path][name] += line
    return out


def rewrite(path, text):
    """text, coopdx's file at path, with the display lists in the table vanilla's."""
    ours = table().get(path, {})
    def body(m):
        return m.group(1) + "\n" + ours[m.group(2)].rstrip("\n") + m.group(4) if m.group(2) in ours else m.group(0)
    return LIST.sub(body, text)


if __name__ == "__main__":
    if sys.argv[1] == "generate":
        generate(sys.argv[2], sys.argv[3])
    else:
        open(sys.argv[4], "w").write(rewrite(sys.argv[2], open(sys.argv[3]).read()))
