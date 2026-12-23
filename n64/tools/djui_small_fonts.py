#!/usr/bin/env python3
"""djui_small_fonts.py OUT FONT.txt...: the console's small fonts (n64/small_font.txt has one's glyphs as text) as C, a
struct SmallFont's fields each (n64/src/djui_gfx.c): its atlas, 32 cells of 8x8 a row, a texel its intensity in 4 bits, two to
a byte; each glyph's width in pixels; and the rows over the baseline, an E's."""
import sys

CELL, ACROSS, FIRST, LAST = 8, 32, ord("!"), ord("~")


def glyphs(path):
    found = {}
    for line in open(path, encoding="ascii"):
        line = line.rstrip("\n")
        if line[1:3] == " |":  # (the rest: what's said of it)
            rows = line[3:].split("|")
            assert len(rows) <= CELL and all(set(r) <= {".", "#"} and len(r) == len(rows[0]) <= CELL for r in rows), line
            found[line[0]] = rows
    missing = [chr(c) for c in range(FIRST, LAST + 1) if chr(c) not in found]
    assert not missing, f"no glyph for {missing}"
    return [found[chr(c)] for c in range(FIRST, LAST + 1)]


def main():
    with open(sys.argv[1], "w") as out:
        for path in sys.argv[2:]:
            font = glyphs(path)
            texels = [[0] * (ACROSS * CELL) for _ in range((len(font) + ACROSS - 1) // ACROSS * CELL)]
            for i, glyph in enumerate(font):
                for y, row in enumerate(glyph):
                    for x, c in enumerate(row):
                        texels[i // ACROSS * CELL + y][i % ACROSS * CELL + x] = 15 if c == "#" else 0
            data = [line[x] << 4 | line[x + 1] for line in texels for x in range(0, len(line), 2)]
            out.write("{ { " + ",".join(f"0x{b:02X}" for b in data) + " },\n  { " + ",".join(str(len(g[0])) for g in font)
                      + " }, " + str(len(font[ord("E") - FIRST])) + " },\n")


if __name__ == "__main__":
    main()
