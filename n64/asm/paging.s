// The TLB miss's vector and the other exceptions' (copied over libultra's at 0x80000000 and 0x80000180 by
// n64/src/paging.c): a miss in the paged window (n64/src/paging.h's N64_PAGED_BASE, its top byte) has any entry of the
// TLB's made its pair of pages', as n64/src/paging.c's list says they are, all there at the vector (32 instructions at
// most: another's is 0x80 on). A load or fetch from one that isn't valid there (TLBL, an exception of the others') is a page
// to copy in, which the C does (n64_paging_refill) on a stack of its own, the registers it may change saved meanwhile;
// anything else, or one past the code paged, is libultra's exception as before. Interrupts are off throughout (the
// exception's level).
.set noat      // allow manual use of $at
.set noreorder // don't insert nops after branches

#include "macros.inc"

#define C0_ENTRYLO0 $2
#define C0_ENTRYLO1 $3
#define C0_BADVADDR $8
#define C0_CAUSE    $13
#define EXC_TLBL    (2 << 2) // the Cause's code: a load's (or fetch's) TLB exception

.section .text, "ax"

glabel n64_paging_vector
    mfc0  $k0, C0_BADVADDR
    srl   $k1, $k0, 24
    xori  $k1, $k1, 0x7F          // N64_PAGED_BASE >> 24
    bnez  $k1, .Lnot_paged
     srl  $k0, $k0, 13            // its pair's number
    andi  $k0, $k0, 0x7FF
    sll   $k0, $k0, 2
    lui   $k1, %hi(gN64PagePlaces)
    addu  $k1, $k1, $k0
    lw    $k0, %lo(gN64PagePlaces)($k1) // both pages'
    srl   $k1, $k0, 16
    sll   $k1, $k1, 1
    ori   $k1, $k1, 0x19          // entry_lo's: cacheable, global
    mtc0  $k1, C0_ENTRYLO0
    andi  $k0, $k0, 0xFFFF
    sll   $k0, $k0, 1
    ori   $k0, $k0, 0x19
    mtc0  $k0, C0_ENTRYLO1        // (EntryHi is the pair's by the miss, PageMask 0)
    nop
    nop
    tlbwr
    nop                           // (its entry's there five instructions on: VR4300 manual, table 19-1)
    nop
    nop
    nop
    eret
.Lnot_paged:
    la    $k0, __osException
    jr    $k0
     nop
glabel n64_paging_vector_end

glabel n64_paging_exception_vector
    la    $k0, n64_paging_exception
    jr    $k0
     nop
glabel n64_paging_exception_vector_end

// the others: a TLBL in the window a page to copy, anything else libultra's
glabel n64_paging_exception
    mfc0  $k0, C0_CAUSE
    andi  $k0, $k0, 0x7C
    li    $k1, EXC_TLBL
    bne   $k0, $k1, .Lnot_ours
     mfc0 $k0, C0_BADVADDR
    srl   $k0, $k0, 24
    li    $k1, 0x7F               // N64_PAGED_BASE >> 24
    bne   $k0, $k1, .Lnot_ours
     nop
    la    $k0, gN64PagingSave
    sd    $at, 0x00($k0)
    sd    $v0, 0x08($k0)
    sd    $v1, 0x10($k0)
    sd    $a0, 0x18($k0)
    sd    $a1, 0x20($k0)
    sd    $a2, 0x28($k0)
    sd    $a3, 0x30($k0)
    sd    $t0, 0x38($k0)
    sd    $t1, 0x40($k0)
    sd    $t2, 0x48($k0)
    sd    $t3, 0x50($k0)
    sd    $t4, 0x58($k0)
    sd    $t5, 0x60($k0)
    sd    $t6, 0x68($k0)
    sd    $t7, 0x70($k0)
    sd    $t8, 0x78($k0)
    sd    $t9, 0x80($k0)
    sd    $ra, 0x88($k0)
    sd    $sp, 0x90($k0)
    mflo  $k1
    sd    $k1, 0x98($k0)
    mfhi  $k1
    sd    $k1, 0xA0($k0)
    la    $sp, gN64PagingStack + 0x400 - 0x10
    jal   n64_paging_refill
     mfc0 $a0, C0_BADVADDR
    move  $k1, $v0                // whether it was ours to copy
    la    $k0, gN64PagingSave
    ld    $at, 0x98($k0)
    mtlo  $at
    ld    $at, 0xA0($k0)
    mthi  $at
    ld    $at, 0x00($k0)
    ld    $v0, 0x08($k0)
    ld    $v1, 0x10($k0)
    ld    $a0, 0x18($k0)
    ld    $a1, 0x20($k0)
    ld    $a2, 0x28($k0)
    ld    $a3, 0x30($k0)
    ld    $t0, 0x38($k0)
    ld    $t1, 0x40($k0)
    ld    $t2, 0x48($k0)
    ld    $t3, 0x50($k0)
    ld    $t4, 0x58($k0)
    ld    $t5, 0x60($k0)
    ld    $t6, 0x68($k0)
    ld    $t7, 0x70($k0)
    ld    $t8, 0x78($k0)
    ld    $t9, 0x80($k0)
    ld    $ra, 0x88($k0)
    beqz  $k1, .Lnot_ours
     ld   $sp, 0x90($k0)
    eret
     nop
.Lnot_ours:
    la    $k0, __osException
    jr    $k0
     nop
