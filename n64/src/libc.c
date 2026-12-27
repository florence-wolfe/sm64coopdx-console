/* The console's C library: what coopdx calls that libultra doesn't have. The heap is the RAM between the
 * buffers and the asset regions (n64/sm64.ld); printf goes to the IS-Viewer, which Ares shows. */
#include <ultra64.h>
#include "PR/R4300.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "macros.h"

#define ALIGN16(x) (((x) + 15) & ~15)

extern u8 _heapStart[], _heapEnd[];
OSIntMask __osDisableInt(void);
void __osRestoreInt(OSIntMask mask);
s32 _Printf(char *(*prout)(char *, const char *, size_t), char *dst, const char *fmt, va_list args);

/* ---- the heap ----
 * The smallest there's room in of a list of the free blocks: the big ones stay for what's big (a mod's model), where Lua's
 * chunks of 4 KB left pieces of them. Each block starts with a header (16 bytes, so what malloc
 * returns is 16-aligned) that knows the block before it, so freeing merges a block with both free
 * neighbours. malloc and free run with interrupts off: the game and audio threads can both call them. */

struct Block {
    u32 size;     /* the whole block's, header included: a multiple of 16 */
    u32 prevSize; /* the block before's, 0 for the first */
    u32 used;     /* 0: free; MODS: taken in a mod's call */
#define MODS 2
    u32 caller; /* where it was allocated from, for heap_report */
};
struct FreeBlock {
    struct Block header;
    struct FreeBlock *next, *prev;
};

#define HEADER sizeof(struct Block)
#define MIN_BLOCK sizeof(struct FreeBlock)

static struct FreeBlock *sFree;
static u8 *sHeapEnd;
u32 gHeapUsed; /* bytes in use, headers included */
u32 gHeapPeak; /* the most there were: within a frame too, as when a level loads; but Lua's copies of its code */
static u32 sModsUsed; /* those of them that mods' calls took */
int gN64HeapGames; /* what's asked for is the game's, in a mod's call too (n64/override/stdlib.h) */

static struct Block *next_block(struct Block *b) {
    u8 *next = (u8 *) b + b->size;
    return next < sHeapEnd ? (struct Block *) next : NULL;
}

static void list_remove(struct FreeBlock *f) {
    if (f->prev) { f->prev->next = f->next; } else { sFree = f->next; }
    if (f->next) { f->next->prev = f->prev; }
}

static void list_add(struct FreeBlock *f) {
    f->prev = NULL;
    f->next = sFree;
    if (sFree) { sFree->prev = f; }
    sFree = f;
}

static void heap_init(void) {
    u8 *start = (u8 *) ALIGN16((uintptr_t) _heapStart);
    sHeapEnd = (u8 *) ((uintptr_t) _heapEnd & ~15);
    struct FreeBlock *f = (struct FreeBlock *) start;
    f->header.size = sHeapEnd - start;
    f->header.prevSize = 0;
    f->header.used = FALSE;
    list_add(f);
}

/* What's free of it, and what the game itself has of it: neither a mod's call's nor Lua's copies of its code */
u32 n64_heap_left(void) {
    return (u32) (_heapEnd - _heapStart) - gHeapUsed;
}
u32 n64_heap_games(void) {
    extern u32 gN64LuaCodeHeap; /* n64/src/lua_code.c */
    return gHeapUsed - sModsUsed - gN64LuaCodeHeap;
}

