/* Code and data paged in from the cartridge as they're run or read, as GoldenEye's were (Mario's animations, the
 * Mario head's code and data, n64/sm64.ld): linked at a window of addresses no RAM has (N64_PAGED_BASE), which the
 * CPU's TLB maps, read-only, each 4 KB page of it copied from the cartridge into a frame of RAM when it's first run
 * or read. A TLB entry maps two pages, side by side in the window, each to a frame of its own or none, and the TLB has 32:
 * one more takes any's place. (From the one filled longest ago, what's drawn each frame being 8 KB more than they hold had
 * every page of it copied again each frame, 840 a second on the title screen, where any has a few.) A list has where each
 * page is, by which a miss of the TLB's is seen to in 25 instructions (n64/asm/paging.s), some 2 microseconds: with several
 * players a frame of a mod's has ten, big mods' 40, and each was 25 to 50 as it was looked for. One that's in no frame is
 * then not valid there, and its copy (n64_paging_refill), 640 microseconds, takes the next frame of those whose pages the TLB
 * hasn't, or if it has them all, any. The copy waits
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
#define PAGES (N64_PAGED_SIZE / PAGE)
#define ENTRIES 32 /* the TLB's */
#define MAX_FRAMES 64

/* n64/asm/paging.s's: the registers it saves, and the stack the C runs on */
u64 gN64PagingSave[24];
u8 gN64PagingStack[0x400] ALIGNED16;
extern u8 n64_paging_vector[], n64_paging_vector_end[], n64_paging_exception_vector[], n64_paging_exception_vector_end[];

/* Where each page of the window is, as the miss's handler has it for the TLB: its frame's number in RAM (of 4 KB) << 5, and 1 if it may be
 * mapped; 0: in no frame */
u16 gN64PagePlaces[PAGES] ALIGNED16;
#define VALID 1
/* The frames, side by side; each one's page (its address in the window; 0: none yet) */
static u8 *sFrames;
static u32 sHas[MAX_FRAMES];
static u32 sFrameCount, sLast; /* the last filled */
/* What's paged: its offset in the window and size, its place in the cartridge, its addresses to make right (NULL: none):
 * each page's first among the places after those, then these, in their pages, each an address's high half, or odd: the byte
 * after a jump's word (netplay/app/src/convert/code.rs's Paged) */
#define MAX_AREAS 8
static struct { u32 at, size, rom; const u16 *fixes; } sAreas[MAX_AREAS];
static u32 sAreaCount;
u32 gN64PagingFaults, gN64PagingCycles, gN64PagingMostCycles;

/* A page's EntryLo: its frame, cacheable (3), read-only (not D), valid or not, global (an entry's G is both its pages'), as n64/asm/paging.s's */
static u32 entry_lo(u32 page) {
    return gN64PagePlaces[page] << 1 | 3 << 3 | 1;
}

/* TLB entry `index`: `hi` (its pair's virtual address and ASID 0) to `lo0` and `lo1` (4 KB pages: PageMask 0) */
static void tlb_write(u32 index, u32 hi, u32 lo0, u32 lo1) {
    __asm__ volatile("mtc0 %0, $0\n\tmtc0 %1, $10\n\tmtc0 %2, $2\n\tmtc0 %3, $3\n\tmtc0 $zero, $5\n\tnop\n\tnop\n\t"
                     "tlbwi\n\tnop\n\tnop" : : "r"(index), "r"(hi), "r"(lo0), "r"(lo1));
}

static u32 pair_hi(u32 page) {
    return N64_PAGED_BASE + (page & ~1) * PAGE;
}

/* the TLB's entry for the pair that `page` is in, or less than 0 */
static s32 tlb_find(u32 page) {
    s32 index;
    __asm__ volatile("mtc0 %1, $10\n\tnop\n\tnop\n\tnop\n\ttlbp\n\tnop\n\tnop\n\tnop\n\tmfc0 %0, $0" : "=r"(index) : "r"(pair_hi(page)));
    return index;
}

