#!/usr/bin/env python3
"""relay.py SYMS SECONDS PORT_HOST PORT_JOIN...: consoles' links in Ares, on one computer.

Each console is an Ares instance with its debug server on (DebugServer/Enabled, DebugServer/Port, and
Input/Defocus=Allow so those in the background keep going). The relay finds each console's mailbox
(n64/src/link_ares.c, its symbol gN64LinkMailbox in SYMS, the build's `nm -n`), tells the first console to
host and the others to join (n64/src/link.h's control messages), each in the room ROOM_CODE (a room server's,
as each player's app tells its console), once each has set its mailbox up, and
moves datagrams between the host and
each of the others through Ares's debugger, while they run, as each player's computer would over the
internet: the others' to the host, as from their peer numbers (1 on, in order), and the host's to the
peer each names (n64/src/link.h). It prints what it moves every second: datagrams and bytes from each
console, and the packets by coopdx's type (src/pc/network/packets/packet.h), whose first byte the
console's uncompressed packets are.

Where a guest's player is, and the guests' pings of each other, it passes on to them itself, as the host's app
does (passed_on); with RELAY_PASS=0 the host's console does, as up to v0.2.0.

A bad network, for tests, from the environment: RELAY_LOSS (a fraction of the consoles' datagrams lost),
RELAY_DELAY_MS and RELAY_JITTER_MS (each held that long, give or take the jitter, so they may arrive out of
order), RELAY_SEED (the random choices'; 1 by default). The computer's own messages come through as they
are. An Ares that closes is gone for the others, as a player's app tells them when its player quits
(netplay/app's LINK_PEER_GONE), and the rest carry on. RELAY_LATE (NAME=SECONDS, comma separated: join2=70)
has a console told to join only that long after the relay starts, a player joining a game under way; till
then it's in a game of its own. RELAY_STALL (NAME=SECONDS:LONG: join1=95:8) has nothing go to or from a console for
that long from then, and what's sent meanwhile lost: a player's bad connection. RELAY_POKE (NAME=SECONDS:ADDRESS:HEX, comma separated: join1=40:80323a59:01)
writes those bytes into a console's memory that long after the relay starts, a state forced for a test.
RELAY_SAY (NAME=SECONDS:LINE, a line each: join1=40:/players) has a console's chat take a line then, as one its player
typed in the app; what each console's chat has is printed.
RELAY_RECORD=DIR keeps what each console is given, in DIR/NAME.packets (a datagram as the ring has it: n64/tools/icache/trace.sh's).

Each console's exchanges run on a thread of their own: the debugger's answers wait on its Ares, and polled in
turn, five busy instances held the host's ring up until it was full (its datagrams dropped)."""
import collections
import os
import random
import select
import socket
import struct
import sys
import threading
import time

MAGIC = 0x434C4E4B
RING = 0x4000
HEADER = 32  # magic, outHead, outTail, inHead, inTail, unused[3]
FRAME = 3  # a datagram's length and peer
PEER_COMPUTER = 0xFE  # n64/src/link.h: control messages
PEER_MANY = 0xFD  # a host's datagram for several peers: how many, their peers, the datagram
LINK_PROTOCOL = 5
LINK_HELLO, LINK_HOST, LINK_JOIN, LINK_PEER_GONE, LINK_TEST_VANISH, LINK_ROOM, LINK_CHAT = 1, 2, 3, 4, 5, 6, 8
ROOM_CODE = b"K7QX-2M4P"
CHUNK = 0x800  # bytes a debugger request reads or writes
# the stops for exceptions the game handles itself, resumed at once (netplay/app/src/gdb.rs's STOPS_HANDLED): the FPU's,
# and a page to copy in from the cartridge, of which there can be hundreds in a second
HANDLED = ("S08", "S0b")