/* from the smallest free block there's room in, or `top`: at the end of the highest one; `used` TRUE, or MODS */
static void *heap_take(size_t size, void *caller, int top, u32 used) {
    OSIntMask mask = __osDisableInt();
    if (sHeapEnd == NULL) { heap_init(); }
    u32 need = ALIGN16(size) + HEADER;
    if (need < MIN_BLOCK) { need = MIN_BLOCK; }
    struct FreeBlock *f = NULL;
    for (struct FreeBlock *b = sFree; b != NULL && (top || f == NULL || f->header.size != need); b = b->next) {
        if (b->header.size >= need && (f == NULL || (top ? b > f : b->header.size < f->header.size))) { f = b; }
    }
    if (f == NULL) {
        __osRestoreInt(mask);
        return NULL;
    }
    struct Block *b = &f->header;
    if (top && b->size - need >= MIN_BLOCK) { /* the rest of it stays in the list */
        struct Block *after = next_block(b);
        if (after) { after->prevSize = need; }
        b->size -= need;
        u32 before = b->size;
        b = (struct Block *) ((u8 *) b + before);
        b->size = need;
        b->prevSize = before;
    } else {
        list_remove(f);
    }
    if (b->size - need >= MIN_BLOCK) {
        struct FreeBlock *rest = (struct FreeBlock *) ((u8 *) b + need);
        rest->header.size = b->size - need;
        rest->header.prevSize = need;
        rest->header.used = FALSE;
        b->size = need;
        struct Block *after = next_block(&rest->header);
        if (after) { after->prevSize = rest->header.size; }
        list_add(rest);
    }
    b->used = used;
    b->caller = (u32) caller;
    gHeapUsed += b->size;
    if (used == MODS) { sModsUsed += b->size; }
    extern u32 gN64LuaCodeHeap; /* n64/src/lua_code.c: given back when there's no room (heap_alloc) */
    if (gHeapUsed - gN64LuaCodeHeap > gHeapPeak) { gHeapPeak = gHeapUsed - gN64LuaCodeHeap; }
    __osRestoreInt(mask);
    return (u8 *) b + HEADER;
}

static void *heap_alloc(size_t size, void *caller) {
    int n64_lua_code_release(void); /* n64/src/lua_code.c: what it has only copies in */
    int n64_lua_trim(void);         /* n64/src/lua_host.c: what Lua has and doesn't use */
    int n64_lua_calling(void);      /* and whether a mod asks, which can't have all of it */
    int n64_lua_may_have(size_t size, int release);
    int mods = !gN64HeapGames && n64_lua_calling();
    void *p = NULL;
    do {
        if (!mods || n64_lua_may_have(size, FALSE)) { p = heap_take(size, caller, FALSE, mods ? MODS : TRUE); }
    } while (p == NULL && (((!mods || n64_lua_may_have(size, TRUE)) && n64_lua_code_release()) || n64_lua_trim()));
    if (p == NULL) { printf("heap: no room for %u bytes, from %08x\n", (u32) size, (u32) caller); }
    return p;
}

void *malloc(size_t size) {
    return heap_alloc(size, __builtin_return_address(0));
}

/* at the heap's top, where they're together; NULL, no more said of it, if there's no room */
void *n64_malloc_top(size_t size) {
    return heap_take(size, __builtin_return_address(0), TRUE, TRUE);
}

void free(void *p) {
    if ((u32) p < K0BASE) { return; } /* none, or in the cartridge: a list of a mod's (n64/lua/lobject.h) */
    OSIntMask mask = __osDisableInt();
    struct Block *b = (struct Block *) ((u8 *) p - HEADER);
    if (!b->used) { /* its list would go round, and what looks through it for ever */
        __osRestoreInt(mask);
        printf("heap: freed twice, the second time from %08x\n", (u32) __builtin_return_address(0));
        return;
    }
    gHeapUsed -= b->size;
    if (b->used == MODS) { sModsUsed -= b->size; }
    b->used = FALSE;
    struct Block *after = next_block(b);
    if (after && !after->used) {
        list_remove((struct FreeBlock *) after);
        b->size += after->size;
    }
    if (b->prevSize != 0) {
        struct Block *before = (struct Block *) ((u8 *) b - b->prevSize);
        if (!before->used) {
            before->size += b->size;
            b = before; /* already in the list */
            after = next_block(b);
            if (after) { after->prevSize = b->size; }
            __osRestoreInt(mask);
            return;
        }
    }
    after = next_block(b);
    if (after) { after->prevSize = b->size; }
    list_add((struct FreeBlock *) b);
    __osRestoreInt(mask);
}

void n64_report_begin(void); /* n64/src/report.c */
void n64_report(const char *fmt, ...);
void n64_report_callers(u32 sp);

/* The heap's state, for failures: what's used and free, the largest free block, a map of it, a
 * character for each 16 KB ('#' all used, '.' all free, '+' some of each), and the used blocks of 8 KB
 * or more, with where they were allocated from. */
