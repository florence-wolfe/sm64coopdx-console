/* Code and data paged in from the cartridge as they're run or read, as GoldenEye's were (Mario's animations, the
 * Mario head's code and data, n64/sm64.ld): linked at a window of addresses no RAM has (N64_PAGED_BASE), which the
 * CPU's TLB maps, read-only, each 4 KB page of it copied from the cartridge into a frame of RAM when it's first run
 * or read (n64/asm/paging.s: a TLB miss there, or its entry's other page not yet valid), a TLB entry
 * (two pages, each its frame) taken from the one filled longest ago when it has none. The copy waits for the PI's DMA
 * going on (the audio's, the link's: libultra's PI manager's), then is done by polling, interrupts off, and its
 * interrupt is cleared but for a DMA of the manager's that came first, left for it. The caches are written back and
 * invalidated whole first: they're indexed by the address a line was read at, so a frame's lines of the code it had
 * (read at its mapped address) aren't where its own address would find them.
 * Code paged calls the game's with long calls (-mlong-calls): the game's 256 MB of addresses isn't its. */
#include <ultra64.h>
#include <stdbool.h>
#include <stdlib.h>
#include "PR/R4300.h"
#include "PR/rcp.h"
#include "macros.h"
#include "paging.h"

#define PAGE 0x1000
#define PAIR (2 * PAGE)
#define MAX_ENTRIES 32

/* n64/asm/paging.s's: the registers it saves, and the stack the C runs on */
u64 gN64PagingSave[24];
u8 gN64PagingStack[0x400] ALIGNED16;
extern u8 n64_paging_vector[], n64_paging_vector_end[], n64_paging_exception_vector[];

/* Each entry's: its two pages' frames (a pair of RAM, entry i's), the pair it maps (0: none) and its EntryLos */
static u8 *sFrames[MAX_ENTRIES];
static u32 sPairs[MAX_ENTRIES], sLos[MAX_ENTRIES][2];
static u32 sEntries, sNext, sRom, sSize;
u32 gN64PagingFaults, gN64PagingCycles, gN64PagingMostCycles;

/* TLB entry `index`: `hi` (its pair's virtual address and ASID 0) to `lo0` and `lo1` (4 KB pages: PageMask 0) */
static void tlb_write(u32 index, u32 hi, u32 lo0, u32 lo1) {
    __asm__ volatile("mtc0 %0, $0\n\tmtc0 %1, $10\n\tmtc0 %2, $2\n\tmtc0 %3, $3\n\tmtc0 $zero, $5\n\tnop\n\tnop\n\t"
                     "tlbwi\n\tnop\n\tnop" : : "r"(index), "r"(hi), "r"(lo0), "r"(lo1));
}

/* A page's EntryLo: its frame, cacheable (3), read-only (not D), valid, global; a page not there, global only (an
 * entry's G is both its pages') */
#define LO_NONE 1
static u32 entry_lo(u32 physical) {
    return (physical >> 12) << 6 | 3 << 3 | 1 << 1 | LO_NONE;
}

void n64_paging_init(u32 rom, u32 size, u32 entries) {
    sRom = rom;
    sSize = MIN(size, N64_PAGED_SIZE);
    sEntries = MIN(entries, MAX_ENTRIES);
    u8 *pool = malloc((sEntries + 1) * PAIR);
    for (u32 i = 0; i < sEntries; i++) { sFrames[i] = (u8 *) (((u32) pool + PAIR - 1) & ~(PAIR - 1)) + i * PAIR; }
    /* every entry unmatched (kseg0's addresses, which the TLB never translates), mapping nothing */
    for (u32 i = 0; i < MAX_ENTRIES; i++) {
        tlb_write(i, K0BASE + i * PAIR, 0, 0);
        sPairs[i] = 0;
    }
    sNext = 0;
    /* the TLB miss's vector, and the other exceptions' (an entry's page not yet valid is one), first ours */
    u32 vector = n64_paging_vector_end - n64_paging_vector;
    bcopy(n64_paging_vector, (void *) UT_VEC, vector);
    bcopy(n64_paging_exception_vector, (void *) E_VEC, vector);
    osWritebackDCache((void *) UT_VEC, E_VEC + vector - UT_VEC);
    osInvalICache((void *) UT_VEC, E_VEC + vector - UT_VEC);
}

/* n64/asm/paging.s's: the page with `address` copied in and mapped, into its pair's entry (one taken if it has none:
 * a miss); FALSE if it's past the code paged */
s32 n64_paging_refill(u32 address) {
    u32 start = osGetCount(), offset = (address - N64_PAGED_BASE) & ~(PAGE - 1), pair = offset & ~(PAIR - 1);
    if (sEntries == 0 || offset >= sSize) { return FALSE; }
    u32 index = 0;
    while (index < sEntries && sPairs[index] != N64_PAGED_BASE + pair) { index++; }
    if (index == sEntries) { /* a miss: the entry filled longest ago, both its pages gone */
        index = sNext;
        sNext = (sNext + 1) % sEntries;
        sPairs[index] = N64_PAGED_BASE + pair;
        sLos[index][0] = sLos[index][1] = LO_NONE;
    }
    u32 half = (offset - pair) / PAGE, frame = K0_TO_PHYS(sFrames[index]) + half * PAGE;
    u32 length = MIN(PAGE, sSize - offset);
    osWritebackDCacheAll();
    while (IO_READ(PI_STATUS_REG) & (PI_STATUS_DMA_BUSY | PI_STATUS_IO_BUSY)) {}
    bool theirs = IO_READ(MI_INTR_REG) & MI_INTR_PI;
    IO_WRITE(PI_DRAM_ADDR_REG, frame);
    IO_WRITE(PI_CART_ADDR_REG, 0x10000000 + sRom + offset);
    IO_WRITE(PI_WR_LEN_REG, ((length + 1) & ~1) - 1);
    while (IO_READ(PI_STATUS_REG) & PI_STATUS_DMA_BUSY) {}
    if (!theirs) { IO_WRITE(PI_STATUS_REG, PI_STATUS_CLR_INTR); }
    osInvalICache((void *) K0BASE, ICACHE_SIZE);
    sLos[index][half] = entry_lo(frame);
    tlb_write(index, N64_PAGED_BASE + pair, sLos[index][0], sLos[index][1]);
    u32 cycles = osGetCount() - start;
    gN64PagingFaults++;
    gN64PagingCycles += cycles;
    gN64PagingMostCycles = MAX(gN64PagingMostCycles, cycles);
    return TRUE;
}
