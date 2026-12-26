/* Code and data paged in from the cartridge as they're run or read, as GoldenEye's were (Mario's animations, the
 * Mario head's code and data, n64/sm64.ld): linked at a window of addresses no RAM has (N64_PAGED_BASE), which the
 * CPU's TLB maps, read-only, each 4 KB page of it copied from the cartridge into a frame of RAM when it's first run
 * or read (n64/asm/paging.s: a TLB miss there, or its entry's other page not yet valid). A TLB entry maps two pages, side
 * by side in the window, each to a frame of its own or none, and the TLB has 32: one more takes any's place (by the CPU's
 * counter: from the one filled longest ago, what's drawn each frame being 8 KB more than they hold had every page of it
 * copied again each frame, 840 a second on the title screen, where any has a few). A page whose entry's gone is still in
 * its frame, and is mapped again as it is, some microseconds and not a copy's 860, until another page takes the frame: the
 * next of those not mapped, or if all are any. The copy waits
 * for the PI's DMA going on (the audio's, the link's: libultra's PI manager's), then is done by polling, interrupts off,
 * and its interrupt is cleared but for a DMA of the manager's that came first, left for it. The caches' lines the
 * frame's page before was read through are invalidated first: they're indexed by the address a line was read at, the
 * page's in the window, and known by the frame's.
 * What's paged is in areas: the game's own, then each compiled Lua mod's (n64/src/characters.c), whose pages' addresses
 * are made right in their frames, written past the data cache, as what reads them reads them at another address.
 * Code paged calls the game's with long calls (-mlong-calls): the game's 256 MB of addresses isn't its. */
#include <ultra64.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "PR/R4300.h"
#include "PR/rcp.h"
#include "macros.h"
#include "paging.h"
#ifdef N64_PAGES
#include <stdio.h>
#endif
u32 __osDisableInt(void); /* n64/lib/src */
void __osRestoreInt(u32);

#define PAGE 0x1000
#define PAIR (2 * PAGE)
#define ENTRIES 32 /* the TLB's */
#define MAX_FRAMES 64

/* n64/asm/paging.s's: the registers it saves, and the stack the C runs on */
u64 gN64PagingSave[24];
u8 gN64PagingStack[0x400] ALIGNED16;
extern u8 n64_paging_vector[], n64_paging_vector_end[], n64_paging_exception_vector[];

/* Each entry's: the pair of pages it maps (0: none) and its EntryLos */
static u32 sPairs[ENTRIES], sLos[ENTRIES][2];
/* The frames, side by side; each one's page (its address in the window; 0: none yet), and the entry that maps it (or
 * NONE: `page` is what it had) */
#define NONE 0xFF
static u8 *sFrames;
static struct { u32 page; u8 entry; } sHas[MAX_FRAMES];
static u32 sFrameCount, sLast; /* the last filled */
static u8 sFrameOf[N64_PAGED_SIZE / PAGE]; /* the one each page of the window is in (or NONE) */
/* What's paged: its offset in the window and size, its place in the cartridge, its addresses to make right (NULL: none):
 * each page's first among the places after those, then these, in their pages, each an address's high half, or odd: the byte
 * after a jump's word (netplay/app/src/convert/code.rs's Paged) */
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

/* entry `i` as its EntryLos are now: with none, unmatched (kseg0's addresses, which the TLB never translates) */
static void entry_set(u32 i) {
    if (sLos[i][0] == LO_NONE && sLos[i][1] == LO_NONE) { sPairs[i] = 0; }
    tlb_write(i, sPairs[i] != 0 ? sPairs[i] : K0BASE + i * PAIR, sLos[i][0], sLos[i][1]);
}

/* frame `i` no page's */
static void unmap(u32 i) {
    u32 entry = sHas[i].entry;
    if (entry == NONE) { return; }
    sHas[i].entry = NONE;
    sLos[entry][sHas[i].page / PAGE % 2] = LO_NONE;
    entry_set(entry);
}

/* frame `to`'s page mapped, by entry `index` for the pair it's in (its other page's frame may have been the one taken) */
static void map(u32 to, u32 index, u32 pair, u32 page) {
    sHas[to].entry = index;
    sPairs[index] = N64_PAGED_BASE + pair;
    sLos[index][page % 2] = entry_lo(K0_TO_PHYS(sFrames + to * PAGE));
    entry_set(index);
}

