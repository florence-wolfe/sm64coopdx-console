#!/usr/bin/env python3
"""make.py: the texture test's textures/*.tex, as DynOS writes them (a node of type 2: its name, its PNG's size, its PNG)."""
import pathlib
import struct
import zlib

here = pathlib.Path(__file__).parent / "textures"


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
