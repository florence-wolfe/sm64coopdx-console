#!/usr/bin/env python3
"""characters.py: the characters the console loads into its character pool as players pick them
(n64/src/characters.c), made packs the game reads from the ROM (n64/Makefile):

    characters.py ids MANIFEST                      the pack characters' ids (their models' names)
    characters.py voices MANIFEST PACK              on the computer, with ffmpeg: the pack characters' voice clips
                                                    (PACK/sound/NAME.ogg) as AIFF, PACK/voices/NAME.aiff, which
                                                    the build (in the container, without ffmpeg) encodes
    characters.py clips MANIFEST ROOT EXT           the voice clips the characters have (ROOT/NAME.EXT: a pack's
                                                    PACK/sound .ogg, coopdx's sound/samples .aiff)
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
    characters.py table WORK VERTEX_BUFFER SEQS SEQS_OUT OUT.c
                                                    the game's side of the packs (OUT.c): its functions their
                                                    blocks may use, by name, the packs it reads (pack_abi) and
                                                    the voices' sound ids; the sound player sequence (SEQS,
                                                    vanilla's sequences) with the voices' channel added
                                                    (SEQS_OUT)
    characters.py pack MANIFEST PACK BUILD VERTEX_BUFFER OUT
                                                    a manifest's characters as a pack file: a row for each, the
                                                    names of the game's functions their blocks use, their icons
                                                    (PACK/textures/ICON.png), their blocks (BUILD/ID/) and their
                                                    voices' ADPCM, then an end mark
    characters.py append ROM PACK... OUT            ROM with the packs after it, each where the end mark before
                                                    it was (the ROM ends with its own pack's); a pack whose bytes
                                                    aren't those it was made with (its checksum) is refused
    characters.py deliver ROM PACK... [-- PACK...] OUT
                                                    ROM with the packs where the player's computer puts them while
                                                    the game runs (netplay/app/src/packs.rs), for an emulator's
                                                    test, which has no cartridge to write; those after -- 8 MB
                                                    further on, for one that takes others (N64_AUTOPLAY_DO=luapacks)

A manifest (n64/characters/*.json) lists a pack's characters as its Lua gives them to Character Select: each
one's name, the coopdx character it plays as ("base": its sounds and animations), its model and caps (DynOS's
names, the pack's actors/NAME.bin), its life icon (the pack's textures/NAME.png or DynOS's of it, NAME.tex; 16x16),
its voices (each of coopdx's CharacterSound but the CHAR_SOUND_, its clip or clips, the pack's sound/NAME.ogg) and
its first palette; one with no caps has Mario's, and one with no palette its base's colors; "omit": why, for one
left out. The built-in one (n64/characters/coopdx.json) lists
coopdx's own characters but Mario, whose models are C sources of the game's."""
import json
import os
import re
import struct
import subprocess
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

PARTS = ["PANTS", "SHIRT", "GLOVES", "SHOES", "HAIR", "SKIN", "CAP", "EMBLEM"]
B_BASE = 0x01000000          # the second link's address
IMPORT_A, IMPORT_B = 0xF0000000, 0xF8000000  # the game's symbols' placeholders in each link

