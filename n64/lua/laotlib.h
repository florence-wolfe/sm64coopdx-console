/*
** The C library's functions Lua uses, its own (laotlib.c): the console's
** maths are the game's, in single precision, and its printf's floats
** aren't exact.
*/

#ifndef laotlib_h
#define laotlib_h

#include <stddef.h>

double laot_floor (double x);
double laot_ceil (double x);
double laot_fmod (double x, double y);
double laot_frexp (double x, int *e);
double laot_ldexp (double x, int e);
double laot_sin (double x);
double laot_cos (double x);
double laot_tan (double x);
double laot_asin (double x);
double laot_acos (double x);
double laot_atan2 (double y, double x);
double laot_exp (double x);
double laot_log (double x);
double laot_log2 (double x);
double laot_log10 (double x);
double laot_pow (double x, double y);
double laot_sinh (double x);
double laot_cosh (double x);
double laot_tanh (double x);

/* a decimal numeral (Lua reads hexadecimal ones itself) */
double laot_strtod (const char *s, char **end);

/* one format item, with what's around it (all Lua asks: 'l_sprintf') */
int laot_sprintf (char *s, size_t size, const char *format, ...);

/* 'math.random's numbers: 31 bits */
int laot_rand (void);
void laot_srand (unsigned int seed);

#endif
