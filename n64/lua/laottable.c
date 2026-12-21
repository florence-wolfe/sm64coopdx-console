/*
** The runtime's functions that compiled code from mods' packs calls
** (laot.h's LAOT_FUNCTIONS): a jump to each, at an address of its own
** (n64/sm64.ld)
*/

#define laottable_c
#define LUA_CORE

#include "laot.h"

#if defined(TARGET_N64)

#define LAOT_JUMP(f)	"j " #f "\nnop\n"

__asm__ (
  ".section .laot_table, \"ax\"\n"
  ".set push\n"
  ".set noreorder\n"
  ".globl laot_table\n"
  "laot_table:\n"
  LAOT_FUNCTIONS(LAOT_JUMP)
  ".set pop\n"
  ".text\n"
);

#endif
