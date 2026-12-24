#!/usr/bin/env python3
"""packets.py RECORD PLAYERS FRAMES OUT: what a linked console was given (n64/tools/relay.py's RELAY_RECORD), its last FRAMES
frames', cut into frames for n64sim's PACKETS: a frame's is up to when each of the other players' own packet has come."""
import struct
import sys

PLAYER = 1  # src/pc/network/packets/packet.h's PACKET_PLAYER

record, others, frames, out = open(sys.argv[1], "rb").read(), int(sys.argv[2]) - 1, int(sys.argv[3]), sys.argv[4]
lots, lot, came, at, kinds = [], b"", 0, 0, {}
while at + 3 <= len(record):
    size = 3 + (record[at] << 8 | record[at + 1])
    datagram, at = record[at:at + size], at + size
    if datagram[2] == 0xFE:  # the computer's own
        continue
    lot += datagram
    came += datagram[3] == PLAYER
    if came == others:
        lots.append(lot)
        lot, came = b"", 0
lots = lots[-frames:]
with open(out, "wb") as f:
    f.write(b"".join(struct.pack(">I", len(lot)) + lot for lot in lots))
for lot in lots:
    at = 0
    while at < len(lot):
        kinds.setdefault(lot[at + 3], []).append(lot[at] << 8 | lot[at + 1])
        at += 3 + (lot[at] << 8 | lot[at + 1])
print(f"{out}: {len(lots)} frames, {sum(map(len, lots)) / max(1, len(lots)):.0f} bytes each;",
      ", ".join(f"{len(k) / len(lots):.1f} of kind {kind} ({sum(k) // len(k)} bytes)" for kind, k in sorted(kinds.items())))
