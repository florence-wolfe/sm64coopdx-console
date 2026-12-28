#!/usr/bin/env python3
"""order.py MAP CODE_PLACES DATA_PLACES DIR: the linker's lists of the game's code and variables, for n64/sm64.ld to include, in
an order that has each function CODE_PLACES names (n64/code_places.txt) at its place in the instruction cache, and each
variable DATA_PLACES does (n64/data_places.txt) at its in the data cache. MAP is a link's without the lists, which has what the
game has and how big it is (n64/Makefile links twice): so each is at its place in every build, however the code has changed.

The caches hold 16 KB in lines of 32 bytes and 8 KB in lines of 16, each at the one place in it that it shares with those 16 KB,
or 8, before and after. After each that has a place comes the one whose place is the nearest on, and between them what has none,
the biggest that fits first. There's not enough of that for all the gaps: CODE_PLACES has the functions frames use most
first, and as many of them have their places as leave no more than MOST_EMPTY. What no frame runs of a function (cold.py) comes
before all others', so that it's as near as a branch reaches."""
import bisect
import collections
import re
import struct
import sys

CODE = 0x4000, 32
DATA = 0x2000, 16
MAIN = 0x80000400  # n64/sm64.ld's .main
MOST_EMPTY = 0x4000
REACH = 0x20000  # a branch's, either way


