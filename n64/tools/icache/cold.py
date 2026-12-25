#!/usr/bin/env python3
"""The code of the game's functions that frames don't run, out of the way of what they do. A cache's line has eight instructions,
and in one of a function's that no frame runs (an object's other states, a check that never fails) is what isn't needed.

cold.py learn OUT TRACE...  writes OUT (n64/cold_code.txt): which instructions of each function the frames that trace.sh
                            simulated ran (build/icache's traces, of builds with the code whole, `make N64_WHOLE=1`; a
                            function that has changed since, by its size in the last that has it, is only of those as it is)
cold.py LIST CC ARGS...     runs one of the compiler's own programs (n64/Makefile's -wrapper): the assembler's file has each
                            function that LIST names, if it's still as big, in two sections, its blocks that frames ran and,
                            in .text.FUNCTION.cold, the others. order.py has them near enough for a branch.
cold.py check FILE.s...     splits every function there in some random ways, and looks whether each still does the same

What a function does is the same however LIST is, or if it's wrong: the same instructions in the same order, but for jumps
between the two.

What's assembled so is also without the nops that guard nothing. On the first consoles' CPUs a multiplication may be wrong right after a
floating-point one, but not with any instruction between them (Nintendo's Developers News 1.2, the R4300 bug), and -mfix4300 has a nop
after each of those: two in three that a frame runs, 10000, are before something else. (With no list they stay, `make N64_WHOLE=1`: what's
learned of those builds counts them.)"""
import collections
import os
import random
import re
import sys

# What ends a block (a branch to a label that's a number is a division's check that it isn't by 0, a few instructions together)
ENDS = re.compile(r"\t(b|j|jr|beql?|bnel?|blezl?|bgtzl?|bltzl?|bgezl?|bc1[tf]l?)\t(?!.*\b\d+f$)")
ALWAYS = "b", "j", "jr"
OTHER = {"beq": "bne", "bne": "beq", "blez": "bgtz", "bgtz": "blez", "bltz": "bgez", "bgez": "bltz", "bc1t": "bc1f", "bc1f": "bc1t"}
# What may as well be done after a jump is taken as before it: not a load, a compare or a multiplication, which others wait for
SIMPLE = re.compile(r"\t(addiu|addu|subu|li|lui|move|sll|sra|srl|and|andi|or|ori|xor|xori|slt|sltu|slti|sltiu|sw|sh|sb|swc1|sdc1)\t")


# What the nop after a floating-point multiplication stays before: another, and what may not be within two instructions of a read
# of the last one's result (mflo), which the compiler counted it for
GUARDED = re.compile(r"\t(d?mul|d?divu?\t|mthi|mtlo)")


def unguarded(lines):
    """A function's lines but for the nops after multiplications that nothing needs"""
    out = []
    for i, line in enumerate(lines):
        if line == "\tnop" and i and re.match(r"\tmul\.[sd]\t", lines[i - 1]):
            after = next((x for x in lines[i + 1:] if not re.match(r"\S+:$", x)), "")
            if re.match(r"\t[a-z]", after) and not GUARDED.match(after):
                continue
        out.append(line)
    return out


class Block:
    def __init__(self, first):
        self.labels, self.code, self.first, self.after = [], [], first, first

    def end(self):
        """how it ends: the branch's name, or None"""
        m = len(self.code) > 1 and ENDS.match(self.code[-2])
        return m and m.group(1)

    def target(self):
        return re.split(r"[\t,]", self.code[-2])[-1]

    def falls(self):
        return self.end() not in ALWAYS


def blocks(body, name):
    """A function's lines after its last directive as its blocks, and its tables of jumps; or None if they aren't plain"""
    out, tables, table, ended = [Block(0)], [], False, 0
    n = 0
    for line in body:
        if line.startswith("\t.section\t"):
            table = line != f"\t.section\t.text.{name}"
            if table:
                if not line.startswith("\t.section\t.rodata"):
                    return None
                tables.append(line)
        elif table:
            tables.append(line)
        elif re.match(r"\d+:$", line):
            out[-1].code.append(line)
        elif re.match(r"\S+:$", line):
            if out[-1].code:
                out.append(Block(n))
            out[-1].labels.append(line[:-1])
            ended = 0
        elif re.match(r"\t[a-z]", line):
            if ended == 2:  # (after a branch and what follows it)
                out.append(Block(n))
                ended = 0
            out[-1].code.append(line)
            n += 1
            out[-1].after = n
            ended = 2 if ended else 1 if ENDS.match(line) else 0
        elif line:
            return None
    return (out, tables, n) if n and not table and ended != 1 else None


