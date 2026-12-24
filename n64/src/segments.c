/* The console's asset loading (n64/regions.h): a level script's LOAD_MIO0 decompresses a segment from the
 * ROM into its segment number's region, where the segment was linked. */
#include <ultra64.h>
#include <stdio.h>
#include "n64/regions.h"
#include "game/main.h"
#include "game/memory.h"
#include "macros.h"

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

static u8 stream_u8(struct RomStream *s) {
    if (s->p == s->end) { s->p = stream_next(s); }
    return *s->p++;
}

static u32 stream_u32(struct RomStream *s) {
    u32 v = stream_u8(s) << 24;
    v |= stream_u8(s) << 16;
    v |= stream_u8(s) << 8;
    return v | stream_u8(s);
}

/* MIO0 straight from the ROM into the region: its three parts (a bit a step, literal or copy; the
 * copies' lengths and distances; the literal bytes) are each read in order, so each is a stream. Vanilla
 * reads the whole segment into memory first, a buffer as big as it (229 KB for the castle's level data)
 * that the heap, split by what lives across levels, can't always find. The copies' and literals' places
 * are kept in registers, a level's load being mostly this loop. */
void load_segment_decompress(s32 segment, u8 *srcStart, UNUSED u8 *srcEnd) {
    static u8 sBuffers[3][2][STREAM_BUFFER] __attribute__((aligned(16)));
    if (segment < 0 || segment >= 32 || sRegions[segment].start == 0) {
        n64_fatal("load_segment_decompress: no region for segment", segment, (u32) srcStart);
    }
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
    u8 *out = (u8 *) sRegions[segment].start, *end = out + size;
    u8 *copy = copies.p, *copyEnd = copies.end, *literal = literals.p, *literalEnd = literals.end;
    while (out < end) {
        u32 bits = stream_u32(&steps);
        for (s32 bit = 0; bit < 32 && out < end; bit++, bits <<= 1) {
            if (bits & 0x80000000) {
                if (literal == literalEnd) { literal = stream_next(&literals); literalEnd = literals.end; }
                *out++ = *literal++;
                continue;
            }
            if (copy == copyEnd) { copy = stream_next(&copies); copyEnd = copies.end; }
            u32 length = *copy++ << 4;
            if (copy == copyEnd) { copy = stream_next(&copies); copyEnd = copies.end; }
            u32 distance = ((length & 0xF0) << 4 | *copy++) + 1;
            length = (length >> 8) + 3;
            if (length > (u32) (end - out)) { length = end - out; }
            for (u8 *from = out - distance; length != 0; length--) { *out++ = *from++; }
        }
    }
    /* the DMAs read ahead: done before their queues go */
    osRecvMesg(&steps.queue, NULL, OS_MESG_BLOCK);
    osRecvMesg(&copies.queue, NULL, OS_MESG_BLOCK);
    osRecvMesg(&literals.queue, NULL, OS_MESG_BLOCK);
#ifdef N64_AUTOPLAY /* for checking against another MIO0 decoder */
    u32 sum = 0;
    for (u8 *p = (u8 *) sRegions[segment].start; p < end; p++) { sum = sum * 31 + *p; }
    printf("segment %x: rom %08x, %u bytes, sum %08x\n", segment, (u32) srcStart, size, sum);
#endif
}
