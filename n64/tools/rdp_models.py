#!/usr/bin/env python3
"""rdp_models.py IN OUT VERTEX_BUFFER

Rewrites a model's display lists that coopdx changed from vanilla in ways only its PC renderer draws
(first, those whose render state coopdx changed are vanilla's: vanilla_dls.py):

Combiners. coopdx's character models (its colorable Mario, Luigi, Toad, Wario, Waluigi and their caps)
mix two textures in their color combiner. Some do it in one-cycle mode, which coopdx's PC renderer allows
but the RDP doesn't: there TEXEL1 is the next pixel's first texture, not the second texture, so those
parts show the wrong texels and flicker. This rewrites such a combine to two-cycle mode, where the first
cycle's TEXEL1 is the second texture, with the second cycle passing the first's result through, until the
display list next sets a combine mode or ends. (Their two-cycle combines are already written for the RDP.)
In two-cycle mode, converted or not, the blender's first cycle passes the color through
(gsDPSetBlenderPassFirstCycle, n64/port.h): the layer's render mode is a one-cycle one, which would blend
twice. A display list that does, or calls one that does, starts with a mark (gsSPMarkBlenderChanged), after
which the master list sets the layer's mode again (src/game/rendering_graph_node.c).

Texture halves. Vanilla's impact smoke and Bowser's flame load each 64x64 16-bit texture (8 KB) as two
64x32 halves (TMEM holds 4 KB), the top half's before its triangles and the bottom's after. coopdx loads
it whole and comments out the second load; its vertices map the whole texture. This loads the halves
again, the bottom one with its tile starting at row 32, where the bottom triangles' coordinates start.

Metal. coopdx's characters' metal mixes two textures, a shade one times the player's metal color (the cap's)
plus a light one, for each character's colored metal; each is 16-bit and 2048 texels (64x32, the wings'
32x64), 8 KB together, twice TMEM, where the second load went past its end and they drew black. This
halves each along its long side (32x32, 2 KB: halve_texture.py makes them), loads them at TMEM's 0 and
256, and halves the texture's scale on that side, so the same texture coordinates cover it. And it leaves
out the light texture's term (a few faint highlights: its texels average 4% of white): with it, the
combine needs two cycles, which the next parts' display lists, inheriting the combine, aren't in.

Toad's face. coopdx's Toad draws its face as two 32-bit textures, its eyes over its face, each 32x32 (4 KB,
all of TMEM), the second loaded past TMEM's end. This loads 16-bit ones (rgba16_texture.py makes them), at
TMEM's 0 and 256.

Vertex loads. coopdx's Toad loads up to 63 vertices at once (its PC renderer's buffer holds 64); the
microcode's holds VERTEX_BUFFER (F3DEX3's 56, Fast3D's 16). This draws a load past it in batches using at
most that many of its vertices, each batch loading those it uses, as runs of consecutive ones. The RSP
lights and scales a vertex when it's loaded, so this needs nothing changing either between a load and its
triangles; nothing does in Toad's display lists."""
import re
import sys

import vanilla_dls

LIST = re.compile(r"((?:static\s+)?(?:const\s+)?Gfx\s+(\w+)\[\]\s*=\s*\{)(.*?)(\n\};)", re.S)
METAL = re.compile(r"gsDPSetTextureImage\([^)]*texture_metal(\w*)_(?:shade|light)\)")


