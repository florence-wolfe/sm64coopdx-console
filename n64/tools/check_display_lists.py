#!/usr/bin/env python3
"""check_display_lists.py FILE...

Reads the display lists (Gfx arrays of gs* macros) in C sources and prints what the console's RSP
(Fast3D) or RDP can't draw as coopdx's PC renderer does:
  texel1    a one-cycle combine that reads TEXEL1, the next pixel's texel on the RDP
  vertices  a vertex load past Fast3D's 16-vertex buffer, or a triangle with a vertex above 15
  tmem      a texture load past TMEM's 4 KB (2 KB for color-indexed ones), or a LoadBlock over 2048 texels
  ext       a command or geometry mode of coopdx's GBI extensions, which Fast3D doesn't have
  cull      a geometry mode culling both sides, which the PC draws as culling neither
A display list that doesn't set its cycle type is taken to be in one-cycle mode, its layer's; a finding
that depends on it says "(cycle inherited)", wrong if a two-cycle display list calls it."""
import re
import sys

GBI = "include/PR/gbi.h"
SIZ_BYTES = {"G_IM_SIZ_4b": 0.5, "G_IM_SIZ_8b": 1, "G_IM_SIZ_16b": 2, "G_IM_SIZ_32b": 4,
             "G_IM_SIZ_4b_LOAD_BLOCK": 2, "G_IM_SIZ_8b_LOAD_BLOCK": 2, "G_IM_SIZ_16b_LOAD_BLOCK": 2,
             "G_IM_SIZ_32b_LOAD_BLOCK": 4}
EXT_FLAGS = ("G_PACKED_NORMALS_EXT", "G_LIGHT_MAP_EXT", "G_LIGHTING_ENGINE_EXT", "G_CULL_INVERT_EXT",
             "G_FRESNEL_COLOR_EXT", "G_FRESNEL_ALPHA_EXT")
MAPPED = ("gsSPCopyLightEXT",)  # n64/port.h's


def split_args(s):
    """Top-level comma-separated arguments of s."""
    args, depth, cur = [], 0, ""
    for ch in s:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == "," and depth == 0:
            args.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        args.append(cur.strip())
    return args


def combiner_modes():
    """G_CC_* name -> its 8 arguments."""
    modes = {}
    for m in re.finditer(r"#define\s+(G_CC_\w+)\s+([^\n]+)", open(GBI).read()):
        args = split_args(m.group(2).split("/*")[0])
        if len(args) == 8:
            modes[m.group(1)] = args
    return modes


def num(s):
    s = re.sub(r"\b(\d+)[uUlL]+\b", r"\1", s)
    try:
        return eval(s, {})
    except Exception:
        return None


def display_lists(text):
    """(name, entries) for each Gfx array: entries are (macro, args) with their line numbers."""
    for m in re.finditer(r"\bGfx\s+(\w+)\s*\[\s*\w*\s*\]\s*=\s*\{", text):
        start = m.end()
        end = text.find("\n};", start)
        if end < 0:
            continue
        body = re.sub(r"/\*.*?\*/|//[^\n]*", "", text[start:end], flags=re.S)
        body = "\n".join(l for l in body.split("\n") if not l.strip().startswith("#"))
        line0 = text.count("\n", 0, start) + 1
        entries, offset = [], 0
        for e in split_args(body):
            offset = body.find(e, offset)
            line = line0 + body.count("\n", 0, offset)
            mm = re.match(r"(\w+)\s*\((.*)\)\s*$", e, re.S)
            if mm:
                entries.append((line, mm.group(1), split_args(mm.group(2))))
        yield m.group(1), entries


def check(path, modes, out):
    text = open(path, errors="replace").read()
    for name, entries in display_lists(text):
        cycles = None  # inherited
        load_tmem, load_siz = 0, None
        for line, macro, args in entries:
            where = f"{path}:{line}: {name}"

            def report(kind, what):
                out.append(f"{kind:8} {where}: {what}")

            if macro == "gsDPSetCycleType":
                cycles = 2 if "2CYCLE" in args[0] else 1 if "1CYCLE" in args[0] else cycles
            elif macro in ("gsDPSetCombineMode", "gsDPSetCombineLERP"):
                first = (modes.get(args[0]) if macro == "gsDPSetCombineMode" else args[:8]) or []
                if cycles != 2 and any(a in ("TEXEL1", "TEXEL1_ALPHA") for a in first):
                    report("texel1", f"{macro}({', '.join(args)})" + (" (cycle inherited)" if cycles is None else ""))
            elif macro == "gsSPVertex" and len(args) == 3:
                n, v0 = num(args[1]), num(args[2])
                if n is not None and v0 is not None and v0 + n > 16:
                    report("vertices", f"gsSPVertex loads {n} at {v0}")
            elif macro in ("gsSP1Triangle", "gsSP2Triangles", "gsSP1Quadrangle"):
                vs = [num(a) for i, a in enumerate(args) if not (macro == "gsSP2Triangles" and i in (3, 7))
                      and not (macro != "gsSP2Triangles" and i == len(args) - 1)]
                if any(v is not None and v > 15 for v in vs):
                    report("vertices", f"{macro}({', '.join(args)})")
            elif macro == "gsDPSetTile" and len(args) == 12 and args[4] in ("G_TX_LOADTILE", "7"):
                load_tmem, load_siz = num(args[3]) or 0, args[1]
            elif macro == "gsDPLoadBlock" and len(args) == 5:
                lrs = num(args[3])
                if lrs is not None and lrs + 1 > 2048:
                    report("tmem", f"gsDPLoadBlock of {lrs + 1} texels")
                if lrs is not None and load_siz in SIZ_BYTES and load_tmem * 8 + (lrs + 1) * SIZ_BYTES[load_siz] > 4096:
                    report("tmem", f"gsDPLoadBlock of {(lrs + 1) * SIZ_BYTES[load_siz]:.0f} bytes at tmem {load_tmem * 8}")
            elif macro in ("gsDPLoadTextureBlock", "gsDPLoadTextureBlock_4b"):
                fmt = args[1]
                siz = "G_IM_SIZ_4b" if macro.endswith("_4b") else args[2]
                w, h = (num(args[2]), num(args[3])) if macro.endswith("_4b") else (num(args[3]), num(args[4]))
                if w and h and siz in SIZ_BYTES:
                    size = w * h * SIZ_BYTES[siz]
                    limit = 2048 if fmt == "G_IM_FMT_CI" else 4096
                    if size > limit:
                        report("tmem", f"{macro} of {w}x{h} {siz[9:]} ({size:.0f} bytes)")
            if (macro.endswith("EXT") or "_EXT_" in macro) and macro not in MAPPED:
                report("ext", macro)
            if macro in ("gsSPSetGeometryMode", "gsSPGeometryMode", "gsSPLoadGeometryMode"):
                setting = args[-1] if macro == "gsSPGeometryMode" else " ".join(args)
                for flag in EXT_FLAGS:
                    if flag in setting:
                        report("ext", f"{macro} sets {flag}")
                if "G_CULL_BOTH" in setting:
                    report("cull", f"{macro} sets G_CULL_BOTH")


def main():
    modes = combiner_modes()
    out = []
    for path in sys.argv[1:]:
        check(path, modes, out)
    print("\n".join(out))
    kinds = {}
    for o in out:
        kinds[o.split()[0]] = kinds.get(o.split()[0], 0) + 1
    print(f"{len(out)} findings: " + ", ".join(f"{n} {k}" for k, n in sorted(kinds.items())), file=sys.stderr)


main()
