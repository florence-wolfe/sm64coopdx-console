// The console's entry point (n64/sm64.ld). The boot code has copied the code segment's first megabyte
// here; this copies the rest from the ROM, zeroes the bss and the buffers after it, and starts the game
// (main_func) on the idle thread's stack.
.set noat      // allow manual use of $at
.set noreorder // don't insert nops after branches

#include "macros.inc"

#define PI_DRAM_ADDR 0x00
#define PI_CART_ADDR 0x04
#define PI_WR_LEN    0x0C // a DMA from the cartridge to RDRAM
#define PI_STATUS    0x10 // bits 0 and 1: DMA and I/O busy

.section .text, "ax"

glabel entry_point
    la    $t0, _mainSegmentStart + 0x100000
    la    $t1, _mainSegmentRomStart + 0x100000
    la    $t2, _smallSegmentRomEnd // (its small data after it)
    subu  $t2, $t2, $t1          // what's left of the segment
    blez  $t2, .Lzero
     lui  $t3, 0xA460            // the PI's registers
    li    $at, 0x1FFFFFFF
    and   $t0, $t0, $at          // the physical address
    sw    $t0, PI_DRAM_ADDR($t3)
    lui   $at, 0x1000            // the cartridge's
    addu  $t1, $t1, $at
    sw    $t1, PI_CART_ADDR($t3)
    addiu $t2, $t2, -1
    sw    $t2, PI_WR_LEN($t3)
.Lwait:
    lw    $t4, PI_STATUS($t3)
    andi  $t4, $t4, 3
    bnez  $t4, .Lwait
     nop

.Lzero:
    la    $t0, _mainSegmentNoloadStart
    la    $t1, _buffersSegmentNoloadEnd
.Lzero_loop:
    sw    $zero, ($t0)
    sw    $zero, 4($t0)
    addiu $t0, $t0, 8
    sltu  $at, $t0, $t1
    bnez  $at, .Lzero_loop
     nop

    la    $gp, _gp                // small data's (n64/sm64.ld), as each thread's context has it
    la    $sp, gIdleThreadStack + 0x800
    la    $t2, main_func
    jr    $t2
     nop
