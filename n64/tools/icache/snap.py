#!/usr/bin/env python3
"""snap.py PORT ELF FRAME[,FRAME...] OUT: snapshots of the console Ares runs (its debug server at PORT), each as frame FRAME, or
the first after it, begins (n64_frame_begin): OUT-FRAME.snap, for n64sim (its registers, a few of the RCP's and of the game's
addresses, and its 8 MB of RAM), and OUT-FRAME.syms, its functions' addresses: the ELF's, and those of mods' compiled ones by
their scripts and lines, in the cartridge's window and where they're kept in RAM (n64/src/lua_code.c). For trace.sh."""
import socket
import struct
import sys
import time


class Console:
    """Ares's debug server: a stop comes when a breakpoint's reached, or the game stops for a page it pages in"""

    def __init__(self, port):
        self.sock = socket.create_connection(("localhost", port))
        self.pending, self.stops = b"", []
        self.sock.sendall(b"+")
        self.ask("qSupported:swbreak+")
        self.go("c")

    def send(self, body):
        self.sock.sendall(f"${body}#{sum(body.encode()) % 256:02x}".encode())

    def packet(self, seconds):
        self.sock.settimeout(seconds)
        while True:
            start = self.pending.find(b"$")
            end = self.pending.find(b"#", start + 1) if start >= 0 else -1
            if end >= 0 and len(self.pending) >= end + 3:
                body = self.pending[start + 1:end].decode("latin1")
                self.pending = self.pending[end + 3:]
                self.sock.sendall(b"+")
                return body
            got = self.sock.recv(65536)
            if not got:
                sys.exit("snap.py: Ares closed the connection")
            self.pending += got

    def ask(self, body):
        self.send(body)
        while True:
            answer = self.packet(30)
            if answer[:1] not in ("S", "T"):
                return answer
            self.stops.append(answer)

    def go(self, how):
        self.stops.clear()
        self.send(how)

    def wait(self):
        while not self.stops:
            answer = self.packet(60)
            if answer[:1] in ("S", "T"):
                self.stops.append(answer)

    def word(self, at):
        while True:  # (what it had still to say to the relay before may come first)
            answer = self.ask(f"m{at:x},4")
            if len(answer) == 8 and all(c in "0123456789abcdefABCDEF" for c in answer):
                return int(answer, 16)

    def pc(self):
        return int(self.ask("p37"), 16) & 0xFFFFFFFF


def symbols(path):
    """{name: address}, and the functions' (address, name), local names first"""
    d = open(path, "rb").read()
    at, size, count = struct.unpack(">I", d[0x20:0x24]) + struct.unpack(">HH", d[0x2E:0x32])
    heads = [struct.unpack(">7I", d[at + i * size:][:28]) for i in range(count)]
    code = [(h[3], h[3] + h[5]) for h in heads if h[1] == 1 and h[2] & 4 and h[5] and (h[3] >= 0x80000000 or h[3] >> 24 == 0x7F)]
    named, functions = {}, []
    for _, kind, _, _, offset, bytes_, link in heads:
        if kind != 2:
            continue
        strings = d[heads[link][4]:heads[link][4] + heads[link][5]]
        for p in range(offset, offset + bytes_, 16):
            name, value, _, info, _, section = struct.unpack(">IIIBBH", d[p:p + 16])
            if info & 15 > 2 or not 0 < section < 0xFF00:
                continue
            name = strings[name:strings.index(b"\0", name)].decode()
            named[name] = value
            if not name.startswith((".L", "$", "__compound")) and info & 15 != 1 and any(a <= value < z for a, z in code):
                functions.append((info & 15, value, name))
    return named, {value: name for _, value, name in sorted(functions)}