static void heap_report(void) {
    u32 freeBytes = 0, freeBlocks = 0, largest = 0;
    char map[96];
    u32 cells = 0;
    u8 *start = (u8 *) ALIGN16((uintptr_t) _heapStart);
    for (u8 *cell = start; cell < sHeapEnd && cells < sizeof(map) - 1; cell += 0x4000) {
        map[cells++] = '?';
    }
    map[cells] = '\0';
    for (struct Block *b = (struct Block *) start; b != NULL; b = next_block(b)) {
        if (!b->used) {
            freeBytes += b->size;
            freeBlocks++;
            if (b->size > largest) { largest = b->size; }
        }
        u32 first = ((u8 *) b - start) / 0x4000, last = ((u8 *) b + b->size - 1 - start) / 0x4000;
        for (u32 c = first; c <= last && c < cells; c++) {
            char mark = b->used ? '#' : '.';
            map[c] = map[c] == '?' || map[c] == mark ? mark : '+';
        }
    }
    n64_report("heap: %u used, %u free in %u blocks, the largest %u", gHeapUsed, freeBytes, freeBlocks, largest);
    n64_report("heap: %s", map);
    for (struct Block *b = (struct Block *) start; b != NULL; b = next_block(b)) {
        if (b->used && b->size >= 0x2000) {
            n64_report("heap: %08x %6u from %08x", (u32) b, b->size, b->caller);
        }
    }
}

#ifdef N64_AUTOPLAY
/* For the tests' logs: the heap's blocks in use by where they were asked for, those that take most first */
void n64_heap_log(void) {
    static struct { u32 caller, count, bytes; } sBy[256];
    u32 callers = 0, freeBytes = 0, largest = 0;
    for (struct Block *b = (struct Block *) ALIGN16((uintptr_t) _heapStart); b != NULL; b = next_block(b)) {
        if (!b->used) {
            freeBytes += b->size;
            largest = b->size > largest ? b->size : largest;
            continue;
        }
        u32 i = 0;
        while (i < callers && sBy[i].caller != b->caller) { i++; }
        if (i == callers) {
            if (callers == ARRAY_COUNT(sBy)) { continue; }
            sBy[callers].caller = b->caller;
            sBy[callers].count = sBy[callers].bytes = 0;
            callers++;
        }
        sBy[i].count++;
        sBy[i].bytes += b->size;
    }
    printf("heap: %u used, %u free, the largest %u\n", gHeapUsed, freeBytes, largest);
    for (u32 n = 0; n < 24; n++) {
        u32 most = 0;
        for (u32 i = 1; i < callers; i++) { most = sBy[i].bytes > sBy[most].bytes ? i : most; }
        if (callers == 0 || sBy[most].bytes == 0) { break; }
        printf("heap: %7u in %4u from %08x\n", sBy[most].bytes, sBy[most].count, sBy[most].caller);
        sBy[most].bytes = 0;
    }
}
#endif

void n64_frag(void) {
    static const u32 sizes[] = { 64, 256, 1024, 4112, 16400, 65536, 0xFFFFFFFF }; u32 n[7] = { 0 }, bytes[7] = { 0 };
    static struct { u32 caller, n, bytes; } c[96]; bzero(c, sizeof(c));
    for (struct Block *b = (struct Block *) ALIGN16((uintptr_t) _heapStart); b != NULL; b = next_block(b)) {
        if (!b->used) { u32 i = 0; while (b->size > sizes[i]) { i++; } n[i]++; bytes[i] += b->size; continue; }
        u32 i = 0; while (i < 95 && c[i].caller != 0 && c[i].caller != b->caller) { i++; } c[i].caller = b->caller; c[i].n++; c[i].bytes += b->size;
    }
    static u32 sOnce; if (!sOnce) { sOnce = 1; u32 k = 0, run = 0; for (struct Block *b = (struct Block *) ALIGN16((uintptr_t) _heapStart); b != NULL && k < 400; b = next_block(b)) { if (b->size == 4096 && b->used) { run = 6; } if (run) { run--; if (k % 10 == 0) { printf("\nseq:"); } k++; printf(" %s%u", b->used ? b->size == 4096 ? "C" : "u" : "FREE", b->size); if (b->used && b->size != 4096) { printf("@%x", b->caller); } } } printf("\n"); }
    printf("frag: used %u, free", gHeapUsed); for (u32 i = 0; i < 7; i++) { printf(" <=%u: %u, %u;", sizes[i], n[i], bytes[i]); } printf("\n");
    for (u32 i = 0; i < 95 && c[i].caller; i++) { if (c[i].bytes > 3000) { printf("frag: by %08x: %u, %u\n", c[i].caller, c[i].n, c[i].bytes); } }
}

