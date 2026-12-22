#!/usr/bin/env python3
"""extended_bank.py OUT.c: coopdx's extended bank of instruments (its bank 42, sound/sound_banks/30_extended.json), which
most of its mods' music is for, as the console's sound engine has a bank (src/audio/internal.h). Its samples are all
vanilla's, which every ROM has: only what's said of them is here, taken from coopdx's own sound data as its build made it
(sound/sound_data_compressed.*, for a PC), each sample's place in the ROM from sound/samples_assets.c.
Run from the repository's top."""
import re
import struct
import sys
import zlib

BANK = 42
VANILLA_SAMPLES = 0x593560  # where the ROM has them (n64/Makefile's sound_data.tbl)


def bank_of(name):
    data = zlib.decompress(open(name, "rb").read())
    at, size = struct.unpack_from("<QI", data, 8 + 16 * BANK)
    return data, at, size


tbl, samples_at, _ = bank_of("sound/sound_data_compressed.tbl")
ctl, at, _ = bank_of("sound/sound_data_compressed.ctl")
instrument_count, drum_count = struct.unpack_from("<II", ctl, at)
at += 16  # what its pointers count from

names = {int(a, 16): n for n, a in re.findall(r"#define SAMPLE_(\w+) (0x\w+)", open("sound/samples_offsets.h").read())}
in_rom = {n: (int(a, 16), int(size)) for n, a, size in
          re.findall(r"ROM_ASSET_LOAD_SAMPLE\((\w+), .*?\], (0x\w+), (\d+),", open("sound/samples_assets.c").read())}

out, made = [], {}


def once(kind, place, make):
    """The C name of what's at a place in the bank, made the first time it's asked for."""
    if (kind, place) not in made:
        made[kind, place] = f"{kind}{len(made)}"
        out.append(make(made[kind, place], at + place))
    return made[kind, place]


def envelope(place):
    entries, p = [], at + place
    while True:
        delay, arg = struct.unpack_from(">hh", ctl, p)  # (big-endian on a PC too)
        entries.append((delay, arg))
        p += 4
        if delay <= 0:  # a stop, a hang or going back: its end
            break
    text = ", ".join(f"{{ {d}, {a} }}" for d, a in entries)
    if ("envelope", text) not in made:  # (coopdx has each instrument's own, 21 different)
        made["envelope", text] = f"envelope{len(made)}"
        out.append(f"static const struct AdsrEnvelope {made['envelope', text]}[] = {{ {text} }};")
    return made["envelope", text]


def loop(name, p):
    start, end, count = struct.unpack_from("<III", ctl, p)
    state = ", ".join(map(str, struct.unpack_from("<16h", ctl, p + 16))) if count else "0"
    return f"static const struct AdpcmLoop {name} = {{ {start}, {end}, {count}u, 0, {{ {state} }} }};"


def book(name, p):
    order, predictors = struct.unpack_from("<ii", ctl, p)
    count = 8 * order * predictors
    values = ", ".join(map(str, struct.unpack_from(f"<{count}h", ctl, p + 8)))
    return f"static const struct {{ s32 order, npredictors; s16 book[{count}]; }} {name} = {{ {order}, {predictors}, {{ {values} }} }};"


def sample(name, p):
    where, loop_at, book_at, size = struct.unpack_from("<QQQI", ctl, p + 8)
    rom, rom_size = in_rom[names[samples_at + where]]
    assert rom_size == size and VANILLA_SAMPLES <= rom, names[samples_at + where]
    return (f"static const struct AudioBankSample {name} = {{ 0, 1, gSoundDataRaw + {rom - VANILLA_SAMPLES}, "
            f"(struct AdpcmLoop *) &{once('loop', loop_at, loop)}, (struct AdpcmBook *) &{once('book', book_at, book)}, {size} }};")


def sound(p):
    where, tuning = struct.unpack_from("<Qf", ctl, p)
    return f"{{ (struct AudioBankSample *) &{once('sample', where, sample)}, {tuning!r}f }}" if where else "{ NULL, 0 }"


def instrument(name, p):
    _, low, high, release, env = struct.unpack_from("<4BxxxxQ", ctl, p)
    sounds = ", ".join(sound(p + 16 + 16 * i) for i in range(3))
    return f"static const struct Instrument {name} = {{ 1, {low}, {high}, {release}, (struct AdsrEnvelope *) {envelope(env)}, {sounds} }};"


def drum(name, p):
    release, pan = struct.unpack_from("<BB", ctl, p)
    env, = struct.unpack_from("<Q", ctl, p + 24)
    return f"static const struct Drum {name} = {{ {release}, {pan}, 1, {sound(p + 8)}, (struct AdsrEnvelope *) {envelope(env)} }};"


def table(kind, name, make, places):
    entries = [f"&{once(kind, p, make)}" if p else "NULL" for p in places]
    lines = "\n".join("    " + " ".join(e + "," for e in entries[i:i + 8]) for i in range(0, len(entries), 8))
    c_type = "Instrument" if kind == "instrument" else "Drum"
    out.append(f"const struct {c_type} *const {name}[{len(places)}] = {{\n{lines}\n}};")


drums_at, = struct.unpack_from("<Q", ctl, at)
table("instrument", "gN64ExtendedInstruments", instrument, struct.unpack_from(f"<{instrument_count}Q", ctl, at + 8))
table("drum", "gN64ExtendedDrums", drum, struct.unpack_from(f"<{drum_count}Q", ctl, at + drums_at))

with open(sys.argv[1], "w") as f:
    f.write("/* made by n64/tools/extended_bank.py */\n#include <ultra64.h>\n#include \"types.h\"\n#include \"audio/internal.h\"\n\n"
            "extern u8 gSoundDataRaw[];\n\n" + "\n".join(out) + "\n")