def metal(text):
    """text with coopdx's metal textures halved and loaded both within TMEM (the module's comment)."""
    text = re.sub(r'(#include "actors/\w+/custom_\w*metal(_wing)?\w*)\.rgba16\.inc\.c"',
                  lambda m: m.group(1) + (".halfh" if m.group(2) else ".halfw") + '.rgba16.inc.c"', text)
    def one(m):
        name, body = m.group(2), m.group(3)
        loads = METAL.findall(body)
        if not loads and not ("metal_wings" in name and "gsSPTexture(" in body):
            return m.group(0)
        wing = any("wings" in t for t in loads) or not loads
        body = body.replace("TEXEL0, 0, SHADE, TEXEL1,", "TEXEL0, 0, SHADE, 0,")
        body = body.replace("G_IM_SIZ_16b_LOAD_BLOCK, 0, 512,", "G_IM_SIZ_16b_LOAD_BLOCK, 0, 256,")
        body = re.sub(r"gsDPLoadBlock\((\d), 0, 0, 2047, (128|256)\)", r"gsDPLoadBlock(\1, 0, 0, 1023, 256)", body)
        def tile(t):
            a = [x.strip() for x in t.group(1).split(",")]
            if a[0] != "G_IM_FMT_RGBA" or a[1] != "G_IM_SIZ_16b":
                return t.group(0)
            a[2] = "8"
            a[3] = "256" if a[3] == "512" else a[3]
            a[7 if wing else 10] = "5"
            return "gsDPSetTile(" + ", ".join(a) + ")"
        body = re.sub(r"gsDPSetTile\(([^)]*)\)", tile, body)
        body = re.sub(r"gsDPSetTileSize\((\d), 0, 0, (\d+), (\d+)\)",
                      lambda t: f"gsDPSetTileSize({t.group(1)}, 0, 0, {t.group(2) if wing else 124}, {124 if wing else t.group(3)})",
                      body)
        def scale(t):
            a, b = int(t.group(1), 0), int(t.group(2), 0)
            return f"gsSPTexture({a if wing else a // 2}, {b // 2 if wing else b},"
        body = re.sub(r"gsSPTexture\((\w+), (\w+),(?=[^)]*, 1\))", scale, body)
        return m.group(1) + body + m.group(4)
    return LIST.sub(one, text)

def faces(text):
    """text with coopdx's 32-bit face textures 16-bit, both within TMEM (the module's comment)."""
    text = re.sub(r'(#include "actors/\w+/\w+)\.rgba32\.inc\.c"', r'\1.rgba16.inc.c"', text)
    def one(m):
        body = m.group(3)
        if "G_IM_SIZ_32b" not in body:
            return m.group(0)
        body = body.replace("G_IM_SIZ_32b_LOAD_BLOCK, 0, 512,", "G_IM_SIZ_32b_LOAD_BLOCK, 0, 256,")
        body = body.replace("G_IM_SIZ_32b_LOAD_BLOCK", "G_IM_SIZ_16b_LOAD_BLOCK")
        body = re.sub(r"gsDPLoadBlock\((\d), 0, 0, 1023, 128\)", r"gsDPLoadBlock(\1, 0, 0, 1023, 256)", body)
        body = re.sub(r"G_IM_SIZ_32b, 8, (0|512),", lambda t: f"G_IM_SIZ_16b, 8, {int(t.group(1)) // 2},", body)
        if "32b" in body:
            sys.exit(f"{sys.argv[1]}: {m.group(2)} loads a 32-bit texture another way")
        return m.group(1) + body + m.group(4)
    return LIST.sub(one, text)


LERP = re.compile(r"^(\s*)gsDPSetCombineLERP\((.*)\),\s*$")
PASS = ["0", "0", "0", "COMBINED", "0", "0", "0", "COMBINED"]
VERTEX = re.compile(r"^(\s*)gsSPVertex\((\w+) \+ (\d+), (\d+), 0\),\s*$")
TRIANGLES = re.compile(r"^\s*gsSP(1Triangle|2Triangles)\((.*)\),\s*$")
SECOND_HALF = re.compile(r"^(\s*)//(gsDPLoadTextureBlock\(\(u8\s*\*\)\s*(\w+) \+ 0x1000, .*, 64, 32, .*\),)\s*$")


def load_halves(out, line):
    """The bottom half's load for coopdx's commented-out one, the whole texture's load before it made the
    top half's; None if line isn't one."""
    m = SECOND_HALF.match(line)
    if not m:
        return None
    indent, load, texture = m.groups()
    for i in range(len(out) - 1, -1, -1):
        if re.match(rf"\s*gsDPLoadTextureBlock\({texture}, ", out[i]):
            top = out[i].replace(", 64, 64, ", ", 64, 32, ", 1).replace(", 6, 6, ", ", 6, 5, ", 1)
            if top == out[i]:
                sys.exit(f"{sys.argv[1]}: {texture}'s load isn't a 64x64 one: {out[i].strip()}")
            out[i] = top
            break
    else:
        sys.exit(f"{sys.argv[1]}: no load of {texture} before its second half")
    return (f"{indent}{load}\n"
            f"{indent}gsDPSetTileSize(G_TX_RENDERTILE, 0, 32 << G_TEXTURE_IMAGE_FRAC, "
            f"63 << G_TEXTURE_IMAGE_FRAC, 63 << G_TEXTURE_IMAGE_FRAC),\n")


