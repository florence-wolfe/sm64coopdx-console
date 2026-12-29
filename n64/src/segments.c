/* The console's asset loading (n64/regions.h): a level script's LOAD_MIO0 decompresses a segment from the
 * ROM into its segment number's region, where the segment was linked. */
#include <ultra64.h>
#include <stdbool.h>
#include <stdio.h>
#include "n64/regions.h"
#include "game/main.h"
#include "game/memory.h"
#include "macros.h"
#include "characters.h"

void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */

/* Each segment number's region, and the next region's start, where it ends. */
static const struct { u32 start, end; } sRegions[32] = {
    [0x02] = { REGION_02, REGION_ZBUFFER },
    [0x03] = { REGION_03, REGION_04 },
    [0x04] = { REGION_04, REGION_05 },
    [0x05] = { REGION_05, REGION_06 },
    [0x06] = { REGION_06, REGION_07 },
    [0x07] = { REGION_07, REGION_08 },
    [0x08] = { REGION_08, REGION_09 },
    [0x09] = { REGION_09, REGION_0A },
    [0x0A] = { REGION_0A, REGION_0B },
    [0x0B] = { REGION_0B, REGION_1A },
    [0x1A] = { REGION_1A, REGION_1B },
    [0x1B] = { REGION_1B, REGIONS_END },
};

/* Where each segment that the level has loaded ends (n64/src/levels.c, which has them 0 as one starts) */
u32 gN64SegmentEnds[32];

/* A sequential reader of the ROM, STREAM_BUFFER bytes a DMA, in two buffers: the next part is read into one
 * while the other is used. */
#define STREAM_BUFFER 0x400
struct RomStream {
    u8 *buffers[2];
    u8 filling; /* the buffer the DMA in flight fills */
    u32 rom;    /* where the next DMA reads from */
    u8 *p, *end;
    OSIoMesg io;
    OSMesgQueue queue;
    OSMesg mesg;
};

static void stream_dma(struct RomStream *s) {
    u8 *buffer = s->buffers[s->filling];
    osInvalDCache(buffer, STREAM_BUFFER);
    osPiStartDma(&s->io, OS_MESG_PRI_NORMAL, OS_READ, s->rom, buffer, STREAM_BUFFER, &s->queue);
    s->rom += STREAM_BUFFER;
}

/* The next part, once its DMA is done; then the part after it read into the buffer used until now. */
static u8 *stream_next(struct RomStream *s) {
    osRecvMesg(&s->queue, NULL, OS_MESG_BLOCK);
    u8 *buffer = s->buffers[s->filling];
    s->filling ^= 1;
    stream_dma(s);
    s->end = buffer + STREAM_BUFFER;
    return buffer;
}

static void stream_init(struct RomStream *s, u8 (*buffers)[STREAM_BUFFER], u32 rom) {
    s->buffers[0] = buffers[0];
    s->buffers[1] = buffers[1];
    s->filling = 0;
    s->rom = rom & ~15; /* DMA wants an even ROM address */
    osCreateMesgQueue(&s->queue, &s->mesg, 1);
    stream_dma(s);
    s->p = stream_next(s) + (rom & 15);
}

static u32 stream_u32(struct RomStream *s) { /* (each stream but the literals' is of words or halves, from a multiple of 4) */
    if (s->p == s->end) { s->p = stream_next(s); }
    u32 v = *(const u32 *) s->p;
    s->p += 4;
    return v;
}

/* What a region has: a level often has some of the last one's segments, and always the common objects' (163 KB of some 550), which
 * stay as they are if nothing has written over them since, as their sums say: of the words, and of those sums. */
static struct Kept { const u8 *src; u32 size, sums[2]; } sKept[32];

static const u8 *sum_up(const u8 *from, const u8 *to, u32 *sums) {
    u32 a = sums[0], b = sums[1];
    for (; to - from >= 16; from += 16) {
        const u32 *w = (const u32 *) from;
        b += a += w[0];
        b += a += w[1];
        b += a += w[2];
        b += a += w[3];
    }
    sums[0] = a;
    sums[1] = b;
    return from;
}
static void sum_rest(const u8 *from, const u8 *to, u32 *sums) {
    for (from = sum_up(from, to, sums); from < to; from++) { sums[1] += sums[0] += *from; }
}
/* whether that's what the level there loaded into a segment's region (a pack's level may have its own data in the level's) */
bool n64_segment_is(s32 segment, const u8 *src) {
    return sKept[segment].src == src && (gN64PackLevel == NULL || gN64PackLevel->segments >> segment & 1);
}
static bool kept(s32 segment, const u8 *src) {
    const struct Kept *k = &sKept[segment];
    if (k->src != src) { return false; }
    u32 sums[2] = { 0, 0 };
    const u8 *start = (const u8 *) sRegions[segment].start;
    sum_rest(start, start + k->size, sums);
    return sums[0] == k->sums[0] && sums[1] == k->sums[1];
}

