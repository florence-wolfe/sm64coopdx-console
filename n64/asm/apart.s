// The game's stack and another in turns, in one thread (n64/src/apart.c).
.set noat
.set noreorder

#include "macros.inc"

.section .text, "ax"

// void n64_apart_switch(u32 *from, u32 to): this stack is left, the registers a function keeps for its caller on it (but $fp, the display
// list's head, which both have) and where that ends in *from; and the one that ends at `to`, left so, goes on
glabel n64_apart_switch
    addiu $sp, $sp, -0x58
    sdc1  $f20, 0x00($sp)
    sdc1  $f22, 0x08($sp)
    sdc1  $f24, 0x10($sp)
    sdc1  $f26, 0x18($sp)
    sdc1  $f28, 0x20($sp)
    sdc1  $f30, 0x28($sp)
    sw    $s0, 0x30($sp)
    sw    $s1, 0x34($sp)
    sw    $s2, 0x38($sp)
    sw    $s3, 0x3C($sp)
    sw    $s4, 0x40($sp)
    sw    $s5, 0x44($sp)
    sw    $s6, 0x48($sp)
    sw    $s7, 0x4C($sp)
    sw    $ra, 0x50($sp)
    sw    $sp, 0($a0)
    move  $sp, $a1
    ldc1  $f20, 0x00($sp)
    ldc1  $f22, 0x08($sp)
    ldc1  $f24, 0x10($sp)
    ldc1  $f26, 0x18($sp)
    ldc1  $f28, 0x20($sp)
    ldc1  $f30, 0x28($sp)
    lw    $s0, 0x30($sp)
    lw    $s1, 0x34($sp)
    lw    $s2, 0x38($sp)
    lw    $s3, 0x3C($sp)
    lw    $s4, 0x40($sp)
    lw    $s5, 0x44($sp)
    lw    $s6, 0x48($sp)
    lw    $s7, 0x4C($sp)
    lw    $ra, 0x50($sp)
    jr    $ra
     addiu $sp, $sp, 0x58
