#!/usr/bin/env python3
"""make.py: the song test's song, sound/song.ogg: 22 seconds at 44100 Hz (ffmpeg's own Vorbis encoder, two channels), a tone
of 1000 Hz for the first, one of 1500, and one of 2000 for the last, each a whole number of periods in the 512 samples that
the console's test looks at (n64/src/autoplay.c's song_steps). And sound/sides.mp3, 6 seconds in stereo: 2500 Hz on the left, 3000 on
the right."""
import math
import pathlib
import struct
import subprocess
import tempfile
import wave

here = pathlib.Path(__file__).parent / "sound"
RATE = 44100


def write(name, codec, left, right):
    with tempfile.TemporaryDirectory() as d:
        with wave.open(f"{d}/a.wav", "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(b"".join(struct.pack("<hh", *s) for s in zip(left, right)))
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", f"{d}/a.wav", *codec,
                        "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact", here / name], check=True)


at, samples = 0.0, []
for i in range(22 * RATE):
    hz = 1000 if i < RATE else 1500 if i < 21 * RATE else 2000
    at += 2 * math.pi * hz / RATE  # (its phase goes on from tone to tone: no click)
    samples.append(round(32767 * 0.2 * math.sin(at)))
here.mkdir(exist_ok=True)
write("song.ogg", ["-c:a", "vorbis", "-strict", "experimental", "-b:a", "32k"], samples, samples)
write("sides.mp3", ["-c:a", "libmp3lame", "-b:a", "128k"], *([round(32767 * 0.2 / 0.95 * math.sin(2 * math.pi * hz * i / RATE)) for i in range(6 * RATE)] for hz in (2500, 3000)))  # (LAME makes it .95 as loud)