void *calloc(size_t n, size_t size) {
    void *p = heap_alloc(n * size, __builtin_return_address(0));
    if (p) { memset(p, 0, n * size); }
    return p;
}

void *realloc(void *p, size_t size) {
    if (p == NULL) { return heap_alloc(size, __builtin_return_address(0)); }
    if (size == 0) { free(p); return NULL; }
    struct Block *b = (struct Block *) ((u8 *) p - HEADER);
    if (b->size - HEADER >= size) { return p; }
    void *q = heap_alloc(size, __builtin_return_address(0));
    if (q) {
        memcpy(q, p, b->size - HEADER);
        free(p);
    }
    return q;
}

/* ---- strings ---- */

/* By words where the addresses allow: coopdx copies and clears matrices (64 bytes) and display list
 * memory all the time. (libultra's memcpy, n64/lib/src/string.c, goes a byte at a time.) */
#undef memcpy /* the functions themselves (n64/override/string.h) */
#undef memset
/* A word wherever it is (lwl and lwr). */
struct Unaligned32 { u32 word; } __attribute__((packed));

/* A word at a time once the destination is aligned, read from a source that isn't as well: the link's
 * datagrams go 3 bytes into their packet (n64/src/link_sc64.c), and a packet's fields anywhere in it
 * (src/pc/network/packets/packet_read_write.c), which a byte at a time cost the frame 0.2 ms. */
void *memcpy(void *dst, const void *src, size_t n) {
    u8 *d = dst;
    const u8 *s = src;
    if (n >= 8) {
        for (; (uintptr_t) d & 3; n--) { *d++ = *s++; }
        if (((uintptr_t) s & 3) == 0) {
            for (; n >= 16; n -= 16, d += 16, s += 16) {
                u32 a = ((const u32 *) s)[0], b = ((const u32 *) s)[1], c = ((const u32 *) s)[2], e = ((const u32 *) s)[3];
                ((u32 *) d)[0] = a;
                ((u32 *) d)[1] = b;
                ((u32 *) d)[2] = c;
                ((u32 *) d)[3] = e;
            }
            for (; n >= 4; n -= 4, d += 4, s += 4) {
                *(u32 *) d = *(const u32 *) s;
            }
        } else {
            for (; n >= 4; n -= 4, d += 4, s += 4) {
                *(u32 *) d = ((const struct Unaligned32 *) s)->word;
            }
        }
    }
    while (n--) { *d++ = *s++; }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    u8 *d = dst;
    if (((uintptr_t) d & 3) == 0) {
        u32 word = (u8) c * 0x01010101u;
        for (; n >= 16; n -= 16, d += 16) {
            ((u32 *) d)[0] = word;
            ((u32 *) d)[1] = word;
            ((u32 *) d)[2] = word;
            ((u32 *) d)[3] = word;
        }
        for (; n >= 4; n -= 4, d += 4) {
            *(u32 *) d = word;
        }
    }
    while (n--) { *d++ = c; }
    return dst;
}

/* memset(dst, 0, n) for memory that isn't in the data cache (a new object's fields): the cache's lines (16
 * bytes) wholly within it are claimed without their read from RAM (the CPU's Create Dirty Exclusive, as
 * src/game/memory.c's display lists'), then written whole. */
void n64_zero_new(void *dst, size_t n) {
    u8 *d = dst, *end = d + n;
    u32 *line = (u32 *) (((uintptr_t) d + 15) & ~15), *last = (u32 *) ((uintptr_t) end & ~15);
    if (line >= last) {
        memset(dst, 0, n);
        return;
    }
    memset(d, 0, (u8 *) line - d);
    for (; line < last; line += 4) {
        __asm__ volatile("cache 0xD, 0(%0)" : : "r"(line));
        line[0] = 0;
        line[1] = 0;
        line[2] = 0;
        line[3] = 0;
    }
    memset(last, 0, end - (u8 *) last);
}