# A pack file, as the game reads it (n64/src/characters.h's struct N64PackHeader and N64CharacterAsset, big-endian):
# its header, its rows, its import names, its icons, and from a multiple of 16 on (the header's head) its blocks and
# its voices' ADPCM; after it an end mark, a header with no size, where the next pack goes. The header's checksum is
# the CRC-32 (zlib's) of the pack's bytes with the checksum's own as 0: what tells a pack from another, and from a
# damaged copy of itself.
PACK_MAGIC = b"N64CPACK"
PACK_HEADER = ">8sIIIHHIHH"                # magic, size, abi, head, characters, imports, checksum, levels, mods
PACK_CHECKSUM = struct.calcsize(">8sIIIHH")  # the checksum's place in the header
PACK_ROW = ">32sBBHIIHH5I2IIBxH8IIIIQ"     # struct N64CharacterAsset
PACK_FORMAT = 8  # raised when the game would read a pack made before wrongly (pack_abi)
PACKS_DELIVERED = 0x02000000  # where the computer puts packs (n64/src/characters.h's N64_PACKS_DELIVERED)
# The game's functions a block may use (its geo layouts' nodes', a level's script's), which the game finds by name
# (gN64Exports). A pack's Lua functions aren't the game's: it stands in for those (n64/src/characters.c's lua_geo) until
# it has them in C, here. A level's (the app's netplay/app/src/convert/level.rs) are its area's camera, skybox and
# weather, its script's level function and the behaviors it places.
EXPORTS = ["bhvMario", "bhvSpinAirborneWarp", "geo_camera_main", "geo_camera_fov", "geo_envfx_main", "geo_skybox_main",
           "lvl_init_or_update",
           # the other ways into a level (src/game/area.c's sWarpBhvSpawnTable)
           "bhvDoorWarp", "bhvStar", "bhvExitPodiumWarp", "bhvWarp", "bhvWarpPipe", "bhvFadingWarp", "bhvInstantActiveWarp",
           "bhvAirborneWarp", "bhvHardAirKnockBackWarp", "bhvSpinAirborneCircleWarp", "bhvDeathWarp", "bhvFlyingWarp",
           "bhvSwimmingWarp", "bhvPaintingStarCollectWarp", "bhvPaintingDeathWarp", "bhvAirborneStarCollectWarp",
           "bhvAirborneDeathWarp", "bhvLaunchStarCollectWarp", "bhvLaunchDeathWarp",
           # the segments a level's script loads (its skybox, its objects' actors) and their models' scripts
           "_water_skybox_mio0SegmentRomStart", "_water_skybox_mio0SegmentRomEnd", "_bitfs_skybox_mio0SegmentRomStart",
           "_bitfs_skybox_mio0SegmentRomEnd", "_wdw_skybox_mio0SegmentRomStart", "_wdw_skybox_mio0SegmentRomEnd",
           "_cloud_floor_skybox_mio0SegmentRomStart", "_cloud_floor_skybox_mio0SegmentRomEnd",
           "_ccm_skybox_mio0SegmentRomStart", "_ccm_skybox_mio0SegmentRomEnd", "_ssl_skybox_mio0SegmentRomStart",
           "_ssl_skybox_mio0SegmentRomEnd", "_bbh_skybox_mio0SegmentRomStart", "_bbh_skybox_mio0SegmentRomEnd",
           "_bitdw_skybox_mio0SegmentRomStart", "_bitdw_skybox_mio0SegmentRomEnd",
           "_clouds_skybox_mio0SegmentRomStart", "_clouds_skybox_mio0SegmentRomEnd",
           "_bits_skybox_mio0SegmentRomStart", "_bits_skybox_mio0SegmentRomEnd",
           "_effect_mio0SegmentRomStart", "_effect_mio0SegmentRomEnd", "_vanilla_objects_mio0SegmentRomStart",
           "_vanilla_objects_mio0SegmentRomEnd", "_common0_mio0SegmentRomStart",
           "_common0_mio0SegmentRomEnd", "_group1_mio0SegmentRomStart", "_group1_mio0SegmentRomEnd",
           "_group2_mio0SegmentRomStart", "_group2_mio0SegmentRomEnd", "_group3_mio0SegmentRomStart",
           "_group3_mio0SegmentRomEnd", "_group4_mio0SegmentRomStart", "_group4_mio0SegmentRomEnd",
           "_group5_mio0SegmentRomStart", "_group5_mio0SegmentRomEnd", "_group6_mio0SegmentRomStart",
           "_group6_mio0SegmentRomEnd", "_group7_mio0SegmentRomStart", "_group7_mio0SegmentRomEnd",
           "_group8_mio0SegmentRomStart", "_group8_mio0SegmentRomEnd", "_group9_mio0SegmentRomStart",
           "_group9_mio0SegmentRomEnd", "_group10_mio0SegmentRomStart", "_group10_mio0SegmentRomEnd",
           "_group11_mio0SegmentRomStart", "_group11_mio0SegmentRomEnd", "_group12_mio0SegmentRomStart",
           "_group12_mio0SegmentRomEnd", "_group13_mio0SegmentRomStart", "_group13_mio0SegmentRomEnd",
           "_group14_mio0SegmentRomStart", "_group14_mio0SegmentRomEnd", "_group15_mio0SegmentRomStart",
           "_group15_mio0SegmentRomEnd", "_group16_mio0SegmentRomStart", "_group16_mio0SegmentRomEnd",
           "_group17_mio0SegmentRomStart", "_group17_mio0SegmentRomEnd", "script_func_global_1",
           "script_func_global_2", "script_func_global_3", "script_func_global_4", "script_func_global_5",
           "script_func_global_6", "script_func_global_7", "script_func_global_8", "script_func_global_9",
           "script_func_global_10", "script_func_global_11", "script_func_global_12", "script_func_global_13",
           "script_func_global_14", "script_func_global_15", "script_func_global_16", "script_func_global_17",
           "script_func_global_18",
           "geo_mario_set_player_colors", "geo_mario_hand_foot_scaler", "geo_mario_rotate_wing_cap_wings",
           "geo_switch_mario_hand_grab_pos", "geo_switch_mario_hand", "geo_switch_mario_eyes",
           "geo_mirror_mario_backface_culling", "geo_switch_mario_cap_on_off", "geo_update_layer_transparency",
           "geo_switch_anim_state", "geo_move_mario_part_from_parent", "geo_mario_tilt_torso", "geo_mario_head_rotation",
           "geo_switch_mario_cap_effect", "geo_mirror_mario_set_alpha", "geo_switch_mario_stand_run"]
