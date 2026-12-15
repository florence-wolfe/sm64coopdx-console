#!/usr/bin/env python3
"""characters.py: the characters the console loads into its character pool as players pick them
(n64/src/characters.c), built in (n64/Makefile):

    characters.py ids MANIFEST                      the pack characters' ids (their models' names)
    characters.py voices MANIFEST PACK              on the computer, with ffmpeg: the pack characters' voice clips
                                                    (PACK/sound/NAME.ogg) as AIFF, PACK/voices/NAME.aiff, which
                                                    the build (in the container, without ffmpeg) encodes
    characters.py clips MANIFEST ROOT EXT           the voice clips the characters have (ROOT/NAME.EXT: a pack's
                                                    PACK/sound .ogg, coopdx's sound/samples .aiff)
    characters.py header MANIFEST OUT.h             N64_PACK_CHARACTERS, their count (written if it changes)
    characters.py convert MANIFEST PACK ID OUTDIR VERTEX_BUFFER
                                                    a pack character's models as C (n64/tools/dynos_to_c.py):
                                                    OUTDIR/ID/character.c, which includes them
    characters.py voice MANIFEST ID AIFCDIR OUTDIR  a pack character's voices (AIFCDIR/NAME.aifc, the build's
                                                    encoding of its clips) as a bank of the game's sound engine:
                                                    OUTDIR/ID/voice.inc.c, voice.bin (their ADPCM), voice.json
    characters.py provide OBJ BASE OUT.ld           a linker script giving each symbol OBJ needs a placeholder
                                                    address from BASE (those another ELF doesn't have: the game's)
    characters.py block A.bin B.bin A.ld A.syms OUT.blk OUT.json
                                                    a character linked twice, at 0 (A) and at 0x01000000 (B),
                                                    as a block the game can put anywhere: its data, the places
                                                    of its pointers into itself and of those to the game's
                                                    symbols (imports)
    characters.py pack BUILTIN MANIFEST PACK BUILD OUT.bin OUT.c SEQS SEQS_OUT
                                                    every character's block in one ROM segment, then their
                                                    voices' ADPCM, and the table the game reads it by (OUT.c),
                                                    with the pack characters' icons (PACK/textures/ICON.png);
                                                    the sound player sequence (SEQS, vanilla's sequences) with
                                                    their voices' channel added (SEQS_OUT)

A manifest (n64/characters/*.json) lists a pack's characters as its Lua gives them to Character Select: each
one's name, the coopdx character it plays as ("base": its sounds and animations), its model and caps (DynOS's
names, the pack's actors/NAME.bin), its life icon (the pack's textures/NAME.png, 16x16), its voices (each of
coopdx's CharacterSound but the CHAR_SOUND_, its clip or clips, the pack's sound/NAME.ogg) and its first palette;
"omit": why, for one left out. The built-in one (n64/characters/coopdx.json) lists
coopdx's own characters but Mario, whose models are C sources of the game's."""
import json
import os
import re
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

PARTS = ["PANTS", "SHIRT", "GLOVES", "SHOES", "HAIR", "SKIN", "CAP", "EMBLEM"]
B_BASE = 0x01000000          # the second link's address
IMPORT_A, IMPORT_B = 0xF0000000, 0xF8000000  # the game's symbols' placeholders in each link


def manifest(path):
    """A manifest's characters, but those it omits ("omit": why: one the console can't draw yet)."""
    return [c for c in json.load(open(path))["characters"] if "omit" not in c] if path else []


def char_id(c):
    return c["model"][:-len("_geo")] if c["model"].endswith("_geo") else c["model"]


def write_if_changed(path, text):
    if not os.path.exists(path) or open(path).read() != text:
        open(path, "w").write(text)


VOICE_RATE_MAX = 22050  # the pack's clips are 16 kHz but for a few; a higher one is resampled to this


