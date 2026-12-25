/* The console's <string.h>: coopdx's (include/libc/string.h) declares only libultra's three; the rest are
 * n64/src/libc.c's. */
#ifndef STRING_H
#define STRING_H

#include <PR/ultratypes.h>

void *memcpy(void *dst, const void *src, size_t size);
void *memset(void *dst, int c, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *str);
char *strchr(const char *str, s32 ch);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strncpy(char *dst, const char *src, size_t n);
char *strstr(const char *haystack, const char *needle);
size_t strspn(const char *str, const char *set);
char *strpbrk(const char *str, const char *set);
void *memchr(const void *p, int c, size_t n);
char *strcpy(char *dst, const char *src);
char *strdup(const char *s);
#include <stdlib.h>
#ifdef N64_GET
#define strdup(s) ((char *) N64_GET(strdup(s)))
#endif
char *strtok(char *s, const char *separators);
char *strcat(char *dst, const char *src);
char *strncat(char *dst, const char *src, size_t n);
#include <strings.h>

/* GCC's own where it knows the size (a matrix's 64 bytes, a packet's field, a structure): stores in place
 * of a call, which -fno-builtin (n64/Makefile) had each be. The rest still call n64/src/libc.c's. */
#define memcpy __builtin_memcpy
#define memset __builtin_memset

#endif