class Gdb:
    """Ares's debug server: requests answered while the console runs (after 'c')."""

    def __init__(self, port):
        deadline = time.time() + 30
        while True:
            try:
                self.sock = socket.create_connection(("::1", port), timeout=10)
                break
            except OSError:
                if time.time() > deadline:
                    raise
                time.sleep(0.2)
        self.pending = b""
        self.stopped = False
        self.sock.sendall(b"+")  # Ares wants GDB's opening: an ack, then qSupported
        self.request("qSupported:swbreak+")
        self.resume()

    def resume(self):
        """Ares halts the emulation when a client connects; 'c' resumes it, unanswered (Ares still answers
        reads and writes while it runs). Before the console has powered on, Ares answers 'c' at once with a
        stop and stays halted: so 'c' again until one goes unanswered (as sm64-splitscreen-online's app). Or is by a
        stop the game handles itself, which only a console that runs has: with a page wanted every few ms there was
        always one, and it went on five a second, a minute for a Lua mod's first frames."""
        while True:
            self.sock.sendall(self.packet("c"))
            self.sock.settimeout(0.3)
            try:
                if self.reply() in HANDLED:
                    self.sock.sendall(self.packet("c"))
                    break
            except socket.timeout:
                break
            finally:
                self.sock.settimeout(10)
            time.sleep(0.2)
        self.stopped = False

    @staticmethod
    def packet(body):
        return f"${body}#{sum(body.encode()) % 256:02x}".encode()

    def reply(self):
        while True:
            s = self.pending.find(b"$")
            e = self.pending.find(b"#", s)
            if s >= 0 and e >= 0 and len(self.pending) >= e + 3:
                reply = self.pending[s + 1:e].decode()
                self.pending = self.pending[e + 3:]
                self.sock.sendall(b"+")
                return reply
            data = self.sock.recv(65536)
            if not data:
                raise ConnectionError("Ares closed the debug connection")
            self.pending += data

    def request(self, body):
        self.sock.sendall(self.packet(body))
        while True:
            reply = self.reply()
            if reply[:1] not in ("S", "T"):
                return reply
            if reply in HANDLED:
                self.sock.sendall(self.packet("c"))
            else:
                self.stopped = True  # the console halted: the answer to 'c', resumed after this request

    def wait(self, seconds):
        """That long, a console that stops for what it handles itself resumed as it does: the title screen with a Lua mod
        on can want 50 pages a frame, each a stop, which a sleep left halted till the next request."""
        until = time.time() + seconds
        while (left := until - time.time()) > 0 and not self.stopped:
            s = self.pending.find(b"$")
            e = self.pending.find(b"#", s)
            if s < 0 or e < 0 or len(self.pending) < e + 3:  # (an ack alone isn't a reply)
                if select.select([self.sock], [], [], left)[0]:
                    data = self.sock.recv(65536)
                    if not data:
                        raise ConnectionError("Ares closed the debug connection")
                    self.pending += data
                continue
            reply = self.reply()
            if reply in HANDLED:
                self.sock.sendall(self.packet("c"))
            elif reply[:1] in ("S", "T"):
                self.stopped = True

    @staticmethod
    def pieces(addr, n):
        """The (address, length) requests for n bytes at addr. Ares does a request of exactly 2, 4 or 8 bytes
        as one access of 2 or 4 bytes (8 as two of 4), at the address aligned down to it: a read of one that
        isn't aligned gets the bytes from there, and a write also writes the bytes from there to the
        address. So such a request goes as its first byte and the rest."""
        out = []
        while n > 0:
            k = min(CHUNK, n)
            if k in (2, 4, 8) and addr % min(k, 4) != 0:
                k = 1
            out.append((addr, k))
            addr, n = addr + k, n - k
        return out

    def read(self, addr, n):
        return b"".join(bytes.fromhex(self.request(f"m{a:x},{k:x}")) for a, k in self.pieces(addr, n))

    def write(self, addr, data):
        for a, k in self.pieces(addr, len(data)):
            part = data[a - addr:a - addr + k]
            if self.request(f"M{a:x},{k:x}:{part.hex()}") != "OK":
                raise RuntimeError(f"write at {a:08x} failed")