def split_vertices(indent, array, offset, triangles, size):
    """The batches' loads and triangles for a load of array + offset's triangles, size vertices at most each."""
    out, batch = [], []

    def flush():
        used = sorted({v for t in batch for v in t[:3]})
        slot = {}
        for v in used:
            if v - 1 in slot and slot[v - 1] == len(slot) - 1:  # extends the run
                slot[v] = len(slot)
                out[-1][2] += 1
            else:
                slot[v] = len(slot)
                out.append([v, slot[v], 1])
        loads = [f"{indent}gsSPVertex({array} + {offset + v}, {n}, {s}),\n" for v, s, n in out]
        out.clear()
        tris = [f"{indent}gsSP1Triangle({slot[a]}, {slot[b]}, {slot[c]}, {f}),\n" for a, b, c, f in batch]
        batch.clear()
        return loads + tris

    lines = []
    for t in triangles:
        if len({v for u in batch + [t] for v in u[:3]}) > size:
            lines += flush()
        batch.append(t)
    return lines + flush()


def main():
    out = []
    cycles, forced = 1, False
    size = int(sys.argv[3])
    load, triangles = None, []  # a load past the microcode's buffer, and its triangles so far
    text = faces(metal(vanilla_dls.rewrite(sys.argv[1], open(sys.argv[1]).read())))
    for line in text.splitlines(keepends=True):
        indent = re.match(r"\s*", line).group(0)
        if load:
            m = TRIANGLES.match(line)
            if m:
                v = [int(a, 0) for a in m.group(2).split(",")]
                triangles += [tuple(v[i:i + 4]) for i in range(0, len(v), 4)]
                continue
            out += split_vertices(*load, triangles, size)
            load, triangles = None, []
        m = VERTEX.match(line)
        if m and int(m.group(4)) > size:
            load = (m.group(1), m.group(2), int(m.group(3)))
            continue
        halves = load_halves(out, line)
        if halves is not None:
            line = halves
        elif re.match(r"\s*(const\s+)?Gfx \w+\[\] = \{", line):
            cycles, forced = 1, False  # a display list starts in one-cycle mode
        elif "gsDPSetCycleType(G_CYC_2CYCLE)" in line:
            cycles = 2
            line += f"{indent}gsDPSetBlenderPassFirstCycle(),\n"
        elif "gsDPSetCycleType(G_CYC_1CYCLE)" in line:
            cycles, forced = 1, False
        elif ("gsDPSetCombineMode(" in line or "gsSPEndDisplayList()" in line) and forced:
            out.append(f"{indent}gsDPSetCycleType(G_CYC_1CYCLE),\n")
            forced = False
        else:
            m = LERP.match(line)
            if m and cycles == 1:
                args = [a.strip() for a in m.group(2).split(",")]
                if len(args) != 16:
                    sys.exit(f"{sys.argv[1]}: a combine without 16 arguments: {line.strip()}")
                if forced or any(a in ("TEXEL1", "TEXEL1_ALPHA") for a in args[:8]):
                    if not forced:
                        out.append(f"{indent}gsDPSetCycleType(G_CYC_2CYCLE),\n")
                        out.append(f"{indent}gsDPSetBlenderPassFirstCycle(),\n")
                        forced = True
                    args[8:] = PASS
                    line = f"{m.group(1)}gsDPSetCombineLERP({', '.join(args)}),\n"
        out.append(line)
    open(sys.argv[2], "w").write(mark_blender_changes("".join(out)))


def mark_blender_changes(text):
    """text with each display list that sets the blender's first cycle to pass, or calls one in this file
    that does, starting with gsSPMarkBlenderChanged()."""
    bodies = {m.group(2): m.group(3) for m in LIST.finditer(text)}
    marked = {name for name, body in bodies.items() if "gsDPSetBlenderPassFirstCycle" in body}
    while True:
        callers = {name for name, body in bodies.items() if name not in marked
                   and any(re.search(r"gsSP(DisplayList|BranchList)\(\s*" + m + r"\s*\)", body) for m in marked)}
        if not callers:
            break
        marked |= callers
    def mark(m):
        if m.group(2) not in marked:
            return m.group(0)
        return m.group(1) + "\n    gsSPMarkBlenderChanged()," + m.group(3) + m.group(4)
    return LIST.sub(mark, text)


main()
