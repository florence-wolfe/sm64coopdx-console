#!/usr/bin/env python3
"""make.py: the music test's sound/*.m64: a channel for each note, held, each of an instrument whose sample and pitch the
console's test knows (n64/src/autoplay.c's music_steps)."""
import pathlib
import struct

here = pathlib.Path(__file__).parent / "sound"
DRUMS = 0x7F


def sequence(notes, size=0):
    """notes: (instrument, semitone); at least `size` bytes, the notes at the end"""
    n = len(notes)
    first = max(13 + 3 * n + 6, size - 18 * n)
    out = bytearray()

    def channel(i):  # each part's place, by its size
        return first + 18 * i

    out += bytes([0xD3, 0x20])                               # softer in a pause
    out += struct.pack(">BH", 0xD7, (1 << n) - 1)            # its channels
    out += bytes([0xDD, 120, 0xDB, 0x7F])                    # 120 beats a minute, as loud as its player is
    out += bytes([0xDF, 0, 0xDE, 0])                         # (no transposition)
    for i in range(n):
        out += struct.pack(">BH", 0x90 + i, channel(i))
    wait = len(out)
    out += bytes([0xFD, 0xFF, 0xFF]) + struct.pack(">BH", 0xFB, wait)  # and again, forever
    out = out.ljust(first, b"\0")
    for i, (instrument, semitone) in enumerate(notes):
        assert len(out) == channel(i)
        layer = channel(i) + 12
        out += bytes([0xC4, 0xC1, instrument, 0xD4, 0])      # large notes, its instrument, no reverb
        out += struct.pack(">BH", 0x90, layer)
        out += bytes([0xFD, 0xFF, 0xFF, 0xFF])               # a wait longer than the test, and its end
        out += bytes([semitone, 0xFF, 0xFF, 100, 0, 0xFF])   # the note, as long, its end
    return bytes(out)


here.mkdir(exist_ok=True)
# an instrument's low and normal sounds, one past 127, one there isn't (the last before it instead), a drum
(here / "song.m64").write_bytes(sequence([(0, 20), (0, 40), (150, 39), (148, 39), (DRUMS, 0)]))
(here / "other.m64").write_bytes(sequence([(1, 27), (200, 39), (DRUMS, 0)]))
# longer than the sound engine's own memory for a sequence, as Flood's longest is
(here / "large.m64").write_bytes(sequence([(14, 39), (100, 45)], 27000))
