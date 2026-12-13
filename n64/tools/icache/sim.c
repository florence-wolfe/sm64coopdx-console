/* The instruction cache's misses in traced frames with the code's sections at given addresses, for icache.py
 * (which compiles this): Ares's cache, 512 lines of 32 bytes, each at one place. */
#include <stdint.h>
#include <string.h>

/* A block of code that ran: its section, the offset in it, and the length. */
typedef struct {
    uint32_t section, offset, length;
} Span;

static int run(const Span *spans, int from, int to, const uint32_t *base, uint32_t *cache) {
    int misses = 0;
    for (int i = from; i < to; i++) {
        uint32_t start = base[spans[i].section] + spans[i].offset;
        uint32_t last = (start + spans[i].length - 1) >> 5;
        for (uint32_t line = start >> 5; line <= last; line++) {
            if (cache[line & 511] != line) {
                cache[line & 511] = line;
                misses++;
            }
        }
    }
    return misses;
}

/* marks: for each trace, the span it starts at, the one its measured frame does, the one that frame's drawing
 * does, and its end. out: each trace's misses in the measured frame's logic and in its drawing; what runs
 * before the frame only fills the cache. */
void sim(const Span *spans, const int32_t *marks, int traces, const uint32_t *base, int32_t *out) {
    for (int t = 0; t < traces; t++) {
        const int32_t *m = &marks[4 * t];
        uint32_t cache[512];
        memset(cache, 0xff, sizeof(cache));
        run(spans, m[0], m[1], base, cache);
        out[2 * t] = run(spans, m[1], m[2], base, cache);
        out[2 * t + 1] = run(spans, m[2], m[3], base, cache);
    }
}
