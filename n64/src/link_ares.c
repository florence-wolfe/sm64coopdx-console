/* The link in Ares: a mailbox in RAM that the relay (n64/tools/relay.py) finds by its symbol and reads and
 * writes through Ares's debugger, as sm64-splitscreen-online's (its src/link_ares.c).
 *
 * Two rings of bytes, each with a free-running head (bytes written) and tail (bytes taken): "out" written
 * here and emptied by the relay, "in" the other way round. A datagram is its length (2 bytes) and its
 * bytes. Each side writes the bytes before the head that publishes them, and reads the head before the
 * bytes. The relay reads and writes RAM, not the CPU's data cache: the counters are read and written
 * uncached, and the rings' bytes written back from the cache after they're written and invalidated in it
 * before they're read. */
#include "link.h"

#define LINK_MAGIC 0x434C4E4B /* "CLNK": written last, so the relay knows the rings are reset */
#define RING 0x4000           /* bytes each way, a power of 2 */

struct LinkMailbox {
    u32 magic;
    u32 role;    /* the relay's: enum LinkRole */
    u32 outHead;
    u32 outTail; /* the relay's */
    u32 inHead;  /* the relay's */
    u32 inTail;
    u32 unused[2];
    u8 out[RING]; /* from a data cache line's start: the counters' lines are never cached */
    u8 in[RING];
};

struct LinkMailbox gN64LinkMailbox __attribute__((aligned(16)));
#define MAILBOX ((volatile struct LinkMailbox *) ((u32) &gN64LinkMailbox | 0xA0000000))

/* fn on the ring's bytes from position start, length of them, in one or two runs (where the ring wraps) */
static void ring_range(u8 *ring, u32 start, u32 length, void (*fn)(void *, s32)) {
    u32 at = start % RING;
    u32 first = length < RING - at ? length : RING - at;
    if (first != 0) { fn(ring + at, first); }
    if (length > first) { fn(ring, length - first); }
}

void link_init(void) {
    osWritebackDCache(&gN64LinkMailbox, sizeof(gN64LinkMailbox)); /* nothing of it in the cache to write later */
    MAILBOX->magic = 0;
    MAILBOX->role = LINK_ROLE_NONE;
    MAILBOX->outHead = MAILBOX->outTail = 0;
    MAILBOX->inHead = MAILBOX->inTail = 0;
    MAILBOX->magic = LINK_MAGIC;
}

enum LinkRole link_role(void) {
    return MAILBOX->role;
}

bool link_send(const u8 *data, u16 length) {
    u32 head = MAILBOX->outHead;
    if (RING - (head - MAILBOX->outTail) < 2u + length) { return false; }
    u8 *out = gN64LinkMailbox.out;
    out[head % RING] = length >> 8;
    out[(head + 1) % RING] = length;
    for (u32 i = 0; i < length; i++) { out[(head + 2 + i) % RING] = data[i]; }
    ring_range(out, head, 2 + length, osWritebackDCache);
    MAILBOX->outHead = head + 2 + length;
    return true;
}

u16 link_recv(u8 *data, u16 max) {
    u32 tail = MAILBOX->inTail;
    u32 waiting = MAILBOX->inHead - tail;
    if (waiting < 2) { return 0; }
    u8 *in = gN64LinkMailbox.in;
    ring_range(in, tail, waiting, osInvalDCache);
    u16 length = in[tail % RING] << 8 | in[(tail + 1) % RING];
    for (u32 i = 0; i < length && i < max; i++) { data[i] = in[(tail + 2 + i) % RING]; }
    MAILBOX->inTail = tail + 2 + length;
    return length;
}
