/* What the CPU takes for each kind of thing (N64_AUTOPLAY_DO=costs, one console, in BOB: N64_AUTOPLAY_LEVELS=9), in the log: in an
 * emulator, on the console, and in the model of it that the speed tools count with (n64/tools/icache/n64sim.c). Each 6400 times, the
 * second time round (its code in the cache by then), with interrupts off; twice what COUNT says, the loop's own taken off. Then
 * some of them while the RSP and the RDP draw, on the console only (an emulator's take no time). */
#ifdef N64_AUTOPLAY_DO_costs
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include "types.h"
#include "macros.h"
#include "game/game_init.h"
#include "buffers/buffers.h"

u32 __osDisableInt(void);
void __osRestoreInt(u32 mask);

#define DATA_SIZE 0x1A000

/* `op` 64 times (k: 16 more each time), `step` bytes on each of 100 rounds; %1 is the data's place, $f2 and $f4 are 3 and 1.5 */
#define COST(name, step, op)                                                                                                     \
    static u32 name(u8 *at) {                                                                                                    \
        u32 took = 0;                                                                                                            \
        for (s32 i = 0; i < 2; i++) {                                                                                            \
            u8 *p = at;                                                                                                          \
            u32 end;                                                                                                             \
            __asm__ volatile(".set push; .set noreorder; .set noat; .set mips3; .balign 32\n"                                    \
                             "li $t0, 3; mtc1 $t0, $f2; cvt.s.w $f2, $f2; li $t1, 0x3FC00000; mtc1 $t1, $f4; mov.s $f0, $f4\n"   \
                             "li $t9, 100; mfc0 %1, $9; nop; nop\n"                                                              \
                             "1: .set k, 0; .rept 64; " op "; .set k, k + 16; .endr\n"                                           \
                             "addiu $t9, $t9, -1; bnez $t9, 1b; addiu %0, %0, " #step "\n"                                       \
                             "mfc0 %2, $9; .set pop"                                                                             \
                             : "+r"(p), "=&r"(took), "=&r"(end) : : "$8", "$9", "$10", "$11", "$25", "$31", "hi", "lo", "$f0", "$f2",\
                               "$f4", "$f6", "memory");                                                                          \
            took = 2 * (end - took) - 300;                                                                                       \
        }                                                                                                                        \
        return took;                                                                                                             \
    }
COST(cost_nop, 0, "nop")
COST(cost_add, 0, "addu $t0, $t0, $t1")
COST(cost_lw, 0, "lw $t2, 0(%0)")
COST(cost_lw_used, 0, "lw $t2, 0(%0); addu $t3, $t2, $t2")
COST(cost_lw_used_later, 0, "lw $t2, 0(%0); nop; addu $t3, $t2, $t2")
COST(cost_sw, 0, "sw $t0, 0(%0)")
COST(cost_ld, 0, "ld $t2, 0(%0)")
COST(cost_sd, 0, "sd $t0, 0(%0)")
COST(cost_sw_lw, 0, "sw $t0, 0(%0); lw $t2, 0(%0)")
COST(cost_lb, 0, "lb $t2, 1(%0)")
COST(cost_lwc1, 0, "lwc1 $f6, 0(%0)")
COST(cost_swc1, 0, "swc1 $f2, 0(%0)")
COST(cost_mult, 0, "mult $t0, $t1")
COST(cost_mult_mflo, 0, "mult $t0, $t1; mflo $t2")
COST(cost_div, 0, "div $0, $t0, $t1; mflo $t2")
COST(cost_adds, 0, "add.s $f0, $f2, $f4")
COST(cost_adds_on, 0, "add.s $f0, $f0, $f4")
COST(cost_subs, 0, "sub.s $f0, $f2, $f4")
COST(cost_muls, 0, "mul.s $f0, $f2, $f4")
COST(cost_muld, 0, "mul.d $f0, $f0, $f0")
COST(cost_addd, 0, "add.d $f0, $f0, $f0")
COST(cost_abss, 0, "abs.s $f0, $f2")
COST(cost_negs, 0, "neg.s $f0, $f2")
COST(cost_cvtds, 0, "cvt.d.s $f6, $f2")
COST(cost_cvtsd, 0, "cvt.s.d $f0, $f6")
COST(cost_ceqs, 0, "c.eq.s $f2, $f4")
COST(cost_divs, 0, "div.s $f0, $f2, $f4")
COST(cost_sqrts, 0, "sqrt.s $f0, $f2")
COST(cost_movs, 0, "mov.s $f0, $f2")
COST(cost_cvtsw, 0, "cvt.s.w $f0, $f2")
COST(cost_truncws, 0, "trunc.w.s $f0, $f2")
COST(cost_cs, 0, "c.lt.s $f2, $f4")
COST(cost_cs_branch, 0, "c.lt.s $f2, $f4; nop; bc1t 2f; nop; 2:")
COST(cost_mtc1, 0, "mtc1 $t0, $f0")
COST(cost_mfc1, 0, "mfc1 $t2, $f2")
COST(cost_not_taken, 0, "beq $0, $t0, 2f; nop; 2:")
COST(cost_taken, 0, "beq $0, $0, 2f; nop; 2:")
COST(cost_likely_not, 0, "beql $0, $t0, 2f; nop; 2:")
COST(cost_bnez_used, 0, "lw $t2, 0(%0); beq $t2, $t0, 2f; nop; 2:")
COST(cost_jal, 0, "bal 2f; nop; 2:")
COST(cost_jr, 0, "bal 2f; nop; b 3f; nop; 2: jr $ra; nop; 3:")
COST(cost_miss, 1024, "lw $t2, k(%0)")
COST(cost_miss_store, 1024, "sw $t0, k(%0)")
COST(cost_uncached, 0, "lw $t2, 0(%0)")
COST(cost_uncached_store, 0, "sw $t0, 0(%0)")
COST(cost_made, 1024, "cache 0xD, k(%0)")
COST(cost_code_miss, 0, "b 2f; nop; .space 504; 2:")
COST(cost_code_lines, 0, "b 2f; nop; .space 504; .balign 32; 2:")
COST(cost_code_bnez, 0, "bnez $t0, 2f; nop; .space 504; .balign 32; 2:")
COST(cost_code_not, 0, ".rept 64; bnez $0, .+8; nop; .endr")
COST(cost_code_j, 0, "j 2f; nop; .space 504; 2:")
COST(cost_code_jal, 0, "jal 2f; nop; j 3f; nop; .space 240; 2: jr $ra; nop; .space 248; 3:")
COST(cost_code_back, 0, "b 3f; nop; .space 240; 2: b 4f; nop; .space 120; 3: b 2b; nop; .space 120; 4:")
COST(cost_code_straight, 0, ".rept 128; addu $t0, $t0, $t1; .endr")