void *memmove(void *dst, const void *src, size_t n) {
    u8 *d = dst;
    const u8 *s = src;
    s32 words = (((uintptr_t) d | (uintptr_t) s) & 3) == 0;
    if (d < s) {
        for (; words && n >= 4; n -= 4, d += 4, s += 4) { *(u32 *) d = *(const u32 *) s; }
        while (n--) { *d++ = *s++; }
    } else {
        d += n;
        s += n;
        for (; words && n % 4 != 0; n--) { *--d = *--s; }
        for (; words && n != 0; n -= 4) {
            d -= 4;
            s -= 4;
            *(u32 *) d = *(const u32 *) s;
        }
        while (n--) { *--d = *--s; }
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const u8 *x = a, *y = b;
    for (; n > 0; n--, x++, y++) {
        if (*x != *y) { return *x - *y; }
    }
    return 0;
}

size_t strlen(const char *s) {
    const char *p = s;
    while (*p) { p++; }
    return p - s;
}

char *strchr(const char *s, s32 c) {
    for (; *s != (char) c; s++) {
        if (*s == '\0') { return NULL; }
    }
    return (char *) s;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (u8) *a - (u8) *b;
}

int strncmp(const char *a, const char *b, size_t n) {
    for (; n > 0; n--, a++, b++) {
        if (*a != *b || *a == '\0') { return (u8) *a - (u8) *b; }
    }
    return 0;
}

char *strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i] != '\0'; i++) { dst[i] = src[i]; }
    for (; i < n; i++) { dst[i] = '\0'; }
    return dst;
}

char *strstr(const char *haystack, const char *needle) {
    size_t n = strlen(needle);
    for (; *haystack != '\0'; haystack++) {
        if (strncmp(haystack, needle, n) == 0) { return (char *) haystack; }
    }
    return n == 0 ? (char *) haystack : NULL;
}

size_t strspn(const char *s, const char *set) {
    const char *p = s;
    while (*p && strchr(set, *p)) { p++; }
    return p - s;
}

char *strpbrk(const char *s, const char *set) {
    for (; *s; s++) {
        if (strchr(set, *s)) { return (char *) s; }
    }
    return NULL;
}

void *memchr(const void *p, int c, size_t n) {
    for (const u8 *s = p; n > 0; n--, s++) {
        if (*s == (u8) c) { return (void *) s; }
    }
    return NULL;
}

char *strcpy(char *dst, const char *src) {
    memcpy(dst, src, strlen(src) + 1);
    return dst;
}

char *strdup(const char *s) {
    size_t size = strlen(s) + 1;
    char *copy = malloc(size);
    return copy != NULL ? memcpy(copy, s, size) : NULL;
}

char *strcat(char *dst, const char *src) {
    strcpy(dst + strlen(dst), src);
    return dst;
}

char *strncat(char *dst, const char *src, size_t n) {
    char *end = dst + strlen(dst);
    for (; n > 0 && *src != '\0'; n--) { *end++ = *src++; }
    *end = '\0';
    return dst;
}

char *strtok(char *s, const char *separators) {
    static char *sNext;
    if (s == NULL) { s = sNext; }
    s += strspn(s, separators);
    if (*s == '\0') {
        sNext = s;
        return NULL;
    }
    sNext = strpbrk(s, separators);
    if (sNext == NULL) {
        sNext = s + strlen(s);
    } else {
        *sNext++ = '\0';
    }
    return s;
}

/* ---- formatting (libultra's _Printf) ----
 * snprintf keeps its limit where the output function can see it: not reentrant, which the game's
 * threads don't need (they don't format at the same time). */

/* Where the output goes and where it must stop. _Printf hands its output function back whatever pointer
 * it returned, so this travels as one, per call: threads can format at once (n64/src/profile.c). */
struct Limited {
    char *pos, *limit;
};

static char *prout_limited(char *state, const char *src, size_t count) {
    struct Limited *out = (struct Limited *) state;
    size_t room = out->limit - out->pos;
    if (count > room) { count = room; }
    memcpy(out->pos, src, count);
    out->pos += count;
    return state;
}

