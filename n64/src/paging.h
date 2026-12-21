/* Code paged in from the cartridge as it's run (n64/src/paging.c). */
#pragma once
#include <ultra64.h>

/* The window paged code is at (linked there; mapped by the TLB, n64/asm/paging.s checks its top byte): 16 MB. */
#define N64_PAGED_BASE 0x7F000000
#define N64_PAGED_SIZE 0x01000000

/* Paged from now: `size` bytes of code from `rom` (its place in the cartridge) at N64_PAGED_BASE, through `entries` TLB
 * entries (at most 32, the TLB's), each two pages' frames of 4 KB of the heap's. */
void n64_paging_init(u32 rom, u32 size, u32 entries);

/* What paging has cost: its copies, and their CPU cycles (osGetCount's, half the CPU's), in all and the most. */
extern u32 gN64PagingFaults, gN64PagingCycles, gN64PagingMostCycles;
