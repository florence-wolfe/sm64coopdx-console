#!/usr/bin/env python3
"""characters.py: the characters the console loads into its character pool as players pick them
(n64/src/characters.c), built in (n64/Makefile):

    characters.py ids MANIFEST                      the pack characters' ids (their models' names)
    characters.py header MANIFEST OUT.h             N64_PACK_CHARACTERS, their count (written if it changes)
    characters.py convert MANIFEST PACK ID OUTDIR VERTEX_BUFFER
                                                    a pack character's models as C (n64/tools/dynos_to_c.py):
                                                    OUTDIR/ID/character.c, which includes them
    characters.py provide OBJ BASE OUT.ld           a linker script giving each symbol OBJ needs a placeholder
                                                    address from BASE (those another ELF doesn't have: the game's)
    characters.py block A.bin B.bin A.ld A.syms OUT.blk OUT.json
                                                    a character linked twice, at 0 (A) and at 0x01000000 (B),
                                                    as a block the game can put anywhere: its data, the places
                                                    of its pointers into itself and of those to the game's
                                                    symbols (imports)
    characters.py pack BUILTIN MANIFEST PACK BUILD OUT.bin OUT.c
                                                    every character's block in one ROM segment, and the table
                                                    the game reads it by (OUT.c), with the pack characters'
                                                    icons (PACK/textures/ICON.png)

A manifest (n64/characters/*.json) lists a pack's characters as its Lua gives them to Character Select: each
one's name, the coopdx character it plays as ("base": its sounds and animations), its model and caps (DynOS's
names, the pack's actors/NAME.bin), its life icon (the pack's textures/NAME.png, 16x16) and its first palette;
"omit": why, for one left out. The built-in one (n64/characters/coopdx.json) lists
coopdx's own characters but Mario, whose models are C sources of the game's."""
import json
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

PARTS = ["PANTS", "SHIRT", "GLOVES", "SHOES", "HAIR", "SKIN", "CAP", "EMBLEM"]
B_BASE = 0x01000000          # the second link's address
IMPORT_A, IMPORT_B = 0xF0000000, 0xF8000000  # the game's symbols' placeholders in each link


def manifest(path):
    """A manifest's characters, but those it omits ("omit": why: one the console can't draw yet)."""
    return [c for c in json.load(open(path))["characters"] if "omit" not in c] if path else []


def char_id(c):
    return c["model"][:-len("_geo")] if c["model"].endswith("_geo") else c["model"]


def write_if_changed(path, text):
    if not os.path.exists(path) or open(path).read() != text:
        open(path, "w").write(text)


def cmd_ids(path):
    print(" ".join(char_id(c) for c in manifest(path)))


def cmd_header(path, out):
    write_if_changed(out, "/* n64/tools/characters.py: the characters built in from a pack (n64/Makefile's "
                          "N64_CHARACTERS) */\n#define N64_PACK_CHARACTERS %d\n" % len(manifest(path)))


def cmd_convert(path, pack, cid, outdir, vertex_buffer):
    import dynos_to_c
    c = next(c for c in manifest(path) if char_id(c) == cid)
    names = [c["model"]] + [c["caps"][k] for k in ("normal", "metal", "wing", "metalWing")]
    bins = [os.path.join(pack, "actors", n + ".bin") for n in dict.fromkeys(names)]
    out = os.path.join(outdir, cid)
    conv = dynos_to_c.Converter(bins, int(vertex_buffer))
    conv.sources = [os.path.basename(b) for b in bins]
    conv.write(out)
    issues = {k: sorted(v) for k, v in conv.issues.items()}
    json.dump({"lua": conv.lua_usage, "issues": issues}, open(os.path.join(out, "report.json"), "w"), indent=1)
    lua = "".join(f"Gfx *{f}(s32 callContext, struct GraphNode *node, void *context);\n" for f in sorted(conv.lua_usage))
    write_if_changed(os.path.join(out, "character.c"),
                     f"/* {c['name']}, from {', '.join(conv.sources)} (n64/tools/characters.py) */\n"
                     "#include <ultra64.h>\n#include \"sm64.h\"\n#include \"geo_commands.h\"\n"
                     "#include \"make_const_nonconst.h\"\n#include \"game/mario_misc.h\"\n"
                     "#include \"game/rendering_graph_node.h\"\n" + lua +
                     "#include \"model.rdp.inc.c\"\n#include \"geo.inc.c\"\n")


def cmd_provide(obj, base, out):
    """Every symbol obj needs, PROVIDEd at a placeholder (the link's other ELFs, given with --just-symbols, define
    theirs): the game's functions, which a character reaches through the game's table (n64/src/characters.c)."""
    nm = subprocess.run(["mips-linux-gnu-nm", "-u", obj], capture_output=True, text=True, check=True).stdout
    names = sorted({line.split()[-1] for line in nm.splitlines() if line.strip()})
    base = int(base, 0)
    write_if_changed(out, "".join(f"PROVIDE({n} = 0x{base + 4 * i:08X});\n" for i, n in enumerate(names)))


