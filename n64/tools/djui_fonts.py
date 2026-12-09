#!/usr/bin/env python3
"""djui_fonts.py PNG ROWS OUT: one of DJUI's font atlases (textures/custom_font/*.rgba32.png, white glyphs
on transparency) as the console draws it (n64/src/djui_gfx.c): its first ROWS rows (the first 48 are the
ASCII glyphs, all the console draws), each texel its alpha as a 4-bit intensity, two to a byte, as a C
list of bytes. An 8-bit RGBA or palette PNG (with its transparency chunk), read with the
standard library."""
import struct
import sys
import zlib


def read_png(path):
    """The width, and each row's alphas."""
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"{path}: not a PNG")
    at, idat, width, height, color, palette_alpha = 8, b"", 0, 0, 0, b""
    while at < len(data):
        length, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + length]
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or color not in (3, 6) or interlace:
                sys.exit(f"{path}: not 8-bit RGBA or palette, uninterlaced")
        elif kind == b"tRNS":
            palette_alpha = body
        elif kind == b"IDAT":
            idat += body
        at += 12 + length
    raw = zlib.decompress(idat)
    bpp = 4 if color == 6 else 1
    stride = width * bpp
    rows, prev = [], bytearray(stride)
    for y in range(height):
        filt = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if filt == 1:
                line[x] = (line[x] + a) & 0xFF
            elif filt == 2:
                line[x] = (line[x] + b) & 0xFF
            elif filt == 3:
                line[x] = (line[x] + (a + b) // 2) & 0xFF
            elif filt == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 0xFF
        prev = line
        if color == 6:
            rows.append([line[4 * x + 3] for x in range(width)])
        else:  # palette entries past the transparency chunk's are opaque
            rows.append([palette_alpha[i] if i < len(palette_alpha) else 255 for i in line])
    return width, rows


def main():
    path, keep, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    width, rows = read_png(path)
    if keep > len(rows) or width % 2:
        sys.exit(f"{path}: {width}x{len(rows)}, can't keep {keep} rows")
    packed = bytearray()
    for line in rows[:keep]:
        alphas = [(a * 15 + 127) // 255 for a in line]
        packed.extend((alphas[x] << 4) | alphas[x + 1] for x in range(0, width, 2))
    with open(out, "w") as f:
        f.write(",".join(f"0x{b:02X}" for b in packed) + ",\n")


main()