/* What it takes while the RSP and the RDP draw the last frame again: a load past the cache in each megabyte of the RAM (a bank of it,
 * with one row open; the colors are in the last, the depths in the sixth: n64/regions.h), then code, a dirty line, uncached
 * stores; and how long the frame takes them, by what the CPU does meanwhile. */
#define SP_STATUS (*(volatile u32 *) 0xA4040010)
#define MI_REG(i) (*(volatile u32 *) (0xA4300000 + 4 * (i))) /* 0 mode, 2 interrupt */
static void costs_while_drawing(u8 *heap) {
    static const struct { const char *name; u32 (*of)(u8 *at); u32 at; } sWhile[] = {
        { "nothing", NULL }, { "addu", cost_add },
        { "a load past the cache, bank 0", cost_miss, 0x80080000 }, { "a load past the cache, bank 1", cost_miss, 0x80180000 },
        { "a load past the cache, bank 2", cost_miss, 0x80280000 }, { "a load past the cache, bank 3", cost_miss, 0x80380000 },
        { "a load past the cache, bank 4", cost_miss, 0x80480000 }, { "a load past the cache, bank 5", cost_miss, 0x80580000 },
        { "a load past the cache, bank 6", cost_miss, 0x80680000 }, { "a load past the cache, bank 7", cost_miss, 0x80780000 },
        { "code past the cache", cost_code_miss }, { "a dirty line", cost_miss_store }, { "uncached sw", cost_uncached_store, 1 }, { "uncached sd", cost_sd, 1 },
    };
    struct SPTask *last = &gGfxPools[(gGlobalTimer - 1) % GFX_NUM_POOLS].spTask;
    static OSTask sTask;
    for (s32 i = 0; i < ARRAY_COUNT(sWhile); i++) {
        u8 *at = sWhile[i].at == 0 ? heap : sWhile[i].at == 1 ? (u8 *) osVirtualToPhysical(heap) + 0xA0000000 : (u8 *) sWhile[i].at;
        u32 begin = osGetCount();
        while (osGetCount() - begin < 46875 * 100) {} /* the frame's tasks go by */
        u32 mask = __osDisableInt();
        while (!(SP_STATUS & 1)) {}
        osWritebackDCacheAll();
        u32 idle = sWhile[i].of != NULL ? sWhile[i].of(at) : 0, took = 0, times = 0;
        osWritebackDCacheAll();
        SP_STATUS = 8, MI_REG(0) = 0x800; /* the interrupts of the last */
        sTask = last->task;
        sTask.t.flags = 0;
        osSpTaskLoad(&sTask);
        begin = osGetCount();
        osSpTaskStartGo(&sTask);
        while (!(MI_REG(2) & 0x20) && osGetCount() - begin < 46875 * 200) {
            if (sWhile[i].of == NULL) { continue; }
            u32 one = sWhile[i].of(at);
            if (!(MI_REG(2) & 0x20)) { took += one / 64, times++; }
        }
        u32 drawn = osGetCount() - begin;
        SP_STATUS = 8, MI_REG(0) = 0x800;
        osWritebackDCacheAll();
        __osRestoreInt(mask);
        if (times == 0) { times = 1; }
        printf("costs: %-31s %u.%02u, while a frame's drawn %u.%02u; the frame %u us\n", sWhile[i].name, idle / 6400, idle % 6400 / 64,
               took / times / 100, took / times % 100, drawn / 47);
    }
}