# The graph nodes a character's geo layouts make (process_geo_layout, src/engine/geo_layout.c): each command's (by its
# first byte) struct (src/engine/graph_node.h) and its bytes on the console, which the game's table asserts (table);
# and a scale command's with three scales (0x40 in its second byte). Each takes its bytes of the character's block from
# a multiple of 8 on (dynamic_pool_alloc, src/game/memory.c); a command not here makes none.
GRAPH_NODES = {0x0B: ("GraphNodeStart", 28), 0x0C: ("GraphNodeMasterList", 92), 0x0D: ("GraphNodeLevelOfDetail", 32),
               0x0E: ("GraphNodeSwitchCase", 44), 0x10: ("GraphNodeTranslationRotation", 44),
               0x11: ("GraphNodeTranslation", 40), 0x12: ("GraphNodeRotation", 40),
               0x13: ("GraphNodeAnimatedPart", 40), 0x14: ("GraphNodeBillboard", 40),
               0x15: ("GraphNodeDisplayList", 32), 0x16: ("GraphNodeShadow", 32), 0x17: ("GraphNodeObjectParent", 32),
               0x18: ("GraphNodeGenerated", 40), 0x1C: ("GraphNodeHeldObject", 68), 0x1D: ("GraphNodeScale", 36),
               0x20: ("GraphNodeCullingRadius", 32), 0x22: ("GraphNodeSwitchCase", 44),
               0x23: ("GraphNodeGenerated", 40), 0x24: ("GraphNodeBone", 56)}
GRAPH_NODE_SCALE_XYZ = ("GraphNodeScaleXYZ", 44)


def manifest(path):
    """A manifest's characters, but those it omits ("omit": why: one the console can't draw yet)."""
    return [c for c in json.load(open(path))["characters"] if "omit" not in c] if path else []


def char_id(c):
    return c["model"][:-len("_geo")] if c["model"].endswith("_geo") else c["model"]


def geo_names(c):
    """A pack character's geo layouts: its body's, then its caps' (normal, metal, wing, metal wing; None: it has none)."""
    return [c["model"]] + [c.get("caps", {}).get(k) for k in ("normal", "metal", "wing", "metalWing")]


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
    voice, 81 bytes (its persistent memory, which vanilla's sound player and its three jingles fill but for 16 bytes,
    N64_VOICE_SCRIPT_ROOM bigger, src/audio/heap.c): as a voice starts the game gives the channel its sound id, which
    is its instrument in the character's bank, its length and its velocity (src/audio/external.c), which the script
    writes into its own commands (chan_writeseq) before it plays them. A mod's stereo song (n64/src/mod_sounds.c, which says so
    in io 2) is two layers, its left side's and its right's, by the bank's first instrument and its second. The script is vanilla's sound player's length into it (gN64VoiceScript)."""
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
         "chan_freelayer 0", "chan_freelayer 1",
         "chan_ioreadval 4", "chan_writeseq 0, .voice_instrument, 1",
         "chan_ioreadval 6", "chan_writeseq 0x80, .voice_note, 1",
         "chan_ioreadval 7", "chan_writeseq 0, .voice_note, 2",
         "chan_ioreadval 1", "chan_writeseq 0, .voice_note, 3",
         ".voice_instrument:", "chan_setinstr 0",
         "chan_ioreadval 2", "chan_bltz .voice_one",
         "chan_setlayer 0, .voice_left", "chan_setlayer 1, .voice_right", "chan_jump .voice_wait",
         ".voice_one:", "chan_setlayer 0, .voice_note", "chan_jump .voice_wait",
         ".voice_stop:", "chan_freelayer 0", "chan_freelayer 1", "chan_jump .voice_wait",
         ".voice_note:", "layer_note1 39, 0x100, 127", "layer_end",  # its length two bytes, written as it starts
         ".voice_left:", "layer_setpan 0", "layer_note1 39, 0x7FFF, 127", "layer_end",
         ".voice_right:", "layer_setinstr 1", "layer_setpan 127", "layer_note1 39, 0x7FFF, 127", "layer_end"]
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


