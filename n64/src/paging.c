/* Code paged in from the cartridge as it's run, as GoldenEye's was: linked at a window of addresses no RAM has
 * (N64_PAGED_BASE), which the CPU's TLB maps, each 8 KB of it (a TLB entry's two 4 KB pages) copied from the cartridge
 * into one of a few frames of RAM when it's first run (a TLB miss there, n64/asm/paging.s), the frame filled longest
 * ago given to the next. The copy waits for the PI's DMA going on (the audio's, the link's: libultra's PI manager's),
 * then is done by polling, interrupts off, and its interrupt is cleared but for a DMA of the manager's that came first,
 * left for it. The caches are written back and invalidated whole first: they're indexed by the address a line was read
 * at, so a frame's lines of the code it had (read at its mapped address) aren't where its own address would find them.
 * Code paged calls the game's with long calls (-mlong-calls): the game's 256 MB of addresses isn't its. */
#include <ultra64.h>
#include <stdbool.h>
#include <stdlib.h>
#include "PR/R4300.h"
#include "PR/rcp.h"
#include "macros.h"
#include "paging.h"

#define PAIR 0x2000
#define MAX_FRAMES 32

/* n64/asm/paging.s's: the registers it saves, and the stack the C runs on */
u64 gN64PagingSave[24];
u8 gN64PagingStack[0x400] ALIGNED16;
extern u8 n64_paging_vector[], n64_paging_vector_end[];

static u8 *sFrames[MAX_FRAMES];
static u32 sFrameCount, sNext, sRom, sSize;
u32 gN64PagingFaults, gN64PagingCycles, gN64PagingMostCycles;

/* TLB entry `index`: `hi` (its pair's virtual address and ASID 0) to `lo0` and `lo1` (4 KB pages: PageMask 0) */
static void tlb_write(u32 index, u32 hi, u32 lo0, u32 lo1) {
    __asm__ volatile("mtc0 %0, $0\n\tmtc0 %1, $10\n\tmtc0 %2, $2\n\tmtc0 %3, $3\n\tmtc0 $zero, $5\n\tnop\n\tnop\n\t"
                     "tlbwi\n\tnop\n\tnop" : : "r"(index), "r"(hi), "r"(lo0), "r"(lo1));
}

/* A page's EntryLo: its frame, cacheable (3), read-only (not D), valid, global */
static u32 entry_lo(u32 physical) {
    return (physical >> 12) << 6 | 3 << 3 | 1 << 1 | 1;
}

void n64_paging_init(u32 rom, u32 size, u32 frames) {
    sRom = rom;
    sSize = MIN(size, N64_PAGED_SIZE);
    sFrameCount = MIN(frames, MAX_FRAMES);
    u8 *pool = malloc((sFrameCount + 1) * PAIR);
    for (u32 i = 0; i < sFrameCount; i++) { sFrames[i] = (u8 *) (((u32) pool + PAIR - 1) & ~(PAIR - 1)) + i * PAIR; }
    /* every entry unmatched: kseg0's addresses, which the TLB never translates */
    for (u32 i = 0; i < MAX_FRAMES; i++) { tlb_write(i, K0BASE + i * PAIR, 0, 0); }
    u32 vector = n64_paging_vector_end - n64_paging_vector;
    bcopy(n64_paging_vector, (void *) UT_VEC, vector);
    osWritebackDCache((void *) UT_VEC, vector);
    osInvalICache((void *) UT_VEC, vector);
}

/* n64/asm/paging.s's: the page pair with `address` copied in and mapped; FALSE if it's past the code paged */
s32 n64_paging_refill(u32 address) {
    u32 start = osGetCount(), offset = (address - N64_PAGED_BASE) & ~(PAIR - 1);
    if (sFrameCount == 0 || offset >= sSize) { return FALSE; }
    u32 index = sNext;
    sNext = (sNext + 1) % sFrameCount;
    u32 frame = K0_TO_PHYS(sFrames[index]), length = MIN(PAIR, sSize - offset);
    osWritebackDCacheAll();
    while (IO_READ(PI_STATUS_REG) & (PI_STATUS_DMA_BUSY | PI_STATUS_IO_BUSY)) {}
    bool theirs = IO_READ(MI_INTR_REG) & MI_INTR_PI;
    IO_WRITE(PI_DRAM_ADDR_REG, frame);
    IO_WRITE(PI_CART_ADDR_REG, 0x10000000 + sRom + offset);
    IO_WRITE(PI_WR_LEN_REG, ((length + 1) & ~1) - 1);
    while (IO_READ(PI_STATUS_REG) & PI_STATUS_DMA_BUSY) {}
    if (!theirs) { IO_WRITE(PI_STATUS_REG, PI_STATUS_CLR_INTR); }
    osInvalICache((void *) K0BASE, ICACHE_SIZE);
    tlb_write(index, N64_PAGED_BASE + offset, entry_lo(frame), entry_lo(frame + PAIR / 2));
    u32 cycles = osGetCount() - start;
    gN64PagingFaults++;
    gN64PagingCycles += cycles;
    gN64PagingMostCycles = MAX(gN64PagingMostCycles, cycles);
    return TRUE;
}
