#!/usr/bin/env python3
"""make.py: the texture test's textures/*.tex, actors/*.bin and *.col, as DynOS writes them: nodes, each a type, a name and
what it has, little-endian (netplay/app/src/convert/dynos.rs reads them)."""
import pathlib
import struct
import zlib

here = pathlib.Path(__file__).parent / "textures"
actors = here.parent / "actors"


def png(w, h, pixel):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + b"".join(bytes(pixel(x, y)) for x in range(w)) for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def tex(name, w, h, pixel):
    data = png(w, h, pixel)
    (here / f"{name}.tex").write_bytes(bytes([2, len(name)]) + name.encode() + struct.pack("<I", len(data)) + data)


# four corners of a color each, a white frame, a texel wide, and a clear hole
def corners(x, y, n=64):
    if x in (0, n - 1) or y in (0, n - 1):
        return 255, 255, 255, 255
    if 28 <= x < 36 and 28 <= y < 36:
        return 0, 0, 0, 0
    return [(255, 0, 0, 255), (0, 255, 0, 255), (0, 0, 255, 255), (255, 255, 0, 255)][(y >= n // 2) * 2 + (x >= n // 2)]


tex("test_corners", 64, 64, corners)
tex("test_big", 256, 256, lambda x, y: (x // 16 * 16, y // 16 * 16, 128, 255))
tex("test_circle", 64, 64, lambda x, y: (255, 255, 255, max(0, min(255, int((30 - ((x - 31.5) ** 2 + (y - 31.5) ** 2) ** 0.5) * 64)))))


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
        else:
            out += b"PNTR" + bytes([len(w)]) + w.encode() + struct.pack("<I", 0)
    return out


# a platform 400 units a side and 100 high, each face a color of its own (its vertices' colors), and its collision
S, H = 200, 100
corners8 = [(x, y, z) for y in (0, H) for x in (-S, S) for z in (-S, S)]
faces = [((4, 5, 7, 6), (255, 160, 0)), ((0, 2, 3, 1), (90, 60, 0)), ((0, 1, 5, 4), (200, 0, 0)), ((3, 2, 6, 7), (0, 200, 0)),
         ((1, 3, 7, 5), (0, 0, 220)), ((2, 0, 4, 6), (200, 0, 200))]
vertices = b"".join(struct.pack("<hhhhhhBBBB", *corners8[c], 0, 0, 0, *color, 255) for face, color in faces for c in face)
triangles = [(4 * f + a, 4 * f + b, 4 * f + c) for f in range(6) for a, b, c in ((0, 1, 2), (0, 2, 3))]
G_LIGHTING, G_SHADE_ONLY = 0x20000, (0xFCFFFFFF, 0xFFFE793C)
platform = [0xE7000000, 0, *G_SHADE_ONLY, 0xD9000000 | (0xFFFFFF & ~G_LIGHTING), 0, 0x01000000 | 24 << 12 | 24 << 1, "platform_vtx"]
for a, b, c in triangles:
    platform += [0x05000000 | 2 * a << 16 | 2 * b << 8 | 2 * c, 0]
platform += [0xE7000000, 0, 0xD9FFFFFF, G_LIGHTING, 0xDF000000, 0]
geo = [0x20 | 600 << 16, 0x04, 0x15 | 1 << 8, "platform_dl", 0x05, 0x01]
actors.mkdir(exist_ok=True)
(actors / "test_platform_geo.bin").write_bytes(
    node(3, "platform_vtx", struct.pack("<I", 24) + vertices)
    + node(4, "platform_dl", struct.pack("<I", len(platform) // 2) + words(platform))
    + node(5, "test_platform_geo", struct.pack("<I", len(geo)) + words(geo)))
solid = [0x40, 8, *(v for c in corners8 for v in c), 0, 12]
for face, _ in faces:
    solid += [face[0], face[1], face[2], face[0], face[2], face[3]]
solid += [0x41, 0x42]
(actors / "test_platform_collision.col").write_bytes(node(11, "another_name", struct.pack(f"<I{len(solid)}h", len(solid), *solid)))

# a sign, two panels side by side: its material, which main.lua changes, as fast64 has one (its texture 16x16, its image the
# sixth command, after one that's two on the console, the switch to two cycles), and its triangles, which main.lua scrolls
panels = [(-200, 0, 0, 0), (-10, 0, 1024, 0), (-10, 200, 1024, 1024), (-200, 200, 0, 1024),
          (10, 0, 9000, -9000), (200, 0, 10000, -9000), (200, 200, 10000, -8000), (10, 200, 9000, -8000)]
panels = b"".join(struct.pack("<hhhhhhBBBB", x, y, 0, 0, s, t, 255, 255, 255, 255) for x, y, s, t in panels)
material = [0xE7000000, 0, 0xFCFFFFFF, 0xFFFCF238, 0xE3000A01, 0x00100000, 0xD7000002, 0xFFFFFFFF, 0xE8000000, 0,
            0xFD100000, "sign_placeholder", 0xF5100000, 0x07000000, 0xF3000000, 0x070FF200, 0xF5100800, 0x00010040,
            0xF2000000, 0x0003C03C, 0xDF000000, 0]
sign = [0xD9000000 | (0xFFFFFF & ~(G_LIGHTING | 0x600)), 0, 0x01000000 | 8 << 12 | 8 << 1, "sign_vtx"]
for a, b, c in ((0, 1, 2), (0, 2, 3), (4, 5, 6), (4, 6, 7)):
    sign += [0x05000000 | 2 * a << 16 | 2 * b << 8 | 2 * c, 0]
sign += [0xDF000000, 0]
revert = [0xE7000000, 0, 0xE3000A01, 0, 0xD7000000, 0, 0xD9FFFFFF, G_LIGHTING | 0x400, 0xDF000000, 0]
geo = [0x20 | 600 << 16, 0x04, 0x23, "lua:test_sign_geo", 0x15 | 1 << 8, "mat_test_sign", 0x15 | 1 << 8, "test_sign_tri",
       0x15 | 1 << 8, "sign_revert", 0x05, 0x01]
placeholder = png(16, 16, lambda x, y: (255, 0, 255, 255) if (x // 4 + y // 4) % 2 else (0, 0, 0, 255))
lists = ((material, "mat_test_sign"), (sign, "test_sign_tri"), (revert, "sign_revert"))
(actors / "test_sign_geo.bin").write_bytes(
    node(2, "sign_placeholder", struct.pack("<I", len(placeholder)) + placeholder)
    + node(3, "sign_vtx", struct.pack("<I", 8) + panels)
    + b"".join(node(4, name, struct.pack("<I", len(dl) // 2) + words(dl)) for dl, name in lists)
    + node(5, "test_sign_geo", struct.pack("<I", len(geo)) + words(geo)))

# a flag, two panels of a color each, the second hung on the first's end: the parts of the animation main.lua gives it
flag = b"".join(struct.pack("<hhhhhhBBBB", x, y, 0, 0, 0, 0, *color, 255)
                for color in ((255, 0, 0), (255, 255, 0)) for x, y in ((0, 0), (150, 0), (150, 150), (0, 150)))
halves = []
for first in (0, 4):
    dl = [0xE7000000, 0, *G_SHADE_ONLY, 0xD9000000 | (0xFFFFFF & ~(G_LIGHTING | 0x600)), 0, 0x01000000 | 8 << 12 | 8 << 1, "flag_vtx"]
    for a, b, c in ((first, first + 1, first + 2), (first, first + 2, first + 3)):
        dl += [0x05000000 | 2 * a << 16 | 2 * b << 8 | 2 * c, 0]
    halves.append(dl + [0xE7000000, 0, 0xD9FFFFFF, G_LIGHTING | 0x400, 0xDF000000, 0])
geo = [0x20 | 600 << 16, 0x04, 0x13 | 1 << 8, 0, "flag_near", 0x04, 0x13 | 1 << 8 | 150 << 16, 0, "flag_far", 0x05, 0x05, 0x01]
(actors / "test_flag_geo.bin").write_bytes(
    node(3, "flag_vtx", struct.pack("<I", 8) + flag)
    + b"".join(node(4, name, struct.pack("<I", len(dl) // 2) + words(dl)) for dl, name in zip(halves, ("flag_near", "flag_far")))
    + node(5, "test_flag_geo", struct.pack("<I", len(geo)) + words(geo)))