int vsnprintf(char *dst, size_t size, const char *fmt, va_list args) {
    struct Limited out = { dst, size > 0 ? dst + size - 1 : dst };
    s32 written = _Printf(prout_limited, (char *) &out, fmt, args);
    if (size > 0) {
        dst[written < 0 ? 0 : (size_t) written < size - 1 ? (size_t) written : size - 1] = '\0';
    }
    return written;
}

int snprintf(char *dst, size_t size, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(dst, size, fmt, args);
    va_end(args);
    return written;
}

/* The IS-Viewer. Ares prints the text at the start of its buffer when its length is written. A SummerCart64
 * (firmware v2.20, sw/controller/src/isv.c; as sm64-splitscreen-online's src/isviewer.c does) polls a ring
 * in its memory instead: the token "IS64" at +0x00, its read pointer at +0x04 (moved past what it has
 * sent over USB), the write pointer at +0x14, the ring from +0x20; the console can write there only while
 * the cartridge's ROM write is on and `sc64deployer debug --isv 0x03FF0000` listens, until then what it
 * writes doesn't read back and its lines are lost. A line is padded to whole words with NULs, and dropped
 * when the ring is full: the game never waits on its log. */
#define PI_STATUS (*(volatile u32 *) 0xA4600010)
#define ISV_TOKEN_WORD (*(volatile u32 *) 0xB3FF0000)
#define ISV_READ_POINTER (*(volatile u32 *) 0xB3FF0004)
#define ISV_WRITE_LEN (*(volatile u32 *) 0xB3FF0014) /* the SummerCart64's write pointer */
#define ISV_BUFFER ((volatile u32 *) 0xB3FF0020)
#define ISV_TOKEN 0x49533634 /* "IS64" */
#define ISV_RING_SIZE (0x10000 - 0x20)
/* Whether the cartridge is a SummerCart64: its identifier register, which its key unlocks. */
#define SC64_IDENTIFIER (*(volatile u32 *) 0xBFFF000C)
#define SC64_KEY (*(volatile u32 *) 0xBFFF0010)
#define SC64_ID 0x53437632 /* "SCv2" */

static void pi_wait(void) {
    while (PI_STATUS & 3) {}
}

static u32 isv_word(const char *s, u32 len, u32 i) {
    u32 word = 0;
    for (u32 j = 0; j < 4; j++) {
        word = (word << 8) | (i + j < len ? (u8) s[i + j] : 0);
    }
    return word;
}

static void sc64_write(const char *s, u32 len) {
    static s32 sListening;
    static u32 sWritePointer;
    pi_wait();
    ISV_TOKEN_WORD = ISV_TOKEN;
    pi_wait();
    if (ISV_TOKEN_WORD != ISV_TOKEN) {
        sListening = FALSE;
        return;
    }
    pi_wait();
    u32 readPointer = ISV_READ_POINTER;
    if (!sListening) {
        /* the last line wasn't written: the ring goes on from where its last writer left it (an earlier
         * run, or this one before the computer stopped listening) */
        pi_wait();
        sWritePointer = ISV_WRITE_LEN;
    }
    if (readPointer >= ISV_RING_SIZE || sWritePointer >= ISV_RING_SIZE || ((readPointer | sWritePointer) & 3)) {
        /* whatever the memory held when it was powered on: the cartridge sends nothing while a pointer is
         * beyond the ring, so its own last */
        readPointer = sWritePointer = 0;
        pi_wait();
        ISV_WRITE_LEN = 0;
        pi_wait();
        ISV_READ_POINTER = 0;
    }
    u32 used = (sWritePointer + ISV_RING_SIZE - readPointer) % ISV_RING_SIZE;
    if (used + ((len + 3) & ~3) >= ISV_RING_SIZE) { return; }
    for (u32 i = 0; i < len; i += 4) {
        pi_wait();
        ISV_BUFFER[sWritePointer / 4] = isv_word(s, len, i);
        sWritePointer = (sWritePointer + 4) % ISV_RING_SIZE;
    }
    pi_wait();
    ISV_WRITE_LEN = sWritePointer;
    /* Whether the line was written: the token reads back from a cartridge that isn't letting the console
     * write, too, once a run has left it there. The console took itself to be writing then, and moved its
     * own pointer on; when the computer began to listen the cartridge, its pointers still the earlier
     * run's, sent all that lay between: that run's lines at the start of this one's log. */
    pi_wait();
    sListening = ISV_WRITE_LEN == sWritePointer;
}