class Console:
    def __init__(self, name, port, base, role):
        self.name, self.gdb, self.base, self.role = name, Gdb(port), base, role
        self.greeted = False
        self.out = self.base + HEADER
        self.inn = self.out + RING
        self.ready = False
        self.vanished = False  # cut off (LINK_TEST_VANISH): only the computer's messages still reach it
        self.closed = False  # its Ares closed: nothing reaches it
        self.join_at = 0.0  # when it's told its role (RELAY_LATE), as time.time() has it
        self.pokes = []  # (when, address, bytes): RELAY_POKE's, as time.time() has it
        self.lines = []  # (when, line): RELAY_SAY's
        self.out_tail = self.in_head = 0
        self.to_console = collections.deque()  # datagrams for this console, waiting for room (others' threads add)
        record = os.environ.get("RELAY_RECORD")
        self.record = open(f"{record}/{name}.packets", "wb") if record else None

    def ring_read(self, ring, start, n):
        at = start % RING
        first = min(n, RING - at)
        return self.gdb.read(ring + at, first) + (self.gdb.read(ring, n - first) if n > first else b"")

    def ring_write(self, ring, start, data):
        at = start % RING
        first = min(len(data), RING - at)
        self.gdb.write(ring + at, data[:first])
        if len(data) > first:
            self.gdb.write(ring, data[first:])

    def exchange(self):
        """The console's new datagrams; then as many of those waiting for it as its ring has room for."""
        if self.gdb.stopped:
            self.gdb.resume()
        magic, out_head, out_tail, in_head, in_tail = struct.unpack(">5I", self.gdb.read(self.base, 20))
        if magic != MAGIC:
            self.ready = False
            return []
        if not self.ready:  # set up (again: a reset console starts its rings over)
            if time.time() < self.join_at:  # a late one: in a game of its own till then
                return []
            self.ready = True
            self.out_tail, self.in_head = out_tail, in_head
            self.to_console.clear()
            self.to_console.append((PEER_COMPUTER, bytes([self.role]) + self.name.encode()))
            self.to_console.append((PEER_COMPUTER, bytes([LINK_ROOM]) + ROOM_CODE))
            print(f"relay: {self.name}: ready, told to {'host' if self.role == LINK_HOST else 'join'}", flush=True)
        sent = []  # (peer, datagram)
        if out_head != self.out_tail:
            data = self.ring_read(self.out, self.out_tail, (out_head - self.out_tail) % 2**32)
            i = 0
            while i + FRAME <= len(data):
                n = data[i] << 8 | data[i + 1]
                sent.append((data[i + 2], data[i + FRAME:i + FRAME + n]))
                i += FRAME + n
            self.out_tail = out_head
            self.gdb.write(self.base + 8, struct.pack(">I", self.out_tail))
        written = b""
        while self.to_console:
            peer, d = self.to_console[0]
            if RING - ((self.in_head - in_tail) % 2**32) - len(written) < FRAME + len(d):
                break
            written += struct.pack(">HB", len(d), peer) + d
            self.to_console.popleft()
        if written:
            self.ring_write(self.inn, self.in_head, written)
            if self.record:
                self.record.write(written)
                self.record.flush()
            self.in_head = (self.in_head + len(written)) % 2**32
            self.gdb.write(self.base + 12, struct.pack(">I", self.in_head))
        # its hellos (control messages) are the relay's, not the other consoles'
        for peer, d in sent:
            if peer == PEER_COMPUTER and d[:1] == bytes([LINK_HELLO]) and not self.greeted:
                self.greeted = True
                protocol = int.from_bytes(d[1:5], "big")
                if protocol != LINK_PROTOCOL:
                    print(f"relay: {self.name}: link protocol {protocol}, the relay's {LINK_PROTOCOL}", flush=True)
            if peer == PEER_COMPUTER and d[:1] == bytes([LINK_CHAT]):
                print(f"relay: {self.name}: chat: {d[1:].decode('latin1')}", flush=True)
        if any(peer == PEER_COMPUTER and d[:1] == bytes([LINK_TEST_VANISH]) for peer, d in sent):
            self.vanished = True
            print(f"relay: {self.name}: vanishes", flush=True)
        return [(peer, d) for peer, d in sent if peer != PEER_COMPUTER]


class Guest:
    """What's known of a guest's game by what its console has sent: where its player is, its number, and the last ping of it
    from each other guest (when it was sent, by that one's clock)"""

    def __init__(self):
        self.area = self.player = None
        self.pings = {}