def split(name, head, body, hot):
    """A function's lines, its blocks that `hot` says apart from the others; or None if there's nothing to be apart"""
    found = blocks(body, name)
    if not found:
        return None
    all_blocks, tables, n = found
    is_hot = [hot(b.first, b.after, n) for b in all_blocks]
    if all(is_hot) or not is_hot[0]:
        return None

    def label(i):
        if not all_blocks[i].labels:
            all_blocks[i].labels.append(f"$Lcold_{name}_{i}")
        return all_blocks[i].labels[0]

    parts = {True: [], False: []}
    for i, b in enumerate(all_blocks):
        code = list(b.code)
        if b.falls() and i + 1 < len(all_blocks) and is_hot[i + 1] != is_hot[i]:
            after = next((k for k in range(i + 1, len(all_blocks)) if is_hot[k]), None)
            how = b.end()
            if is_hot[i] and how and after is not None and b.target() in all_blocks[after].labels:
                # to the next that's here unless it's to the cold one: the other way around
                branch = re.match(r"\t(\w+)\t(.*?)[^\t,]+$", code[-2])
                likely = how.endswith("l")
                code[-2:] = [f"\t{OTHER[how.rstrip('l') if likely else how]}\t{branch.group(2)}{label(i + 1)}"] + \
                    (["\tnop"] if likely else []) + ([code[-1]] if not (likely and code[-1] == "\tnop") else [])
            elif not is_hot[i] and not how and len(code) > 1 and SIMPLE.match(code[-1]) and not re.match(r"\tjalr?\t", code[-2]):
                code[-1:] = [f"\tb\t{label(i + 1)}", code[-1]]
            else:
                code += [f"\tb\t{label(i + 1)}", "\tnop"]
        parts[is_hot[i]].append((i, code))

    def lines(part):
        out = [x for i, code in part for x in [f"{l}:" for l in all_blocks[i].labels] + code]
        # the linker works out an address's high half with a low one of its section: where that went, one that's never run
        halves = {half: list(dict.fromkeys(x for line in out for x in re.findall(f"%{half}\\(([^()]*)\\)", line))) for half in ("hi", "lo")}
        return out + [f"\taddiu\t$0,$0,%lo({x})" for x in halves["hi"] if x not in halves["lo"]]

    return head + lines(parts[True]) + CLOSE + [f"\t.end\t{name}", f"\t.size\t{name}, .-{name}"] + \
        [f'\t.section\t.text.{name}.cold,"ax",@progbits', "\t.align\t2", f"\t.type\t{name}.cold, @function", "\t.set\tnoreorder",
         "\t.set\tnomacro", f"{name}.cold:"] + lines(parts[False]) + CLOSE + [f"\t.size\t{name}.cold, .-{name}.cold"] + tables + \
        [f"\t.section\t.text.{name}"]


CLOSE = ["\t.set\tmacro", "\t.set\treorder"]


def functions(lines):
    """[(its name, or None for what isn't a function's, its lines, its head, its body)], in order"""
    out, at = [], 0
    for i, line in enumerate(lines):
        if not line.startswith("\t.ent\t"):
            continue
        name = line[6:]
        end = lines.index(f"\t.end\t{name}", i)
        if "\t.set\tnomacro" in lines[i:end] and lines[end - 2:end] == CLOSE and lines[end + 1] == f"\t.size\t{name}, .-{name}":
            head = lines.index("\t.set\tnomacro", i) + 1
            out += [(None, lines[at:i], None, None), (name, lines[i:end + 2], lines[i:head], lines[head:end - 2])]
            at = end + 2
    return out + [(None, lines[at:], None, None)]


def wrapped(listed, command):
    """The compiler's own program, with the assembler's file split first"""
    source = next((a for a in command[1:] if a.endswith(".s")), None)
    if os.path.basename(command[0]).endswith("as") and source:
        obj = re.sub("^build/[^/]*/", "", command[command.index("-o") + 1])
        known = {}
        for line in open(listed):
            if line.startswith(obj + ":"):
                key, size, ran = line.split()
                known[key[len(obj) + 1:]] = int(size), [tuple(map(int, r.split("-"))) for r in ran.split(",")]

        if listed != "/dev/null":
            with open(source) as f:
                lines = f.read().split("\n")
            out = []
            for name, whole, head, body in functions(lines):
                size, ran = known.get(name, (0, []))
                done = ran and split(name, head, body, lambda start, end, n: n != size or any(start <= b and a < end for a, b in ran)) or whole
                out += unguarded(done) if name else done
            with open(source, "w") as f:
                f.write("\n".join(out))
    os.execvp(command[0], command)