def sections(path):
    """What a link placed, by its part of the game: {"text", "data", "small", "sbss", "bss": [(section, object, address,
    size)]}, what's before the functions (the boot code, the table of jumps) not; and where its buffers and stack are"""
    parts = collections.defaultdict(list)
    part, name, line = None, None, ""
    for next_line in open(path):
        last, line = line, next_line
        if last.startswith(".buffers.noload"):  # (its address on the next line)
            parts["buffers"] = [int(line.split()[0], 16) & 0xFFFFFFFF]
        elif line.rstrip().endswith(" gThread5Stack"):
            parts["stack"] = [int(line.split()[0], 16) & 0xFFFFFFFF]
        if line[:1] == ".":
            part = {".main": "text", ".small": "small", ".main.noload": "bss"}.get(line.split(None, 1)[0])
        elif part == "text" and "__n64_text_end" in line:
            part = "data"
        elif part:
            m = re.match(r" ([.]\S+)\s*$", line)
            if m:  # a long name: the rest is on the next line
                name = m.group(1)
                continue
            m = re.match(r" ([.]\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
            if not m and name:
                m = re.match(r"\s+()0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", line)
            section = m and (m.group(1) or name)
            if section and int(m.group(3), 16):
                if re.search(r"[.](str|cst)\d", section):
                    of = None  # (strings, the linker's to merge: before all the other data)
                elif re.match(r"[.](text|data|rodata|sdata|sbss|bss)\b", section) and not m.group(4).endswith("n64/asm/entry.o"):
                    of = "sbss" if section.startswith(".sbss") else part
                elif part == "small" and re.match(r"[.](ctors|init_array)", section):
                    of = "constructors"  # (after them)
                else:
                    of = None
                if of:
                    parts[of].append((section, m.group(4), int(m.group(2), 16) & 0xFFFFFFFF, int(m.group(3), 16)))
            name = None
    return parts


def key(section, obj):
    """How the places' files name a section: its file and its function, as src/game/mario.o:set_mario_action, or its variable's
    section, as src/game/mario.o:.sbss.gMarioState; a library's file as libultra.a:osSendMesg.o"""
    m = re.match(r".*/(\w+\.a)\((\S+)\)$", obj)
    text = section.startswith(".text")
    if m:
        return f"{m.group(1)}:{m.group(2)}" + ("" if text else ":" + section)
    return f"{re.sub('^build/[^/]*/', '', obj)}:{section[6:] if text else section}"


def is_cold(section):
    return section.startswith(".text.") and section.endswith(".cold")


def pattern(section, obj):
    """The same as the linker's script has it"""
    m = re.match(r".*/(\w+\.a)\((\S+)\)$", obj)
    return f"*{m.group(1)}:{m.group(2)}({section})" if m else f"{obj}({section})"


def places(path):
    """{key: (line, byte in it)}; the byte None but for the variables of a few bytes, which have their lines together"""
    out = {}
    for line in open(path):
        if line[:1] not in "#\n":
            place, name = line.split()
            at, _, byte = place.partition(".")
            out[name] = int(at, 16), int(byte, 16) if byte else None
    return out


def members(archive, known={}):
    """A library's files: {name: its bytes}"""
    if archive not in known:
        d, at, names, files = open(archive, "rb").read(), 8, b"", {}
        while at < len(d):
            name, size = d[at:at + 16].decode().rstrip(), int(d[at + 48:at + 58])
            body = d[at + 60:at + 60 + size]
            if name == "//":  # the long names
                names = body
            elif re.match(r"/\d", name):
                files[names[int(name[1:]):].split(b"/", 1)[0].decode()] = body
            else:
                files[name.rstrip("/")] = body
            at += 60 + size + size % 2
        known[archive] = files
    return known[archive]


def alignment(section, obj, known={}):
    """What a section starts on, by its object file (32 bits, big-endian)"""
    if obj not in known:
        m = re.match(r"(.*\.a)\((\S+)\)$", obj)
        d = members(m.group(1))[m.group(2)] if m else open(obj, "rb").read()
        at, size, count, names = struct.unpack(">I", d[0x20:0x24]) + struct.unpack(">HHH", d[0x2E:0x34])
        heads = [struct.unpack(">10I", d[at + i * size:][:40]) for i in range(count)]
        text = lambda o: d[heads[names][4] + o:d.index(b"\0", heads[names][4] + o)].decode()
        known[obj] = {text(h[0]): max(1, h[8]) for h in heads}
    return known[obj][section]


def order(items, wanted, start, cache, together=False):
    """[(section, object, None or the address it's put at)] and where they end. Each starts on 16 bytes, but with `together`
    those of fewer, several to 16; and then all of them are in it"""
    size, line = cache
    placed, rest, few = collections.defaultdict(list), collections.defaultdict(list), []
    cold = {(section[:-5], obj): (z + 15 & ~15, section, obj) for section, obj, _, z in items if is_cold(section)}
    for section, obj, _, z in items:
        if is_cold(section):
            continue
        at, byte = wanted.get(key(section, obj), (None, None))
        if at is not None:
            group = placed[at * line]
            lines = [g for g in group if g[0][0] is not None]
            if byte is not None and lines:  # with the others of its line
                lines[0].append((byte, section, obj, z))
            else:
                group.append([(byte, section, obj, z)])
        elif together and z < 16:
            few.append((alignment(section, obj), z, section, obj))
        elif (section, obj) in cold:
            rest[(z + 15 & ~15) + cold[section, obj][0]].append([(section, obj), cold[section, obj][1:]])
        else:
            rest[z + 15 & ~15].append([(section, obj)])
    bunch, taken = [], 0
    for on, z, section, obj in sorted(few, key=lambda x: (-x[0], -x[1])):
        if (taken + on - 1) // on * on + z > 16:
            rest[16].append(bunch)
            bunch, taken = [], 0
        bunch.append((section, obj))
        taken = (taken + on - 1) // on * on + z
    if bunch:
        rest[16].append(bunch)
    sizes, spots, out, at, near = sorted(rest), sorted(placed), [], start, []
    while spots:
        spot = spots[bisect.bisect_left(spots, at % size) % len(spots)]
        gap = (spot - at) % size
        if near and (sum(x[0] for x in near) >= size or at - near[0][3] > REACH // 2):
            gap += size  # (the same place, a turn of them between)
        at += gap
        while gap:
            i = next((i for i, x in enumerate(near) if x[0] <= gap), None)
            if i is not None:
                z, section, obj, _ = near.pop(i)
                out.append((section, obj, None))
                gap -= z
                continue
            i = bisect.bisect_right(sizes, gap) - 1
            if i < 0:
                break
            z = sizes[i]
            out += [(*x, None) for x in rest[z].pop()]
            if not rest[z]:
                del sizes[i]
            gap -= z
        end = at
        for _, on, z, section, obj in sorted((x[0] or 0, alignment(x[1], x[2]) if together else 16, x[3], x[1], x[2]) for x in placed[spot].pop()):
            end = (end + on - 1) // on * on
            out.append((section, obj, end))
            if (section, obj) in cold:
                near.append((*cold[section, obj], end))
            end += z
        if not placed[spot]:
            spots.remove(spot)
        at = end + 15 & ~15
    for z, section, obj, _ in near:
        out.append((section, obj, None))
        at += z
    if together:
        for z in reversed(sorted(rest)):
            for bunch in rest[z]:
                out += [(*bunch[0], at)] + [(*x, None) for x in bunch[1:]]
                at += z
    return out, at


def write(path, listed, base):
    """The list, for an output section that starts at `base`"""
    with open(path, "w") as f:
        for section, obj, at in listed:
            if at is not None:
                f.write(f". = {at - base:#x};\n")
            f.write(f"{pattern(section, obj)};\n")


def ends(items, at):
    return at + sum(z + 15 & ~15 for _, _, _, z in items)


def spare(items, wanted, most):
    """Some of a part's, of `most` bytes together, none of which has a place: to be between another part's"""
    out = []
    for x in sorted(items, key=lambda x: -x[3]):
        if x[3] <= min(512, most) and key(*x[:2]) not in wanted:
            out.append(x)
            most -= x[3] + 15 & ~15
    return out


if __name__ == "__main__":
    parts, code, data, out = sections(sys.argv[1]), places(sys.argv[2]), places(sys.argv[3]), sys.argv[4]
    start, size = parts["text"][0][2], {x[:2]: x[3] + 15 & ~15 for x in parts["text"]}
    while True:
        listed, at = order(parts["text"], code, start, CODE)
        if at - start - sum(size[x[:2]] for x in listed) <= MOST_EMPTY:
            break
        code = dict(list(code.items())[:-len(code) // 40])  # (the least used without)
    write(f"{out}/code_order.ld", listed, MAIN)
    done = {x[:2] for x in listed}
    text_end = ends([x for x in parts["text"] if x[:2] not in done], at)

    # The variables' places are by the game's stack's in the cache, which comes after them all, and so moves as they do: some
    # bytes are left empty before it for it to be where they are by. How many depends on what's last: each way to leave one of
    # the big ones without its place is tried, with some of them, more or fewer, between those of a few bytes, which come
    # before, and the one with the fewest taken.
    data_at = text_end + parts["data"][0][2] - ends(parts["text"], parts["text"][0][2])  # (after the strings)
    best = None
    ways = [None] + [key(*x[:2]) for x in parts["bss"] if key(*x[:2]) in data]
    for without, most in ((w, m) for w in ways for m in range(0x1000, 0x2000, 0x300)):
        lent = spare(parts["bss"], data, most)
        few, others = parts["sbss"] + lent, [x for x in parts["bss"] if x not in lent]
        at = parts["stack"][0]
        for _ in range(5):  # (each time by where it was with them the last, till it stays there)
            turn = (at - data["stack"][0] * DATA[1]) // DATA[1]
            wanted = {k: (line + turn & DATA[0] // DATA[1] - 1, byte) for k, (line, byte) in data.items() if k != without}
            listed, end = order(parts["data"], wanted, data_at, DATA)
            done = {x[:2] for x in listed}
            small_at = ends([x for x in parts["data"] if x[:2] not in done], end)
            small, end = order(parts["small"], wanted, small_at, DATA, True)
            noload = ends(parts["constructors"], end)
            sbss, end = order(few, wanted, noload, DATA, True)
            bss, end = order(others, wanted, end, DATA, True)
            was, at = at, (end + 0x3F & ~0x3F) + parts["stack"][0] - parts["buffers"][0]
            if was == at:
                break
        empty = (was - at) % DATA[0]
        if best is None or empty < best[0]:
            best = empty, listed, small_at, small, noload, sbss, bss, end
        if empty == 0:
            break
    empty, listed, small_at, small, noload, sbss, bss, end = best
    write(f"{out}/data_order.ld", listed, MAIN)
    write(f"{out}/small_order.ld", small, small_at)
    write(f"{out}/sbss_order.ld", sbss, noload)
    write(f"{out}/bss_order.ld", bss, noload)
    with open(f"{out}/bss_order.ld", "a") as f:
        f.write(f". = {(end + 0x3F & ~0x3F) + empty - noload:#x};\n")
