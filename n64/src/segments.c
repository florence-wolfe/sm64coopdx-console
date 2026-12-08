/* The console's asset loading (n64/regions.h): a level script's LOAD_MIO0 decompresses a segment from the
 * ROM into its segment number's region, where the segment was linked. */
#include <ultra64.h>
#include <stdlib.h>
#include "n64/regions.h"
#include "game/main.h"
#include "game/memory.h"
#include "macros.h"

#define ALIGN16(x) (((x) + 15) & ~15)

void decompress(void *mio0, void *dest); /* n64/asm/decompress.s */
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

/* vanilla's dma_read: from the ROM, in 4 KB blocks */
static void dma_read(u8 *dest, u8 *srcStart, u8 *srcEnd) {
    u32 size = ALIGN16(srcEnd - srcStart);
    osInvalDCache(dest, size);
    while (size != 0) {
        u32 copySize = size >= 0x1000 ? 0x1000 : size;
        osPiStartDma(&gDmaIoMesg, OS_MESG_PRI_NORMAL, OS_READ, (uintptr_t) srcStart, dest, copySize,
                     &gDmaMesgQueue);
        osRecvMesg(&gDmaMesgQueue, NULL, OS_MESG_BLOCK);
        dest += copySize;
        srcStart += copySize;
        size -= copySize;
    }
}

void load_segment_decompress(s32 segment, u8 *srcStart, u8 *srcEnd) {
    if (segment < 0 || segment >= 32 || sRegions[segment].start == 0) {
        n64_fatal("load_segment_decompress: no region for segment", segment, (u32) srcStart);
    }
    u32 compressedSize = ALIGN16(srcEnd - srcStart);
    u8 *compressed = malloc(compressedSize);
    if (compressed == NULL) {
        n64_fatal("load_segment_decompress: no memory for the compressed segment", segment, compressedSize);
    }
    dma_read(compressed, srcStart, srcEnd);
    u32 size = *(u32 *) (compressed + 4); /* MIO0's header: "MIO0", then the decompressed size */
    if (sRegions[segment].start + size > sRegions[segment].end) {
        n64_fatal("load_segment_decompress: segment bigger than its region", segment, size);
    }
    decompress(compressed, (void *) sRegions[segment].start);
    free(compressed);
}