def cmd_block(a_bin, b_bin, a_ld, a_syms, out_blk, out_json):
    a, b = open(a_bin, "rb").read(), open(b_bin, "rb").read()
    if len(a) != len(b) or len(a) % 4:
        sys.exit(f"{a_bin}, {b_bin}: {len(a)} and {len(b)} bytes")
    provided = [line.split()[0][len("PROVIDE("):] for line in open(a_ld)]
    relocs, imports, used = [], [], {}
    for off in range(0, len(a), 4):
        wa, wb = struct.unpack_from(">I", a, off)[0], struct.unpack_from(">I", b, off)[0]
        if wa == wb:
            continue
        if (wb - wa) & 0xFFFFFFFF == B_BASE and wa <= len(a):  # into itself
            relocs.append(off)
        elif wb - wa == IMPORT_B - IMPORT_A and wa >= IMPORT_A and (wa - IMPORT_A) % 4 == 0 \
                and (wa - IMPORT_A) // 4 < len(provided):
            name = provided[(wa - IMPORT_A) // 4]
            imports.append((off, name))
            used[name] = True
        else:
            sys.exit(f"{a_bin}: word {off:#x} is {wa:#x} linked at 0 and {wb:#x} at {B_BASE:#x}")
    syms = {}
    for line in open(a_syms):
        f = line.split()
        if len(f) == 3 and f[1] in "DdRrBbSsGgVv":
            syms[f[2]] = int(f[0], 16)
    open(out_blk, "wb").write(a)
    json.dump({"size": len(a), "relocs": relocs, "imports": imports, "symbols": syms}, open(out_json, "w"))


def cmd_pack(builtin, path, pack, build, out_bin, out_c):
    import dynos_to_c
    entries = []
    for c in manifest(builtin):
        entries.append((c, c["id"], c["character"], c["base"], c["geos"], c.get("capEnemy", [None, None]), None))
    for i, c in enumerate(manifest(path)):
        geos = [c["model"]] + [c["caps"][k] for k in ("normal", "metal", "wing", "metalWing")]
        entries.append((c, char_id(c), f"CT_N64_PACK + {i}", c["base"], geos, [None, None], c["palette"]))
    imports = {}
    blob, rows, lua, icons = bytearray(), [], {}, []
    for c, cid, character, base, geos, cap_enemy, palette in entries:
        info = json.load(open(os.path.join(build, cid, "character.json")))
        report = os.path.join(build, cid, "report.json")
        if os.path.exists(report):
            lua.update(json.load(open(report))["lua"])
        data = open(os.path.join(build, cid, "character.blk"), "rb").read()
        offset = len(blob)
        blob += data
        blob += b"".join(struct.pack(">I", r) for r in info["relocs"])
        for off, name in info["imports"]:
            index = imports.setdefault(name, len(imports))
            blob += struct.pack(">IHH", off, index, 0)
        blob += bytes(-len(blob) % 16)
        def sym(name, optional=False):
            if name is None or (optional and name not in info["symbols"]):
                return "0"
            if name not in info["symbols"]:
                sys.exit(f"{cid}: no {name}")
            return f"0x{info['symbols'][name]:X}"
        pal = "{ " + ", ".join(f"0x{int(palette[p], 16):06X}" for p in PARTS) + " }" if palette else "{ 0 }"
        icon = "NULL"
        if "icon" in c:  # in the game's RAM, as the player list shows other players' (RGBA16, as the HUD draws it)
            w, h, px = dynos_to_c.png_decode(open(os.path.join(pack, "textures", c["icon"] + ".png"), "rb").read())
            if (w, h) != (16, 16):
                sys.exit(f"{c['icon']}.png is {w}x{h}, not 16x16")
            icon = f"n64_icon_{len(icons)}"
            icons.append(f"ALIGNED8 static const u8 {icon}[] = {{ " +
                          ", ".join(f"0x{b:02X}" for b in dynos_to_c.encode(0, 2, px)) + " };\n")
        rows.append(f'    {{ "{c["name"]}", {character}, {base}, 0x{offset:X}, 0x{len(data):X}, {len(info["relocs"])}, '
                    f'{len(info["imports"])}, {{ {", ".join(sym(g) for g in geos)} }}, '
                    f'{{ {", ".join(sym(g) for g in cap_enemy)} }}, {sym("n64_color_sites", True)}, {bool(palette):d}, '
                    f'{pal}, {icon} }},\n')
    open(out_bin, "wb").write(bytes(blob))
    stubs = "".join(
        f"__attribute__((weak)) Gfx *{f}(s32 callContext, struct GraphNode *node, UNUSED void *context) {{\n" +
        ("    if (callContext == GEO_CONTEXT_RENDER) { ((struct GraphNodeSwitchCase *) node)->selectedCase = 0; }\n"
         if use == "switch" else "") + "    return NULL;\n}\n"
        for f, use in sorted(lua.items()))
    # by the assembler's names, which can't clash with the game's declarations of them
    decls = "".join(f"extern u8 n64_import_{i}[] __asm__(\"{n}\");\n" for n, i in imports.items())
    write_if_changed(out_c,
        "/* The characters the console loads as players pick them (n64/tools/characters.py, n64/src/characters.c):\n"
        " * each one's place in the characters' ROM segment, and the game's symbols they use. */\n"
        "#include <ultra64.h>\n#include \"sm64.h\"\n#include \"engine/graph_node.h\"\n"
        "#include \"game/characters.h\"\n#include \"n64/src/characters.h\"\n\n"
        "/* A pack's Lua geo functions, until the game has them in C: a switch's case 0. */\n" + stubs + "\n" + decls +
        "\n" + "".join(icons) +
        f"\nvoid *const gN64CharacterImports[] = {{\n" + "".join(f"    n64_import_{i},\n" for i in imports.values()) +
        "};\n\n"
        f"const struct N64CharacterAsset gN64CharacterAssets[] = {{\n" + "".join(rows) + "};\n"
        f"const u32 gN64CharacterAssetCount = {len(rows)};\n")


if __name__ == "__main__":
    commands = {"ids": cmd_ids, "header": cmd_header, "convert": cmd_convert, "provide": cmd_provide,
                "block": cmd_block, "pack": cmd_pack}
    if len(sys.argv) < 2 or sys.argv[1] not in commands:
        sys.exit(__doc__)
    commands[sys.argv[1]](*sys.argv[2:])