static void isv_write(const char *s, u32 len) {
    static enum { UNCHECKED, SUMMERCART64, OTHER } sCartridge;
    OSIntMask mask = __osDisableInt();
    if (sCartridge == UNCHECKED) {
        static const u32 sUnlock[] = { 0, 0x5F554E4C, 0x4F434B5F }; /* "_UNLOCK_" */
        for (u32 i = 0; i < ARRAY_COUNT(sUnlock); i++) {
            pi_wait();
            SC64_KEY = sUnlock[i];
        }
        pi_wait();
        sCartridge = SC64_IDENTIFIER == SC64_ID ? SUMMERCART64 : OTHER;
    }
    if (sCartridge == SUMMERCART64) {
        sc64_write(s, len);
    } else {
        for (u32 i = 0; i < len; i += 4) {
            pi_wait();
            ISV_BUFFER[i / 4] = isv_word(s, len, i);
        }
        pi_wait();
        ISV_WRITE_LEN = len;
    }
    pi_wait();
    __osRestoreInt(mask);
}

int vprintf(const char *fmt, va_list args) {
    char line[256];
    int written = vsnprintf(line, sizeof(line), fmt, args);
    isv_write(line, strlen(line));
    return written;
}

int printf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int written = vprintf(fmt, args);
    va_end(args);
    return written;
}

int fprintf(FILE *file, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int written = vprintf(fmt, args);
    va_end(args);
    return written;
}

/* What went wrong, in the log, then stop. */
void n64_fatal(const char *message, u32 a, u32 b) {
    extern u32 gGlobalTimer;
    extern s16 gCurrLevelNum, gCurrAreaIndex;
    n64_report_begin();
    n64_report("FATAL: %s (0x%x, 0x%x)", message, a, b);
    n64_report("frame %u, level %d area %d", gGlobalTimer, gCurrLevelNum, gCurrAreaIndex);
    n64_report_callers((u32) __builtin_frame_address(0));
    if (sHeapEnd != NULL) { heap_report(); }
    __osDisableInt();
    while (TRUE) {}
}

void abort(void) { n64_fatal("abort, from", (u32) __builtin_return_address(0), 0); while (TRUE) {} }

/* ---- doubles from 64-bit integers and to them, which the compiler calls (its own library's are for another ABI) ---- */

double __floatdidf(long long n) { return (double) (s32) (n >> 32) * 4294967296.0 + (double) (u32) n; }
unsigned long long __fixunsdfdi(double x) {
    u32 high = x / 4294967296.0;
    return (unsigned long long) high << 32 | (u32) (x - (double) high * 4294967296.0);
}
long long __fixdfdi(double x) { return x < 0 ? -__fixunsdfdi(-x) : __fixunsdfdi(x); }

/* ---- files: the console has none ---- */

FILE *fopen(const char *path, const char *mode) { return NULL; }
int fclose(FILE *file) { return 0; }
int remove(const char *path) { return -1; }

/* ---- the rest ---- */

static u32 sRandom = 1;
int rand(void) {
    sRandom = sRandom * 1103515245 + 12345;
    return (sRandom >> 16) & RAND_MAX;
}
void srand(unsigned seed) { sRandom = seed; }

int abs(int x) { return x < 0 ? -x : x; }
/* no clock: the time since the console came on, from the start of 2026 */
struct tm *localtime(const time_t *t) {
    static struct tm sTime;
    sTime.tm_sec = *t % 60, sTime.tm_min = *t / 60 % 60, sTime.tm_hour = *t / 3600 % 24;
    sTime.tm_mday = 1, sTime.tm_mon = 0, sTime.tm_year = 2026 - 1900;
    return &sTime;
}

time_t time(time_t *t) {
    time_t now = (time_t) (osGetTime() / 46875000); /* the CPU counter's rate */
    if (t) { *t = now; }
    return now;
}