/* four bytes at any address */
struct Four { u32 is; } __attribute__((packed));
#define COPY4(to, from) (((struct Four *) (to))->is = ((const struct Four *) (from))->is)
#define STEPS_MOST (32 * 18) /* what a word of steps can write */

/* MIO0 straight from the ROM into the region: its three parts (a bit a step, literal or copy; the
 * copies' lengths and distances; the literal bytes) are each read in order, so each is a stream. Vanilla
 * reads the whole segment into memory first, a buffer as big as it (229 KB for the castle's level data)
 * that the heap, split by what lives across levels, can't always find. The copies' and literals' places
 * are kept in registers, a level's load being mostly this loop: 32 steps at a time with no look at where each
 * part ends, where it's far enough; and a copy by four bytes, up to 3 more than it's long, which the next steps write
 * over (most of a segment's copies are of 6 to 9, from farther than 4 back). */
void load_segment_decompress(s32 segment, u8 *srcStart, UNUSED u8 *srcEnd) {
    static u8 sBuffers[3][2][STREAM_BUFFER] __attribute__((aligned(16)));
    if (segment < 0 || segment >= 32 || sRegions[segment].start == 0) {
        n64_fatal("load_segment_decompress: no region for segment", segment, (u32) srcStart);
    }
    u8 *start = (u8 *) sRegions[segment].start;
    if (kept(segment, srcStart)) {
        gN64SegmentEnds[segment] = (u32) start + sKept[segment].size;
#ifdef N64_AUTOPLAY
        printf("segment %x: rom %08x, %u bytes, there still\n", segment, (u32) srcStart, sKept[segment].size);
#endif
        return;
    }
    sKept[segment].src = NULL;
    struct RomStream steps, copies, literals;
    stream_init(&steps, sBuffers[0], (u32) srcStart);
    u32 magic = stream_u32(&steps), size = stream_u32(&steps);
    u32 copiesOffset = stream_u32(&steps), literalsOffset = stream_u32(&steps);
    if (magic != 0x4D494F30) { /* "MIO0" */
        n64_fatal("load_segment_decompress: not MIO0", segment, (u32) srcStart);
    }
    if (sRegions[segment].start + size > sRegions[segment].end) {
        n64_fatal("load_segment_decompress: segment bigger than its region", segment, size);
    }
    gN64SegmentEnds[segment] = sRegions[segment].start + size;
    stream_init(&copies, sBuffers[1], (u32) srcStart + copiesOffset);
    stream_init(&literals, sBuffers[2], (u32) srcStart + literalsOffset);
    u8 *out = start, *end = out + size;
    const u8 *copy = copies.p, *copyEnd = copies.end, *literal = literals.p, *literalEnd = literals.end;
    const u8 *summed = start;
    u32 sums[2] = { 0, 0 };
    while (out < end) {
        u32 bits = stream_u32(&steps);
        if (end - out > STEPS_MOST + 4 && literalEnd - literal >= 32 && copyEnd - copy >= 64) {
            for (s32 step = 32; step != 0; step--, bits <<= 1) {
                if ((s32) bits < 0) {
                    *out++ = *literal++;
                    continue;
                }
                u32 what = *(const u16 *) copy, distance = (what & 0xFFF) + 1, length = (what >> 12) + 3;
                copy += 2;
                const u8 *from = out - distance;
                u8 *to = out;
                out += length;
                if (distance >= 4) {
                    do {
                        COPY4(to, from);
                        to += 4;
                        from += 4;
                    } while (to < out);
                } else {
                    do { *to++ = *from++; } while (to < out);
                }
            }
        } else {
            for (s32 bit = 0; bit < 32 && out < end; bit++, bits <<= 1) {
                if (bits & 0x80000000) {
                    if (literal == literalEnd) { literal = stream_next(&literals); literalEnd = literals.end; }
                    *out++ = *literal++;
                    continue;
                }
                if (copy == copyEnd) { copy = stream_next(&copies); copyEnd = copies.end; }
                u32 what = *(const u16 *) copy, length = (what >> 12) + 3;
                copy += 2;
                if (length > (u32) (end - out)) { length = end - out; }
                for (const u8 *from = out - (what & 0xFFF) - 1; length != 0; length--) { *out++ = *from++; }
            }
        }
        if (out - summed >= 256) { summed = sum_up(summed, out, sums); } /* (while the cache has it) */
    }
    sum_rest(summed, end, sums);
    sKept[segment] = (struct Kept) { srcStart, size, { sums[0], sums[1] } };
    /* the DMAs read ahead: done before their queues go */
    osRecvMesg(&steps.queue, NULL, OS_MESG_BLOCK);
    osRecvMesg(&copies.queue, NULL, OS_MESG_BLOCK);
    osRecvMesg(&literals.queue, NULL, OS_MESG_BLOCK);
#ifdef N64_AUTOPLAY /* for checking against another MIO0 decoder */
    printf("segment %x: rom %08x, %u bytes, sums %08x %08x\n", segment, (u32) srcStart, size, sums[0], sums[1]);
#endif
}
