/* Code and data paged in from the cartridge as they're run or read, as GoldenEye's were (Mario's animations, the
 * Mario head's code and data, n64/sm64.ld): linked at a window of addresses no RAM has (N64_PAGED_BASE), which the
 * CPU's TLB maps, read-only, each 4 KB page of it copied from the cartridge into a frame of RAM when it's first run
 * or read (n64/asm/paging.s: a TLB miss there, or its entry's other page not yet valid), a TLB entry
 * (two pages, each its frame) taken from any when it has none (by the CPU's counter: from the one filled longest ago,
 * what's drawn each frame being a pair bigger than they hold had every page of it copied again each frame, 840 a second
 * on the title screen, where any has a few). The copy waits for the PI's DMA
 * going on (the audio's, the link's: libultra's PI manager's), then is done by polling, interrupts off, and its
 * interrupt is cleared but for a DMA of the manager's that came first, left for it. The caches are written back and
 * invalidated whole first: they're indexed by the address a line was read at, so a frame's lines of the code it had
 * (read at its mapped address) aren't where its own address would find them.
 * What's paged is in areas: the game's own, then each compiled Lua mod's (n64/src/characters.c), whose pages' addresses
 * are made right in their frames, written past the data cache, as what reads them reads them at another address.
 * Code paged calls the game's with long calls (-mlong-calls): the game's 256 MB of addresses isn't its. */
#include <ultra64.h>
#include <stdbool.h>
#include <stdlib.h>
#include "PR/R4300.h"
#include "PR/rcp.h"
#include "macros.h"
#include "paging.h"
#ifdef N64_PAGES
#include <stdio.h>
u32 __osDisableInt(void); /* n64/lib/src */
void __osRestoreInt(u32);
#endif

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
static u32 sEntries;
/* What's paged: its offset in the window and size, its place in the cartridge, its addresses to make right (NULL: none) */
#define MAX_AREAS 8
static struct { u32 at, size, rom; const u16 *fixes; } sAreas[MAX_AREAS];
static u32 sAreaCount;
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
    sAreas[0].at = 0;
    sAreas[0].size = MIN(size, N64_PAGED_SIZE);
    sAreas[0].rom = rom;
    sAreas[0].fixes = NULL;
    sAreaCount = 1;
    sEntries = MIN(entries, MAX_ENTRIES);
    u8 *pool = malloc((sEntries + 1) * PAIR);
    for (u32 i = 0; i < sEntries; i++) { sFrames[i] = (u8 *) (((u32) pool + PAIR - 1) & ~(PAIR - 1)) + i * PAIR; }
    /* every entry unmatched (kseg0's addresses, which the TLB never translates), mapping nothing */
    for (u32 i = 0; i < MAX_ENTRIES; i++) {
        tlb_write(i, K0BASE + i * PAIR, 0, 0);
        sPairs[i] = 0;
    }
    /* the TLB miss's vector, and the other exceptions' (an entry's page not yet valid is one), first ours */
    u32 vector = n64_paging_vector_end - n64_paging_vector;
    bcopy(n64_paging_vector, (void *) UT_VEC, vector);
    bcopy(n64_paging_exception_vector, (void *) E_VEC, vector);
    osWritebackDCache((void *) UT_VEC, E_VEC + vector - UT_VEC);
    osInvalICache((void *) UT_VEC, E_VEC + vector - UT_VEC);
}

u32 n64_paging_add(u32 rom, u32 size, const u16 *fixes) {
    if (sAreaCount == 0 || sAreaCount == MAX_AREAS) { return 0; }
    u32 at = (sAreas[sAreaCount - 1].at + sAreas[sAreaCount - 1].size + 0xFFFF) & ~0xFFFF;
    if (at >= N64_PAGED_SIZE || size > N64_PAGED_SIZE - at) { return 0; }
    sAreas[sAreaCount].at = at;
    sAreas[sAreaCount].size = size;
    sAreas[sAreaCount].rom = rom;
    sAreas[sAreaCount].fixes = fixes;
    sAreaCount++; /* (nothing's run or read there before this gives where) */
    return N64_PAGED_BASE + at;
}

#ifdef N64_PAGES /* (n64/Makefile) */
/* The pages used since the frame began, in the order they were: every page is unmapped then, so that each one's first use
 * is a miss (with its copy: such a build is slow) */
static u32 sUsed[N64_PAGED_SIZE / PAGE / 32];
static u16 sOrder[1024];
static u32 sUsedCount;
/* and the functions Lua called: mods' compiled ones and C's (n64/lua's luaV_execute and luaD_call), each once */
static const void *sCalled[1024];
static u32 sCalledCount;

