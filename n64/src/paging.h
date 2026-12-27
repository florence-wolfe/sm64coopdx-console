/* Code paged in from the cartridge as it's run (n64/src/paging.c). */
#pragma once
#include <stdbool.h>
#include <ultra64.h>

/* The window paged code is at (linked there; mapped by the TLB, n64/asm/paging.s checks its top byte): 16 MB. */
#define N64_PAGED_BASE 0x7F000000
#define N64_PAGED_SIZE 0x01000000

/* Paged from now: `size` bytes of code from `rom` (its place in the cartridge) at N64_PAGED_BASE, into `frames` of 4 KB
 * of the heap's (at most 64, the TLB's). */
void n64_paging_init(u32 rom, u32 size, u32 frames);

/* `size` bytes of a mod's code from `rom` paged too, after what is already, at a multiple of 64 KB, its address given
 * (0: no room). Linked at 0, its addresses' high halves are made right as each page is copied in: `fixes` (the heap's,
 * kept) says where they are, for each page its first place's index among the places after these, and last their count,
 * then each place in its page (the app's netplay/app/src/convert/code.rs makes them). */
u32 n64_paging_add(u32 rom, u32 size, const u16 *fixes);
/* Those from `rom` on in the cartridge, the last added, no longer paged, their fixes given back: from the address given on
 * nothing's there any more. */
u32 n64_paging_drop(u32 rom);

/* `size` bytes, 64 at most, at `from` in the window: a copy of them, in place until the next call, read by themselves from the
 * cartridge, some 10 microseconds, if their page isn't in a frame, whose copy takes 860. (A mod's addresses in them aren't made right.) */
const void *n64_paging_peek(const void *from, u32 size);

/* Whether the `size` bytes at `from` in the window are all in frames: to be run with no copy. */
bool n64_paging_in(const void *from, u32 size);
/* A mod's function at `from`, `size` bytes, read from the cartridge to `to` (8-aligned) by itself, its addresses made right, to be run there
 * (n64/src/lua_code.c): some 170 microseconds for 1 KB, where each page of 4 KB with any of it takes 640. FALSE: it can't be run there (it jumps out of itself). */
bool n64_paging_function(void *to, const void *from, u32 size);

/* What paging has cost: its copies, and their CPU cycles (osGetCount's, half the CPU's), in all and the most. */
extern u32 gN64PagingFaults, gN64PagingCycles, gN64PagingMostCycles;
