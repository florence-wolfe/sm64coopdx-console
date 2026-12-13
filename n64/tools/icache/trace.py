#!/usr/bin/env python3
"""trace.py PORT ELF OUTDIR FRAME...: from Ares's debug server (its GDB server, DebugServer/Enabled), the
code the console ran in the frames given (gGlobalTimer's value, ascending and some seconds apart), each from
the start of the frame before it (what the cache holds as it starts): the addresses of the blocks Ares
stepped through, as 32-bit words in OUTDIR/FRAME.bin. A block is the code up to a jump, a call or a return
(icache.py has what exactly), so every function entered and returned to is there. For trace.sh."""
import array
import socket
import struct
import sys
import time

from icache import Elf

port, elf_path, out = int(sys.argv[1]), sys.argv[2], sys.argv[3]
frames = [int(f) for f in sys.argv[4:]]
symbols = Elf(elf_path).symbols
BEGIN, END, TIMER = symbols["n64_frame_begin"], symbols["display_and_vsync"], symbols["gGlobalTimer"]

sock = socket.create_connection(("localhost", port))
sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
pending = b""
stops = []  # the stops Ares has reported: "S05" at a breakpoint or after a step, and the FPU's "S08"


def send(body):
    sock.sendall(f"${body}#{sum(body.encode()) % 256:02x}".encode())


def packet(timeout):
    global pending
    sock.settimeout(timeout)
    while True:
        s = pending.find(b"$")
        e = pending.find(b"#", s + 1) if s >= 0 else -1
        if e >= 0 and len(pending) >= e + 3:
            body = pending[s + 1:e].decode("latin1")
            pending = pending[e + 3:]
            sock.sendall(b"+")
            return body
        pending += sock.recv(65536)


def cmd(body):
    """A command's reply: the next packet that isn't a stop."""
    send(body)
    while True:
        p = packet(30)
        if p[:1] not in ("S", "T"):
            return p
        stops.append(p)


def go(how):
    """Continues ("c") or steps a block ("s")."""
    stops.clear()
    send(how)


def wait(timeout=30):
    """Waits for Ares to stop."""
    while not stops:
        p = packet(timeout)
        if p[:1] in ("S", "T"):
            stops.append(p)


def pc():
    return int(cmd("p37"), 16) & 0xFFFFFFFF


def timer():
    return struct.unpack(">I", bytes.fromhex(cmd(f"m{TIMER:x},4")))[0]


def to_begin():
    """Runs to the next n64_frame_begin. Ares stays on a breakpoint it is at, so it is stepped off first."""
    while True:
        go("s")
        wait()
        assert cmd(f"Z0,{BEGIN:x},4") == "OK"
        go("c")
        wait(120)
        assert cmd(f"z0,{BEGIN:x},4") == "OK"
        if pc() == BEGIN:  # and not one of the FPU's stops
            return


def capture(path):
    """From n64_frame_begin, where Ares is, to display_and_vsync the second time: a frame, what runs until
    the next one, and that one's logic and drawing."""
    pcs = array.array("I", [BEGIN])
    start, ends = time.time(), 0
    while True:
        go("s")
        wait()  # before the next command: Ares answers one sent with the step before it steps
        p = pc()
        if p == END:
            ends += 1
            if ends == 2:
                break
        pcs.append(p)
        assert len(pcs) < 3000000, "no end of the frame"
    open(path, "wb").write(pcs.tobytes())
    print(f"{path}: {len(pcs)} blocks in {time.time() - start:.0f} s", flush=True)


sock.sendall(b"+")
cmd("qSupported:swbreak+")
go("c")  # Ares halts when a client connects
for frame in frames:
    while True:  # running: the timer read until the frame is near
        time.sleep(0.002)
        t = timer()
        if stops:  # one of the FPU's
            go("c")
        if t >= frame - 40:
            break
    assert t < frame - 2, f"frame {frame} passed ({t})"
    cmd(f"Z0,{BEGIN:x},4")
    wait(120)
    cmd(f"z0,{BEGIN:x},4")
    while pc() != BEGIN:
        to_begin()
    while timer() < frame - 1:
        to_begin()
    assert timer() == frame - 1, (timer(), frame)
    capture(f"{out}/{frame}.bin")
    go("c")