REPO = os.path.join(HERE, "..", "..")
COOPDX_VOICE_CHANNELS = {"SOUND_BANK_LUIGI_VOICE": ("seq_luigi.inc", ".channel10_table"),
                         "SOUND_BANK_WARIO_VOICE": ("seq_wario.inc", ".channel11_table"),
                         "SOUND_BANK_TOAD_VOICE": ("seq_toad.inc", ".channel12_table")}


def coopdx_voices(character):
    """coopdx's own character's voices as its sound player plays them on PC: its sounds (src/game/characters.c),
    their ids (include/*_sounds.h), each id's script on its bank's channel (include/seq_*.inc, US: the first note
    its layer plays, its instrument, pitch and velocity) and that instrument's sample (sound/sound_banks/*.json, in
    sound/samples): by CharacterSound name, each a clip a sound id has."""
    text = open(os.path.join(REPO, "src", "game", "characters.c")).read()
    block = text[text.index(f"[{character}] = {{"):]
    block = block[:block.index("\n    [CT_", 1)] if "\n    [CT_" in block[1:] else block
    defines = {}
    for name in ("luigi_sounds.h", "wario_sounds.h", "toad_sounds.h"):
        for d, bank, sid in re.findall(r"#define (SOUND_\w+)\s+SOUND_ARG_LOAD\((SOUND_BANK_\w+),\s*(0x[0-9A-Fa-f]+|\d+)",
                                       open(os.path.join(REPO, "include", name)).read()):
            defines[d] = (bank, int(sid, 0))
    player_banks = json.load(open(os.path.join(REPO, "sound", "sequences.json")))["00_sound_player"]
    ids, names, _ = voice_ids()
    voices = {}
    for field, define in re.findall(r"\.sound(\w+)\s*=\s*(\w+)", block):
        kind = re.sub(r"(?<!^)(?=[A-Z])", "_", field).upper()
        if kind not in ids or define not in defines or defines[define][0] not in COOPDX_VOICE_CHANNELS:
            continue
        bank, sid = defines[define]
        seq, table = COOPDX_VOICE_CHANNELS[bank]
        lines, keep = [], [True]  # the US build's lines
        for line in open(os.path.join(REPO, "include", seq)).read().splitlines():
            line = line.strip()
            m = re.match(r"\.(ifdef|ifndef) (\w+)", line)
            if m:
                keep.append(keep[-1] and (m.group(2) == "VERSION_US") == (m.group(1) == "ifdef"))
            elif line == ".else":
                keep[-1] = keep[-2] and not keep[-1]
            elif line == ".endif":
                keep.pop()
            elif line and keep[-1]:
                lines.append(line)
        at = {l[:-1]: i for i, l in enumerate(lines) if l.endswith(":")}
        refs = []
        for l in lines[at[table] + 1:]:
            if not l.startswith("sound_ref"):
                break
            refs.append(l.split()[1])
        def walk(label, end):
            i = at[label] + 1
            while not lines[i].startswith(end):
                op = lines[i].split()[0]
                if op in ("chan_jump", "layer_jump", "layer_call"):  # to the first note
                    i = at[lines[i].split()[1]] + 1
                    continue
                yield lines[i]
                i += 1
        clips = []
        for j in range(VOICE_VARIANTS.get(kind, 1)):
            cmds = list(walk(refs[sid + j], "chan_end"))
            bank_index = next(int(l.split()[1]) for l in cmds if l.startswith("chan_setbank"))
            inst = next((int(l.split()[1]) for l in cmds if l.startswith("chan_setinstr")), None)
            layer = next(l.split(",")[1].strip() for l in cmds if l.startswith("chan_setlayer"))
            transpose, note, velocity = 0, 39, 127
            for l in walk(layer, "layer_end"):
                if l.startswith("layer_transpose"):
                    transpose = int(l.split()[1], 0)
                elif l.startswith("layer_setinstr"):
                    inst = int(l.split()[1], 0)
                elif l.startswith("layer_note1"):
                    _, args = l.split(None, 1)
                    note, _, velocity = (int(a, 0) for a in args.split(","))
                    break
            b = json.load(open(os.path.join(REPO, "sound", "sound_banks", player_banks[bank_index] + ".json")))
            sound = b["instruments"][b["instrument_list"][inst]]["sound"]
            sound = sound["sample"] if isinstance(sound, dict) else sound
            clips.append({"clip": f"{b['sample_bank']}/{sound}", "semitones": note + transpose - 39,
                          "velocity": velocity})
        voices[kind] = clips
    return voices


