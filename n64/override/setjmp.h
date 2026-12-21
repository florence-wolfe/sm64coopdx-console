/* The console's setjmp and longjmp (n64/asm/setjmp.s), Lua's errors'. $fp isn't kept: it's the display list's head
 * (src/game/game_init.h), which what longjmp leaves may have written past. */
#pragma once
typedef unsigned long long jmp_buf[12]; /* $f20-$f30 (doubles), then s0-s7, gp, sp, ra */
int setjmp(jmp_buf env) __attribute__((returns_twice));
void longjmp(jmp_buf env, int value) __attribute__((noreturn));