void n64_paging_init(u32 rom, u32 size, u32 frames) {
    sAreas[0].at = 0;
    sAreas[0].size = MIN(size, N64_PAGED_SIZE);
    sAreas[0].rom = rom;
    sAreas[0].fixes = NULL;
    sAreaCount = 1;
    sFrameCount = MIN(frames, MAX_FRAMES);
    sFrames = (u8 *) (((u32) malloc((sFrameCount + 1) * PAGE) + PAGE - 1) & ~(PAGE - 1));
    osWritebackDCacheAll(); /* (nothing of the heap's from before is written over them) */
    for (u32 i = 0; i < MAX_FRAMES; i++) { sHas[i].page = 0, sHas[i].entry = NONE; }
    memset(sFrameOf, NONE, sizeof(sFrameOf));
    for (u32 i = 0; i < ENTRIES; i++) {
        sLos[i][0] = sLos[i][1] = LO_NONE;
        entry_set(i);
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
static u32 sFirst[1024]; /* and the instruction that did (the page's own, if it was run) */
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
    for (u32 i = 0; i < sUsedCount; i++) { printf(" %x/%x", sOrder[i], sFirst[i]); }
    if (sUsedCount != 0) { printf("\n"); }
    u32 mask = __osDisableInt();
    sUsedCount = 0;
    bzero(sUsed, sizeof(sUsed));
    for (u32 i = 0; i < sFrameCount; i++) { unmap(i); }
    __osRestoreInt(mask);
}
#endif

/* The caches' lines that a page of the window at `page` was read through (none of it written: it's read-only), whosever
 * they are now: the data's are 16 bytes, written back if they've been written, the instructions' 32 */
static void caches_forget(u32 page) {
    u32 data = K0BASE + (page & (DCACHE_SIZE - 1)), code = K0BASE + (page & (ICACHE_SIZE - 1));
    for (u32 i = 0; i < PAGE; i += 16) { __asm__ volatile("cache 0x01, 0(%0)" : : "r"(data + i)); }
    for (u32 i = 0; i < PAGE; i += 32) { __asm__ volatile("cache 0x00, 0(%0)" : : "r"(code + i)); }
}

u32 n64_paging_drop(u32 rom) {
    u32 kept = 1, count = sAreaCount;
    while (kept < count && sAreas[kept].rom < rom) { kept++; }
    u32 from = N64_PAGED_BASE + (kept < count ? sAreas[kept].at : N64_PAGED_SIZE);
    u32 mask = __osDisableInt(); /* (a thread's miss may be for another page) */
    for (u32 i = 0; i < sFrameCount; i++) {
        if (sHas[i].page < from) { continue; }
        unmap(i);
        caches_forget(sHas[i].page);
        sFrameOf[(sHas[i].page - N64_PAGED_BASE) / PAGE] = NONE;
        sHas[i].page = 0;
    }
    sAreaCount = MIN(kept, count);
    __osRestoreInt(mask);
    for (; kept < count; kept++) { free((void *) sAreas[kept].fixes); }
    return from;
}

/* A frame for a page to be copied into, no page's now */
static u32 frame_take(u32 any) {
    u32 i = sLast, n = 0;
    do {
        i = i + 1 < sFrameCount ? i + 1 : 0;
    } while (sHas[i].entry != NONE && ++n < sFrameCount);
    if (sHas[i].entry != NONE) {
        i = any % sFrameCount;
        unmap(i);
    }
    if (sHas[i].page != 0) {
        caches_forget(sHas[i].page);
        sFrameOf[(sHas[i].page - N64_PAGED_BASE) / PAGE] = NONE;
    }
    sLast = i;
    return i;
}

/* `length` bytes from the cartridge, interrupts off, by polling */
static void copy(u32 to, u32 rom, u32 length) {
    while (IO_READ(PI_STATUS_REG) & (PI_STATUS_DMA_BUSY | PI_STATUS_IO_BUSY)) {}
    bool theirs = IO_READ(MI_INTR_REG) & MI_INTR_PI;
    IO_WRITE(PI_DRAM_ADDR_REG, to);
    IO_WRITE(PI_CART_ADDR_REG, 0x10000000 + rom);
    IO_WRITE(PI_WR_LEN_REG, ((length + 1) & ~1) - 1);
    while (IO_READ(PI_STATUS_REG) & PI_STATUS_DMA_BUSY) {}
    if (!theirs) { IO_WRITE(PI_STATUS_REG, PI_STATUS_CLR_INTR); }
}

const void *n64_paging_peek(const void *from, u32 size) {
    static u8 sBytes[80] ALIGNED16; /* 64, from up to 1 before (a cartridge's addresses are even) */
    u32 offset = (u32) from - N64_PAGED_BASE, area = 0;
    while (area < sAreaCount && offset - sAreas[area].at >= sAreas[area].size) { area++; }
    if (area == sAreaCount || sFrameOf[offset / PAGE] != NONE) { return from; }
    osInvalDCache(sBytes, sizeof(sBytes));
    u32 mask = __osDisableInt();
    copy(K0_TO_PHYS(sBytes), sAreas[area].rom + ((offset - sAreas[area].at) & ~1), size + 2);
    __osRestoreInt(mask);
    return sBytes + (offset & 1);
}

/* n64/asm/paging.s's: the page with `address` copied in, if it isn't in a frame, and mapped, by its pair's entry (one
 * taken if it has none); FALSE if it's past the code paged */
s32 n64_paging_refill(u32 address) {
    u32 start = osGetCount(), offset = (address - N64_PAGED_BASE) & ~(PAGE - 1), pair = offset & ~(PAIR - 1);
    u32 area = 0;
    while (area < sAreaCount && offset - sAreas[area].at >= sAreas[area].size) { area++; } /* (before it: past it too) */
    if (sFrameCount == 0 || area == sAreaCount) { return FALSE; }
    u32 in = offset - sAreas[area].at, index = 0, page = offset / PAGE, any = start >> 4;
#ifdef N64_PAGES
    if (!((sUsed[page / 32] >> page % 32) & 1) && sUsedCount < ARRAY_COUNT(sOrder)) {
        sUsed[page / 32] |= 1u << page % 32;
        __asm__ ("mfc0 %0, $14" : "=r"(sFirst[sUsedCount])); /* EPC */
        sOrder[sUsedCount++] = page;
    }
#endif
    while (index < ENTRIES && sPairs[index] != N64_PAGED_BASE + pair) { index++; }
    if (index == ENTRIES) { /* a free one, or any, its pages gone */
        index = 0;
        while (index < ENTRIES && sPairs[index] != 0) { index++; }
        if (index == ENTRIES) {
            index = any % ENTRIES;
            for (u32 i = 0; i < sFrameCount; i++) {
                if (sHas[i].entry == index) { unmap(i); }
            }
        }
    }
    u32 to = sFrameOf[page];
    if (to != NONE) {
        map(to, index, pair, page);
        return TRUE;
    }
    to = frame_take(any);
    u32 frame = K0_TO_PHYS(sFrames + to * PAGE);
    copy(frame, sAreas[area].rom + in, MIN(PAGE, sAreas[area].size - in));
    const u16 *fixes = sAreas[area].fixes;
    if (fixes != NULL) {
        const u16 *places = fixes + (sAreas[area].size + PAGE - 1) / PAGE + 1;
        u32 base = N64_PAGED_BASE + sAreas[area].at;
        for (u32 i = fixes[in / PAGE]; i < fixes[in / PAGE + 1]; i++) {
            u32 place = PHYS_TO_K1(frame) + places[i];
            if (place & 1) { /* its 26 low bits: where it goes, a quarter of it */
                vu32 *jump = (vu32 *) (place - 1);
                *jump = (*jump & 0xFC000000) | ((*jump + (base >> 2)) & 0x03FFFFFF);
            } else {
                *(vu16 *) place += base >> 16;
            }
        }
    }
    sHas[to].page = N64_PAGED_BASE + offset;
    sFrameOf[page] = to;
    map(to, index, pair, page);
    u32 cycles = osGetCount() - start;
    gN64PagingFaults++;
    gN64PagingCycles += cycles;
    gN64PagingMostCycles = MAX(gN64PagingMostCycles, cycles);
    return TRUE;
}
