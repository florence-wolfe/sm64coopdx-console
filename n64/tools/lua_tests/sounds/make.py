#!/usr/bin/env python3
"""make.py: the sound test's sound/*: tones, each a whole number of periods in the 512 samples that the console's test looks
at (n64/src/autoplay.c's sound_steps), as Ogg Vorbis (ffmpeg's own encoder, two channels); one as an MP3 (LAME's); one as
an AIFF; and one that can't be read."""
import math
import pathlib
import struct
import subprocess
import tempfile
import wave

here = pathlib.Path(__file__).parent / "sound"


def samples(hz, rate, seconds, loud):
    return [round(32767 * loud * math.sin(2 * math.pi * hz * i / rate)) for i in range(int(rate * seconds))]


def encoded(name, codec, hz, rate, seconds, loud):
    with tempfile.TemporaryDirectory() as d:
        with wave.open(f"{d}/a.wav", "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(b"".join(struct.pack("<h", s) * 2 for s in samples(hz, rate, seconds, loud)))
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", f"{d}/a.wav", "-c:a", codec, "-strict", "experimental",
                        "-b:a", "96k", "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact", here / name], check=True)


def aiff(name, hz, rate, seconds, loud):
    s = samples(hz, rate, seconds, loud)
    e = 16383 + rate.bit_length() - 1  # the rate as an 80-bit float
    comm = struct.pack(">hIhHQ", 1, len(s), 16, e, rate << (64 - rate.bit_length()))
    ssnd = struct.pack(">II", 0, 0) + struct.pack(f">{len(s)}h", *s)
    body = b"AIFF" + b"COMM" + struct.pack(">I", len(comm)) + comm + b"SSND" + struct.pack(">I", len(ssnd)) + ssnd
    (here / f"{name}.aiff").write_bytes(b"FORM" + struct.pack(">I", len(body)) + body)


here.mkdir(exist_ok=True)
encoded("tone-1000.ogg", "vorbis", 1000, 32000, 1.5, 0.5)
encoded("tone-1500.ogg", "vorbis", 1500, 48000, 1.5, 0.2)
encoded("tone-2000.mp3", "libmp3lame", 2000, 44100, 1.5, 0.2 / 0.95)  # (LAME makes it .95 as loud)
encoded("tone-2500.ogg", "vorbis", 2500, 32000, 1.5, 0.2)
aiff("tone-3000", 3000, 16000, 0.5, 0.2)
(here / "unread.mp3").write_bytes(b"not an MP3")
