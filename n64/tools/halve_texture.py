#!/usr/bin/env python3
"""halve_texture.py IN OUT w|h WIDTH HEIGHT

A 16-bit RGBA texture's bytes (a .rgba16.inc.c, as n64graphics writes them) halved along its width (w) or
height (h), each texel the mean of the two it replaces: coopdx's metal textures, made to fit TMEM twice
(rdp_models.py)."""
import sys

src, dst, axis, width, height = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5])
data = [int(b, 16) for b in open(src).read().replace("\n", "").split(",") if b.strip()]
texels = [data[i] << 8 | data[i + 1] for i in range(0, len(data), 2)]
if len(texels) != width * height:
    sys.exit(f"{src}: {len(texels)} texels, not {width}x{height}")


def mean(a, b):
    r = (((a >> 11) & 31) + ((b >> 11) & 31) + 1) // 2
    g = (((a >> 6) & 31) + ((b >> 6) & 31) + 1) // 2
    bl = (((a >> 1) & 31) + ((b >> 1) & 31) + 1) // 2
    return r << 11 | g << 6 | bl << 1 | ((a | b) & 1)


out = []
if axis == "w":
    for y in range(height):
        for x in range(0, width, 2):
            out.append(mean(texels[y * width + x], texels[y * width + x + 1]))
else:
    for y in range(0, height, 2):
        for x in range(width):
            out.append(mean(texels[y * width + x], texels[(y + 1) * width + x]))
open(dst, "w").write(",".join(f"0x{t >> 8:02x},0x{t & 255:02x}" for t in out) + ",\n")