def passed_on(guests, k, d):
    """netplay/app/src/passing.rs's take, for the datagram d of guest k: the guests that it goes to from here, and what the
    host's console gets of it (None: it isn't for it)."""
    guest = guests[k]
    if len(d) == 17 and d[0] in (25, 26):  # PACKET_CHANGE_LEVEL, PACKET_CHANGE_AREA
        guest.area = bytes([d[6], d[8], d[9], d[10], d[12]])
    elif len(d) > 14 and d[:5] == b"\x01\0\0\x03\xff":  # PACKET_PLAYER
        guest.area, guest.player = d[5:10], d[10]
        kept = bytearray(d)  # not for its console to pass on: the flag, and that in the hash
        kept[3] ^= 2
        kept[-4] ^= 2
        return [i for i, other in guests.items() if i != k and other.area == guest.area], bytes(kept)
    elif len(d) == 18 and d[:3] == b"\x16\0\0" and d[4] != 0:  # PACKET_PING
        to = [i for i, other in guests.items() if other.player == d[4]]
        for i in to:
            guests[i].pings[k] = d[6:14]
        return to, None
    elif len(d) == 18 and d[:3] == b"\x17\0\0":  # PACKET_PONG
        for i, sent in guest.pings.items():
            if sent == d[6:14]:
                del guest.pings[i]
                return [i], None
    return [], d


def now_s(start):
    return f"{time.time() - start:6.1f}s"


def hash_ok(d):
    """coopdx's check of a packet (src/pc/network/packets/packet_read_write.c's packet_check_hash): its bytes
    XORed into a u32, each at its place in the word (byte i at bits 8 * (i % 4)), equal to the u32 after
    them, in the sender's order (big-endian, the console's)."""
    if len(d) < 4:
        return False
    h = 0
    for i, b in enumerate(d[:-4]):
        h ^= b << (8 * (i % 4))
    return h == int.from_bytes(d[-4:], "big")


