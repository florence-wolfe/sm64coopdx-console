#!/usr/bin/env python3
"""model_cost.py GEO_LAYOUT FILE... [--case NAME=N ...] [--most]

What one frame of a model draws, from its C source (geo layouts and display lists, as an actor's geo.inc.c and
model.inc.c, or n64/tools/dynos_to_c.py's): the geo layout GEO_LAYOUT walked as the game walks it, each switch
taking its case 0 (a moving, capped Mario with his eyes open, as the game's switch functions choose it) unless
--case gives the switch function another (with --most, the case drawing the most triangles), and a
level-of-detail node only if it draws up close; then the display
lists it draws, with those they call. Prints its triangles, its vertex loads and the vertices they load (the
RSP's work: it transforms and lights each vertex loaded, and sets up each triangle), and every display list
the files have (all of which are in memory), for comparing characters."""
import re
import sys

ARRAY = re.compile(r"(?:static\s+)?(?:const\s+)?(GeoLayout|Gfx)\s+(\w+)\[\]\s*=\s*\{(.*?)\n\};", re.S)
CALL = re.compile(r"(\w+)\s*\((.*)\)\s*$", re.S)


def items(body):
    """body's top-level comma-separated macro calls, as (name, [arguments])."""
    body = re.sub(r"//[^\n]*|/\*.*?\*/", "", body, flags=re.S)
    out, depth, start = [], 0, 0
    for i, ch in enumerate(body + ","):
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        elif ch == "," and depth == 0:
            text = body[start:i].strip()
            start = i + 1
            m = CALL.match(text)
            if m:
                out.append((m.group(1), split(m.group(2))))
    return out


def split(args):
    out, depth, start = [], 0, 0
    for i, ch in enumerate(args + ","):
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        elif ch == "," and depth == 0:
            out.append(args[start:i].strip())
            start = i + 1
    return [a for a in out if a]


def target(arg):
    """The array an argument names (a vertex array plus an offset, a cast, &)."""
    m = re.match(r"\(?\s*(?:\([^)]*\)\s*)?&?\s*(\w+)", arg)
    return m.group(1) if m else None


def console_side(text):
    """text with its preprocessor lines out, keeping what the console builds: TARGET_N64's side of #ifdef
    TARGET_N64 and #ifndef TARGET_N64, an #if's first branch, other names undefined."""
    out, keep = [], [True]
    for line in text.splitlines():
        m = re.match(r"\s*#\s*(ifdef|ifndef|if|else|elif|endif)\b\s*(\w*)", line)
        if not m:
            if all(keep) and not re.match(r"\s*#", line):
                out.append(line)
            continue
        kind, name = m.groups()
        if kind in ("ifdef", "ifndef"):
            keep.append((name == "TARGET_N64") == (kind == "ifdef"))
        elif kind == "if":
            keep.append(True)
        elif kind in ("else", "elif"):
            keep[-1] = not keep[-1]
        else:
            keep.pop()
    return "\n".join(out)


class Files:
    def __init__(self, paths=(), texts=()):
        self.geos, self.dls = {}, {}
        for text in [open(path).read() for path in paths] + list(texts):
            for kind, name, body in ARRAY.findall(console_side(text)):
                (self.geos if kind == "GeoLayout" else self.dls)[name] = items(body)

    def geo_children(self, name, cases):
        """The nodes geo layout name makes, as a tree: [(macro, arguments, children)]."""
        root = []
        stack = [root]
        def run(name):
            for macro, args in self.geos[name]:
                if macro == "GEO_OPEN_NODE":
                    if not stack[-1]:
                        sys.exit(f"{name}: a node opened with no node before it")
                    stack.append(stack[-1][-1][2])
                elif macro == "GEO_CLOSE_NODE":
                    stack.pop()
                elif macro in ("GEO_END", "GEO_RETURN"):
                    return True
                elif macro == "GEO_BRANCH_AND_LINK":
                    run(args[0])
                elif macro == "GEO_BRANCH":
                    run(args[1])
                    if args[0].strip() == "0":
                        return True
                else:
                    stack[-1].append((macro, args, []))
            return True
        run(name)
        return root

    def draw(self, name, cases, out, most=False):
        """The display lists a frame of geo layout name draws, appended to out."""
        def heaviest(children):
            def tris(child):
                dls = []
                walk_into(dls, [child])
                return sum(self.cost(d)[0] for d in dls)
            return max(range(len(children)), key=lambda i: tris(children[i]))
        def walk_into(dls, nodes):
            saved = out[:]
            out.clear()
            walk(nodes)
            dls += out
            out[:] = saved
        def walk(nodes):
            for macro, args, children in nodes:
                dl = None
                if macro in ("GEO_DISPLAY_LIST", "GEO_ANIMATED_PART", "GEO_BONE", "GEO_BONE_WITH_SCALE") or \
                        macro.endswith("_WITH_DL") or macro.endswith("_AND_DL"):
                    dl = target(args[-1])
                if dl and dl != "NULL":
                    out.append(dl)
                if macro == "GEO_SWITCH_CASE":
                    case = cases.get(args[1].strip(), heaviest(children) if most and children else 0)
                    if case < len(children):
                        walk([children[case]])
                elif macro == "GEO_RENDER_RANGE":
                    if int(args[0], 0) <= 0 <= int(args[1], 0):
                        walk(children)
                else:
                    walk(children)
        walk(self.geo_children(name, cases))

    def cost(self, dl, seen=None):
        """(triangles, vertex loads, vertices loaded) of a display list and those it calls."""
        tris = loads = verts = 0
        for macro, args in self.dls.get(dl, []):
            if macro == "gsSP1Triangle":
                tris += 1
            elif macro == "gsSP2Triangles":
                tris += 2
            elif macro == "gsSPVertex":
                loads += 1
                verts += int(args[1], 0)
            elif macro in ("gsSPDisplayList", "gsSPBranchList") and target(args[0]) in self.dls:
                t, l, v = self.cost(target(args[0]))
                tris, loads, verts = tris + t, loads + l, verts + v
                if macro == "gsSPBranchList":
                    break
        return tris, loads, verts


def main():
    args = sys.argv[1:]
    cases, most = {}, "--most" in args
    if most:
        args.remove("--most")
    while "--case" in args:
        i = args.index("--case")
        fn, n = args[i + 1].split("=")
        cases[fn] = int(n)
        del args[i:i + 2]
    if len(args) < 2:
        sys.exit(__doc__)
    geo, files = args[0], Files(args[1:])
    if geo not in files.geos:
        sys.exit(f"no geo layout {geo} in {', '.join(args[1:])}")
    drawn = []
    files.draw(geo, cases, drawn, most)
    tris = loads = verts = 0
    for dl in drawn:
        t, l, v = files.cost(dl)
        tris, loads, verts = tris + t, loads + l, verts + v
    every = sum({"gsSP1Triangle": 1, "gsSP2Triangles": 2}.get(m, 0) for dl in files.dls.values() for m, _ in dl)
    print(f"{geo}: a frame draws {tris} triangles, {loads} vertex loads of {verts} vertices "
          f"({len(drawn)} display lists); the files have {every} triangles in all")


if __name__ == "__main__":
    main()
