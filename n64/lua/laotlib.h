/*
** The C library's functions Lua uses, its own (laotlib.c): the console's
** maths are the game's, in single precision, and its printf's floats
** aren't exact.
*/

#ifndef laotlib_h
#define laotlib_h

#include <stddef.h>

/* (luaconf.h's, which laotlib.c doesn't have) */
#if !defined(LUAI_COLD)
#if defined(TARGET_N64)
#define LUAI_COLD	__attribute__((long_call))
#else
#define LUAI_COLD
#endif
#endif

LUAI_COLD double laot_floor (double x);
LUAI_COLD double laot_ceil (double x);
LUAI_COLD double laot_fmod (double x, double y);
LUAI_COLD double laot_frexp (double x, int *e);
LUAI_COLD double laot_ldexp (double x, int e);
LUAI_COLD double laot_sin (double x);
LUAI_COLD double laot_cos (double x);
LUAI_COLD double laot_tan (double x);
LUAI_COLD double laot_asin (double x);
LUAI_COLD double laot_acos (double x);
LUAI_COLD double laot_atan2 (double y, double x);
LUAI_COLD double laot_exp (double x);
LUAI_COLD double laot_log (double x);
LUAI_COLD double laot_log2 (double x);
LUAI_COLD double laot_log10 (double x);
LUAI_COLD double laot_pow (double x, double y);
LUAI_COLD double laot_sinh (double x);
LUAI_COLD double laot_cosh (double x);
LUAI_COLD double laot_tanh (double x);

/* a decimal numeral (Lua reads hexadecimal ones itself) */
LUAI_COLD double laot_strtod (const char *s, char **end);

/* one format item, with what's around it (all Lua asks: 'l_sprintf') */
LUAI_COLD int laot_sprintf (char *s, size_t size, const char *format, ...);

/* 'math.random's numbers: 31 bits */
LUAI_COLD int laot_rand (void);
LUAI_COLD void laot_srand (unsigned int seed);

#endif