def main():
    syms, seconds, ports = sys.argv[1], float(sys.argv[2]), [int(a) for a in sys.argv[3:]]
    base = None
    for line in open(syms):
        p = line.split()
        if len(p) == 3 and p[2] == "gN64LinkMailbox":
            base = (int(p[0], 16) & 0x1FFFFFFF) | 0xA0000000  # uncached, as the console writes it
    if base is None:
        sys.exit(f"relay: no gN64LinkMailbox in {syms}")
    host = Console("host", ports[0], base, LINK_HOST)
    joins = [Console(f"join{k}", port, base, LINK_JOIN) for k, port in enumerate(ports[1:], 1)]
    consoles = [host] + joins
    for item in filter(None, os.environ.get("RELAY_LATE", "").split(",")):
        name, late = item.split("=")
        for c in consoles:
            if c.name == name:
                c.join_at = time.time() + float(late)
                print(f"relay: {name}: joins {float(late):.0f}s in", flush=True)
    for item in filter(None, os.environ.get("RELAY_POKE", "").split(",")):
        name, spec = item.split("=")
        at, address, data = spec.split(":")
        for c in consoles:
            if c.name == name:
                c.pokes.append((time.time() + float(at), int(address, 16), bytes.fromhex(data)))
    for item in filter(None, os.environ.get("RELAY_SAY", "").split("\n")):
        name, spec = item.split("=", 1)
        at, line = spec.split(":", 1)
        for c in consoles:
            if c.name == name:
                c.lines.append((time.time() + float(at), line))
    counts = {c.name: [0, 0, collections.Counter()] for c in consoles}
    loss = float(os.environ.get("RELAY_LOSS", 0))
    delay = float(os.environ.get("RELAY_DELAY_MS", 0)) / 1000
    jitter = float(os.environ.get("RELAY_JITTER_MS", 0)) / 1000
    rng = random.Random(int(os.environ.get("RELAY_SEED", 1)))
    held, lost = [], 0  # (when due, console, (peer, datagram)); datagrams dropped
    if loss or delay or jitter:
        print(f"relay: losing {loss:.0%}, holding {delay * 1000:.0f} ms, give or take {jitter * 1000:.0f}", flush=True)

    stalls = {}  # name: (from, to), seconds after the start
    for item in filter(None, os.environ.get("RELAY_STALL", "").split(",")):
        name, spec = item.split("=")
        stalls[name] = (float(spec.split(":")[0]), sum(map(float, spec.split(":"))))
        print(f"relay: {name}: nothing to or from it from {stalls[name][0]:.0f} to {stalls[name][1]:.0f} s", flush=True)

    def stalled(name):
        return name in stalls and stalls[name][0] <= time.time() - start < stalls[name][1]

    lock = threading.Lock()  # the routing's: held, lost, rng and counts
    stop = threading.Event()

    def send(console, peer, d):  # with the lock held
        nonlocal lost
        if stalled(console.name) or rng.random() < loss:
            lost += 1
        elif delay or jitter:
            held.append((time.time() + max(0.0, delay + rng.uniform(-jitter, jitter)), console, (peer, d)))
        else:
            arrive(console, peer, d)

    guests = {k: Guest() for k in range(1, len(joins) + 1)} if os.environ.get("RELAY_PASS") != "0" else None

    def arrive(console, peer, d):  # with the lock held
        if console is host and guests and peer in guests:
            to, kept = passed_on(guests, peer, d)
            for i in to:
                if not joins[i - 1].vanished:
                    send(joins[i - 1], 0, d)
            if kept is None:
                return
            d = kept
        console.to_console.append((peer, d))

    def serve(k, src):
        """A console's exchanges, its datagrams routed to the others: its thread's, its debugger connection only
        this thread's."""
        while not stop.is_set() and not src.closed:
            was_there = not src.vanished
            try:
                for poke in [p for p in src.pokes if p[0] <= time.time()]:
                    src.gdb.write(poke[1], poke[2])
                    src.pokes.remove(poke)
                    print(f"relay: {now_s(start)} {src.name}: wrote {poke[2].hex()} at {poke[1]:08x}", flush=True)
                for at, line in [said for said in src.lines if said[0] <= time.time()]:
                    src.to_console.append((PEER_COMPUTER, bytes([LINK_CHAT]) + line.encode()))
                    src.lines.remove((at, line))
                    print(f"relay: {now_s(start)} {src.name}: its player types: {line}", flush=True)
                sent = src.exchange()
                src.gdb.wait(0.002)
            except (OSError, ConnectionError) as e:  # its Ares closed: gone, its peers told as a vanish's
                print(f"relay: {now_s(start)} {src.name}: {e}", flush=True)
                src.closed = src.vanished = True
                sent = []
            with lock:
                if was_there and src.vanished:  # each side's computer tells it its peers are gone
                    gone = lambda peer: (PEER_COMPUTER, bytes([LINK_PEER_GONE, peer]))
                    if src is host:
                        for j in joins:
                            j.to_console.append(gone(0))
                            host.to_console.append(gone(joins.index(j) + 1))
                    else:
                        host.to_console.append(gone(k))
                        src.to_console.append(gone(0))
                for peer, d in sent if not src.vanished and not stalled(src.name) else []:
                    peers = [peer]
                    if src is host and peer == PEER_MANY:  # each of the peers it names gets the datagram
                        peers, d = list(d[1:1 + d[0]]), d[1 + d[0]:]
                    if not hash_ok(d):
                        print(f"relay: {now_s(start)} {src.name}: bad hash, {len(d)} bytes to peer {peer}: "
                              f"{d[:16].hex()}", flush=True)
                    if src is host:  # to the peer it names; the host is the others' peer 0
                        for peer in peers:
                            if 1 <= peer <= len(joins) and not joins[peer - 1].vanished:
                                send(joins[peer - 1], 0, d)
                    elif not host.vanished:  # to the host, as from this console's peer number
                        send(host, k, d)
                    c = counts[src.name]
                    c[0] += 1
                    c[1] += len(d)
                    c[2][d[0] if d else -1] += 1

    start = last = time.time()
    for k, c in enumerate(consoles):
        threading.Thread(target=serve, args=(k, c), daemon=True).start()
    while time.time() - start < seconds and not all(c.closed for c in consoles):
        now = time.time()
        with lock:
            due = [h for h in held if h[0] <= now]
            held = [h for h in held if h[0] > now]
            for _, console, item in sorted(due, key=lambda h: h[0]):
                if not console.vanished:
                    arrive(console, *item)
            if now - last >= 1:
                if lost:
                    print(f"relay: {now - start:6.1f}s {lost} datagrams lost", flush=True)
                    lost = 0
                for name, (n, b, types) in counts.items():
                    if n:
                        kinds = " ".join(f"{t}:{k}" for t, k in sorted(types.items()))
                        print(f"relay: {now - start:6.1f}s {name} sent {n} ({b} bytes): {kinds}", flush=True)
                counts = {c.name: [0, 0, collections.Counter()] for c in consoles}
                last = now
        time.sleep(0.002)
    stop.set()


main()
