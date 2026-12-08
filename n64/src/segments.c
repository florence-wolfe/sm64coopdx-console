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
    [0x02] = { REGION_02, REGION_03 },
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

/* A sequential reader of the ROM, STREAM_BUFFER bytes a DMA. */
#define STREAM_BUFFER 0x400
struct RomStream {
    u8 *buffer;
    u32 rom; /* where the next fill reads from */
    u32 pos;
};

static void stream_fill(struct RomStream *s) {
    osInvalDCache(s->buffer, STREAM_BUFFER);
    osPiStartDma(&gDmaIoMesg, OS_MESG_PRI_NORMAL, OS_READ, s->rom, s->buffer, STREAM_BUFFER, &gDmaMesgQueue);
    osRecvMesg(&gDmaMesgQueue, NULL, OS_MESG_BLOCK);
    s->rom += STREAM_BUFFER;
    s->pos = 0;
}

static void stream_init(struct RomStream *s, u8 *buffer, u32 rom) {
    s->buffer = buffer;
    s->rom = rom & ~15; /* DMA wants an even ROM address */
    stream_fill(s);
    s->pos = rom & 15;
}

static inline u8 stream_u8(struct RomStream *s) {
    if (s->pos == STREAM_BUFFER) { stream_fill(s); }
    return s->buffer[s->pos++];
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
 * that the heap, split by what lives across levels, can't always find. */
void load_segment_decompress(s32 segment, u8 *srcStart, UNUSED u8 *srcEnd) {
    static u8 sBuffers[3][STREAM_BUFFER] __attribute__((aligned(16)));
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
    stream_init(&copies, sBuffers[1], (u32) srcStart + copiesOffset);
    stream_init(&literals, sBuffers[2], (u32) srcStart + literalsOffset);
    u8 *out = (u8 *) sRegions[segment].start, *end = out + size;
    u32 bits = 0, bitsLeft = 0;
    while (out < end) {
        if (bitsLeft == 0) {
            bits = stream_u32(&steps);
            bitsLeft = 32;
        }
        if (bits & 0x80000000) {
            *out++ = stream_u8(&literals);
        } else {
            u32 copy = stream_u8(&copies) << 8;
            copy |= stream_u8(&copies);
            u8 *from = out - (copy & 0xFFF) - 1;
            for (u32 n = (copy >> 12) + 3; n != 0 && out < end; n--) {
                *out++ = *from++;
            }
        }
        bits <<= 1;
        bitsLeft--;
    }
#ifdef N64_AUTOPLAY /* for checking against another MIO0 decoder */
    u32 sum = 0;
    for (u8 *p = (u8 *) sRegions[segment].start; p < end; p++) { sum = sum * 31 + *p; }
    printf("segment %x: rom %08x, %u bytes, sum %08x\n", segment, (u32) srcStart, size, sum);
#endif
}
