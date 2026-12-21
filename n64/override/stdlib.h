/* The console's <stdlib.h>: the heap (n64/src/libc.c) and what else coopdx's code calls. */
#pragma once
#include <stddef.h>
void *malloc(size_t size);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t size);
void free(void *p);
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