def mods_functions(ram, named):
    """Those of the mods', of Lua's prototypes in its list of all it has: (start, end, name)"""
    word = lambda a: struct.unpack_from(">I", ram, a & 0x7FFFFF)[0]
    out, home = [], {}
    for i in range(word(named["sKeptCount"])):
        proto, at = struct.unpack_from(">II", ram, (named["sKept"] & 0x7FFFFF) + 16 * i)
        home[proto] = at
    state = word(named["gLuaState"])
    o = word(word(state + 16) + 64) if state else 0
    while o:
        if ram[(o & 0x7FFFFF) + 4] & 0x3F == 9:  # a prototype
            source, line, code, size = word(o + 72), word(o + 36), word(o + 80), word(o + 84)
            script = ram[(source & 0x7FFFFF) + 16:][:80].split(b"\0")[0].decode("latin1") if source else "?"
            name = f"{script.split(chr(92))[-1].lstrip('=@')}:{line}"
            if code and size:
                out.append((code, code + size, name))
                if home.get(o, code) != code:
                    out.append((home[o], home[o] + size, name + " (cartridge)"))
        o = word(o)
    return out


def main():
    port, elf, frames, out = int(sys.argv[1]), sys.argv[2], [int(x) for x in sys.argv[3].split(",")], sys.argv[4]
    named, functions = symbols(elf)
    begin, console = named["n64_frame_begin"], Console(port)
    for frame in frames:
        while console.word(named["gGlobalTimer"]) < frame - 1:
            if console.stops:
                console.go("c")
            time.sleep(0.003)
        console.ask(f"Z0,{begin:x},4")
        while True:
            console.wait()
            if console.pc() == begin:
                if console.word(named["gGlobalTimer"]) >= frame:
                    break
                console.ask(f"z0,{begin:x},4")  # (off the breakpoint)
                console.go("s")
                console.wait()
                console.ask(f"Z0,{begin:x},4")
            console.go("c")
        console.ask(f"z0,{begin:x},4")
        g = console.ask("g")
        registers = [int(g[i:i + 16], 16) for i in range(0, len(g), 16)]
        now = console.word(named["gGlobalTimer"])
        ram = b"".join(bytes.fromhex(console.ask(f"m{a:x},800")) for a in range(0x80000000, 0x80800000, 0x800))
        word = lambda a: struct.unpack_from(">I", ram, a & 0x7FFFFF)[0]
        task = word(named["sCurrentDisplaySPTask"])  # (its state, after its OSTask: 3, the RSP's done and the RDP isn't)
        extra = [
            console.word(0xA430000C), console.word(0xA4300008),  # MI: what it masks, and has
            word(named["sFrameStart"]) + word(named["gN64FramePeriod"]) & 0xFFFFFFFF,  # Count, about
            console.word(0xA4500004) & 0x3FFFF, named["__osThreadTail_fix"] + 0x10, begin, named.get("sPairs", 0), named.get("sLos", 0),
            console.word(0xA4040010), console.word(0xA4000FC0), console.word(0xA4500010) or 1520,
            console.word(0xA4600010) & 1 | (2 if task and word(task + 0x48) == 3 else 0),
        ]
        with open(f"{out}-{frame}.snap", "wb") as f:
            f.write(struct.pack("<71Q", *registers[:71]) + struct.pack("<12Q", *extra) + ram)
        ends = {0x8: named["__n64_text_end"], 0x7: named["_pagedSegmentEnd"]}
        starts = sorted(a for a in functions if a < ends[8] or a < 0x80000000)
        listed = [(a, min(z, ends[a >> 28]) if a < ends[a >> 28] else z, functions[a]) for a, z in zip(starts, starts[1:] + [1 << 32])]
        listed += mods_functions(ram, named) + [(0x80000000, 0x80000400, "(vectors)")]
        with open(f"{out}-{frame}.syms", "w") as f:
            f.write("".join(f"{a:x} {z:x} {name}\n" for a, z, name in sorted(listed)))
        print(f"frame {now}: {out}-{frame}.snap", flush=True)
        if frame != frames[-1]:
            console.go("s")
            console.wait()
            console.go("c")


if __name__ == "__main__":
    main()