def learn(out, names):
    from traces import Code

    ran, sizes = collections.defaultdict(set), {}
    for name in names:
        code = Code(name)
        for start, end in set(code.runs):
            while start < end:
                a, b, key = code.find(start)
                if re.match(r"\S+\.o:", key):
                    ran[key, (b - a) // 4].update(range((start - a) // 4, (min(end, b) - a + 3) // 4))
                    sizes[key] = (b - a) // 4
                start = b
    with open(out, "w") as f:
        f.write("# Which instructions of the game's functions frames run, of how many: n64/tools/icache/cold.py has the others apart\n"
                "# (made by it, from frames of vanilla's levels and Flood's as the console ran them). Those with some that none do.\n")
        for key, size in sorted(sizes.items()):
            some, ranges = sorted(ran[key, size]), []
            for i in some:
                if ranges and i == ranges[-1][1] + 1:
                    ranges[-1][1] = i
                else:
                    ranges.append([i, i])
            if len(some) < size:
                f.write(f"{key} {size} {','.join(f'{a}-{b}' for a, b in ranges)}\n")


def steps(lines, name):
    """{label: index} and the instructions of a function in all of its sections, for check"""
    code, labels, on = [], {}, False
    for line in lines:
        m = re.match(r"\t\.section\t(\S+?)(,|$)", line)
        if m:
            on = m.group(1) in (f".text.{name}", f".text.{name}.cold")
            if m.group(1).endswith(".cold"):
                code.append("(another section)")
        elif re.match(r"\d+:$", line):
            code.append(line)
        elif re.match(r"\S+:$", line):
            labels[line[:-1]] = len(code) if on else line
        elif on and re.match(r"\t[a-z]", line):
            code.append(line)
    return code, labels


def check(paths):
    """Walks each function as it was and split at once, both ways at each branch, by what's done and in which order"""
    count = 0
    for path in paths:
        for name, _, head, body in functions(open(path).read().split("\n")):
            if not name or not blocks(body, name):
                continue
            for part in (0.9, 0.5, 0.1):
                chance = random.Random(f"{name}{part}")
                done = split(name, head, body, lambda start, end, n: not start or chance.random() < part)
                if not done:
                    continue
                count += 1
                tables = collections.Counter(l for l in body if l.startswith("\t.word"))
                assert tables == collections.Counter(l for l in done if l.startswith("\t.word")), name
                one = steps([f"\t.section\t.text.{name}"] + body, name)
                two = steps([f"\t.section\t.text.{name}"] + done, name)

                def skip(side, at):
                    # past the jumps put in, what's after them done first: (what's done, where it goes on)
                    code, labels = side
                    m = at < len(code) and re.match(r"\tb\t(\S+)$", code[at])
                    return m and labels[m.group(1)], code[at + 1] if m else None

                seen, left = set(), [(0, 0)] + [(one[1][l], two[1][l]) for l in one[1] if l in two[1] and isinstance(one[1][l], int)]
                while left:
                    a, b = left.pop()
                    if (a, b) in seen:
                        continue
                    seen.add((a, b))
                    for _ in range(8):
                        to, then = skip(two, b)
                        mine = a < len(one[0]) and one[0][a]
                        if to is None or mine and re.match(r"\tb\t", mine) and one[1][mine.split("\t")[2]] is not None and mine == two[0][b]:
                            break
                        if then == "\tnop":
                            b = to
                        elif then == mine:
                            a, b = a + 1, to
                        else:
                            raise AssertionError(f"{path}: {name}: {mine} {then}")
                    if a >= len(one[0]) and b >= len(two[0]):
                        continue
                    x, y = one[0][a], two[0][b]
                    end = ENDS.match(x)
                    if not end:
                        assert x == y, f"{path}: {name}: {x} {y}"
                        if a + 1 < len(one[0]):
                            left.append((a + 1, b + 1))
                        continue
                    how, slot = end.group(1), one[0][a + 1]
                    to = one[1].get(re.split(r"[\t,]", x)[-1])
                    if x == y:
                        assert slot == two[0][b + 1], name
                        if to is not None:
                            left.append((to, two[1][re.split(r"[\t,]", y)[-1]]))
                        if how not in ALWAYS:
                            left.append((a + 2, b + 2))
                        continue
                    likely = how.endswith("l")
                    turned = OTHER[how.rstrip("l") if likely else how]
                    m = re.match(r"\t(\w+)\t(.*?)([^\t,]+)$", y)
                    assert m.group(1) == turned and m.group(2) == re.match(r"\t\w+\t(.*?)[^\t,]+$", x).group(1), f"{name}: {x} {y}"
                    left.append((a + 2, two[1][m.group(3)]))
                    if likely:
                        assert two[0][b + 1] == "\tnop", name
                        assert slot == "\tnop" or two[0][b + 2] == slot, name
                        left.append((to, b + 2 + (slot != "\tnop")))
                    else:
                        assert two[0][b + 1] == slot, name
                        left.append((to, b + 2))
    print(count, "functions split and the same")


if __name__ == "__main__":
    if sys.argv[1] == "learn":
        learn(sys.argv[2], sys.argv[3:])
    elif sys.argv[1] == "check":
        check(sys.argv[2:])
    else:
        wrapped(sys.argv[1], sys.argv[2:])
