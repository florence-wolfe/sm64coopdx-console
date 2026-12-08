/* The FPU operations the console's FPU leaves to software.
 *
 * coopdx's code is written on PC, where a NaN (from 0/0, say) goes through later arithmetic as a NaN,
 * compares unordered, and converts to the integer 0x80000000. The VR4300 does none of that itself: an
 * operation on a NaN or a denormal, or a conversion to an integer that doesn't fit, raises an
 * Unimplemented Operation exception, which can't be turned off (an operating system does them in
 * software). libultra stops the thread; n64/src/n64_main.c's fault thread calls this, which does the
 * operation as the PC would, with denormals as zero (the console flushes denormal results to zero:
 * FPCSR_FS), and moves the thread past it, branching for it if it was in a branch delay slot. */
#include <ultra64.h>
#include <stdio.h>
#include <math.h>
#include "macros.h"

#define CAUSE_BD 0x80000000      /* the instruction is in a branch delay slot */
#define FPCSR_CAUSE 0x3F000
#define FPCSR_CE 0x20000         /* Unimplemented Operation */
#define FPCSR_C 0x800000         /* the compare condition */
#define FMT_S 16
#define FMT_D 17

#define QNAN_S 0x7FBFFFFF        /* MIPS's quiet NaNs */
#define QNAN_D 0x7FF7FFFFFFFFFFFFULL

u32 gFpuEmulated; /* how many, for the log */

/* ---- the thread's saved registers ---- */

/* A general register: the context saves r1-r25 and r28-r31 (not k0, k1). */
static u64 *gpr(OSThread *t, u32 r) {
    u64 *saved = &t->context.at;
    if (r == 0 || r == 26 || r == 27) { return NULL; }
    return &saved[r <= 25 ? r - 1 : r - 3];
}

static u32 gpr_value(OSThread *t, u32 r) {
    u64 *p = gpr(t, r);
    return p ? (u32) *p : 0;
}

/* An FPU register's word: they're saved in pairs (__OSfp), the odd one first. */
static u32 *fpr_word(OSThread *t, u32 r) {
    __OSfp *pair = &t->context.fp0 + r / 2;
    return (r & 1) ? (u32 *) &pair->f.f_odd : (u32 *) &pair->f.f_even;
}

static u64 fpr_double(OSThread *t, u32 r) {
    return ((u64) *fpr_word(t, r | 1) << 32) | *fpr_word(t, r & ~1);
}

static void set_fpr_double(OSThread *t, u32 r, u64 bits) {
    *fpr_word(t, r | 1) = bits >> 32;
    *fpr_word(t, r & ~1) = (u32) bits;
}

/* ---- values: NaN, denormals as zero ---- */

union F { u32 bits; f32 f; };
union D { u64 bits; f64 d; };

static int is_nan_s(u32 bits) { return (bits & 0x7F800000) == 0x7F800000 && (bits & 0x7FFFFF); }
static int is_nan_d(u64 bits) { return (bits & 0x7FF0000000000000ULL) == 0x7FF0000000000000ULL && (bits & 0xFFFFFFFFFFFFFULL); }
static u32 flush_s(u32 bits) { return (bits & 0x7F800000) == 0 ? bits & 0x80000000 : bits; }
static u64 flush_d(u64 bits) { return (bits & 0x7FF0000000000000ULL) == 0 ? bits & 0x8000000000000000ULL : bits; }

/* As a double, for comparing and converting: NaN or not, denormals as zero. */
static f64 operand(OSThread *t, u32 fmt, u32 r, int *nan) {
    if (fmt == FMT_S) {
        union F v = { flush_s(*fpr_word(t, r)) };
        *nan = is_nan_s(v.bits);
        return *nan ? 0 : v.f;
    }
    union D v = { flush_d(fpr_double(t, r)) };
    *nan = is_nan_d(v.bits);
    return *nan ? 0 : v.d;
}

static void set_nan(OSThread *t, u32 fmt, u32 fd) {
    if (fmt == FMT_S) { *fpr_word(t, fd) = QNAN_S; } else { set_fpr_double(t, fd, QNAN_D); }
}

/* x86's conversion: what isn't a number in range is 0x80000000 (0x8000000000000000 for a long). Longs
 * only in the 32-bit range: converting doubles to 64-bit integers would need libgcc's. */
static void set_int(OSThread *t, u32 funct, u32 fd, f64 x, int nan) {
    int is_long = funct == 0x25 || (funct >= 0x08 && funct <= 0x0B);
    u32 mode = (funct == 0x24 || funct == 0x25) ? 0 : funct & 3; /* round, trunc, ceil, floor */
    int fits = !nan && x > -2147483649.0 && x < 2147483648.0;
    s32 value = (s32) 0x80000000;
    if (fits) {
        value = (s32) x; /* toward zero */
        f64 frac = x - value;
        if (mode == 0 && frac >= 0.5) { value++; }
        if (mode == 0 && frac <= -0.5) { value--; }
        if (mode == 2 && frac > 0) { value++; }
        if (mode == 3 && frac < 0) { value--; }
    }
    if (is_long) {
        set_fpr_double(t, fd, fits ? (u64) (s64) value : 0x8000000000000000ULL);
    } else {
        *fpr_word(t, fd) = (u32) value;
    }
}

/* ---- the instruction ---- */