/* `page` is somewhere else now, or nowhere: so the TLB has it, if it has its pair */
static void placed(u32 page, u32 place) {
    gN64PagePlaces[page] = place;
    s32 index = tlb_find(page);
    if (index >= 0) { tlb_write(index, pair_hi(page), entry_lo(page & ~1), entry_lo(page | 1)); }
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
    bzero(sHas, sizeof(sHas));
    bzero(gN64PagePlaces, sizeof(gN64PagePlaces));
    for (u32 i = 0; i < ENTRIES; i++) { tlb_write(i, K0BASE + i * 2 * PAGE, 1, 1); } /* (kseg0's addresses, which the TLB never translates) */
    /* the TLB miss's vector, all of its handler, and the other exceptions' (an entry's page not valid is one), first ours */
    bcopy(n64_paging_vector, (void *) UT_VEC, n64_paging_vector_end - n64_paging_vector);
    bcopy(n64_paging_exception_vector, (void *) E_VEC, n64_paging_exception_vector_end - n64_paging_exception_vector);
    osWritebackDCache((void *) UT_VEC, E_VEC + 0x80 - UT_VEC);
    osInvalICache((void *) UT_VEC, E_VEC + 0x80 - UT_VEC);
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
/* The pages used since the frame began, in the order they were: none's valid then, so that each one's first use is seen */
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
    for (u32 i = 0; i < sFrameCount; i++) {
        if (sHas[i] != 0) { placed((sHas[i] - N64_PAGED_BASE) / PAGE, gN64PagePlaces[(sHas[i] - N64_PAGED_BASE) / PAGE] & ~VALID); }
    }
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
        if (sHas[i] < from) { continue; }
        placed((sHas[i] - N64_PAGED_BASE) / PAGE, 0);
        caches_forget(sHas[i]);
        sHas[i] = 0;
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
    } while (sHas[i] != 0 && tlb_find((sHas[i] - N64_PAGED_BASE) / PAGE) >= 0 && ++n < sFrameCount);
    if (n == sFrameCount) { i = any % sFrameCount; }
    if (sHas[i] != 0) {
        placed((sHas[i] - N64_PAGED_BASE) / PAGE, 0);
        caches_forget(sHas[i]);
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
    if (area == sAreaCount || gN64PagePlaces[offset / PAGE] != 0) { return from; }
    osInvalDCache(sBytes, sizeof(sBytes));
    u32 mask = __osDisableInt();
    copy(K0_TO_PHYS(sBytes), sAreas[area].rom + ((offset - sAreas[area].at) & ~1), size + 2);
    __osRestoreInt(mask);
    return sBytes + (offset & 1);
}

bool n64_paging_in(const void *from, u32 size) {
    u32 offset = (u32) from - N64_PAGED_BASE;
    if (offset >= N64_PAGED_SIZE) { return true; }
    for (u32 page = offset / PAGE; page <= (offset + size - 1) / PAGE; page++) {
        if (gN64PagePlaces[page] == 0) { return false; }
    }
    return true;
}

bool n64_paging_function(void *to, const void *from, u32 size) {
    u32 offset = (u32) from - N64_PAGED_BASE, area = 0;
    while (area < sAreaCount && offset - sAreas[area].at >= sAreas[area].size) { area++; }
    if (area == sAreaCount) { return false; }
    u32 in = offset - sAreas[area].at;
    osInvalDCache(to, size);
    for (u32 done = 0; done < size; done += PAGE) { /* (interrupts off for no longer than for a page) */
        u32 mask = __osDisableInt();
        copy(K0_TO_PHYS(to) + done, sAreas[area].rom + in + done, MIN(PAGE, size - done));
        __osRestoreInt(mask);
    }
    const u16 *fixes = sAreas[area].fixes;
    if (fixes != NULL) {
        const u16 *places = fixes + (sAreas[area].size + PAGE - 1) / PAGE + 1;
        for (u32 page = in / PAGE; page * PAGE < in + size; page++) {
            for (u32 i = fixes[page]; i < fixes[page + 1]; i++) {
                u32 place = page * PAGE + places[i] - in; /* (one before it: far past it) */
                if (place >= size) { continue; }
                if (place & 1) {
                    u32 *jump = (u32 *) ((u8 *) to + place - 1), goes = ((*jump & 0x03FFFFFF) << 2) - in;
                    if (goes >= size) { return false; }
                    *jump = (*jump & 0xFC000000) | ((((u32) to + goes) >> 2) & 0x03FFFFFF);
                } else {
                    *(u16 *) ((u8 *) to + place) += (N64_PAGED_BASE + sAreas[area].at) >> 16;
                }
            }
        }
    }
    osWritebackDCache(to, size);
    osInvalICache(to, size);
    return true;
}

/* n64/asm/paging.s's: the page with `address`, which isn't valid where the TLB has it, copied in; FALSE if it's past what's paged */
s32 n64_paging_refill(u32 address) {
    u32 start = osGetCount(), offset = (address - N64_PAGED_BASE) & ~(PAGE - 1), page = offset / PAGE;
#ifdef N64_PAGES
    if (!((sUsed[page / 32] >> page % 32) & 1) && sUsedCount < ARRAY_COUNT(sOrder)) {
        sUsed[page / 32] |= 1u << page % 32;
        __asm__ ("mfc0 %0, $14" : "=r"(sFirst[sUsedCount])); /* EPC */
        sOrder[sUsedCount++] = page;
    }
    if (gN64PagePlaces[page] != 0) {
        placed(page, gN64PagePlaces[page] | VALID);
        return TRUE;
    }
#endif
    u32 area = 0;
    while (area < sAreaCount && offset - sAreas[area].at >= sAreas[area].size) { area++; } /* (before it: past it too) */
    if (sFrameCount == 0 || area == sAreaCount) { return FALSE; }
    u32 in = offset - sAreas[area].at, to = frame_take(start >> 4), frame = K0_TO_PHYS(sFrames + to * PAGE);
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
    sHas[to] = N64_PAGED_BASE + offset;
    placed(page, frame / PAGE << 5 | VALID);
    u32 cycles = osGetCount() - start;
    gN64PagingFaults++;
    gN64PagingCycles += cycles;
    gN64PagingMostCycles = MAX(gN64PagingMostCycles, cycles);
    return TRUE;
}
