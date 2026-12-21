// The C library's setjmp and longjmp (n64/override/setjmp.h): the registers a function keeps for its caller, but $fp,
// the display list's head.
.set noat
.set noreorder

#include "macros.inc"

.section .text, "ax"

glabel setjmp
    sdc1  $f20, 0x00($a0)
    sdc1  $f22, 0x08($a0)
    sdc1  $f24, 0x10($a0)
    sdc1  $f26, 0x18($a0)
    sdc1  $f28, 0x20($a0)
    sdc1  $f30, 0x28($a0)
    sw    $s0, 0x30($a0)
    sw    $s1, 0x34($a0)
    sw    $s2, 0x38($a0)
    sw    $s3, 0x3C($a0)
    sw    $s4, 0x40($a0)
    sw    $s5, 0x44($a0)
    sw    $s6, 0x48($a0)
    sw    $s7, 0x4C($a0)
    sw    $gp, 0x50($a0)
    sw    $sp, 0x54($a0)
    sw    $ra, 0x58($a0)
    jr    $ra
     move $v0, $zero

glabel longjmp
    ldc1  $f20, 0x00($a0)
    ldc1  $f22, 0x08($a0)
    ldc1  $f24, 0x10($a0)
    ldc1  $f26, 0x18($a0)
    ldc1  $f28, 0x20($a0)
    ldc1  $f30, 0x28($a0)
    lw    $s0, 0x30($a0)
    lw    $s1, 0x34($a0)
    lw    $s2, 0x38($a0)
    lw    $s3, 0x3C($a0)
    lw    $s4, 0x40($a0)
    lw    $s5, 0x44($a0)
    lw    $s6, 0x48($a0)
    lw    $s7, 0x4C($a0)
    lw    $gp, 0x50($a0)
    lw    $sp, 0x54($a0)
    lw    $ra, 0x58($a0)
    bnez  $a1, 1f
     move $v0, $a1
    li    $v0, 1
1:
    jr    $ra
     nop
