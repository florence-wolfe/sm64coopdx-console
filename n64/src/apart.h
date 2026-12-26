/* What takes longer than a frame has, done apart from the game in the time its frames have left (n64/src/apart.c). */
#pragma once
#include <PR/ultratypes.h>
#include <stdbool.h>

extern bool gN64Apart; /* there's something */

/* `work` begun, as the frames have time, on a stack of its own; `turn` is called as the one or the other goes on, theirs (true) or the game's.
 * FALSE: there's no room for a stack, or something's being done already. */
bool n64_apart_begin(void (*work)(void), void (*turn)(bool works));
/* from the work, at a point where the game may go on: it does, if the turn's over; the next turn comes back here */
void n64_apart_pause(void);
/* the same, from where Lua may be in the middle of something: only if nothing else has its state (n64/src/lua_calls.c) */
void n64_lua_apart_alone(void);
/* whether the turn's over, for one that first makes ready to be left */
extern bool gN64ApartWorks; /* it's the work's turn */
extern u32 gN64ApartUntil;
#define N64_APART_OVER() (gN64ApartWorks && (s32) (osGetCount() - gN64ApartUntil) >= 0)
/* from the game: the work's not gone on with, the turn it had its last */
void n64_apart_drop(void);
/* from the game's loop, its frame drawn: the work has its turn, till a millisecond before the vblank the next frame is due at */
void n64_apart_frame(u32 due);
void n64_apart_turn(u32 counts); /* one now, of that many of the CPU's counts */

extern u8 *gN64StackEnd; /* of the stack that's in use, where it can grow no more */
#ifdef N64_AUTOPLAY
extern const void *gN64ApartAt; /* what it's done last, for the log */
extern u32 gN64ApartTurn, gN64ApartTurns; /* a test's: each turn's counts, if it's not 0; and how many there have been */
#define N64_APART_NONE 0x40000000 /* as gN64ApartTurn: nothing's done apart */
#endif
extern u32 gN64VblankTime; /* when the last vblank was (src/game/main.c) */