def cmd_convert(path, pack, cid, outdir, vertex_buffer):
    import dynos_to_c
    c = next(c for c in manifest(path) if char_id(c) == cid)
    bins = [os.path.join(pack, "actors", n + ".bin") for n in dict.fromkeys(geo_names(c)) if n]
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


def character_types():
    """coopdx's characters' numbers (src/game/characters.h's CharacterType), by name."""
    text = open(os.path.join(REPO, "src", "game", "characters.h")).read()
    text = text[text.index("enum CharacterType {"):]
    return {name: i for i, name in enumerate(re.findall(r"(CT_\w+),", text[:text.index("CT_N64_PACK")]))}


def pack_abi(vertex_buffer):
    """What a pack and the game reading it must have been made alike in, as one word (gN64PackAbi, a pack's header):
    the file's format, the microcode its display lists are for (by its vertex buffer) and the voices' sound ids. The
    game leaves a pack made for another alone."""
    ids, _, count = voice_ids()
    return zlib.crc32(repr((PACK_FORMAT, int(vertex_buffer), list(ids.items()), count)).encode())


def pack_checksum(pack):
    """A pack's checksum (its bytes without the end mark after it), as its header has it."""
    return zlib.crc32(pack[:PACK_CHECKSUM] + bytes(4) + pack[PACK_CHECKSUM + 4:])