void n64_pages_called(const void *function) {
    for (u32 i = 0; i < sCalledCount; i++) {
        if (sCalled[i] == function) { return; }
    }
    if (sCalledCount < ARRAY_COUNT(sCalled)) { sCalled[sCalledCount++] = function; }
}

void n64_pages_frame(void) {
    if (sCalledCount != 0) { printf("calls: %u:", sCalledCount); }
    for (u32 i = 0; i < sCalledCount; i++) { printf(" %x", (u32) sCalled[i]); }
    if (sCalledCount != 0) { printf("\n"); }
    sCalledCount = 0;
    if (sUsedCount != 0) { printf("pages: %u:", sUsedCount); }
    for (u32 i = 0; i < sUsedCount; i++) { printf(" %x", sOrder[i]); }
    if (sUsedCount != 0) { printf("\n"); }
    u32 mask = __osDisableInt();
    sUsedCount = 0;
    bzero(sUsed, sizeof(sUsed));
    for (u32 i = 0; i < sEntries; i++) {
        tlb_write(i, K0BASE + i * PAIR, 0, 0);
        sPairs[i] = 0;
    }
    __osRestoreInt(mask);
}
#endif

/* n64/asm/paging.s's: the page with `address` copied in and mapped, into its pair's entry (one taken if it has none:
 * a miss); FALSE if it's past the code paged */
s32 n64_paging_refill(u32 address) {
    u32 start = osGetCount(), offset = (address - N64_PAGED_BASE) & ~(PAGE - 1), pair = offset & ~(PAIR - 1);
    u32 area = 0;
    while (area < sAreaCount && offset - sAreas[area].at >= sAreas[area].size) { area++; } /* (before it: past it too) */
    if (sEntries == 0 || area == sAreaCount) { return FALSE; }
    u32 in = offset - sAreas[area].at, index = 0;
#ifdef N64_PAGES
    u32 page = offset / PAGE;
    if (!((sUsed[page / 32] >> page % 32) & 1) && sUsedCount < ARRAY_COUNT(sOrder)) {
        sUsed[page / 32] |= 1u << page % 32;
        sOrder[sUsedCount++] = page;
    }
#endif
    while (index < sEntries && sPairs[index] != N64_PAGED_BASE + pair) { index++; }
    if (index == sEntries) { /* a miss: any entry, both its pages gone */
        index = 0;
        while (index < sEntries && sPairs[index] != 0) { index++; }
        if (index == sEntries) { index = (start >> 4) % sEntries; }
        sPairs[index] = N64_PAGED_BASE + pair;
        sLos[index][0] = sLos[index][1] = LO_NONE;
    }
    u32 half = (offset - pair) / PAGE, frame = K0_TO_PHYS(sFrames[index]) + half * PAGE;
    u32 length = MIN(PAGE, sAreas[area].size - in);
    osWritebackDCacheAll();
    while (IO_READ(PI_STATUS_REG) & (PI_STATUS_DMA_BUSY | PI_STATUS_IO_BUSY)) {}
    bool theirs = IO_READ(MI_INTR_REG) & MI_INTR_PI;
    IO_WRITE(PI_DRAM_ADDR_REG, frame);
    IO_WRITE(PI_CART_ADDR_REG, 0x10000000 + sAreas[area].rom + in);
    IO_WRITE(PI_WR_LEN_REG, ((length + 1) & ~1) - 1);
    while (IO_READ(PI_STATUS_REG) & PI_STATUS_DMA_BUSY) {}
    if (!theirs) { IO_WRITE(PI_STATUS_REG, PI_STATUS_CLR_INTR); }
    const u16 *fixes = sAreas[area].fixes;
    if (fixes != NULL) {
        const u16 *places = fixes + (sAreas[area].size + PAGE - 1) / PAGE + 1;
        for (u32 i = fixes[in / PAGE]; i < fixes[in / PAGE + 1]; i++) {
            *(vu16 *) (PHYS_TO_K1(frame) + places[i]) += (N64_PAGED_BASE + sAreas[area].at) >> 16;
        }
    }
    osInvalICache((void *) K0BASE, ICACHE_SIZE);
    sLos[index][half] = entry_lo(frame);
    tlb_write(index, N64_PAGED_BASE + pair, sLos[index][0], sLos[index][1]);
    u32 cycles = osGetCount() - start;
    gN64PagingFaults++;
    gN64PagingCycles += cycles;
    gN64PagingMostCycles = MAX(gN64PagingMostCycles, cycles);
    return TRUE;
}
