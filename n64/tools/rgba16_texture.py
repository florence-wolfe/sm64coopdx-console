#!/usr/bin/env python3
"""rgba16_texture.py IN OUT

A 32-bit RGBA texture's bytes (a .rgba32.inc.c, as n64graphics writes them) as a 16-bit one's: each color
channel to 5 bits, rounded as n64graphics does, and opaque where its alpha is at least half (n64graphics
makes any texel that isn't wholly transparent opaque, which would ring coopdx's Toad's eyes with their
faint edge): Toad's face textures, made to fit TMEM together (rdp_models.py)."""
import sys

src, dst = sys.argv[1], sys.argv[2]
data = [int(b, 16) for b in open(src).read().replace("\n", "").split(",") if b.strip()]
if len(data) % 4:
    sys.exit(f"{src}: {len(data)} bytes, not whole 32-bit texels")


def five(v):
    return ((v + 4) * 0x1F) // 0xFF


out = []
for i in range(0, len(data), 4):
    r, g, b, a = data[i:i + 4]
    out.append(five(r) << 11 | five(g) << 6 | five(b) << 1 | (a >= 128))
open(dst, "w").write(",".join(f"0x{t >> 8:02x},0x{t & 255:02x}" for t in out) + ",\n")