def graph_nodes(data, geos):
    """The bytes the graph nodes a block's geo layouts make take after its data, rounded up to 16 (the room the game
    makes for them, n64/src/characters.c): its body's and its caps' (geos, offsets in data, a cap it hasn't 0), each
    branch followed, as the game makes them (GRAPH_NODES)."""
    import dynos_to_c
    words = [(w,) for w in struct.unpack(f"<{len(data) // 4}I", data)]  # as geo_length reads them (DynOS's)
    total = 0
    for k, g in enumerate(geos):
        if k > 0 and g == 0:
            continue
        i, back, steps = g // 4, [], 0
        while True:
            steps += 1
            if steps > len(words):
                sys.exit(f"geo layout {g:#x}: branches in a loop")
            op, b = words[i][0] & 255, (words[i][0] >> 8) & 255
            if op in (0x00, 0x02):  # a branch, and back after it (GEO_BRANCH's 1, GEO_BRANCH_AND_LINK)
                if op == 0x00 or b == 1:
                    back.append(i + 2)
                i = struct.unpack_from(">I", data, 4 * (i + 1))[0] // 4
                continue
            if op in (0x01, 0x03):
                if not back:
                    break
                i = back.pop()
                continue
            node = GRAPH_NODE_SCALE_XYZ if op == 0x1D and b & 0x40 else GRAPH_NODES.get(op)
            if node:
                total += -(-node[1] // 8) * 8
            i += dynos_to_c.geo_length(words, i)
    return -(-total // 16) * 16


def code_exports():
    """The game's functions and variables a mod's code may use (code_exports.txt), after EXPORTS in its table."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "code_exports.txt")
    names = [line.strip() for line in open(path) if line.strip() and not line.startswith("#")]
    return [n for n in names if n not in EXPORTS]


def cmd_table(work, vertex_buffer, seqs, seqs_out, out_c):
    ids, names, _ = voice_ids()
    script = voice_sequence(seqs, seqs_out, os.path.join(work, "voices"))
    # by the assembler's names, which can't clash with the game's declarations of them
    exports = EXPORTS + code_exports()
    decls = "".join(f"extern u8 n64_export_{i}[] __asm__(\"{n}\");\n" for i, n in enumerate(exports))
    open(out_c, "w").write(
        "/* The game's side of the character packs (n64/tools/characters.py, n64/src/characters.c): its functions their\n"
        " * blocks may use, by name, and the packs it reads. */\n"
        "#include <ultra64.h>\n#include \"sm64.h\"\n#include \"game/characters.h\"\n#include \"engine/graph_node.h\"\n"
        "#include \"n64/src/characters.h\"\n\n" +
        "/* The graph nodes' bytes a pack's rows count (characters.py's GRAPH_NODES). */\n" +
        "".join(f"STATIC_ASSERT(sizeof(struct {s}) == {n}, \"characters.py's GRAPH_NODES\");\n"
                for s, n in sorted(set(GRAPH_NODES.values()) | {GRAPH_NODE_SCALE_XYZ})) + "\n" +
        decls + "\nconst struct N64Export gN64Exports[] = {\n" +
        "".join(f"    {{ \"{n}\", n64_export_{i} }},\n" for i, n in enumerate(exports)) + "};\n"
        f"const u32 gN64ExportCount = {len(exports)};\n"
        f"const u32 gN64PackAbi = 0x{pack_abi(vertex_buffer):08X};\n\n"
        "/* A character's voices: each CharacterSound's sound id on their channel (n64/tools/characters.py), and\n"
        " * the channel's script, its offset in the sound player sequence. */\n"
        "const u8 gN64VoiceIds[CHAR_SOUND_MAX] = { " + ", ".join(str(ids[n]) for n in names) + " };\n"
        f"const u16 gN64VoiceScript = 0x{script:X};\n")


def cmd_pack(path, pack, build, vertex_buffer, out):
    import dynos_to_c
    types = character_types()
    _, names, _ = voice_ids()
    blob = bytearray()  # the blocks, then the voices' ADPCM: the pack from its head on
    rows, imports, icons, voices = [], {}, [], []
    for c in manifest(path):
        if "model" in c:  # a Character Select pack's: the game gives it its next slot
            cid, character, cap_enemy, palette = char_id(c), 0, [None, None], c.get("palette")
            geos = geo_names(c)
        else:             # coopdx's own
            cid, character, cap_enemy, palette = c["id"], types[c["character"]], c.get("capEnemy", [None, None]), None
            geos = c["geos"]
        name = c["name"].encode()
        if len(name) > 31:
            sys.exit(f"{c['name']}: a name longer than a row's 31 bytes")
        info = json.load(open(os.path.join(build, cid, "character.json")))
        report = os.path.join(build, cid, "report.json")
        lua = json.load(open(report))["lua"] if os.path.exists(report) else {}
        data = open(os.path.join(build, cid, "character.blk"), "rb").read()
        offset = len(blob)
        blob += data
        blob += b"".join(struct.pack(">I", r) for r in info["relocs"])
        for off, symbol in info["imports"]:
            if symbol not in EXPORTS and symbol not in lua:
                sys.exit(f"{cid}: it uses {symbol}, which is neither the game's to give (EXPORTS) nor its pack's Lua")
            blob += struct.pack(">IHH", off, imports.setdefault(symbol, len(imports)), 0)
        blob += bytes(-len(blob) % 16)
        def sym(symbol, optional=False):
            if symbol is None or (optional and symbol not in info["symbols"]):
                return 0
            if symbol not in info["symbols"]:
                sys.exit(f"{cid}: no {symbol}")
            return info["symbols"][symbol]
        icon = None
        if "icon" in c:  # in the game's RAM, as the player list shows other players' (RGBA16, as the HUD draws it)
            png = os.path.join(pack, "textures", c["icon"] + ".png")
            if os.path.exists(png):
                png = open(png, "rb").read()
            else:  # a pack with DynOS's textures only: the PNG is in it
                png = next(iter(dynos_to_c.Model(png[:-4] + ".tex").textures.values()))[1]
            w, h, px = dynos_to_c.png_decode(png)
            if (w, h) != (16, 16):
                sys.exit(f"{c['icon']} is {w}x{h}, not 16x16")
            icon = len(icons)
            icons.append(bytes(dynos_to_c.encode(0, 2, px)))
        voice = os.path.join(build, cid, "voice.json")
        kinds = 0
        if os.path.exists(voice):  # its ADPCM after every block (its place filled in below)
            kinds = sum(1 << names.index(k) for k in json.load(open(voice))["kinds"])
            voices.append((len(rows), open(os.path.join(build, cid, "voice.bin"), "rb").read()))
        rows.append([name, character, types[c["base"]], 0, offset, len(data), len(info["relocs"]), len(info["imports"]),
                     *(sym(g) for g in geos), *(sym(g) for g in cap_enemy), sym("n64_color_sites", True), bool(palette),
                     graph_nodes(data, [sym(g) for g in geos]) // 16,
                     *(int(palette[p], 16) if palette else 0 for p in PARTS), icon, sym("n64_voice_bank", True), None,
                     kinds])
    voice_rom, placed = {}, {}
    for row, data in voices:  # once each (Waluigi's are Luigi's)
        if data not in placed:
            placed[data] = len(blob)
            blob += data
        voice_rom[row] = placed[data]
    blob += bytes(-len(blob) % 16)
    # the places, now that the head's size is known: a block's and a voice's ADPCM's after it, an icon's in it
    import_names = b"".join(n.encode() + b"\0" for n in imports)
    icons_at = struct.calcsize(PACK_HEADER) + struct.calcsize(PACK_ROW) * len(rows) + len(import_names)
    head = icons_at + 512 * len(icons)
    head += -head % 16
    abi = pack_abi(vertex_buffer)
    body = bytearray(struct.pack(PACK_HEADER, PACK_MAGIC, head + len(blob), abi, head, len(rows), len(imports), 0, 0, 0))
    for i, r in enumerate(rows):
        r[4] += head
        r[-4] = icons_at + 512 * r[-4] if r[-4] is not None else 0
        r[-2] = head + voice_rom[i] if i in voice_rom else 0
        body += struct.pack(PACK_ROW, *r)
    body += import_names + b"".join(icons)
    body += bytes(head - len(body)) + blob
    struct.pack_into(">I", body, PACK_CHECKSUM, pack_checksum(bytes(body)))
    body += struct.pack(PACK_HEADER, PACK_MAGIC, 0, abi, 0, 0, 0, 0, 0, 0)
    open(out, "wb").write(bytes(body))


def cmd_append(rom, *packs_out, at=None):
    *packs, out = packs_out
    data = bytearray(open(rom, "rb").read())
    mark = struct.calcsize(PACK_HEADER)
    if at is not None:  # the packs from there on instead, up to an end mark as the ROM's
        data += bytes(at - len(data)) + data[-mark:]
    for path in packs:
        pack = open(path, "rb").read()
        magic, size, abi, *_ = struct.unpack(PACK_HEADER, data[-mark:])
        if magic != PACK_MAGIC or size != 0:
            sys.exit(f"{rom} doesn't end with a pack's end mark")
        if pack[:len(PACK_MAGIC)] != PACK_MAGIC or struct.unpack_from(PACK_HEADER, pack)[2] != abi:
            sys.exit(f"{path} isn't a pack made for {rom}'s game (its microcode, its voices; characters.py pack)")
        _, size, _, _, _, _, checksum, _, _ = struct.unpack_from(PACK_HEADER, pack)
        if len(pack) != size + mark or pack_checksum(pack[:size]) != checksum:
            sys.exit(f"{path} is damaged: its bytes aren't those it was made with (its size, its checksum)")
        data[-mark:] = pack
    open(out, "wb").write(bytes(data))


def cmd_deliver(rom, *packs_out):
    *packs, out = packs_out
    others = packs.index("--") if "--" in packs else len(packs)
    cmd_append(rom, *packs[:others], out, at=PACKS_DELIVERED)
    if packs[others + 1:]:
        cmd_append(out, *packs[others + 1:], out, at=PACKS_DELIVERED + 0x00800000)


if __name__ == "__main__":
    commands = {"ids": cmd_ids, "voices": cmd_voices, "clips": cmd_clips, "convert": cmd_convert,
                "voice": cmd_voice, "provide": cmd_provide, "block": cmd_block, "table": cmd_table,
                "pack": cmd_pack, "append": cmd_append, "deliver": cmd_deliver}
    if len(sys.argv) < 2 or sys.argv[1] not in commands:
        sys.exit(__doc__)
    commands[sys.argv[1]](*sys.argv[2:])
