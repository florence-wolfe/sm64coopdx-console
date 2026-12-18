#!/usr/bin/env python3
"""dynos_to_c.py OUTDIR BIN... [--report REPORT.json] [--vertex-buffer N]

A DynOS model (a coopdx mod's actors/*.bin, as Character Select's packs ship their characters) as C source the
console builds: OUTDIR/model.inc.c (lights, vertices, display lists), OUTDIR/geo.inc.c (geo layouts) and
OUTDIR/textures/ (each texture's bytes, in the format its display lists load it as, and a PNG of it to look
at). Several .bin files (a character's body and its caps) make one source: a name two files have with other
contents gets the file's name before it. Everything is static but each file's own geo layout (DynOS's actor:
its last), which has the file's name, the name a pack's Lua knows the model by; so each character compiles on its
own. A pack's character, its body and caps:

    n64/tools/dynos_to_c.py OUT PACK/actors/ec_peach_player_*geo.bin --report OUT/report.json

DynOS's format is coopdx's (data/dynos_bin_*.cpp): a zlib stream of nodes, each display list command as its PC
renderer's F3DEX2 words, pointers as names (and an offset), geo functions as an index into
data/dynos_mgr_builtin.cpp's table or a Lua function's name, geo commands as a little-endian PC packs them, and
textures as the PNGs they were made from (a CI texture's palette left empty: DynOS draws the PNG's colors). The
commands are written back as the GBI's macros, which make the console microcode's own encoding (Fast3D's or
F3DEX3's).

What the RDP needs that coopdx's PC renderer doesn't (n64/tools/rdp_models.py, as for coopdx's own characters,
runs on this output too, for its one-cycle combines):
- Textures in their formats: a CI texture's palette made from its PNG's colors (with those of every texture
  that loads the same palette); IA and I from the PNG's grey as stb_image makes it (n64graphics's IA and I); a
  texture read in two formats, a copy in each.
- 32-bit textures 16-bit, as the console's Toad's faces (n64/tools/rdp_models.py, which takes no other).
- TMEM: the textures loaded for a triangle that don't fit together (4 KB, 2 KB with a palette) have their
  largest ones halved along the longer side until they do (each texel the mean of the two, a CI one's the
  first; the tile's mask one less and shift one more on that side, so the vertices' coordinates cover it),
  placed one after another from TMEM's start, as are those that overlap there (fast64's PC exports put a second
  texture at 512, which the command's 9 bits make 0). A texture loaded as a rectangle isn't halved: one that
  doesn't fit is cut to the texels its triangles read (an atlas's cell: Donkey Kong's tongue), or, grey, made IA
  8-bit (Spike's logo); one that still doesn't fit is reported.
- Vertex loads: a display list loading past the RSP's buffer (--vertex-buffer: 16, Fast3D's, unless given;
  F3DEX3's holds 56; coopdx's PC renderer 64) draws its triangles in batches that fit, each loading the vertices
  it uses. fast64's skinned joints draw triangles between a bone's vertices and those its parent's list left at
  the buffer's start: a skinned list's batches load after those slots, and a parent's load its last vertices
  there again at its end. Each list is checked to draw the same triangles with the same vertices.
- Two textures in a one-cycle combine (fast64's eyes, metal), which only two-cycle mode reads: the material made
  two-cycle, and the layer's render mode set again after its triangles (gsSPN64LayerMode, n64/port.h).
- A load sync before each load (DynOS's PC renderer needs none and fast64's PC exports leave them out), and
  fast64's load of a texture from address 0 at a material's end left out, as for coopdx's own characters.
- One copy of each texture, vertex array and display list: a character's body and caps are files of their own,
  which have their own copies.

- coopdx's gsSPCopyPlayerPartToColor and gsDPSetEnvRGB, which set a color but its alpha (the RDP sets all four):
  each a call to one of the player's colors the game makes for the player drawn, with its alpha (n64_color_sites,
  gsSPN64PlayerColor).

Not done here, and reported (the report's "issues"), for the console's code to have before the model is drawn:
Lua geo functions (the C function of the same name is referenced), pointers to names the files don't have (the
game's own, by name), animations."""
import json
import math
import os
import re
import struct
import sys
import zlib

import model_cost

DATA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data")

FUNC, PNTR, LUAV, TEXR = 0x434E5546, 0x52544E50, 0x5641554C, 0x52584554
T_LIGHT, T_TEXTURE, T_VERTEX, T_DL, T_GEO = 1, 2, 3, 4, 5
T_ANIM, T_ANIM_TABLE, T_GFXDYN = 8, 9, 10
T_LIGHT_T, T_AMBIENT_T, T_TEXLIST, T_LIGHT_0 = 18, 19, 20, 24
F32_SENTINEL = (0x3346, 0x5632, 0x5854)


def builtin_functions():
    """data/dynos_mgr_builtin.cpp's sDynosBuiltinFuncs names, in its order (a FUNC pointer's index)."""
    text = open(os.path.join(DATA, "dynos_mgr_builtin.cpp")).read()
    table = text[text.index("sDynosBuiltinFuncs[] = {"):]
    table = table[:table.index("\n};")]
    return [a or b for a, b in re.findall(r'define_builtin_function\((\w+),|\{ \.name = "(\w+)"', table)]


# --- Reading ---------------------------------------------------------------------------------------------------

