/*
** Where the console's game has its table of the functions compiled Lua
** calls (laot.h, laottable.c; n64/sm64.ld): mods' packs are compiled
** for it, so it never moves.
*/
#ifndef laottable_h
#define laottable_h
#define LAOT_TABLE	0x80000500
#endif
