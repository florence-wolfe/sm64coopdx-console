/* What takes longer than a frame has (a mod's scripts, as they're loaded: over a second), done apart from the game, on a stack of its own,
 * in the time that the frames have left, which they'd wait for the screen in (n64_apart_frame, from src/game/game_init.c's display_and_vsync).
 * It's the game's thread that does both, by turns: the work is left only at points it says it may be (n64_apart_pause), so what it does
 * between two of them is as one step to the game, and a frame is one to it. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "apart.h"
#include "buffers/buffers.h"
#include "game/main.h"

#define STACK 0x6000 /* bytes: a mod's calls are C's, and so are its scripts' in each other */
#define MS (46875000 / 1000)
#define VBLANK 783500 /* counts */
#define LEAST (3 * MS) /* a turn in a frame that has no time left: it'd never be done */

bool gN64Apart, gN64ApartWorks;
u32 gN64ApartUntil, gN64VblankTime;
u8 *gN64StackEnd = gThread5Stack;
static u8 *sStack;
static u32 sGames, sWorks; /* the stacks' pointers, while the other's in use */
static void (*sWork)(void);
static void (*sTurn)(bool);
static bool sDone;
#ifdef N64_AUTOPLAY
u32 gN64ApartTurn, gN64ApartTurns;
const void *gN64ApartAt;
#endif

void n64_apart_switch(u32 *from, u32 to); /* n64/asm/apart.s */
void n64_stack_mark(u8 *stack, u32 size); /* n64/src/frame.c */
u32 n64_stack_used(u8 *stack, u32 size);

#ifdef N64_AUTOPLAY
/* the longest that the work has gone on past its turn's end, and where it was left then */
static struct { u32 over; const void *at, *last; } sLongest[6];
static void longest(const void *at) {
    struct { u32 over; const void *at, *last; } one = { osGetCount() - gN64ApartUntil, at, gN64ApartAt }, was;
    gN64ApartAt = NULL;
    for (u32 i = 0; i < ARRAY_COUNT(sLongest); i++) {
        if (one.over <= sLongest[i].over) { continue; }
        memcpy(&was, &sLongest[i], sizeof(was));
        memcpy(&sLongest[i], &one, sizeof(one));
        one = was;
    }
}
#endif

/* the work's first function: there's none to go back to */
static void begin(void) {
    sWork();
    sDone = true;
    n64_apart_switch(&sWorks, sGames);
}

bool n64_apart_begin(void (*work)(void), void (*turn)(bool)) {
    void *n64_malloc_top(size_t size); /* n64/src/libc.c */
#ifdef N64_AUTOPLAY
    if (gN64ApartTurn == N64_APART_NONE) { return false; }
#endif
    if (gN64Apart || (sStack = n64_malloc_top(STACK)) == NULL) { return false; }
#ifdef N64_AUTOPLAY
    n64_stack_mark(sStack, STACK);
#endif
    /* as n64_apart_switch leaves a stack: 0x58 bytes, `begin` where it goes on; past them the 16 that a function has for its arguments */
    u32 end = ((u32) sStack + STACK) & ~7;
    u32 *left = (u32 *) (end - 16 - 0x58);
    bzero(left, 0x58);
    left[0x50 / 4] = (u32) begin;
    sWorks = (u32) left;
    sWork = work;
    sTurn = turn;
    sDone = false;
    gN64Apart = true;
    return true;
}

static void end(void) {
    gN64Apart = false;
#ifdef N64_AUTOPLAY
    printf("apart: its stack's deepest %u bytes of %u; the longest past a turn's end:", n64_stack_used(sStack, STACK), STACK);
    for (u32 i = 0; i < ARRAY_COUNT(sLongest); i++) { printf(" %u us %08x %08x", sLongest[i].over / 47, (u32) sLongest[i].at, (u32) sLongest[i].last); }
    printf("\n");
    bzero(sLongest, sizeof(sLongest));
#endif
    free(sStack);
    sStack = NULL;
}

void n64_apart_drop(void) {
    if (gN64Apart) { end(); }
}

void n64_apart_pause(void) {
    if (!N64_APART_OVER()) { return; }
#ifdef N64_AUTOPLAY
    longest(__builtin_return_address(0));
#endif
    n64_apart_switch(&sWorks, sGames);
}

void n64_apart_frame(u32 due) {
    s32 left = (s32) (due - gNumVblanks) * VBLANK - (s32) (osGetCount() - gN64VblankTime) - MS;
    n64_apart_turn(MAX(left, LEAST));
}

void n64_apart_turn(u32 counts) {
    sTurn(true);
    gN64ApartUntil = osGetCount() + counts;
#ifdef N64_AUTOPLAY
    if (gN64ApartTurn != 0) { gN64ApartUntil = osGetCount() + gN64ApartTurn; }
    gN64ApartTurns++;
#endif
    gN64ApartWorks = true;
    gN64StackEnd = sStack;
    n64_apart_switch(&sGames, sWorks);
    gN64StackEnd = gThread5Stack;
    gN64ApartWorks = false;
    if (sDone) { end(); }
    sTurn(false);
}