void n64_costs(void) {
    static const struct { const char *name; u32 (*of)(u8 *at); u8 what; } sCosts[] = {
        { "nop", cost_nop }, { "addu", cost_add }, { "lw", cost_lw }, { "lw, its word used next", cost_lw_used },
        { "lw, nop, its word used", cost_lw_used_later }, { "sw", cost_sw }, { "ld", cost_ld }, { "sd", cost_sd },
        { "sw, lw", cost_sw_lw }, { "lb", cost_lb }, { "lwc1", cost_lwc1 }, { "swc1", cost_swc1 }, { "mult", cost_mult },
        { "mult, mflo", cost_mult_mflo }, { "div, mflo", cost_div }, { "add.s", cost_adds }, { "add.s, each to the last", cost_adds_on }, { "sub.s", cost_subs },
        { "mul.s", cost_muls }, { "add.d", cost_addd }, { "mul.d", cost_muld }, { "abs.s", cost_abss }, { "neg.s", cost_negs },
        { "cvt.d.s", cost_cvtds }, { "cvt.s.d", cost_cvtsd }, { "c.eq.s", cost_ceqs },
        { "div.s", cost_divs }, { "sqrt.s", cost_sqrts }, { "mov.s", cost_movs }, { "cvt.s.w", cost_cvtsw },
        { "trunc.w.s", cost_truncws }, { "c.lt.s", cost_cs }, { "c.lt.s, nop, bc1t, nop", cost_cs_branch }, { "mtc1", cost_mtc1 },
        { "mfc1", cost_mfc1 }, { "beq not taken, nop", cost_not_taken }, { "beq taken, nop", cost_taken },
        { "beql not taken", cost_likely_not }, { "lw, beq of it, nop", cost_bnez_used }, { "jal, nop", cost_jal }, { "jal, nop, jr, nop, b, nop", cost_jr },
        { "lw past the cache, the line clean", cost_miss, 1 }, { "sw past the cache, the line dirty", cost_miss_store, 2 },
        { "a line made in the cache, the last one dirty", cost_made, 2 }, { "uncached lw", cost_uncached, 3 },
        { "uncached sw", cost_uncached_store, 3 }, { "uncached sd", cost_sd, 3 }, { "code past the cache, b, nop", cost_code_miss },
        { "the same, each at a line's start", cost_code_lines }, { "128 instructions in a row, past the cache", cost_code_straight },
        { "bnez taken to a line's start, nop, past it", cost_code_bnez }, { "64 of bnez not taken, nop, past it", cost_code_not },
        { "j, nop, past it", cost_code_j }, { "jal, nop, jr, nop, j, nop, past it", cost_code_jal },
        { "b, b back, b, 3 nop, past it", cost_code_back },
    };
    u8 *heap = malloc(DATA_SIZE + 0x2000), *data = (u8 *) (((uintptr_t) heap + 0x1FFF) & ~0x1FFF);
    for (s32 i = 0; i < ARRAY_COUNT(sCosts); i++) {
        u32 mask = __osDisableInt();
        osWritebackDCacheAll();
        osInvalDCache(data, DATA_SIZE);
        u32 took = sCosts[i].of(sCosts[i].what == 3 ? (u8 *) osVirtualToPhysical(data) + 0xA0000000 : data);
        __osRestoreInt(mask);
        printf("costs: %-46s %u.%02u\n", sCosts[i].name, took / 6400, took % 6400 / 64);
    }
    costs_while_drawing(data);
    free(heap);
    printf("autoplay: checks done\n");
}
#endif
