#!/usr/bin/env python3
"""aresprof.py PORT SYMS LEVEL SAMPLES [OUT]: a sampling profiler from outside, for any ROM (vanilla's too):
stops Ares (its GDB server, DebugServer/Enabled) every few milliseconds of the host's, reads the CPU's program
counter, and counts the functions it was in, while gCurrLevelNum (from SYMS) is LEVEL. Ares's emulated time
stops with it, so the samples spread over the game's time as it runs. Prints the functions, most first, as
a share of all samples (the idle thread's included, so shares compare between builds at the same frame rate)."""
import bisect
import collections
import socket
import struct
import sys
import time

port, sym_path, level, wanted = int(sys.argv[1]), sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
funcs, data = [], {}
for line in open(sym_path):
    p = line.split()
    if len(p) == 3:
        a = int(p[0], 16) & 0xFFFFFFFF
        if p[1] in "tT":
            funcs.append((a, p[2]))
        data[p[2]] = a
funcs.sort()
keys = [a for a, _ in funcs]

sock = socket.create_connection(("::1", port), timeout=30)
pending = b""


def send(body):
    sock.sendall(f"${body}#{sum(body.encode()) % 256:02x}".encode())


def reply():
    global pending
    while True:
        s = pending.find(b"$")
        e = pending.find(b"#", s)
        if s >= 0 and e >= 0 and len(pending) >= e + 3:
            body = pending[s + 1:e].decode()
            pending = pending[e + 3:]
            sock.sendall(b"+")
            return body
        pending += sock.recv(65536)


def stop():
    sock.sendall(b"\x03")
    while reply()[:1] not in ("S", "T"):
        pass


sock.sendall(b"+")
send("qSupported:swbreak+")
reply()
counts, total = collections.Counter(), 0
level_addr = data["gCurrLevelNum"]
while total < wanted:
    try:
        stop()
    except OSError:  # Ares gone: what was sampled
        break
    send(f"m{level_addr:x},2")
    lv = struct.unpack(">h", bytes.fromhex(reply()))[0]
    if lv == level:
        send("g")  # all registers, 64 bits each: the program counter is the 38th (Ares's p numbers differ)
        pc = int(reply()[37 * 16:38 * 16], 16) & 0xFFFFFFFF
        i = bisect.bisect_right(keys, pc) - 1
        counts[funcs[i][1] if i >= 0 and pc - keys[i] < 0x10000 else f"{pc:08x}"] += 1
        total += 1
    send("c")
    time.sleep(0.004)
out = open(sys.argv[5], "w") if len(sys.argv) > 5 else sys.stdout
print(f"{total} samples in level {level}", file=out)
for f, c in counts.most_common(60):
    print(f"{100 * c / total:6.2f}% {c:6d} {f}", file=out)