def voice_files(c):
    """A manifest character's voices, by CharacterSound name: each one's clips, each {clip: its name (in its pack's
    sound/, or coopdx's sound/samples/, without its extension), semitones: its pitch, velocity}. "voices":
    "coopdx" for coopdx's own character's (coopdx_voices)."""
    v = coopdx_voices(c["character"]) if c.get("voices") == "coopdx" else c.get("voices", {})
    return {k: [x if isinstance(x, dict) else {"clip": os.path.splitext(x)[0], "semitones": 0, "velocity": 127}
                for x in (f if isinstance(f, list) else [f])] for k, f in v.items()}


def pack_clips(path, root, ext):
    """Every voice clip the manifest's characters name that root has (root/NAME.ext; a manifest may name one its
    pack hasn't)."""
    names = {x["clip"] for c in manifest(path) for clips in voice_files(c).values() for x in clips}
    return sorted(n for n in names if os.path.exists(os.path.join(root, n + ext)))


def cmd_clips(path, root, ext):
    print(" ".join(pack_clips(path, root, ext)))


def cmd_voices(path, pack):
    os.makedirs(os.path.join(pack, "voices"), exist_ok=True)
    made = 0
    for name in pack_clips(path, os.path.join(pack, "sound"), ".ogg"):
        src, dst = os.path.join(pack, "sound", name + ".ogg"), os.path.join(pack, "voices", name + ".aiff")
        if os.path.exists(dst) and os.path.getmtime(dst) >= os.path.getmtime(src):
            continue
        rate = int(subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries",
                                   "stream=sample_rate", "-of", "csv=p=0", src],
                                  capture_output=True, text=True, check=True).stdout.strip())
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", src, "-ac", "1", "-ar", str(min(rate, VOICE_RATE_MAX)),
                        "-f", "aiff", "-acodec", "pcm_s16be", dst], check=True)
        made += 1
    print(f"{made} clips decoded into {os.path.join(pack, 'voices')}")


# A pack character's voices are each a sound of the console's channel for them (src/audio/external.c), in
# CharacterSound's order (src/game/characters.h), its id its instrument's in the character's bank; those the game
# plays as a random one of the next few ids (src/game/mario.c, mario_actions_*.c) take that many, each a clip of the
# voice's in turn. Each plays a note as long as its clip, in the sound player's ticks.
VOICE_VARIANTS = {"YAH_WAH_HOO": 3, "PANTING": 3, "YAHOO_WAHA_YIPPEE": 5}
VOICE_TICKS_PER_SECOND = 96  # the sound player's: 120 beats a minute, 48 ticks a beat


def voice_ids():
    """Each CharacterSound's first sound id (by its name but CHAR_SOUND_), and how many there are."""
    text = open(os.path.join(HERE, "..", "..", "src", "game", "characters.h")).read()
    names = re.findall(r"CHAR_SOUND_(\w+),", text[text.index("enum CharacterSound {"):text.index("CHAR_SOUND_MAX")])
    ids, n = {}, 0
    for name in names:
        ids[name] = n
        n += VOICE_VARIANTS.get(name, 1)
    return ids, names, n


