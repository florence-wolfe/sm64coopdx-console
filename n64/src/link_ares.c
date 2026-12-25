/* The link in Ares: a mailbox in RAM that the relay (n64/tools/relay.py) finds by its symbol and reads and
 * writes through Ares's debugger, as sm64-splitscreen-online's (its src/link_ares.c).
 *
 * Two rings of bytes, each with a free-running head (bytes written) and tail (bytes taken): "out" written
 * here and emptied by the relay, "in" the other way round. A datagram is its length (2 bytes), its peer
 * (n64/src/link.h) and its bytes. Each side writes the bytes before the head that publishes them, and reads
 * the head before the bytes. The relay reads and writes RAM, not the CPU's data cache: the counters are read
 * and written uncached, and the rings' bytes written back from the cache after they're written and
 * invalidated in it before they're read. */
#include <stdio.h>
#include <string.h>
#include "link.h"

#define LINK_MAGIC 0x434C4E4B /* "CLNK": written last, so the relay knows the rings are reset */
#define RING 0x4000           /* bytes each way, a power of 2 */

struct LinkMailbox {
    u32 magic;
    u32 outHead;
    u32 outTail; /* the computer's */
    u32 inHead;  /* the computer's */
    u32 inTail;
    u32 unused[3];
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

static u32 sDropped; /* datagrams the out ring had no room for since the last report: the relay behind */

void link_report(void) {
    if (sDropped != 0) { printf("link: %u datagrams dropped, the ring full\n", sDropped); }
    sDropped = 0;
}

void link_flush(void) {}

void link_init(void) {
    osWritebackDCache(&gN64LinkMailbox, sizeof(gN64LinkMailbox)); /* nothing of it in the cache to write later */
    MAILBOX->magic = 0;
    MAILBOX->outHead = MAILBOX->outTail = 0;
    MAILBOX->inHead = MAILBOX->inTail = 0;
    MAILBOX->magic = LINK_MAGIC;
}

#define FRAME 3 /* a datagram's length and peer */

/* length bytes between the ring at position start and data, in one or two runs (where the ring wraps) */
static void ring_copy(u8 *ring, u32 start, u8 *data, u32 length, bool toRing) {
    u32 at = start % RING;
    u32 first = length < RING - at ? length : RING - at;
    if (toRing) {
        memcpy(ring + at, data, first);
        memcpy(ring, data + first, length - first);
    } else {
        memcpy(data, ring + at, first);
        memcpy(data + first, ring, length - first);
    }
}

bool link_send_two(u8 peer, const u8 *first, u16 firstLength, const u8 *data, u16 length) {
    u32 head = MAILBOX->outHead;
    u16 whole = firstLength + length;
    if (RING - (head - MAILBOX->outTail) < FRAME + whole) {
        sDropped++;
        return false;
    }
    u8 *out = gN64LinkMailbox.out;
    out[head % RING] = whole >> 8;
    out[(head + 1) % RING] = whole;
    out[(head + 2) % RING] = peer;
    ring_copy(out, head + FRAME, (u8 *) first, firstLength, TRUE);
    ring_copy(out, head + FRAME + firstLength, (u8 *) data, length, TRUE);
    ring_range(out, head, FRAME + whole, osWritebackDCache);
    MAILBOX->outHead = head + FRAME + whole;
    return true;
}

bool link_send(u8 peer, const u8 *data, u16 length) {
    return link_send_two(peer, NULL, 0, data, length);
}

u16 link_recv(u8 *peer, u8 *data, u16 max) {
    u32 tail = MAILBOX->inTail;
    u32 waiting = MAILBOX->inHead - tail;
    if (waiting < FRAME) { return 0; }
    u8 *in = gN64LinkMailbox.in;
    ring_range(in, tail, waiting, osInvalDCache);
    u16 length = in[tail % RING] << 8 | in[(tail + 1) % RING];
    *peer = in[(tail + 2) % RING];
    ring_copy(in, tail + FRAME, data, length < max ? length : max, FALSE);
    MAILBOX->inTail = tail + FRAME + length;
    return length;
}
