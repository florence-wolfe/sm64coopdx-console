#!/usr/bin/env python3
"""make.py: the moves tests' actors/*.bin, as DynOS writes them (textures/make.py's nodes; netplay/app/src/convert/dynos.rs reads
them): a hopper, whose mod's Lua picks what it's drawn as, a plain character, and a ring; and moves2's, a dropper and a drop."""
import pathlib
import re
import struct

here = pathlib.Path(__file__).parent
G_LIGHTING = 0x20000
# the game's functions, by their places in DynOS's list of them
functions = (here.parents[3] / "data" / "dynos_mgr_builtin.cpp").read_text().split("sDynosBuiltinFuncs[] = {")[1].split("\n};")[0]
functions = re.findall(r'(?:define_builtin_function\(|{ \.name = ")(\w+)', functions)


def node(kind, name, data):
    return bytes([kind, len(name)]) + name.encode() + data


def words(items):
    """A display list's or geo layout's words, each a number or a name it points to."""
    out = b""
    for w in items:
        if isinstance(w, int):
            out += struct.pack("<I", w)
        elif w.startswith("lua:"):
            out += b"LUAV" + bytes([len(w) - 4]) + w[4:].encode()
        elif w.startswith("game:"):
            out += b"FUNC" + struct.pack("<i", functions.index(w[5:]))
        else:
            out += b"PNTR" + bytes([len(w)]) + w.encode() + struct.pack("<I", 0)
    return out


def box(name, width, low, high, color, parts=()):
    """A box standing on `low`, a shade darker on each side: its vertices and its display list, which also sets the colors that the
    player has for `parts` (gsSPCopyPlayerPartToColor), though it shows none of them."""
    corners = [(x, y, z) for y in (low, high) for x in (-width, width) for z in (-width, width)]
    faces = ((4, 5, 7, 6), (0, 2, 3, 1), (0, 1, 5, 4), (3, 2, 6, 7), (1, 3, 7, 5), (2, 0, 4, 6))
    vertices = b"".join(struct.pack("<hhhhhhBBBB", *corners[c], 0, 0, 0, *(v * (10 - f) // 10 for v in color), 255) for f, face in enumerate(faces) for c in face)
    dl = [w for part in parts for w in (0xD3000000, 2 * (part + 1) + 1)] + [0xE7000000, 0, 0xFCFFFFFF, 0xFFFE793C, 0xD9000000 | (0xFFFFFF & ~G_LIGHTING), 0, 0x01000000 | 24 << 12 | 24 << 1, name + "_vtx"]
    for a, b, c in ((4 * f + a, 4 * f + b, 4 * f + c) for f in range(6) for a, b, c in ((0, 1, 2), (0, 2, 3))):
        dl += [0x05000000 | 2 * a << 16 | 2 * b << 8 | 2 * c, 0]
    dl += [0xE7000000, 0, 0xD9FFFFFF, G_LIGHTING, 0xDF000000, 0]
    return (node(3, name + "_vtx", struct.pack("<I", 24) + vertices), node(4, name, struct.pack("<I", len(dl) // 2) + words(dl)))


def model(name, boxes, geo, mod="moves"):
    made = [box(*b) for b in boxes]
    (here.parent / mod / "actors").mkdir(exist_ok=True)
    (here.parent / mod / "actors" / f"{name}.bin").write_bytes(b"".join(v for v, _ in made) + b"".join(d for _, d in made)
                                                               + node(5, name, struct.pack("<I", len(geo)) + words(geo)))


OPEN, CLOSE, START, END = 0x04, 0x05, 0x0B, 0x01
def draw(name, layer=1):
    return [0x15 | layer << 8, name]
def switch(function, cases):
    return [0x0E, "lua:" + function, OPEN, *(w for c in cases for w in c), CLOSE]
def scaled(by, inside):
    return [0x1D, int(by * 0x10000), OPEN, *inside, CLOSE]
COLORS = [0x18 | 1 << 16, "game:geo_mario_set_player_colors"]  # for the opaque layer


# its body, or a ball, or one with a face of its own that Lua picks too, and turns
turned = [0x18, "lua:test_hopper_turn", 0x10, 0, 0, 0, OPEN, *draw("hopper_nose"), CLOSE]
faced = [START, OPEN, *draw("hopper_body"), *switch("test_hopper_face", [draw("hopper_smile"), draw("hopper_frown")]), *turned, CLOSE]
model("test_hopper_geo", [("hopper_body", 40, 0, 120, (0, 120, 255), [0]), ("hopper_ball", 60, 0, 90, (255, 60, 0)), ("hopper_smile", 20, 120, 160, (0, 255, 0)),
                          ("hopper_frown", 20, 120, 160, (255, 0, 0)), ("hopper_nose", 10, 160, 200, (255, 255, 0))],
      [START, OPEN, *COLORS, *scaled(1, [0x13 | 1 << 8, 0, "hopper_body", OPEN,
                                *switch("test_hopper_shape", [draw("hopper_smile"), scaled(0.5, draw("hopper_ball")), faced]), CLOSE]), CLOSE, END])
model("test_plain_geo", [("plain_body", 50, 0, 150, (160, 160, 160))], [START, OPEN, 0x13 | 1 << 8, 0, "plain_body", CLOSE, END])
model("test_ring_geo", [("ring", 30, 0, 60, (255, 255, 0))], [START, OPEN, *draw("ring"), CLOSE, END])
# (more colors than the hopper has, the last in a layer they aren't set for: beside a hopper it was the hopper's colors that were read there, past
# their end, and a console hung)
model("test_dropper_geo", [("dropper_body", 45, 0, 140, (200, 0, 200), [0, 1, 2]), ("dropper_badge", 46, 60, 100, (255, 200, 255), [2])],
      [START, OPEN, *COLORS, 0x13 | 1 << 8, 0, "dropper_body", OPEN, *draw("dropper_badge", 2), CLOSE, CLOSE, END], "moves2")
model("test_drop_geo", [("drop", 25, 0, 50, (0, 255, 255))], [START, OPEN, *draw("drop"), CLOSE, END], "moves2")