def cmd_voice(path, cid, aifcs, outdir):
    """A character's voices: for each sound id one of its voices has (voice_ids), an instrument of its clip at its
    pitch, each clip's sample, codebook and loop as the game's banks have them (n64/tools/assemble_sound.py), in its
    block (n64_voice_bank), with each id's note's length (its clip's at its pitch) and velocity; the clips' ADPCM
    in voice.bin, which the pack puts after the blocks, each sample's address its place there (n64/src/characters.c
    makes it the ROM's). voice.json: the kinds it has."""
    import assemble_sound
    c = next(c for c in manifest(path) if c.get("id", None) == cid or ("model" in c and char_id(c) == cid))
    ids, names, count = voice_ids()
    slots, kinds = {}, []
    for kind, clips in voice_files(c).items():
        clips = [x for x in clips if os.path.exists(os.path.join(aifcs, x["clip"] + ".aifc"))]
        if kind not in ids or not clips:
            continue
        kinds.append(kind)
        for j in range(VOICE_VARIANTS.get(kind, 1)):
            slots[ids[kind] + j] = clips[j % len(clips)]
    out = os.path.join(outdir, cid)
    data, lines, seconds, rate, index = bytearray(), [], {}, {}, {}
    for clip in sorted({x["clip"] for x in slots.values()}):
        a = assemble_sound.parse_aifc(open(os.path.join(aifcs, clip + ".aifc"), "rb").read(), clip, clip)
        i = index[clip] = len(index)
        size = len(a.data)
        end = size // 9 * 16 + size % 2 + size % 9  # its samples (assemble_sound's, for a sample without a loop)
        seconds[clip], rate[clip] = end / a.sample_rate, a.sample_rate
        lines.append(f"/* {clip}: {a.sample_rate:g} Hz, {seconds[clip]:.2f} s */\n"
                     f"static struct {{ s32 order, npredictors; s16 book[{len(a.book.table)}]; }} ALIGNED8 "
                     f"n64_voice_book_{i} = {{ {a.book.order}, {a.book.npredictors}, {{ " +
                     ", ".join(map(str, a.book.table)) + " } };\n"
                     f"static struct AdpcmLoop ALIGNED8 n64_voice_loop_{i} = {{ 0, {end}, 0, 0, {{ 0 }} }};\n"
                     f"static struct AudioBankSample n64_voice_sample_{i} = {{ 0, 1, (u8 *) 0x{len(data):X}, "
                     f"&n64_voice_loop_{i}, (struct AdpcmBook *) &n64_voice_book_{i}, {size + size % 2} }};\n")
        data += a.data + bytes(-len(a.data) % 16)
    for s, x in sorted(slots.items()):  # each id's, its clip at its pitch (tuning, as assemble_sound's: rate / 32000)
        lines.append(f"static struct Instrument n64_voice_instrument_{s} = {{ 1, 0, 127, 208, n64_voice_envelope, "
                     f"{{ NULL, 0.0f }}, {{ &n64_voice_sample_{index[x['clip']]}, "
                     f"{rate[x['clip']] / 32000 * 2 ** (x['semitones'] / 12):.6f}f }}, {{ NULL, 0.0f }} }};\n")
    def ticks(x):
        return min(0x7FFF, int(seconds[x["clip"]] / 2 ** (x["semitones"] / 12) * VOICE_TICKS_PER_SECOND + 0.999) + 2)
    text = f"/* {c['name']}'s voices (n64/tools/characters.py voice) */\n"
    if slots:
        text += ("#include <ultra64.h>\n#include \"macros.h\"\n#include \"audio/internal.h\"\n#include \"audio/effects.h\"\n"
                 "#include \"n64/src/characters.h\"\n\n"
                 "/* coopdx's characters' voices' envelope and release (sound/sound_banks/26_custom_luigi.json) */\n"
                 "static struct AdsrEnvelope n64_voice_envelope[] = { { 2, 32700 }, { 1, 32700 }, { 32700, 29430 }, "
                 "{ ADSR_HANG, 0 } };\n" + "".join(lines) +
                 f"static struct Instrument *n64_voice_instruments[{count}] = {{\n" +
                 "".join(f"    [{s}] = &n64_voice_instrument_{s},\n" for s in sorted(slots)) +
                 "};\nstatic struct AudioBankSample *n64_voice_samples[] = { " +
                 ", ".join(f"&n64_voice_sample_{i}" for i in range(len(index))) + " };\n"
                 f"static u16 n64_voice_ticks[{count}] = {{ " +
                 ", ".join(str(ticks(slots[s])) if s in slots else "0" for s in range(count)) + " };\n"
                 f"static u8 n64_voice_velocities[{count}] = {{ " +
                 ", ".join(str(slots[s]["velocity"]) if s in slots else "0" for s in range(count)) + " };\n"
                 f"struct N64VoiceBank n64_voice_bank = {{ {count}, {len(index)}, n64_voice_instruments, "
                 "n64_voice_samples, n64_voice_ticks, n64_voice_velocities };\n")
    write_if_changed(os.path.join(out, "voice.inc.c"), text)
    open(os.path.join(out, "voice.bin"), "wb").write(bytes(data))
    json.dump({"kinds": kinds}, open(os.path.join(out, "voice.json"), "w"), indent=1)


