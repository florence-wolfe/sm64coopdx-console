/* The console's <stdlib.h>: the heap (n64/src/libc.c) and what else coopdx's code calls. */
#pragma once
#include <stddef.h>
void *malloc(size_t size);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t size);
void free(void *p);
/* src/'s: coopdx's C and the game's, most of which doesn't look whether there was room (n64/src/lua_host.c) */
#ifdef N64_MENUS_C /* the menus' and popups': the game's, whoever has them made (half of one couldn't be drawn) */
extern int gN64HeapGames; /* n64/src/libc.c */
#define N64_GET(get) ({ gN64HeapGames = 1; void *got_ = (get); gN64HeapGames = 0; got_; })
#elif defined(N64_SHARED_C) /* the rest: with no room it asks again if Lua had garbage; else in a mod's call that's an error, as to Lua's
                             * own, and out of one it's NULL, as ever */
int n64_lua_make_room(void);
#define N64_GET(get) ({ void *got_; while ((got_ = (get)) == NULL && n64_lua_make_room()) {} got_; })
#endif
#ifdef N64_GET
#define malloc(size) N64_GET(malloc(size))
#define calloc(n, size) N64_GET(calloc(n, size))
#define realloc(p, size) N64_GET(realloc(p, size))
#endif
void qsort(void *base, size_t n, size_t size, int (*compare)(const void *, const void *));
int abs(int x);
int atoi(const char *s);
long strtol(const char *s, char **end, int base);
unsigned long strtoul(const char *s, char **end, int base);
double strtod(const char *s, char **end);
double atof(const char *s);
char *getenv(const char *name);
void exit(int status);
void abort(void) __attribute__((noreturn));
typedef struct { long quot; long rem; } ldiv_t;
typedef struct { long long quot; long long rem; } lldiv_t;
ldiv_t ldiv(long num, long denom);
lldiv_t lldiv(long long num, long long denom);
#define RAND_MAX 32767
int rand(void);
void srand(unsigned seed);