/* Does the COP1 instruction; whether it was one this knows. */
static int emulate_cop1(OSThread *t, u32 insn) {
    u32 fmt = (insn >> 21) & 31, ft = (insn >> 16) & 31, fs = (insn >> 11) & 31, fd = (insn >> 6) & 31;
    u32 funct = insn & 63;
    if (insn >> 26 != 0x11 || (fmt != FMT_S && fmt != FMT_D)) { return FALSE; }
    int nan_a, nan_b = 0;
    f64 a = operand(t, fmt, fs, &nan_a);
    f64 b = funct <= 3 || funct >= 48 ? operand(t, fmt, ft, &nan_b) : 0;

    if (funct <= 7) { /* add sub mul div sqrt abs mov neg */
        if (nan_a || nan_b) { set_nan(t, fmt, fd); return TRUE; }
        f64 r;
        switch (funct) {
            case 0: r = a + b; break;
            case 1: r = a - b; break;
            case 2: r = a * b; break;
            case 3: r = a / b; break;
            case 4: if (a < 0) { set_nan(t, fmt, fd); return TRUE; } r = sqrtf(a); break;
            case 5: r = a < 0 ? -a : a; break;
            case 6: r = a; break;
            default: r = -a; break;
        }
        if (fmt == FMT_S) {
            union F v = { .f = (f32) r };
            *fpr_word(t, fd) = flush_s(v.bits);
        } else {
            union D v = { .d = r };
            set_fpr_double(t, fd, flush_d(v.bits));
        }
        return TRUE;
    }
    if ((funct >= 0x08 && funct <= 0x0F) || funct == 0x24 || funct == 0x25) {
        set_int(t, funct, fd, a, nan_a);
        return TRUE;
    }
    if (funct == 0x20 || funct == 0x21) { /* cvt.s, cvt.d */
        if (nan_a) { set_nan(t, funct == 0x20 ? FMT_S : FMT_D, fd); return TRUE; }
        if (funct == 0x20) {
            union F v = { .f = (f32) a };
            *fpr_word(t, fd) = flush_s(v.bits);
        } else {
            union D v = { .d = a };
            set_fpr_double(t, fd, v.bits);
        }
        return TRUE;
    }
    if (funct >= 48) { /* c.cond: bit 0 unordered, 1 equal, 2 less */
        u32 cond = funct & 7;
        int result = (nan_a || nan_b) ? (cond & 1) : (((cond & 2) && a == b) || ((cond & 4) && a < b));
        if (result) { t->context.fpcsr |= FPCSR_C; } else { t->context.fpcsr &= ~FPCSR_C; }
        return TRUE;
    }
    return FALSE;
}

/* Where the branch at pc goes, as it would have (fpcsr from before its delay slot); whether it's one
 * this knows. */
static int branch_target(OSThread *t, u32 pc, u32 fpcsr, u32 *target) {
    u32 insn = *(u32 *) pc, op = insn >> 26, rs = (insn >> 21) & 31, rt = (insn >> 16) & 31;
    u32 taken_to = pc + 4 + ((s32) (s16) insn << 2), not_taken = pc + 8;
    s32 a = gpr_value(t, rs), b = gpr_value(t, rt);
    switch (op) {
        case 0x00: /* jr, jalr */
            if ((insn & 63) != 0x08 && (insn & 63) != 0x09) { return FALSE; }
            *target = gpr_value(t, rs);
            if ((insn & 63) == 0x09 && gpr(t, (insn >> 11) & 31)) { *gpr(t, (insn >> 11) & 31) = (s32) (pc + 8); }
            return TRUE;
        case 0x01: /* bltz, bgez and their likely and link forms */
            if (rt & 0x10) { *gpr(t, 31) = (s32) (pc + 8); }
            *target = ((rt & 1) ? a >= 0 : a < 0) ? taken_to : not_taken;
            return TRUE;
        case 0x02: case 0x03: /* j, jal */
            if (op == 0x03) { *gpr(t, 31) = (s32) (pc + 8); }
            *target = ((pc + 4) & 0xF0000000) | ((insn & 0x3FFFFFF) << 2);
            return TRUE;
        case 0x04: case 0x14: *target = a == b ? taken_to : not_taken; return TRUE;  /* beq(l) */
        case 0x05: case 0x15: *target = a != b ? taken_to : not_taken; return TRUE;  /* bne(l) */
        case 0x06: case 0x16: *target = a <= 0 ? taken_to : not_taken; return TRUE;  /* blez(l) */
        case 0x07: case 0x17: *target = a > 0 ? taken_to : not_taken; return TRUE;   /* bgtz(l) */
        case 0x11: /* bc1f, bc1t (and likely) */
            if (rs != 8) { return FALSE; }
            *target = (((fpcsr & FPCSR_C) != 0) == (rt & 1)) ? taken_to : not_taken;
            return TRUE;
    }
    return FALSE;
}

/* Does the operation the thread stopped on, if this can; whether it did. */
int n64_fpu_emulate(OSThread *t) {
    if (!(t->context.fpcsr & FPCSR_CE)) { return FALSE; }
    u32 pc = t->context.pc, fpcsr = t->context.fpcsr;
    int delay_slot = (t->context.cause & CAUSE_BD) != 0;
    u32 next;
    if (delay_slot && !branch_target(t, pc, fpcsr, &next)) { return FALSE; }
    if (!emulate_cop1(t, *(u32 *) (pc + (delay_slot ? 4 : 0)))) { return FALSE; }
    t->context.fpcsr &= ~FPCSR_CAUSE;
    t->context.pc = delay_slot ? next : pc + 4;
    if (gFpuEmulated++ < 16) {
        printf("FPU: did %08x at %08x for thread %d\n", *(u32 *) (pc + (delay_slot ? 4 : 0)),
               pc + (delay_slot ? 4 : 0), (int) t->id);
    }
    return TRUE;
}