def voice_sequence(seqs, seqs_out, work):
    """Vanilla's sequences with the sound player's (sequence 0) voices' channel added after its end, where none of
    its offsets moves, and the sound player's entry pointing at the copy, at the file's end. One script for every
    voice, 51 bytes (its persistent memory, which vanilla's sound player and its three jingles fill but for 16 bytes,
    N64_VOICE_SCRIPT_ROOM bigger, src/audio/heap.c): as a voice starts the game gives the channel its sound id, which
    is its instrument in the character's bank, its length and its velocity (src/audio/external.c), which the script
    writes into its own commands (chan_writeseq) before it plays them. The script is vanilla's sound player's length into it (gN64VoiceScript)."""
    raw = open(seqs, "rb").read()
    _, n = struct.unpack(">HH", raw[:4])
    entries = [struct.unpack_from(">II", raw, 4 + 8 * i) for i in range(n)]
    player = raw[entries[0][0]:entries[0][0] + entries[0][1]]
    os.makedirs(work, exist_ok=True)
    open(os.path.join(work, "sound_player.bin"), "wb").write(player)
    s = ['#include "seq_macros.inc"', ".section .rodata", ".align 0", "sequence_start:",
         '.incbin "sound_player.bin"',
         "chan_largenoteson", "chan_setnotepriority 14", "chan_setval 0", "chan_iowriteval 5",
         ".voice_wait:",  # io 0: 1 a voice starts (io 4 its id, 6 and 7 its length's high and low byte, 1 its velocity), 0 stop
         "chan_delay1", "chan_ioreadval 0", "chan_bltz .voice_wait", "chan_beqz .voice_stop",
         "chan_freelayer 0",
         "chan_ioreadval 4", "chan_writeseq 0, .voice_instrument, 1",
         "chan_ioreadval 6", "chan_writeseq 0x80, .voice_note, 1",
         "chan_ioreadval 7", "chan_writeseq 0, .voice_note, 2",
         "chan_ioreadval 1", "chan_writeseq 0, .voice_note, 3",
         ".voice_instrument:", "chan_setinstr 0", "chan_setlayer 0, .voice_note", "chan_jump .voice_wait",
         ".voice_stop:", "chan_freelayer 0", "chan_jump .voice_wait",
         ".voice_note:", "layer_note1 39, 0x100, 127", "layer_end"]  # its length two bytes, written as it starts
    open(os.path.join(work, "voices.s"), "w").write("\n".join(s) + "\n")
    pre = subprocess.run(["mips-linux-gnu-cpp", "-P", "-undef", "-DVERSION_US", "-I",
                          os.path.join(HERE, "..", "include"), os.path.join(work, "voices.s")],
                         capture_output=True, text=True, check=True).stdout
    subprocess.run(["mips-linux-gnu-as", "-I", work, "-o", os.path.join(work, "voices.o"), "-"], input=pre,
                   text=True, check=True)
    subprocess.run(["mips-linux-gnu-objcopy", "-O", "binary", "-j", ".rodata", os.path.join(work, "voices.o"),
                    os.path.join(work, "voices.bin")], check=True)
    seq = open(os.path.join(work, "voices.bin"), "rb").read()
    if seq[:len(player)] != player:
        sys.exit("the voices' sound player doesn't start with vanilla's")
    room = int(re.search(r"#define N64_VOICE_SCRIPT_ROOM (\w+)",
                         open(os.path.join(HERE, "..", "src", "characters.h")).read()).group(1), 0)
    if -(-len(seq) // 16) * 16 - -(-len(player) // 16) * 16 > room:
        sys.exit(f"the voices' channel takes {len(seq) - len(player)} bytes, more than N64_VOICE_SCRIPT_ROOM's {room}")
    out = bytearray(raw) + bytes(-len(raw) % 16)
    struct.pack_into(">II", out, 4, len(out), len(seq))
    out += seq
    open(seqs_out, "wb").write(bytes(out))
    return len(player)


def cmd_ids(path):
    print(" ".join(char_id(c) for c in manifest(path)))


def cmd_header(path, out):
    write_if_changed(out, "/* n64/tools/characters.py: the characters built in from a pack (n64/Makefile's "
                          "N64_CHARACTERS) */\n#define N64_PACK_CHARACTERS %d\n" % len(manifest(path)))


def cmd_convert(path, pack, cid, outdir, vertex_buffer):
    import dynos_to_c
    c = next(c for c in manifest(path) if char_id(c) == cid)
    names = [c["model"]] + [c["caps"][k] for k in ("normal", "metal", "wing", "metalWing")]
    bins = [os.path.join(pack, "actors", n + ".bin") for n in dict.fromkeys(names)]
    out = os.path.join(outdir, cid)
    conv = dynos_to_c.Converter(bins, int(vertex_buffer))
    conv.sources = [os.path.basename(b) for b in bins]
    conv.write(out)
    issues = {k: sorted(v) for k, v in conv.issues.items()}
    json.dump({"lua": conv.lua_usage, "issues": issues}, open(os.path.join(out, "report.json"), "w"), indent=1)
    lua = "".join(f"Gfx *{f}(s32 callContext, struct GraphNode *node, void *context);\n" for f in sorted(conv.lua_usage))
    write_if_changed(os.path.join(out, "character.c"),
                     f"/* {c['name']}, from {', '.join(conv.sources)} (n64/tools/characters.py) */\n"
                     "#include <ultra64.h>\n#include \"sm64.h\"\n#include \"geo_commands.h\"\n"
                     "#include \"make_const_nonconst.h\"\n#include \"game/mario_misc.h\"\n"
                     "#include \"game/rendering_graph_node.h\"\n" + lua +
                     "#include \"model.rdp.inc.c\"\n#include \"geo.inc.c\"\n#include \"voice.inc.c\"\n")


def cmd_provide(obj, base, out):
    """Every symbol obj needs, PROVIDEd at a placeholder (the link's other ELFs, given with --just-symbols, define
    theirs): the game's functions, which a character reaches through the game's table (n64/src/characters.c)."""
    nm = subprocess.run(["mips-linux-gnu-nm", "-u", obj], capture_output=True, text=True, check=True).stdout
    names = sorted({line.split()[-1] for line in nm.splitlines() if line.strip()})
    base = int(base, 0)
    write_if_changed(out, "".join(f"PROVIDE({n} = 0x{base + 4 * i:08X});\n" for i, n in enumerate(names)))


def cmd_block(a_bin, b_bin, a_ld, a_syms, out_blk, out_json):
    a, b = open(a_bin, "rb").read(), open(b_bin, "rb").read()
    if len(a) != len(b) or len(a) % 4:
        sys.exit(f"{a_bin}, {b_bin}: {len(a)} and {len(b)} bytes")
    provided = [line.split()[0][len("PROVIDE("):] for line in open(a_ld)]
    relocs, imports, used = [], [], {}
    for off in range(0, len(a), 4):
        wa, wb = struct.unpack_from(">I", a, off)[0], struct.unpack_from(">I", b, off)[0]
        if wa == wb:
            continue
        if (wb - wa) & 0xFFFFFFFF == B_BASE and wa <= len(a):  # into itself
            relocs.append(off)
        elif wb - wa == IMPORT_B - IMPORT_A and wa >= IMPORT_A and (wa - IMPORT_A) % 4 == 0 \
                and (wa - IMPORT_A) // 4 < len(provided):
            name = provided[(wa - IMPORT_A) // 4]
            imports.append((off, name))
            used[name] = True
        else:
            sys.exit(f"{a_bin}: word {off:#x} is {wa:#x} linked at 0 and {wb:#x} at {B_BASE:#x}")
    syms = {}
    for line in open(a_syms):
        f = line.split()
        if len(f) == 3 and f[1] in "DdRrBbSsGgVv":
            syms[f[2]] = int(f[0], 16)
    open(out_blk, "wb").write(a)
    json.dump({"size": len(a), "relocs": relocs, "imports": imports, "symbols": syms}, open(out_json, "w"))


def cmd_pack(builtin, path, pack, build, out_bin, out_c, seqs, seqs_out):
    import dynos_to_c
    entries = []
    for c in manifest(builtin):
        entries.append((c, c["id"], c["character"], c["base"], c["geos"], c.get("capEnemy", [None, None]), None))
    for i, c in enumerate(manifest(path)):
        geos = [c["model"]] + [c["caps"][k] for k in ("normal", "metal", "wing", "metalWing")]
        entries.append((c, char_id(c), f"CT_N64_PACK + {i}", c["base"], geos, [None, None], c["palette"]))
    imports = {}
    blob, rows, lua, icons, voices = bytearray(), [], {}, [], []
    ids, names, _ = voice_ids()
    for c, cid, character, base, geos, cap_enemy, palette in entries:
        info = json.load(open(os.path.join(build, cid, "character.json")))
        report = os.path.join(build, cid, "report.json")
        if os.path.exists(report):
            lua.update(json.load(open(report))["lua"])
        data = open(os.path.join(build, cid, "character.blk"), "rb").read()
        offset = len(blob)
        blob += data
        blob += b"".join(struct.pack(">I", r) for r in info["relocs"])
        for off, name in info["imports"]:
            index = imports.setdefault(name, len(imports))
            blob += struct.pack(">IHH", off, index, 0)
        blob += bytes(-len(blob) % 16)
        def sym(name, optional=False):
            if name is None or (optional and name not in info["symbols"]):
                return "0"
            if name not in info["symbols"]:
                sys.exit(f"{cid}: no {name}")
            return f"0x{info['symbols'][name]:X}"
        pal = "{ " + ", ".join(f"0x{int(palette[p], 16):06X}" for p in PARTS) + " }" if palette else "{ 0 }"
        icon = "NULL"
        if "icon" in c:  # in the game's RAM, as the player list shows other players' (RGBA16, as the HUD draws it)
            w, h, px = dynos_to_c.png_decode(open(os.path.join(pack, "textures", c["icon"] + ".png"), "rb").read())
            if (w, h) != (16, 16):
                sys.exit(f"{c['icon']}.png is {w}x{h}, not 16x16")
            icon = f"n64_icon_{len(icons)}"
            icons.append(f"ALIGNED8 static const u8 {icon}[] = {{ " +
                          ", ".join(f"0x{b:02X}" for b in dynos_to_c.encode(0, 2, px)) + " };\n")
        voice = os.path.join(build, cid, "voice.json")
        kinds = 0
        if os.path.exists(voice):  # its ADPCM after every block (its place filled in below)
            v = json.load(open(voice))
            kinds = sum(1 << names.index(k) for k in v["kinds"])
            voices.append((len(rows), open(os.path.join(build, cid, "voice.bin"), "rb").read()))
        rows.append(f'    {{ "{c["name"]}", {character}, {base}, 0x{offset:X}, 0x{len(data):X}, {len(info["relocs"])}, '
                    f'{len(info["imports"])}, {{ {", ".join(sym(g) for g in geos)} }}, '
                    f'{{ {", ".join(sym(g) for g in cap_enemy)} }}, {sym("n64_color_sites", True)}, {bool(palette):d}, '
                    f'{pal}, {icon}, {sym("n64_voice_bank", True)}, @VOICE{len(rows)}@, 0x{kinds:X}ull }},\n')
    voice_rom, placed = {}, {}
    for row, data in voices:  # once each (Waluigi's are Luigi's)
        if data not in placed:
            placed[data] = len(blob)
            blob += data
        voice_rom[row] = placed[data]
    rows = [r.replace(f"@VOICE{i}@", f"0x{voice_rom.get(i, 0):X}") for i, r in enumerate(rows)]
    open(out_bin, "wb").write(bytes(blob))
    script = voice_sequence(seqs, seqs_out, os.path.join(build, "voices")) if voices else 0
    if not voices:
        open(seqs_out, "wb").write(open(seqs, "rb").read())
    stubs = "".join(
        f"__attribute__((weak)) Gfx *{f}(s32 callContext, struct GraphNode *node, UNUSED void *context) {{\n" +
        ("    if (callContext == GEO_CONTEXT_RENDER) { ((struct GraphNodeSwitchCase *) node)->selectedCase = 0; }\n"
         if use == "switch" else "") + "    return NULL;\n}\n"
        for f, use in sorted(lua.items()))
    # by the assembler's names, which can't clash with the game's declarations of them
    decls = "".join(f"extern u8 n64_import_{i}[] __asm__(\"{n}\");\n" for n, i in imports.items())
    write_if_changed(out_c,
        "/* The characters the console loads as players pick them (n64/tools/characters.py, n64/src/characters.c):\n"
        " * each one's place in the characters' ROM segment, and the game's symbols they use. */\n"
        "#include <ultra64.h>\n#include \"sm64.h\"\n#include \"engine/graph_node.h\"\n"
        "#include \"game/characters.h\"\n#include \"n64/src/characters.h\"\n\n"
        "/* A pack's Lua geo functions, until the game has them in C: a switch's case 0. */\n" + stubs + "\n" + decls +
        "\n" + "".join(icons) +
        f"\nvoid *const gN64CharacterImports[] = {{\n" + "".join(f"    n64_import_{i},\n" for i in imports.values()) +
        "};\n\n"
        f"const struct N64CharacterAsset gN64CharacterAssets[] = {{\n" + "".join(rows) + "};\n"
        f"const u32 gN64CharacterAssetCount = {len(rows)};\n\n"
        "/* A pack character's voices: each CharacterSound's sound id on their channel (n64/tools/characters.py), and\n"
        " * the channel's script, its offset in the sound player sequence (0 for none). */\n"
        "const u8 gN64VoiceIds[CHAR_SOUND_MAX] = { " + ", ".join(str(ids[n]) for n in names) + " };\n"
        f"const u16 gN64VoiceScript = 0x{script:X};\n")


if __name__ == "__main__":
    commands = {"ids": cmd_ids, "voices": cmd_voices, "clips": cmd_clips, "header": cmd_header,
                "convert": cmd_convert, "voice": cmd_voice, "provide": cmd_provide, "block": cmd_block,
                "pack": cmd_pack}
    if len(sys.argv) < 2 or sys.argv[1] not in commands:
        sys.exit(__doc__)
    commands[sys.argv[1]](*sys.argv[2:])