class Reader:
    def __init__(self, data):
        self.b, self.o = data, 0

    def take(self, n):
        self.o += n
        return self.b[self.o - n:self.o]

    def u8(self):
        return self.take(1)[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def s32(self):
        return struct.unpack("<i", self.take(4))[0]

    def string(self):
        return self.take(self.u8()).decode("latin-1")

    def pointer(self, value):
        if value == LUAV:
            return ("lua", self.string())
        if value == FUNC:
            return ("func", self.s32())
        if value == PNTR:
            name = self.string()
            return ("ptr", name, self.u32())
        return None


class Model:
    """One .bin's nodes, by kind, each a dict of name to data in the file's order."""

    def __init__(self, path):
        raw = open(path, "rb").read()
        if raw[:8] == b"DYNOSBIN":
            size = struct.unpack_from("<Q", raw, 8)[0]
            raw = zlib.decompress(raw[16:])
            if len(raw) != size:
                sys.exit(f"{path}: {len(raw)} bytes uncompressed, its header says {size}")
        self.path = path
        self.lights, self.lights_t, self.ambients_t = {}, {}, {}
        self.textures, self.texlists, self.vertices, self.dls, self.geos = {}, {}, {}, {}, {}
        self.anims = 0
        r = Reader(raw)
        while r.o < len(raw):
            t = r.u8()
            if t in (T_LIGHT, T_LIGHT_0):  # Lights1/Lights0: the ambient light (8 bytes), then the light (16)
                name, b = r.string(), r.take(24)
                self.lights[name] = (tuple(b[0:3]), tuple(b[8:11]), struct.unpack("3b", b[16:19]))
            elif t == T_LIGHT_T:
                name, b = r.string(), r.take(12)
                self.lights_t[name] = (tuple(b[0:3]), struct.unpack("3b", b[8:11]))
            elif t == T_AMBIENT_T:
                name, b = r.string(), r.take(8)
                self.ambients_t[name] = tuple(b[0:3])
            elif t == T_TEXTURE:
                name = r.string()
                mark = r.o
                if r.u32() == TEXR:
                    self.textures[name] = ("ref", r.string())
                    continue
                r.o = mark
                self.textures[name] = ("png", r.take(r.s32()))
            elif t == T_TEXLIST:
                name = r.string()
                self.texlists[name] = [r.pointer(r.u32()) for _ in range(r.u32())]
            elif t == T_VERTEX:
                name, n = r.string(), r.u32()
                vtx, floats = [], False
                for i in range(n):
                    ob = struct.unpack("<3f", r.take(12)) if floats else struct.unpack("<3h", r.take(6))
                    rest = struct.unpack("<h2h3bB", r.take(10))
                    if i == 0 and not floats and ob == F32_SENTINEL:
                        floats = True
                        continue
                    vtx.append(tuple(round(c) for c in ob) + rest)
                self.vertices[name] = vtx
            elif t == T_DL:
                name, n = r.string(), r.u32()
                cmds = []
                for _ in range(n):
                    w0, w1 = r.u32(), r.u32()
                    cmds.append((w0, w1, r.pointer(w1)))
                self.dls[name] = cmds
            elif t == T_GEO:
                name, n = r.string(), r.u32()
                words = []
                for _ in range(n):
                    w = r.u32()
                    words.append((w, r.pointer(w)))
                self.geos[name] = words
            elif t == T_GFXDYN:
                r.string(), r.u32(), r.u8()
            elif t in (T_ANIM, T_ANIM_TABLE):
                self.anims += 1
                break  # animations come last; the console's characters have Mario's
            else:
                sys.exit(f"{path}: a node of type {t} at byte {r.o - 1}, which this doesn't read")


# --- PNG -------------------------------------------------------------------------------------------------------

def png_decode(data):
    """(width, height, [(r, g, b, a)...]) of a PNG: 8-bit, not interlaced (what fast64 and DynOS write)."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    o, idat, palette, trns = 8, b"", None, None
    while o < len(data):
        n, kind = struct.unpack_from(">I4s", data, o)
        body = data[o + 8:o + 8 + n]
        o += 12 + n
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            palette = [tuple(body[i:i + 3]) for i in range(0, len(body), 3)]
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
    if depth != 8 or interlace:
        raise ValueError(f"a PNG of depth {depth}, interlace {interlace}")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    raw, stride = zlib.decompress(idat), w * channels
    rows, prev = [], bytearray(stride)
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - channels] if i >= channels else 0
            b, c = prev[i], prev[i - channels] if i >= channels else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    px = []
    for line in rows:
        for x in range(w):
            p = line[x * channels:(x + 1) * channels]
            if ctype == 0:
                px.append((p[0], p[0], p[0], 255))
            elif ctype == 2:
                px.append((p[0], p[1], p[2], 255))
            elif ctype == 3:
                alpha = trns[p[0]] if trns and p[0] < len(trns) else 255
                px.append(palette[p[0]] + (alpha,))
            elif ctype == 4:
                px.append((p[0], p[0], p[0], p[1]))
            else:
                px.append(tuple(p))
    return w, h, px


def png_encode(w, h, px):
    rows = b"".join(b"\0" + bytes(c for p in px[y * w:(y + 1) * w] for c in p) for y in range(h))
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


# --- Texture formats (n64graphics's conversions) ---------------------------------------------------------------

FMT = ["G_IM_FMT_RGBA", "G_IM_FMT_YUV", "G_IM_FMT_CI", "G_IM_FMT_IA", "G_IM_FMT_I"]
SIZ = ["G_IM_SIZ_4b", "G_IM_SIZ_8b", "G_IM_SIZ_16b", "G_IM_SIZ_32b"]
BITS = [4, 8, 16, 32]
FMT_NAME = ["rgba", "yuv", "ci", "ia", "i"]


def rgba16(p):
    r, g, b = (((c + 4) * 31) // 255 for c in p[:3])
    return r << 11 | g << 6 | b << 1 | (1 if p[3] else 0)


def grey(p):
    return (p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8  # stb_image's, as n64graphics loads IA and I


def encode(fmt, siz, px, palette=None):
    """The texture's bytes in its format; a CI one's indices into palette (a list of RGBA16 values)."""
    bits = BITS[siz]
    if fmt == 0 and bits == 16:
        return b"".join(struct.pack(">H", rgba16(p)) for p in px)
    if fmt == 0 and bits == 32:
        return bytes(c for p in px for c in p)
    if fmt == 2:
        values = [palette.index(rgba16(p)) for p in px]
    elif fmt == 3 and bits == 16:
        return bytes(c for p in px for c in (grey(p), p[3]))
    elif fmt == 3 and bits == 8:
        values = [(grey(p) // 0x11) << 4 | p[3] // 0x11 for p in px]
    elif fmt == 3 and bits == 4:
        values = [(grey(p) // 0x24) << 1 | (1 if p[3] else 0) for p in px]
    elif fmt == 4 and bits == 8:
        values = [grey(p) for p in px]
    elif fmt == 4 and bits == 4:
        values = [grey(p) // 0x11 for p in px]
    else:
        raise ValueError(f"texture format {FMT[fmt]} {bits}-bit")
    if bits == 8:
        return bytes(values)
    return bytes(values[i] << 4 | (values[i + 1] if i + 1 < len(values) else 0) for i in range(0, len(values), 2))


def halve(w, h, px, axis, mean=True):
    """The texture halved along axis ("w" or "h"), each texel the mean of the two it replaces (or the first of
    them: a CI texture's colors stay its palette's)."""
    def one(a, b):
        return tuple((i + j + 1) // 2 for i, j in zip(a, b)) if mean else a
    if axis == "w":
        return w // 2, h, [one(px[y * w + x], px[y * w + x + 1]) for y in range(h) for x in range(0, w, 2)]
    return w, h // 2, [one(px[y * w + x], px[(y + 1) * w + x]) for y in range(0, h, 2) for x in range(w)]


def quantize(colors, n):
    """At most n RGBA16 values standing for colors (RGBA16 values with their counts): median cut."""
    boxes = [list(colors.items())]
    def channels(v):
        return (v >> 11 & 31, v >> 6 & 31, v >> 1 & 31, v & 1)
    while len(boxes) < n:
        boxes.sort(key=lambda b: -len(b))
        box = boxes[0]
        if len(box) < 2:
            break
        spans = [max(channels(v)[c] for v, _ in box) - min(channels(v)[c] for v, _ in box) for c in range(4)]
        c = spans.index(max(spans))
        box.sort(key=lambda e: channels(e[0])[c])
        half, total = 0, sum(k for _, k in box)
        for i, (_, k) in enumerate(box):
            half += k
            if half * 2 >= total:
                break
        i = max(1, min(i + 1, len(box) - 1))
        boxes[0:1] = [box[:i], box[i:]]
    out = {}
    for box in boxes:
        total = sum(k for _, k in box)
        mean = [round(sum(channels(v)[c] * k for v, k in box) / total) for c in range(3)]
        alpha = 1 if sum(k for v, k in box if v & 1) * 2 >= total else 0
        value = mean[0] << 11 | mean[1] << 6 | mean[2] << 1 | alpha
        for v, _ in box:
            out[v] = value
    return out


def rgba_from16(v):
    r, g, b = v >> 11 & 31, v >> 6 & 31, v >> 1 & 31
    return ((r * 255) // 31, (g * 255) // 31, (b * 255) // 31, 255 if v & 1 else 0)


# --- Display lists ---------------------------------------------------------------------------------------------

CC_A = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "1", "NOISE"] + ["0"] * 8
CC_B = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "CENTER", "K4"] + ["0"] * 8
CC_C = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "SCALE", "COMBINED_ALPHA",
        "TEXEL0_ALPHA", "TEXEL1_ALPHA", "PRIMITIVE_ALPHA", "SHADE_ALPHA", "ENV_ALPHA", "LOD_FRACTION",
        "PRIM_LOD_FRAC", "K5"] + ["0"] * 16
CC_D = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "1", "0"]
AC_ABD = ["COMBINED", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "1", "0"]
AC_C = ["LOD_FRACTION", "TEXEL0", "TEXEL1", "PRIMITIVE", "SHADE", "ENVIRONMENT", "PRIM_LOD_FRAC", "0"]

GEOMETRY = [(0x1, "G_ZBUFFER"), (0x4, "G_SHADE"), (0x200, "G_CULL_FRONT"), (0x400, "G_CULL_BACK"),
            (0x10000, "G_FOG"), (0x20000, "G_LIGHTING"), (0x40000, "G_TEXTURE_GEN"),
            (0x80000, "G_TEXTURE_GEN_LINEAR"), (0x100000, "G_LOD"), (0x200000, "G_SHADING_SMOOTH")]
# F3DEX2's other modes (shift, length) by macro, and their values' names.
OTHER_H = {(4, 2): ("gsDPSetAlphaDither", {0: "G_AD_PATTERN", 0x10: "G_AD_NOTPATTERN", 0x20: "G_AD_NOISE",
                                           0x30: "G_AD_DISABLE"}),
           (6, 2): ("gsDPSetColorDither", {0: "G_CD_MAGICSQ", 0x40: "G_CD_BAYER", 0x80: "G_CD_NOISE",
                                           0xC0: "G_CD_DISABLE"}),
           (8, 1): ("gsDPSetCombineKey", {0: "G_CK_NONE", 0x100: "G_CK_KEY"}),
           (9, 3): ("gsDPSetTextureConvert", {0: "G_TC_CONV", 0xA00: "G_TC_FILTCONV", 0xC00: "G_TC_FILT"}),
           (12, 2): ("gsDPSetTextureFilter", {0: "G_TF_POINT", 0x2000: "G_TF_BILERP", 0x3000: "G_TF_AVERAGE"}),
           (14, 2): ("gsDPSetTextureLUT", {0: "G_TT_NONE", 0x8000: "G_TT_RGBA16", 0xC000: "G_TT_IA16"}),
           (16, 1): ("gsDPSetTextureLOD", {0: "G_TL_TILE", 0x10000: "G_TL_LOD"}),
           (17, 2): ("gsDPSetTextureDetail", {0: "G_TD_CLAMP", 0x20000: "G_TD_SHARPEN", 0x40000: "G_TD_DETAIL"}),
           (19, 1): ("gsDPSetTexturePersp", {0: "G_TP_NONE", 0x80000: "G_TP_PERSP"}),
           (20, 2): ("gsDPSetCycleType", {0: "G_CYC_1CYCLE", 0x100000: "G_CYC_2CYCLE", 0x200000: "G_CYC_COPY",
                                          0x300000: "G_CYC_FILL"}),
           (23, 1): ("gsDPPipelineMode", {0: "G_PM_NPRIMITIVE", 0x800000: "G_PM_1PRIMITIVE"})}
OTHER_L = {(0, 2): ("gsDPSetAlphaCompare", {0: "G_AC_NONE", 1: "G_AC_THRESHOLD", 3: "G_AC_DITHER"}),
           (2, 1): ("gsDPSetDepthSource", {0: "G_ZS_PIXEL", 4: "G_ZS_PRIM"})}
PART = ["PANTS", "SHIRT", "GLOVES", "SHOES", "HAIR", "SKIN", "CAP", "EMBLEM"]
SITE_PRIM_PART, SITE_ENV_PART, SITE_ENV_RGB = 0, 1, 2  # n64_color_sites' kinds (src/game/mario_misc.c)
LAYERS = ["LAYER_FORCE", "LAYER_OPAQUE", "LAYER_OPAQUE_DECAL", "LAYER_OPAQUE_INTER", "LAYER_ALPHA",
          "LAYER_TRANSPARENT", "LAYER_TRANSPARENT_DECAL", "LAYER_TRANSPARENT_INTER"]


def bits(w, shift, n):
    return (w >> shift) & ((1 << n) - 1)


class Cmd:
    """A display list command: its op and fields, as decoded from F3DEX2's words, which the passes change and
    emit() writes as a macro."""

    def __init__(self, op, **f):
        self.op, self.f = op, f

    def __repr__(self):
        return f"Cmd({self.op}, {self.f})"


def decode(w0, w1, ptr):
    op = w0 >> 24
    if op == 0x01:
        n = bits(w0, 12, 8)
        return Cmd("vtx", ptr=ptr, n=n, v0=bits(w0, 1, 7) - n)
    if op == 0x05:
        return Cmd("tri", tris=[(bits(w0, 16, 8) // 2, bits(w0, 8, 8) // 2, bits(w0, 0, 8) // 2)])
    if op == 0x06:
        return Cmd("tri", tris=[(bits(w0, 16, 8) // 2, bits(w0, 8, 8) // 2, bits(w0, 0, 8) // 2),
                                (bits(w1, 16, 8) // 2, bits(w1, 8, 8) // 2, bits(w1, 0, 8) // 2)])
    if op == 0x07:
        return Cmd("tri", tris=[(bits(w1, 16, 8) // 2, bits(w1, 8, 8) // 2, bits(w1, 0, 8) // 2),
                                (bits(w1, 16, 8) // 2, bits(w1, 0, 8) // 2, bits(w1, 24, 8) // 2)])
    if op == 0xD1:
        return Cmd("envrgb", rgb=(bits(w1, 24, 8), bits(w1, 16, 8), bits(w1, 8, 8)))
    if op == 0xD2:
        if bits(w0, 0, 8) != 0x0A:
            raise ValueError(f"a G_COPYMEM of index {bits(w0, 0, 8)}")
        return Cmd("copylight", dst=(bits(w0, 8, 8) * 8 - 24) // 24, src=(bits(w0, 16, 8) * 8 - 24) // 24)
    if op == 0xD3:
        idx = w1 - 3
        return Cmd("ppart", color=bits(w0, 16, 8), part=idx // 2, offset=idx % 2)
    if op == 0xD7:
        return Cmd("texture", s=bits(w1, 16, 16), t=bits(w1, 0, 16), level=bits(w0, 11, 3), tile=bits(w0, 8, 3),
                   on=bits(w0, 1, 7))
    if op == 0xD9:
        return Cmd("geometry", clear=~w0 & 0xFFFFFF, set=w1)
    if op == 0xDB:
        if bits(w0, 16, 8) == 0x02:  # G_MW_NUMLIGHT, F3DEX2's: the count times 24
            return Cmd("numlights", n=w1 // 24)
        raise ValueError(f"a G_MOVEWORD of index {bits(w0, 16, 8)}")
    if op == 0xDC:
        if bits(w0, 0, 8) != 0x0A:
            raise ValueError(f"a G_MOVEMEM of index {bits(w0, 0, 8)}")
        return Cmd("light", ptr=ptr, n=(bits(w0, 8, 8) * 8 - 24) // 24)
    if op == 0xDE:
        return Cmd("dl", ptr=ptr, raw=w1, branch=bits(w0, 16, 8) == 1)
    if op == 0xDF:
        return Cmd("end")
    if op in (0xE2, 0xE3):
        n = bits(w0, 0, 8) + 1
        return Cmd("othermode", high=op == 0xE3, shift=32 - bits(w0, 8, 8) - n, n=n, data=w1)
    if op == 0xE6:
        return Cmd("loadsync")
    if op == 0xE7:
        return Cmd("pipesync")
    if op == 0xE8:
        return Cmd("tilesync")
    if op == 0xF0:
        return Cmd("loadtlut", tile=bits(w1, 24, 3), count=bits(w1, 14, 10))
    if op in (0xF2, 0xF4):
        return Cmd("tilesize" if op == 0xF2 else "loadtile", tile=bits(w1, 24, 3), uls=bits(w0, 12, 12),
                   ult=bits(w0, 0, 12), lrs=bits(w1, 12, 12), lrt=bits(w1, 0, 12))
    if op == 0xF3:
        return Cmd("loadblock", tile=bits(w1, 24, 3), uls=bits(w0, 12, 12), ult=bits(w0, 0, 12),
                   lrs=bits(w1, 12, 12), dxt=bits(w1, 0, 12))
    if op == 0xF5:
        return Cmd("settile", fmt=bits(w0, 21, 3), siz=bits(w0, 19, 2), line=bits(w0, 9, 9), tmem=bits(w0, 0, 9),
                   tile=bits(w1, 24, 3), palette=bits(w1, 20, 4), cmt=bits(w1, 18, 2), maskt=bits(w1, 14, 4),
                   shiftt=bits(w1, 10, 4), cms=bits(w1, 8, 2), masks=bits(w1, 4, 4), shifts=bits(w1, 0, 4))
    if op in (0xF7, 0xF8, 0xF9, 0xFB):
        name = {0xF7: "fillcolor", 0xF8: "fogcolor", 0xF9: "blendcolor", 0xFB: "envcolor"}[op]
        return Cmd(name, rgba=(bits(w1, 24, 8), bits(w1, 16, 8), bits(w1, 8, 8), bits(w1, 0, 8)))
    if op == 0xFA:
        return Cmd("primcolor", m=bits(w0, 8, 8), l=bits(w0, 0, 8),
                   rgba=(bits(w1, 24, 8), bits(w1, 16, 8), bits(w1, 8, 8), bits(w1, 0, 8)))
    if op == 0xFC:
        return Cmd("combine", lerp=[CC_A[bits(w0, 20, 4)], CC_B[bits(w1, 28, 4)], CC_C[bits(w0, 15, 5)],
                                    CC_D[bits(w1, 15, 3)], AC_ABD[bits(w0, 12, 3)], AC_ABD[bits(w1, 12, 3)],
                                    AC_C[bits(w0, 9, 3)], AC_ABD[bits(w1, 9, 3)],
                                    CC_A[bits(w0, 5, 4)], CC_B[bits(w1, 24, 4)], CC_C[bits(w0, 0, 5)],
                                    CC_D[bits(w1, 6, 3)], AC_ABD[bits(w1, 21, 3)], AC_ABD[bits(w1, 3, 3)],
                                    AC_C[bits(w1, 18, 3)], AC_ABD[bits(w1, 0, 3)]])
    if op == 0xFD:
        return Cmd("timg", fmt=bits(w0, 21, 3), siz=bits(w0, 19, 2), width=bits(w0, 0, 12) + 1, ptr=ptr, raw=w1)
    if op in (0x00, 0xE0):
        return Cmd("noop")
    raise ValueError(f"a command 0x{op:02X} ({w0:08X} {w1:08X})")


def drawn(cmds, pinned, keep):
    """The triangles cmds draws, each as the vertices it reads (an array and an index, or a parent's slot), and
    the vertices it leaves in slots 0 to keep: what batching them must not change."""
    slots, tris = {v: ("pinned", v) for v in pinned}, []
    for c in cmds:
        if c.op == "vtx":
            for k in range(c.f["n"]):
                slots[c.f["v0"] + k] = (c.f["ptr"][1], c.f["ptr"][2] + k)
        elif c.op == "tri":
            tris += [tuple(slots[v] for v in t) for t in c.f["tris"]]
    return tris, [slots.get(v) for v in range(keep + 1)] if keep is not None else None


# --- Geo layouts ----------------------------------------------------------------------------------------------

def geo_length(words, i):
    """The words of the geo command at words[i] (as Converter.emit_geo reads them)."""
    op, b = words[i][0] & 255, (words[i][0] >> 8) & 255
    if op in (0x01, 0x03, 0x04, 0x05, 0x0B, 0x0C, 0x17, 0x20):
        return 1
    if op in (0x00, 0x02, 0x0D, 0x0E, 0x15, 0x16, 0x18, 0x22, 0x23):
        return 2
    if op == 0x10:
        kind = (b >> 4) & 7
        return (4 if kind == 0 else 2 if kind in (1, 2) else 1) + (b >> 7)
    if op in (0x11, 0x12, 0x14):
        return 2 + (b >> 7)
    if op in (0x13, 0x1C):
        return 3
    if op == 0x1D:
        return (4 if b & 0x40 else 2) + (b >> 7)
    if op == 0x24:
        return 8 if b & 0x80 else 5
    sys.exit(f"geo command 0x{op:02X}, which this doesn't read")


# --- Converting ------------------------------------------------------------------------------------------------

class Converter:
    def __init__(self, paths, vertex_buffer):
        self.funcs, self.vertex_buffer, self.alias = builtin_functions(), vertex_buffer, {}
        self.lua_usage = {}  # each Lua function's use: a switch's or a geo function's (GEO_ASM)
        self.color_sites = {}  # the player colors the lists set (color_site)
        self.issues = {}
        self.lights, self.lights_t, self.ambients_t, self.vertices, self.dls, self.geos = {}, {}, {}, {}, {}, {}
        self.pngs, self.refs, self.palettes, self.texlists, self.tops = {}, {}, set(), {}, {}
        self.anims = 0
        for path in paths:
            self.add(Model(path))
        self.first_cases()
        self.drop_unreached()
        self.textures = {}  # name: {fmt, siz, w, h, px, palette (CI), loads}
        self.analyze()

    def issue(self, kind, what):
        self.issues.setdefault(kind, set()).add(what)

    def add(self, m):
        """m's nodes, renamed with its file's name where another file has one of the name with other data."""
        prefix = os.path.basename(m.path).split(".")[0] + "_"
        kinds = [(m.lights, self.lights), (m.lights_t, self.lights_t), (m.ambients_t, self.ambients_t),
                 (m.vertices, self.vertices), (m.dls, self.dls), (m.geos, self.geos), (m.texlists, self.texlists)]
        texts = {n: d for n, (k, d) in m.textures.items() if k == "png" and d}
        rename = {}
        for src, dst in kinds:
            for name, data in src.items():
                if name in dst and dst[name] != data:
                    rename[name] = prefix + name
        for name, data in texts.items():
            if name in self.pngs and self.pngs[name] != data:
                rename[name] = prefix + name
        def ren(p):
            if p and p[0] == "ptr" and p[1] in rename:
                return ("ptr", rename[p[1]], p[2])
            return p
        for src, dst in kinds:
            for name, data in src.items():
                if dst is self.dls:
                    data = [(w0, w1, ren(p)) for w0, w1, p in data]
                elif dst is self.geos:
                    data = [(w, ren(p)) for w, p in data]
                elif dst is self.texlists:
                    data = [ren(p) for p in data]
                dst[rename.get(name, name)] = data
        for name, (kind, data) in m.textures.items():
            name = rename.get(name, name)
            if kind == "ref":
                self.refs[name] = rename.get(data, data)
            elif data:
                self.pngs[name] = data
            else:
                self.palettes.add(name)
        if m.geos:  # DynOS's actor: its file's last geo layout, by the file's name (Lua's name for the model)
            self.tops[rename.get(list(m.geos)[-1], list(m.geos)[-1])] = os.path.basename(m.path).split(".")[0]
        self.anims += m.anims
        if m.anims:
            self.issue("animations", os.path.basename(m.path))

    def first_cases(self):
        """A switch picked by a Lua function keeps its first case alone: the console's stand-ins for a pack's Lua
        functions pick case 0 (n64/tools/characters.py), so the others (Sonic's spin ball, spin dash, mouths and
        hands, which his moveset and Lua pick) are never drawn, and what only they draw is left out
        (drop_unreached). A function the game gets in C would need its switches' cases kept."""
        for name, words in self.geos.items():
            drop, i = [], 0
            while i < len(words):
                n = geo_length(words, i)
                func = words[i + 1][1] if n > 1 else None
                if (words[i][0] & 255 in (0x0E, 0x22) and func and func[0] == "lua" and i + n < len(words)
                        and words[i + n][0] & 255 == 0x04):
                    starts, depth, j = [], 0, i + n  # each case's first command, at the switch's own depth
                    while True:
                        op = words[j][0] & 255
                        depth += (op == 0x04) - (op == 0x05)
                        if depth == 0:
                            break
                        if depth == 1 and op not in (0x04, 0x05):
                            starts.append(j)
                        j += geo_length(words, j)
                    if len(starts) > 1:
                        drop.append((starts[1], j))
                        self.issue("Lua switches, their first case alone", f"{func[1]} ({len(starts)} cases)")
                i += n
            if drop:
                self.geos[name] = [w for k, w in enumerate(words) if not any(a <= k < b for a, b in drop)]

    def drop_unreached(self):
        """Only what the files' geo layouts (self.tops) draw."""
        seen, todo = set(), list(self.tops)
        while todo:
            name = todo.pop()
            if name in seen:
                continue
            seen.add(name)
            ptrs = ([p for _, p in self.geos.get(name, [])] + [p for _, _, p in self.dls.get(name, [])] +
                    list(self.texlists.get(name, [])))
            todo += [p[1] for p in ptrs if p and p[0] == "ptr"]
            if name in self.refs:
                todo.append(self.refs[name])
        for table in (self.lights, self.lights_t, self.ambients_t, self.vertices, self.dls, self.geos, self.texlists,
                      self.pngs, self.refs):
            for name in [n for n in table if n not in seen]:
                del table[name]
        self.palettes &= seen

    def tex_name(self, name):
        while name in self.refs:
            name = self.refs[name]
        return name

    def analyze(self):
        """Each display list's commands, and each texture's format, size and palette, from the loads that load it
        and the render tiles that read it; textures fitted into TMEM."""
        self.cmds = {}
        for name, words in self.dls.items():
            cmds = []
            for w0, w1, ptr in words:
                try:
                    cmds.append(decode(w0, w1, ptr))
                except ValueError as e:
                    sys.exit(f"{name}: {e}")
            self.cmds[name] = cmds
        self.groups = []  # each: (display list, [(texture, (load, load tile, render tile, its tile size))])
        for name, cmds in self.cmds.items():
            self.simulate(name, cmds)
        for name, t in self.textures.items():
            w, h, px = png_decode(self.pngs[t["src"]])
            t.update(w=w, h=h, px=px)
        self.make_palettes()
        self.fit_tmem()
        keep, inherited = self.vertex_chains()
        for name, cmds in self.cmds.items():
            self.cmds[name] = self.batch_vertices(name, cmds, self.vertex_buffer, keep.get(name), inherited[name])
        self.two_cycles()
        self.decals()

    def simulate(self, dl, cmds):
        """The textures dl loads: which texture each load loads (the last texture image's) into which TMEM
        address, and the render tile that then reads that address, whose format is the texture's (a texture
        read in two formats is two textures). The loads before each triangle are a group, in TMEM together."""
        timg, tiles, loaded, tlut, group, read_by = None, {}, {}, None, [], set()
        def read(i, tile):
            """tile reads the texture the last load at its TMEM address loaded: the one before it, or (a tile set
            before its texture's load) the next. fast64's PC exports put a second texture at 512, which the
            command's 9 bits make 0, the first's: a tile reads only one."""
            if id(tile) in read_by:
                return
            read_by.add(id(tile))
            src, load, load_tile, image = loaded[tile.f["tmem"]]
            size = next((d for d in cmds[i + 1:] if d.op == "tilesize" and d.f["tile"] == tile.f["tile"]), None)
            tex = src
            if tex in self.textures and (self.textures[tex]["fmt"], self.textures[tex]["siz"]) != \
                    (tile.f["fmt"], tile.f["siz"]):
                tex = f"{src}_as_{FMT_NAME[tile.f['fmt']]}{BITS[tile.f['siz']]}"
                self.issue("textures read in two formats (a copy for each)", tex)
            t = self.textures.setdefault(tex, {"src": src, "fmt": tile.f["fmt"], "siz": tile.f["siz"], "uses": []})
            image.f["tex"] = tex
            if tile.f["fmt"] == 2:
                if not tlut:
                    sys.exit(f"{dl}: {tex} is CI, with no palette loaded")
                if tile.f["palette"]:
                    sys.exit(f"{dl}: {tex} reads palette {tile.f['palette']} of its TLUT, which this doesn't make")
                t.setdefault("palettes", set()).add((tlut[0], tlut[1]))
            use = (load, load_tile, tile, size)
            t["uses"].append(use)
            group.append((tex, use))
        def load_tile(i, tile):  # whether the next load before any triangle loads through tile
            for d in cmds[i + 1:]:
                if d.op in ("loadblock", "loadtile", "loadtlut"):
                    return d.f["tile"] == tile
                if d.op in ("tri", "end") or (d.op == "settile" and d.f["tile"] == tile):
                    return False
            return False
        for i, c in enumerate(cmds):
            if c.op == "timg":
                timg = c
            elif c.op == "tri" and group:
                self.groups.append((dl, group))
                group = []
            elif c.op == "settile":
                tiles[c.f["tile"]] = c
                c.f["load"] = load_tile(i, c.f["tile"])
                if not c.f["load"] and c.f["tmem"] in loaded:
                    read(i, c)
            elif c.op in ("loadblock", "loadtile", "loadtlut"):
                if timg and timg.f["ptr"] is None and timg.f["raw"] == 0:
                    # fast64's reset at a material's end: a load from address 0 (the console's exception
                    # vectors), which the console leaves out, as for coopdx's own characters (n64/PORT.md)
                    timg.op = c.op = "dropped"
                    continue
                if not timg or not timg.f["ptr"] or timg.f["ptr"][0] != "ptr":
                    sys.exit(f"{dl}: a load with no texture image before it")
                src = self.tex_name(timg.f["ptr"][1])
                tile = tiles.get(c.f["tile"])
                if c.op == "loadtlut":
                    tlut = (src, c.f["count"] + 1)
                    self.palettes.add(src)
                else:
                    if src not in self.pngs:
                        sys.exit(f"{dl}: {src}, loaded, isn't a texture this has")
                    loaded[tile.f["tmem"]] = (src, c, tile, timg)
                    for t in range(8):
                        if t in tiles and not tiles[t].f["load"] and tiles[t].f["tmem"] == tile.f["tmem"]:
                            read(i, tiles[t])
        if group:
            self.groups.append((dl, group))

    def decals(self):
        """Triangles drawn on others (fast64's eyes and lashes, on a face: the same plane), which coopdx's PC
        renderer draws over them (its depth test passes an equal depth) and the RDP's z-buffer doesn't, but in its
        decal mode: a list of triangles lying on a list drawn before it in the same frame (under the same bone, in
        an earlier layer or earlier in its mesh list, not another case of a switch they're under), in every place
        it's drawn, drawn in decal mode, and the layer's render mode set again after it (gsSPN64LayerMode). Not
        the same triangles drawn again (one material over another, nine in ten of each one's the other's in any
        order: Sandy's glass helmet's dome over its highlights, which the alpha test cuts out, so a decal on them was
        drawn almost nowhere), whose depths are the same."""
        TRANSFORMS = ("GEO_ANIMATED_PART", "GEO_BONE", "GEO_BONE_WITH_SCALE", "GEO_TRANSLATE_ROTATE", "GEO_TRANSLATE",
                      "GEO_ROTATE", "GEO_ROTATE_Y", "GEO_TRANSLATE_NODE", "GEO_ROTATION_NODE", "GEO_SCALE",
                      "GEO_SCALE_XYZ", "GEO_BILLBOARD_WITH_PARAMS", "GEO_HELD_OBJECT")
        files = model_cost.Files(texts=["".join(f"const GeoLayout {n}[] = {{\n{''.join(self.emit_geo(n, w))}}};\n"
                                                for n, w in self.geos.items())])
        branched = {a[-1] for body in files.geos.values() for m, a in body if m in ("GEO_BRANCH", "GEO_BRANCH_AND_LINK")}
        drawn = []  # each display list node: (its bone, its layer, its order, its switch cases, its list)
        def walk(nodes, bone, cases):
            for macro, args, children in nodes:
                dl = None
                if macro in ("GEO_DISPLAY_LIST", "GEO_ANIMATED_PART", "GEO_BONE", "GEO_BONE_WITH_SCALE") or \
                        macro.endswith("_WITH_DL") or macro.endswith("_AND_DL"):
                    dl = model_cost.target(args[-1])
                here = id(children) if macro.split("_WITH")[0].split("_AND")[0] in TRANSFORMS else bone
                if dl in self.cmds:
                    drawn.append((here, args[0], len(drawn), cases, dl))
                if macro == "GEO_SWITCH_CASE":
                    for k, child in enumerate(children):
                        walk([child], here, {**cases, id(children): k})
                else:
                    walk(children, here, cases)
        for root in self.geos:
            if root not in branched:
                walk(files.geo_children(root, {}), None, {})
        layer = {name: i for i, name in enumerate(LAYERS)}
        positions = {}  # a triangle list's triangles, by their vertices' places
        def triangles(dl):
            if dl not in positions:
                slots, out = {}, []
                for c in self.cmds[dl]:
                    if c.op == "vtx":
                        a, i = c.f["ptr"][1], c.f["ptr"][2]
                        for k in range(c.f["n"]):
                            slots[c.f["v0"] + k] = self.vertices[a][i + k][:3]
                    elif c.op == "tri":
                        out += [tuple(slots[v] for v in t) for t in c.f["tris"] if all(v in slots for v in t)]
                positions[dl] = out
            return positions[dl]
        def same_triangles(a, b):
            a, b = {tuple(sorted(t)) for t in a}, {tuple(sorted(t)) for t in b}
            shared = len(a & b)
            return shared * 10 >= len(a) * 9 and shared * 10 >= len(b) * 9
        def calls(dl):  # the triangle lists a mesh list calls, in order, with its call's place
            return [(i, c.f["ptr"][1]) for i, c in enumerate(self.cmds[dl]) if c.op == "dl" and c.f["ptr"]
                    and c.f["ptr"][0] == "ptr" and c.f["ptr"][1] in self.cmds and triangles(c.f["ptr"][1])]
        def lies_on(top, base):
            """Whether most of top's triangles lie in base's: each one's middle and corners on the plane of one of
            base's and inside it (a triangle beside base's in their plane, as a face beside a cheek, isn't)."""
            planes = []
            for a, b, c in triangles(base):
                u = [b[i] - a[i] for i in range(3)]
                v = [c[i] - a[i] for i in range(3)]
                n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
                length = math.sqrt(sum(x * x for x in n))
                if length:
                    planes.append(([x / length for x in n], a, b, c))
            def inside(p, n, a, b, c):
                """p on the triangle's plane, and within its edges (by half a unit)"""
                if abs(sum((p[i] - a[i]) * n[i] for i in range(3))) > 0.6:
                    return False
                for e0, e1 in ((a, b), (b, c), (c, a)):
                    edge = [e1[i] - e0[i] for i in range(3)]
                    out = [edge[1] * n[2] - edge[2] * n[1], edge[2] * n[0] - edge[0] * n[2], edge[0] * n[1] - edge[1] * n[0]]
                    size = math.sqrt(sum(x * x for x in out)) or 1
                    if sum((p[i] - e0[i]) * out[i] for i in range(3)) / size > 0.5:
                        return False
                return True
            def covered(p):
                return any(inside(p, *plane) for plane in planes)
            tris = triangles(top)
            mids = [tuple(sum(v[i] for v in t) / 3 for i in range(3)) for t in tris]
            return sum(covered(m) and all(covered(p) for p in t) for m, t in zip(mids, tris)) * 2 >= len(tris) > 0
        on, uses = {}, {}  # (a mesh list, a call's place): the times it's drawn on an earlier list, and drawn
        for bone, lay, order, cases, mesh in drawn:
            for pos, top in calls(mesh):
                uses[(mesh, pos)] = uses.get((mesh, pos), 0) + 1
                for bone2, lay2, order2, cases2, mesh2 in drawn:
                    if bone2 != bone or any(cases2.get(s, k) != k for s, k in cases.items()):
                        continue
                    # (the same triangles again, in any order, as a material drawn over another, have the same
                    # depths: the RDP passes them, and a decal over a base that's a cutout would miss where it's cut)
                    earlier = [base for pos2, base in calls(mesh2)
                               if (layer.get(lay2, 9), order2, pos2) < (layer.get(lay, 9), order, pos) and base != top
                               and not same_triangles(triangles(base), triangles(top))]
                    if any(lies_on(top, base) for base in earlier):
                        on[(mesh, pos)] = on.get((mesh, pos), 0) + 1
                        break
        # a mesh list is drawn in several places (a vanish cap's copy, all one layer): in decal mode only where it's
        # drawn on an earlier list in every one, or the base it's on would be drawn after it somewhere, unseen
        found = {}
        for (mesh, pos), n in on.items():
            if n == uses[(mesh, pos)]:
                found.setdefault(mesh, set()).add(pos)
        for mesh, places in found.items():
            out = []
            for i, c in enumerate(self.cmds[mesh]):
                if i in places:
                    out.append(Cmd("othermode", high=False, shift=10, n=2, data=0xC00))  # ZMODE_DEC
                out.append(c)
                if i in places:
                    out.append(Cmd("layermode"))
                    self.issue("triangles drawn on others, in decal mode", c.f["ptr"][1])
            self.cmds[mesh] = out

    def vertex_chains(self):
        """Which display lists leave vertices that a skinned one draws with: fast64's joints draw triangles
        between a bone's vertices and those its parent's display list loaded last, at the start of the buffer
        (as vanilla Mario's). The game draws a layer's display lists in the geo layout's order, so a skinned
        list's parents are the lists that last loaded vertices in its layer before it, on any of the switches'
        cases. Returns {parent: the highest slot a child of it reads}, and each list's slots read before it
        loads them."""
        inherited = {}
        for dl, cmds in self.cmds.items():
            loaded, before = set(), set()
            for c in cmds:
                if c.op == "vtx":
                    loaded |= set(range(c.f["v0"], c.f["v0"] + c.f["n"]))
                elif c.op == "tri":
                    before |= {v for t in c.f["tris"] for v in t if v not in loaded}
            inherited[dl] = before
        if not any(inherited.values()):
            return {}, inherited
        files = model_cost.Files(texts=["".join(f"const GeoLayout {n}[] = {{\n{''.join(self.emit_geo(n, w))}}};\n"
                                                for n, w in self.geos.items())])
        branched = {a[-1] for body in files.geos.values() for m, a in body if m in ("GEO_BRANCH", "GEO_BRANCH_AND_LINK")}
        keep = {}
        def units(dl, out):
            """The display lists that load or draw vertices, in the order dl runs them."""
            if any(c.op in ("vtx", "tri") for c in self.cmds.get(dl, [])):
                out.append(dl)
            for c in self.cmds.get(dl, []):
                if c.op == "dl" and c.f["ptr"] and c.f["ptr"][0] == "ptr" and c.f["ptr"][1] in self.cmds:
                    units(c.f["ptr"][1], out)
                    if c.f["branch"]:
                        break
            return out
        def walk(nodes, state):
            for macro, args, children in nodes:
                dl = None
                if macro in ("GEO_DISPLAY_LIST", "GEO_ANIMATED_PART", "GEO_BONE", "GEO_BONE_WITH_SCALE") or \
                        macro.endswith("_WITH_DL") or macro.endswith("_AND_DL"):
                    dl = model_cost.target(args[-1])
                if dl in self.cmds:
                    layer = args[0]
                    for u in units(dl, []):
                        for p in state.get(layer, ()):
                            if inherited[u]:
                                keep[p] = max(keep.get(p, -1), max(inherited[u]))
                        if any(c.op == "vtx" for c in self.cmds[u]):
                            state = {**state, layer: {u}}
                if macro == "GEO_SWITCH_CASE":
                    ends = [walk([child], state) for child in children]
                    state = {layer: set().union(*(e.get(layer, set()) for e in ends))
                             for layer in set().union(*ends)} if ends else state
                else:
                    state = walk(children, state)
            return state
        for root in self.geos:
            if root not in branched:
                walk(files.geo_children(root, {}), {})
        return keep, inherited

    def batch_vertices(self, dl, cmds, size, keep, pinned):
        """cmds with their triangles drawn in batches of vertices that fit the RSP's buffer (size: Fast3D's
        holds 16, F3DEX3's 56; DynOS's models load up to 64, which coopdx's PC renderer holds), each batch
        loading those it uses (as runs of consecutive ones) after the slots a skinned list reads from its parent
        (pinned), which stay. A list that fits is left as it is. A parent's last vertices (to slot keep) are
        loaded again after its batches, where its children read them. The RSP lights and transforms a vertex as
        it's loaded, so a triangle whose vertices were loaded before a command other than a load or a triangle
        (a light, a matrix) can't be loaded again after it: that stops the conversion."""
        if max((c.f["v0"] + c.f["n"] for c in cmds if c.op == "vtx"), default=0) <= size:
            return cmds
        base = max(pinned) + 1 if pinned else 0
        if size - base < 3:
            sys.exit(f"{dl}: its parent's vertices (slots 0-{base - 1}) leave no room in a {size}-vertex buffer")
        out, slots, tris, epoch = [], {v: ("pinned", v, 0) for v in pinned}, [], 0
        def flush():
            batch = []
            for t in tris + [None]:
                used = {v for u in batch + ([t] if t else []) for v in u if v[0] != "pinned"}
                if t is None or len(used) > size - base:
                    verts = sorted({v for u in batch for v in u if v[0] != "pinned"})
                    slot, runs = {}, []
                    for v in verts:
                        if runs and runs[-1][0] == v[0] and runs[-1][1] + runs[-1][2] == v[1]:
                            runs[-1][2] += 1
                        else:
                            runs.append([v[0], v[1], 1, base + len(slot)])
                        slot[v] = base + len(slot)
                    out.extend(Cmd("vtx", ptr=("ptr", a, i), n=k, v0=at) for a, i, k, at in runs)
                    pairs = [tuple(v[1] if v[0] == "pinned" else slot[v] for v in u) for u in batch]
                    out.extend(Cmd("tri", tris=pairs[i:i + 2]) for i in range(0, len(pairs), 2))
                    batch = []
                if t:
                    batch.append(t)
            tris.clear()
        final = {}
        for c in cmds:
            if c.op == "vtx":
                a, i = c.f["ptr"][1], c.f["ptr"][2]
                for k in range(c.f["n"]):
                    slots[c.f["v0"] + k] = (a, i + k, epoch)
                    final[c.f["v0"] + k] = (a, i + k)
            elif c.op == "tri":
                for t in c.f["tris"]:
                    if any(slots[v][0] != "pinned" and slots[v][2] != epoch for v in t):
                        sys.exit(f"{dl}: a triangle whose vertices were loaded before another command")
                    tris.append(tuple(slots[v][:2] if slots[v][0] != "pinned" else slots[v] for v in t))
            elif c.op == "end" and keep is not None:
                if tris:
                    flush()
                runs = []
                for v in range(keep + 1):
                    if v not in final:
                        continue
                    a, i = final[v]
                    if runs and runs[-1][0] == a and runs[-1][1] + runs[-1][2] == i and runs[-1][3] + runs[-1][2] == v:
                        runs[-1][2] += 1
                    else:
                        runs.append([a, i, 1, v])
                out.extend(Cmd("vtx", ptr=("ptr", a, i), n=k, v0=at) for a, i, k, at in runs)
                out.append(c)
            else:
                if tris:
                    flush()
                epoch += 1
                out.append(c)
        if tris:
            flush()
        if drawn(cmds, pinned, keep) != drawn(out, pinned, keep):
            sys.exit(f"{dl}: its batches draw other triangles than it did (a bug here)")
        return out

    def two_cycles(self):
        """fast64's one-cycle combines that read a second texture (TEXEL1), which the RDP has only in two-cycle mode
        (in one, TEXEL1 is the next pixel's TEXEL0): the material made two-cycle, its second cycle passing the
        first's through (n64/tools/rdp_models.py then passes the blender's first cycle). fast64's lists set a
        material in a list of its own and draw its triangles in the next its mesh list calls: after those, the
        mesh list sets the layer's render mode again, in one cycle (n64/port.h's gsSPN64LayerMode), or the
        materials it draws next would be in two cycles, blending in the first."""
        PASS = ["0", "0", "0", "COMBINED", "0", "0", "0", "COMBINED"]
        two = set()
        for name, cmds in self.cmds.items():
            cycles2, out = False, []
            for c in cmds:
                if c.op == "othermode" and c.f["high"] and (c.f["shift"], c.f["n"]) == (20, 2):
                    cycles2 = c.f["data"] == 0x100000
                    if cycles2:
                        two.add(name)
                elif c.op == "combine" and not cycles2 and any(a in ("TEXEL1", "TEXEL1_ALPHA") for a in c.f["lerp"][:8]):
                    out.append(Cmd("othermode", high=True, shift=20, n=2, data=0x100000))
                    c.f["lerp"][8:] = PASS
                    cycles2 = True
                    two.add(name)
                    self.issue("one-cycle combines with two textures, drawn in two cycles", name)
                out.append(c)
            self.cmds[name] = out
        for name, cmds in self.cmds.items():
            out, after = [], False
            for c in cmds:
                if c.op == "end" and (after or (name in two and any(d.op == "tri" for d in cmds))):
                    out.append(Cmd("layermode"))
                    after = False
                out.append(c)
                if c.op == "dl" and c.f["ptr"] and c.f["ptr"][0] == "ptr":
                    if c.f["ptr"][1] in two:
                        after = True
                    elif after:
                        out.append(Cmd("layermode"))
                        after = False
            self.cmds[name] = out

    def make_palettes(self):
        """Each palette's colors, from the CI textures read through it; each CI texture's palette. A palette has no
        more colors than its TLUT load loads (fast64's count, past which the RDP reads whatever TMEM has): the PNG's
        transparent texels, of several colors (the RDP's 16-bit colors make any transparent), one color, the most
        common of theirs, and then, if there are still too many, the colors quantized to that many."""
        users, self.palette_count = {}, {}
        for name, t in self.textures.items():
            if t["fmt"] != 2:
                continue
            if len(t["palettes"]) != 1:
                sys.exit(f"{name} is read through {len(t['palettes'])} palettes")
            pal, count = next(iter(t["palettes"]))
            t["palette"] = pal
            users.setdefault(pal, []).append(name)
            self.palette_count[pal] = max(self.palette_count.get(pal, 0), count)
        self.palette_data = {}
        for pal, names in users.items():
            n = min(16 if all(BITS[self.textures[t]["siz"]] == 4 for t in names) else 256, self.palette_count[pal])
            clear = {}
            for t in names:
                for p in self.textures[t]["px"]:
                    if not rgba16(p) & 1:
                        clear[rgba16(p)] = clear.get(rgba16(p), 0) + 1
            if len(clear) > 1:
                one = rgba_from16(max(clear, key=clear.get))
                for t in names:
                    self.textures[t]["px"] = [p if rgba16(p) & 1 else one for p in self.textures[t]["px"]]
            colors = {}
            for t in names:
                for p in self.textures[t]["px"]:
                    colors[rgba16(p)] = colors.get(rgba16(p), 0) + 1
            if len(colors) > n:
                self.issue("palettes quantized (more colors than its TLUT load loads)", f"{pal}: {len(colors)} to {n}")
                mapping = quantize(colors, n)
                for t in names:
                    self.textures[t]["px"] = [rgba_from16(mapping[rgba16(p)]) for p in self.textures[t]["px"]]
                values = sorted(set(mapping.values()))
            else:
                values = sorted(colors)
            self.palette_data[pal] = values

    def tmem_bytes(self, t, use):
        """What a use of t takes of TMEM: the whole texture for a load block, the rectangle for a load tile."""
        load, load_tile = use[0], use[1]
        if load.op == "loadtile":
            return ((load.f["lrt"] - load.f["ult"]) // 4 + 1) * load_tile.f["line"] * 8
        return t["w"] * t["h"] * BITS[t["siz"]] // 8

    def fit_tmem(self):
        """Textures made 16-bit, then halved, until each group's fit TMEM (the module's comment)."""
        for t in self.textures.values():
            t["was"] = (t["w"], t["h"], BITS[t["siz"]])
            if t["fmt"] == 0 and t["siz"] == 3 and all(u[0].op == "loadblock" for u in t["uses"]):
                t["siz"] = 2  # 16-bit, as the console's Toad's faces (and rdp_models.py, which takes no other)
        changed = set()
        for g, (dl, group) in enumerate(self.groups):
            uses = {}
            for tex, use in group:
                uses.setdefault(tex, use)
            limit = 2048 if any(self.textures[n]["fmt"] == 2 for n in uses) else 4096
            def total():
                return sum((self.tmem_bytes(self.textures[n], u) + 7) // 8 * 8 for n, u in uses.items())
            spans = sorted((u[1].f["tmem"] * 8, u[1].f["tmem"] * 8 + self.tmem_bytes(self.textures[n], u))
                           for n, u in uses.items())
            overlap = any(a[1] > b[0] for a, b in zip(spans, spans[1:]))
            if total() <= limit and not overlap:
                continue
            changed.add(g)
            tried = set()
            while total() > limit:
                blocks = [n for n, u in uses.items() if u[0].op == "loadblock" and self.textures[n]["w"] *
                          self.textures[n]["h"] > 64]
                if not blocks:  # rectangles: the largest cut to what it's read of, or made IA 8-bit
                    rects = sorted((n for n, u in uses.items() if u[0].op == "loadtile"),
                                   key=lambda n: (-self.tmem_bytes(self.textures[n], uses[n]), n))
                    step = next(((n, s) for n in rects for s in ("crop", "ia8") if (n, s) not in tried), None)
                    while step is not None:
                        tried.add(step)
                        if (self.crop(step[0], dl) if step[1] == "crop" else self.ia8(step[0], dl)):
                            break
                        step = next(((n, s) for n in rects for s in ("crop", "ia8") if (n, s) not in tried), None)
                    if step is not None:
                        continue
                    self.issue("textures that don't fit TMEM (loaded as rectangles, left as they are)",
                               f"{', '.join(uses)} in {dl}: {total()} bytes")
                    break
                n = max(blocks, key=lambda n: (self.tmem_bytes(self.textures[n], uses[n]), n))
                t = self.textures[n]
                axis = "w" if t["w"] >= t["h"] else "h"
                t["w"], t["h"], t["px"] = halve(t["w"], t["h"], t["px"], axis, t["fmt"] != 2)
        for n, t in self.textures.items():
            if (t["w"], t["h"], BITS[t["siz"]]) != t["was"]:
                self.issue("textures made smaller to fit TMEM", f"{n} {t['was'][0]}x{t['was'][1]} {t['was'][2]}-bit "
                           f"to {t['w']}x{t['h']} {BITS[t['siz']]}-bit")
        # A changed group's textures one after another from TMEM's start; every load and tile of a texture
        # made smaller as it is now.
        for g, (dl, group) in enumerate(self.groups):
            place, at = {}, 0
            for tex, use in group:
                if tex not in place:
                    place[tex] = at
                    at += (self.tmem_bytes(self.textures[tex], use) + 7) // 8
            for tex, (load, load_tile, tile, size) in group:
                self.refit(self.textures[tex], load, load_tile, tile, size, place[tex] if g in changed else None)

    def material_texels(self, dl):
        """The texels the triangles drawn with material dl read, (s0, s1, t0, t1) in its texture's tile's
        coordinates (the vertices' at gsSPTexture's scale, before the tile's shift and origin): those of the
        triangle lists after its call in each mesh list that calls it (fast64's: the material, its triangles, its
        revert); None if there's none, or a vertex isn't one its list loads (a skinned joint's, from its parent)."""
        scale = next(((c.f["s"], c.f["t"]) for c in self.cmds[dl] if c.op == "texture"), None)
        if scale != (0xFFFF, 0xFFFF):
            return None
        st = []
        for cmds in self.cmds.values():
            calls = [c.f["ptr"][1] for c in cmds if c.op == "dl" and c.f["ptr"] and c.f["ptr"][0] == "ptr"]
            for i, name in enumerate(calls):
                if name != dl:
                    continue
                for tri in calls[i + 1:]:
                    if tri not in self.cmds or not any(c.op == "tri" for c in self.cmds[tri]):
                        break
                    slots = {}
                    for c in self.cmds[tri]:
                        if c.op == "vtx":
                            for k in range(c.f["n"]):
                                slots[c.f["v0"] + k] = self.vertices[c.f["ptr"][1]][c.f["ptr"][2] + k]
                        elif c.op == "tri":
                            for v in (v for tr in c.f["tris"] for v in tr):
                                if v not in slots:
                                    return None
                                st.append((slots[v][4] / 32, slots[v][5] / 32))
        if not st:
            return None
        return (min(s for s, _ in st), max(s for s, _ in st), min(t for _, t in st), max(t for _, t in st))

    def crop(self, n, dl):
        """Texture n, loaded as a rectangle by material dl alone, cut to the texels its triangles read and the next
        (the RDP's filter reads three of four), if they're inside it (none read wrapped or clamped): its load loads
        the cut whole, and its tiles' sizes start where the cut is, so the vertices' coordinates read the same
        texels. An atlas's cell (Donkey Kong's tongue, 30x27 of a face's 352x64)."""
        t = self.textures[n]
        if t["fmt"] == 2 or len({id(u[0]) for u in t["uses"]}) != 1:
            return False
        texels = self.material_texels(dl)
        if texels is None or any(u[2].f["shifts"] or u[2].f["shiftt"] or u[3] is None for u in t["uses"]):
            return False
        origin = (t["uses"][0][3].f["uls"] / 4, t["uses"][0][3].f["ult"] / 4)
        if any((u[3].f["uls"], u[3].f["ult"]) != (t["uses"][0][3].f["uls"], t["uses"][0][3].f["ult"])
               for u in t["uses"]):
            return False
        s0, s1, t0, t1 = texels[0] - origin[0], texels[1] - origin[0], texels[2] - origin[1], texels[3] - origin[1]
        if s0 < 0 or t0 < 0 or s1 > t["w"] - 2 or t1 > t["h"] - 2:
            return False
        x0, y0 = int(s0), int(t0)
        w, h = int(s1) + 2 - x0, int(t1) + 2 - y0
        if (w, h) == (t["w"], t["h"]):
            return False
        t["px"] = [t["px"][(y0 + y) * t["w"] + x0 + x] for y in range(h) for x in range(w)]
        t["w"], t["h"], t["rect"] = w, h, True
        load, load_tile = t["uses"][0][0], t["uses"][0][1]
        load.f.update(uls=0, ult=0, lrs=(w - 1) << 2, lrt=(h - 1) << 2)
        line = (w * BITS[t["siz"]] + 63) // 64
        load_tile.f["line"] = line
        for _, _, tile, size in t["uses"]:  # the cut's texels where they were, read without a mask (none wraps)
            tile.f.update(line=line, masks=0, maskt=0)
            size.f.update(uls=size.f["uls"] + (x0 << 2), ult=size.f["ult"] + (y0 << 2),
                          lrs=size.f["uls"] + ((x0 + w - 1) << 2), lrt=size.f["ult"] + ((y0 + h - 1) << 2))
        return True

    def ia8(self, n, dl):
        """Texture n, loaded as a rectangle, grey (a 16-bit one's every texel r = g = b), made IA 8-bit: half its
        bytes, as many texels (4-bit intensity and alpha: Spike's logo, black, white and clear, exactly)."""
        t = self.textures[n]
        if t["fmt"] != 0 or BITS[t["siz"]] != 16 or any(p[0] != p[1] or p[1] != p[2] for p in t["px"]):
            return False
        t["fmt"], t["siz"], t["rect"] = 3, 1, True
        line = (t["w"] * 8 + 63) // 64
        for c in self.cmds[dl]:
            if c.op == "timg" and c.f.get("tex") == n:
                c.f.update(fmt=3, siz=1)
        for _, load_tile, tile, _ in t["uses"]:
            load_tile.f.update(fmt=3, siz=1, line=line)
            tile.f.update(fmt=3, siz=1, line=line)
        return True

    def refit(self, t, load, load_tile, tile, size, tmem):
        """A use of t: its load, load tile, render tile and tile size made to fit its format and size now."""
        w, h, b = t["w"], t["h"], BITS[t["siz"]]
        ow, oh, ob = t["was"]
        if tmem is not None:
            load_tile.f["tmem"] = tile.f["tmem"] = tmem
        if (w, h, b) == (ow, oh, ob) or t.get("rect"):  # a rectangle's, cut or made IA (crop, ia8)
            return
        if load.op != "loadblock":
            sys.exit(f"{tile}: a texture loaded as a rectangle can't be made smaller")
        if id(tile) in t.setdefault("refit", set()):
            return
        t["refit"].add(id(tile))
        load_bits = 32 if b == 32 else 16
        texels = w * h * b // load_bits
        load.f["lrs"] = texels - 1
        words = max(1, w * b // 64)
        load.f["dxt"] = ((1 << 11) + words - 1) // words
        if b < 32:
            load_tile.f["siz"] = 2
        tile.f["siz"] = t["siz"]
        tile.f["line"] = (w * b // 8 + 7) // 8 if b < 32 else (w * 2 + 7) // 8
        for axis, done in (("w", ow // w), ("h", oh // h)):
            steps = int(math.log2(done))
            if not steps:
                continue
            m, s = ("masks", "shifts") if axis == "w" else ("maskt", "shiftt")
            tile.f[m] = max(0, tile.f[m] - steps)
            shift = tile.f[s]
            if shift == 0 or shift <= 10:
                shift += steps
            else:
                shift = shift + steps if shift + steps < 16 else shift + steps - 16
            tile.f[s] = shift
            if size:
                lr, ul = ("lrs", "uls") if axis == "w" else ("lrt", "ult")
                size.f[lr] = ((size.f[lr] - size.f[ul] + 4) >> steps) + size.f[ul] - 4

    # --- Writing -----------------------------------------------------------------------------------------------

    def pointer(self, p, where):
        if p is None:
            return "NULL"
        if p[0] == "func":
            return self.funcs[p[1]]
        if p[0] == "lua":
            self.issue("Lua functions (need a C function of the name)", p[1])
            return p[1]
        name, off = self.alias.get(p[1], p[1]), p[2]
        if name in self.lights:
            return f"&{name}.l[0]" if off == 1 else f"&{name}.a"
        if name in self.lights_t or name in self.ambients_t:
            return f"&{name}"
        if name in self.vertices:
            return f"{name} + {off}"
        if name in self.dls or name in self.geos or name in self.texlists:
            return name
        if self.tex_name(name) in self.pngs or name in self.palettes:
            return self.tex_name(name)  # a texture's (its texture image's commands name the copy they load)
        self.issue("names the files don't have (the game's own, by name)", f"{name} (in {where})")
        return name

    def emit_cmd(self, c, dl):
        f = c.f
        if c.op == "vtx":
            return [f"gsSPVertex({self.pointer(f['ptr'], dl)}, {f['n']}, {f['v0']})"]
        if c.op == "tri":
            if len(f["tris"]) == 1:
                return ["gsSP1Triangle({}, {}, {}, 0)".format(*f["tris"][0])]
            return ["gsSP2Triangles({}, {}, {}, 0, {}, {}, {}, 0)".format(*f["tris"][0], *f["tris"][1])]
        if c.op == "envrgb":
            r, g, b = f["rgb"]
            return [f"gsSPN64PlayerColor({self.color_site((SITE_ENV_RGB, 0, 0, 0, r << 16 | g << 8 | b, 0))})"]
        if c.op == "copylight":
            return [f"gsSPCopyLightEXT({f['dst']}, {f['src']})"]
        if c.op == "ppart":
            m, l, alpha = self.prim if f["color"] == 0 else (0, 0, 0)
            kind = SITE_PRIM_PART if f["color"] == 0 else SITE_ENV_PART
            return [f"gsSPN64PlayerColor({self.color_site((kind, f['part'], f['offset'], alpha, 0, m << 8 | l))})"]
        if c.op == "texture":
            return [f"gsSPTexture({f['s']}, {f['t']}, {f['level']}, {f['tile']}, {f['on']})"]
        if c.op == "geometry":
            out = []
            for bit, macro in ((f["clear"], "gsSPClearGeometryMode"), (f["set"], "gsSPSetGeometryMode")):
                if not bit:
                    continue
                names = [n for v, n in GEOMETRY if bit & v]
                if bit & ~sum(v for v, _ in GEOMETRY):
                    names.append(f"0x{bit & ~sum(v for v, _ in GEOMETRY):X}")
                    self.issue("unknown geometry mode bits", names[-1])
                out.append(f"{macro}({' | '.join(names)})")
            return out
        if c.op == "numlights":
            return [f"gsSPNumLights(NUMLIGHTS_{f['n']})"]
        if c.op == "light":
            return [f"gsSPLight({self.pointer(f['ptr'], dl)}, {f['n']})"]
        if c.op == "dl":
            target = self.pointer(f["ptr"], dl) if f["ptr"] else f"0x{f['raw']:08X}"
            return [f"gsSP{'BranchList' if f['branch'] else 'DisplayList'}({target})"]
        if c.op == "end":
            return ["gsSPEndDisplayList()"]
        if c.op == "othermode":
            table = OTHER_H if f["high"] else OTHER_L
            if (f["shift"], f["n"]) in table and f["data"] in table[(f["shift"], f["n"])][1]:
                macro, names = table[(f["shift"], f["n"])]
                return [f"{macro}({names[f['data']]})"]
            if not f["high"] and (f["shift"], f["n"]) == (3, 29):
                return [f"gsDPSetRenderMode(0x{f['data']:08X}, 0)"]
            which = "G_SETOTHERMODE_H" if f["high"] else "G_SETOTHERMODE_L"
            return [f"gsSPSetOtherMode({which}, {f['shift']}, {f['n']}, 0x{f['data']:X})"]
        if c.op in ("loadsync", "pipesync", "tilesync"):
            return [{"loadsync": "gsDPLoadSync()", "pipesync": "gsDPPipeSync()", "tilesync": "gsDPTileSync()"}[c.op]]
        if c.op == "loadtlut":
            return ["gsDPLoadSync()", f"gsDPLoadTLUTCmd({f['tile']}, {f['count']})"]
        if c.op in ("tilesize", "loadtile"):
            macro = "gsDPSetTileSize" if c.op == "tilesize" else "gsDPLoadTile"
            out = ["gsDPLoadSync()"] if c.op == "loadtile" else []
            return out + [f"{macro}({f['tile']}, {f['uls']}, {f['ult']}, {f['lrs']}, {f['lrt']})"]
        if c.op == "loadblock":
            return ["gsDPLoadSync()", f"gsDPLoadBlock({f['tile']}, {f['uls']}, {f['ult']}, {f['lrs']}, {f['dxt']})"]
        if c.op == "settile":
            mode = lambda m: ("G_TX_CLAMP" if m & 2 else "G_TX_WRAP") + " | " + ("G_TX_MIRROR" if m & 1 else "G_TX_NOMIRROR")
            return [f"gsDPSetTile({FMT[f['fmt']]}, {SIZ[f['siz']]}, {f['line']}, {f['tmem']}, {f['tile']}, "
                    f"{f['palette']}, {mode(f['cmt'])}, {f['maskt']}, {f['shiftt']}, {mode(f['cms'])}, "
                    f"{f['masks']}, {f['shifts']})"]
        if c.op in ("fillcolor", "fogcolor", "blendcolor", "envcolor"):
            macro = {"fogcolor": "gsDPSetFogColor", "blendcolor": "gsDPSetBlendColor", "envcolor": "gsDPSetEnvColor"}
            if c.op == "fillcolor":
                return ["gsDPSetFillColor(0x{:02X}{:02X}{:02X}{:02X})".format(*f["rgba"])]
            return ["{}({}, {}, {}, {})".format(macro[c.op], *f["rgba"])]
        if c.op == "primcolor":
            return ["gsDPSetPrimColor({}, {}, {}, {}, {}, {})".format(f["m"], f["l"], *f["rgba"])]
        if c.op == "combine":
            return [f"gsDPSetCombineLERP({', '.join(f['lerp'])})"]
        if c.op == "timg":
            ptr, t = f["ptr"], self.textures.get(f.get("tex"))
            if t and BITS[t["siz"]] == 16 and t["was"][2] == 32 and f["siz"] == 3:
                f["siz"] = 2  # a 32-bit texture made 16-bit (its load block's image)
            if t and f["width"] > 1 and t["w"] != t["was"][0]:
                f["width"] = t["w"]
            return [f"gsDPSetTextureImage({FMT[f['fmt']]}, {SIZ[f['siz']]}, {f['width']}, "
                    f"{self.alias.get(f['tex'], f['tex']) if t else self.pointer(ptr, dl)})"]
        if c.op == "noop":
            return ["gsSPNoOp()"]
        if c.op == "dropped":
            return []
        if c.op == "layermode":
            return ["gsSPN64LayerMode()"]
        raise ValueError(c.op)

    def write(self, out):
        self.alias = {}
        os.makedirs(os.path.join(out, "textures"), exist_ok=True)
        model = [f"// Made by n64/tools/dynos_to_c.py from {', '.join(sorted(self.sources))}\n"]
        sizes = {"textures": 0, "palettes": 0, "lights": 0, "vertices": 0, "display lists": 0, "geo layouts": 0}
        for name, (amb, col, d) in self.lights.items():
            model.append(f"static const Lights1 {name} = gdSPDefLights1({amb[0]}, {amb[1]}, {amb[2]}, "
                         f"{col[0]}, {col[1]}, {col[2]}, {d[0]}, {d[1]}, {d[2]});\n")
            sizes["lights"] += 24
        for name, (col, d) in self.lights_t.items():
            model.append(f"static const Light {name} = {{{{ {{{col[0]}, {col[1]}, {col[2]}}}, 0, "
                         f"{{{col[0]}, {col[1]}, {col[2]}}}, 0, {{{d[0]}, {d[1]}, {d[2]}}}, 0 }}}};\n")
            sizes["lights"] += 16
        for name, col in self.ambients_t.items():
            model.append(f"static const Ambient {name} = {{{{ {{{col[0]}, {col[1]}, {col[2]}}}, 0, "
                         f"{{{col[0]}, {col[1]}, {col[2]}}}, 0 }}}};\n")
            sizes["lights"] += 8
        for pal, values in self.palette_data.items():  # as long as its TLUT load, which reads that many
            values = values + [0] * (self.palette_count[pal] - len(values))
            model.append(f"ALIGNED8 static const Texture {pal}[] = {{\n" +
                         "".join(f"0x{v >> 8:02x},0x{v & 255:02x}," for v in values) + "\n};\n")
            sizes["palettes"] += len(values) * 2
        for name in self.palettes - set(self.palette_data):
            model.append(f"ALIGNED8 static const Texture {name}[] = {{ 0 }};\n")
        first = {}
        for name, t in self.textures.items():
            pal = self.palette_data.get(t.get("palette")) if t["fmt"] == 2 else None
            data = encode(t["fmt"], t["siz"], t["px"], pal)
            kind = f"{FMT_NAME[t['fmt']]}{BITS[t['siz']]}"
            if (kind, data) in first:  # the same texture under another name (a body's and its caps' files)
                self.alias[name] = first[(kind, data)]
                continue
            first[(kind, data)] = name
            path = os.path.join(out, "textures", f"{name}.{kind}")
            open(path + ".inc.c", "w").write(",".join(f"0x{b:02x}" for b in data) + ",\n")
            open(path + ".png", "wb").write(png_encode(t["w"], t["h"], t["px"]))
            model.append(f"ALIGNED8 static const Texture {name}[] = {{\n#include \"textures/{name}.{kind}.inc.c\"\n}};\n")
            sizes["textures"] += len(data)
        for name, items in self.texlists.items():
            model.append(f"static const Texture *const {name}[] = {{ " +
                         ", ".join(self.pointer(p, name) for p in items) + " };\n")
        seen = {}
        for name, vtx in self.vertices.items():
            if tuple(vtx) in seen:
                self.alias[name] = seen[tuple(vtx)]
                continue
            seen[tuple(vtx)] = name
            model.append(f"static const Vtx {name}[] = {{\n" + "".join(
                f"    {{{{{{{x}, {y}, {z}}}, {fl}, {{{s}, {t}}}, {{0x{r & 255:X}, 0x{g & 255:X}, 0x{b & 255:X}, "
                f"0x{a:X}}}}}}},\n" for x, y, z, fl, s, t, r, g, b, a in vtx) + "};\n")
            sizes["vertices"] += len(vtx) * 16
        seen = {}
        for name in self.dl_order():  # those a list calls first, so it calls the one copy of each
            lines = self.emit_dl(name)
            if tuple(lines) in seen:
                self.alias[name] = seen[tuple(lines)]
                continue
            seen[tuple(lines)] = name
            model.append(f"static const Gfx {name}[] = {{\n" + "".join(f"    {m},\n" for m in lines) + "};\n")
            sizes["display lists"] += len(lines) * 8
        if len(self.color_sites) > 64:
            sys.exit(f"{len(self.color_sites)} player colors, more than the game makes (src/game/mario_misc.c's 64)")
        if self.color_sites:
            words = [len(self.color_sites)]
            for kind, part, offset, alpha, rgb, ml in self.color_sites:
                words += [kind << 24 | part << 16 | offset << 8 | alpha, rgb << 8, ml]
            model.append("/* The player colors the lists set (gsSPN64PlayerColor, n64/port.h), each where a list of coopdx's\n"
                         " * copied a player part's color into the primitive or environment color (gsSPCopyPlayerPartToColor)\n"
                         " * or set the environment's but its alpha (gsDPSetEnvRGB): a count, then each one's kind << 24 | part\n"
                         " * << 16 | light or ambient << 8 | the primitive's alpha, its RGB << 8, the primitive's level << 8 |\n"
                         " * fraction. src/game/mario_misc.c makes them for the player drawn, with its alpha (the vanish cap). */\n"
                         "const u32 n64_color_sites[] = {\n" +
                         "".join(f"    0x{w:08X},\n" for w in words) + "};\n")
            sizes["display lists"] += len(words) * 4
        open(os.path.join(out, "model.inc.c"), "w").write("\n".join(model))
        geo = [f"// Made by n64/tools/dynos_to_c.py from {', '.join(sorted(self.sources))}\n"]
        self.alias.update(self.tops)
        for name in self.geo_order():  # each after those it branches to; each file's own by the file's name
            body = self.emit_geo(name, self.geos[name])
            decl = f"const GeoLayout {self.tops[name]}[]" if name in self.tops else f"static const GeoLayout {name}[]"
            geo.append(f"{decl} = {{\n" + "".join(body) + "};\n")
            sizes["geo layouts"] += len(self.geos[name]) * 4
        open(os.path.join(out, "geo.inc.c"), "w").write("\n".join(geo))
        return sizes

    def dl_order(self):
        """The display lists, each after those it calls (static arrays can't be declared before they're
        defined)."""
        order, done = [], set()
        def visit(name, path):
            if name in done:
                return
            if name in path:
                sys.exit(f"display lists call one another in a loop: {' > '.join(path + [name])}")
            for c in self.cmds[name]:
                p = c.f.get("ptr") if c.op == "dl" else None
                if p and p[0] == "ptr" and p[1] in self.cmds:
                    visit(p[1], path + [name])
            done.add(name)
            order.append(name)
        for name in self.cmds:
            visit(name, [])
        return order

    def geo_order(self):
        order, done = [], set()
        def visit(name):
            if name in done:
                return
            done.add(name)
            for _, p in self.geos[name]:
                if p and p[0] == "ptr" and p[1] in self.geos:
                    visit(p[1])
            order.append(name)
        for name in self.geos:
            visit(name)
        return order

    def color_site(self, site):
        """The index of one of the player colors the lists set (n64_color_sites, written after them)."""
        return self.color_sites.setdefault(site, len(self.color_sites))

    def emit_dl(self, name):
        """name's commands as macros, a player part's two light copies as coopdx's models write them."""
        cmds, lines, i = self.cmds[name], [], 0
        self.prim = (0, 0, 255)  # the primitive color's level, fraction and alpha, which a player's color keeps
        while i < len(cmds):
            c = cmds[i]
            if c.op == "primcolor":
                self.prim = (c.f["m"], c.f["l"], c.f["rgba"][3])
            n = cmds[i + 1] if i + 1 < len(cmds) else None
            if (c.op == "copylight" and n and n.op == "copylight" and c.f["dst"] == 1 and n.f["dst"] == 2 and
                    c.f["src"] % 2 == 1 and n.f["src"] == c.f["src"] + 1 and 3 <= c.f["src"] <= 17):
                lines.append(f"gsSPCopyLightsPlayerPart({PART[(c.f['src'] - 3) // 2]})")
                i += 2
                continue
            lines += self.emit_cmd(c, name)
            i += 1
        return lines

    def emit_geo(self, name, words):
        out, depth, i = [], 1, 0
        def h(v):  # a signed 16-bit half
            return v - 0x10000 if v & 0x8000 else v
        def hh(w):  # CMD_HH(a, b) on a little-endian PC: a | b << 16 (include/command_macros_base.h)
            return h(w & 0xFFFF), h(w >> 16)
        def ptr(j):
            return self.pointer(words[j][1], name) if words[j][1] else (
                "NULL" if words[j][0] == 0 else f"(void *) 0x{words[j][0]:08X}")
        def put(text):
            out.append("   " * depth + text + ",\n")
        while i < len(words):
            w = words[i][0]
            op, b, half = w & 255, (w >> 8) & 255, h(w >> 16)  # CMD_BBH(op, b, half): op | b << 8 | half << 16
            layer = lambda: LAYERS[b & 15] if (b & 15) < 8 else str(b & 15)
            if op == 0x00:
                put(f"GEO_BRANCH_AND_LINK({ptr(i + 1)})"); i += 2
            elif op == 0x01:
                put("GEO_END()"); i += 1
            elif op == 0x02:
                put(f"GEO_BRANCH({b}, {ptr(i + 1)})"); i += 2
            elif op == 0x03:
                put("GEO_RETURN()"); i += 1
            elif op == 0x04:
                put("GEO_OPEN_NODE()"); depth += 1; i += 1
            elif op == 0x05:
                depth -= 1; put("GEO_CLOSE_NODE()"); i += 1
            elif op == 0x0B:
                put("GEO_NODE_START()"); i += 1
            elif op == 0x0C:
                put(f"GEO_ZBUFFER({b})"); i += 1
            elif op == 0x0D:
                put("GEO_RENDER_RANGE({}, {})".format(*hh(words[i + 1][0]))); i += 2
            elif op in (0x0E, 0x22):
                if words[i + 1][1] and words[i + 1][1][0] == "lua":
                    self.lua_usage[words[i + 1][1][1]] = "switch"
                put(f"GEO_SWITCH_CASE({half}, {ptr(i + 1)})"); i += 2
            elif op == 0x10:
                kind, dl = (b >> 4) & 7, b & 0x80
                lay = LAYERS[b & 15] if (b & 15) < 8 else str(b & 15)
                if kind == 0:
                    t = hh(words[i + 1][0]) + hh(words[i + 2][0]) + hh(words[i + 3][0])
                    args = f"{lay}, " + ", ".join(map(str, t))
                    n = 4
                    macro = "GEO_TRANSLATE_ROTATE"
                elif kind in (1, 2):
                    args = f"{lay}, {half}, " + ", ".join(map(str, hh(words[i + 1][0])))
                    n = 2
                    macro = "GEO_TRANSLATE" if kind == 1 else "GEO_ROTATE"
                else:
                    args, n, macro = f"{lay}, {half}", 1, "GEO_ROTATE_Y"
                if dl:
                    put(f"{macro}_WITH_DL({args}, {ptr(i + n)})"); i += n + 1
                else:
                    put(f"{macro}({args})"); i += n
            elif op in (0x11, 0x12, 0x14):
                macro = {0x11: "GEO_TRANSLATE_NODE", 0x12: "GEO_ROTATION_NODE", 0x14: "GEO_BILLBOARD_WITH_PARAMS"}[op]
                args = f"{layer()}, {half}, " + ", ".join(map(str, hh(words[i + 1][0])))
                if b & 0x80:
                    put(f"{macro}{'_AND_DL' if op == 0x14 else '_WITH_DL'}({args}, {ptr(i + 2)})"); i += 3
                else:
                    put(f"{macro}({args})"); i += 2
            elif op == 0x13:
                put(f"GEO_ANIMATED_PART({layer()}, {half}, " + ", ".join(map(str, hh(words[i + 1][0]))) +
                    f", {ptr(i + 2)})"); i += 3
            elif op == 0x15:
                put(f"GEO_DISPLAY_LIST({layer()}, {ptr(i + 1)})"); i += 2
            elif op == 0x16:
                put(f"GEO_SHADOW({half}, " + ", ".join(map(str, hh(words[i + 1][0]))) + ")"); i += 2
            elif op == 0x17:
                put("GEO_RENDER_OBJ()"); i += 1
            elif op in (0x18, 0x23):
                if words[i + 1][1] and words[i + 1][1][0] == "lua":
                    self.lua_usage.setdefault(words[i + 1][1][1], "asm")
                put(f"GEO_ASM({half}, {ptr(i + 1)})"); i += 2
            elif op == 0x1C:
                put(f"GEO_HELD_OBJECT({b}, {half}, " + ", ".join(map(str, hh(words[i + 1][0]))) +
                    f", {ptr(i + 2)})"); i += 3
            elif op == 0x1D:
                if b & 0x40:
                    args = f"{layer()}, " + ", ".join(f"0x{words[i + k][0]:X}" for k in (1, 2, 3))
                    n, macro = 4, "GEO_SCALE_XYZ"
                else:
                    args, n, macro = f"{layer()}, 0x{words[i + 1][0]:X}", 2, "GEO_SCALE"
                if b & 0x80:
                    put(f"{macro}_WITH_DL({args}, {ptr(i + n)})"); i += n + 1
                else:
                    put(f"{macro}({args})"); i += n
            elif op == 0x20:
                put(f"GEO_CULLING_RADIUS({w >> 16})"); i += 1
            elif op == 0x24:
                t = hh(words[i + 1][0]) + hh(words[i + 2][0]) + hh(words[i + 3][0])
                if b & 0x80:
                    s = ", ".join(f"0x{words[i + k][0]:X}" for k in (4, 5, 6))
                    put(f"GEO_BONE_WITH_SCALE({LAYERS[b & 15]}, {', '.join(map(str, t))}, {s}, {ptr(i + 7)})"); i += 8
                else:
                    put(f"GEO_BONE({LAYERS[b & 15]}, {', '.join(map(str, t))}, {ptr(i + 4)})"); i += 5
            else:
                sys.exit(f"{name}: geo command 0x{op:02X} at word {i}, which this doesn't write")
        return out

    def stats(self):
        tris = sum(len(c.f["tris"]) for cmds in self.cmds.values() for c in cmds if c.op == "tri")
        loads = [c.f["n"] for cmds in self.cmds.values() for c in cmds if c.op == "vtx"]
        return {"triangles": tris, "vertices": sum(len(v) for n, v in self.vertices.items() if n not in self.alias),
                "vertex loads": len(loads), "largest load": max(loads, default=0),
                "textures": {n: {"format": f"{FMT_NAME[t['fmt']]}{BITS[t['siz']]}", "size": [t["w"], t["h"]],
                                 "was": list(t["was"])} for n, t in self.textures.items()}}


def main():
    args = sys.argv[1:]
    report, vertex_buffer = None, 16
    if "--report" in args:
        i = args.index("--report")
        report = args[i + 1]
        del args[i:i + 2]
    if "--vertex-buffer" in args:
        i = args.index("--vertex-buffer")
        vertex_buffer = int(args[i + 1])
        del args[i:i + 2]
    if len(args) < 2:
        sys.exit(__doc__)
    out, paths = args[0], args[1:]
    conv = Converter(paths, vertex_buffer)
    conv.sources = [os.path.basename(p) for p in paths]
    sizes = conv.write(out)
    result = {"sources": conv.sources, "bytes": sizes, "total bytes": sum(sizes.values()), **conv.stats(),
              "geo layouts": list(conv.geos),
              "issues": {k: sorted(v) for k, v in conv.issues.items()}}
    if report:
        json.dump(result, open(report, "w"), indent=1)
    print(f"{out}: {result['total bytes']} bytes ({', '.join(f'{k} {v}' for k, v in sizes.items())}), "
          f"{result['triangles']} triangles, {result['vertices']} vertices")
    for kind, items in result["issues"].items():
        print(f"  {kind}: {', '.join(items)}")


if __name__ == "__main__":
    main()
