/* The console's map of integers to pointers (data/dynos_cmap.cpp.h, a C++ map on PC): a sorted array. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "macros.h"
#include "data/dynos_cmap.cpp.h"

struct Entry { int64_t key; void *value; };
struct HMap {
    struct Entry *entries;
    u32 count, capacity;
    u32 iterator;
};

void *hmap_create(UNUSED bool useUnordered) {
    return calloc(1, sizeof(struct HMap));
}

/* Where the key is, or would go. */
static u32 find(struct HMap *m, int64_t key) {
    u32 lo = 0, hi = m->count;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (m->entries[mid].key < key) { lo = mid + 1; } else { hi = mid; }
    }
    return lo;
}

void *hmap_get(void *map, int64_t key) {
    struct HMap *m = map;
    if (!m) { return NULL; }
    u32 i = find(m, key);
    return i < m->count && m->entries[i].key == key ? m->entries[i].value : NULL;
}

void hmap_put(void *map, int64_t key, void *value) {
    struct HMap *m = map;
    if (!m) { return; }
    u32 i = find(m, key);
    if (i < m->count && m->entries[i].key == key) {
        m->entries[i].value = value;
        return;
    }
    if (m->count == m->capacity) {
        u32 capacity = m->capacity ? m->capacity * 2 : 32;
        struct Entry *entries = realloc(m->entries, capacity * sizeof(struct Entry));
        if (!entries) { return; }
        m->entries = entries;
        m->capacity = capacity;
    }
    memmove(&m->entries[i + 1], &m->entries[i], (m->count - i) * sizeof(struct Entry));
    m->entries[i].key = key;
    m->entries[i].value = value;
    m->count++;
}

void hmap_del(void *map, int64_t key) {
    struct HMap *m = map;
    if (!m) { return; }
    u32 i = find(m, key);
    if (i < m->count && m->entries[i].key == key) {
        memmove(&m->entries[i], &m->entries[i + 1], (m->count - i - 1) * sizeof(struct Entry));
        m->count--;
    }
}

void hmap_clear(void *map) {
    struct HMap *m = map;
    if (m) { m->count = 0; }
}

void hmap_destroy(void *map) {
    struct HMap *m = map;
    if (!m) { return; }
    free(m->entries);
    free(m);
}

size_t hmap_len(void *map) {
    struct HMap *m = map;
    return m ? m->count : 0;
}

void *hmap_begin(void *map) {
    struct HMap *m = map;
    if (!m || m->count == 0) { return NULL; }
    m->iterator = 0;
    return m->entries[0].value;
}

void *hmap_next(void *map) {
    struct HMap *m = map;
    if (!m || ++m->iterator >= m->count) { return NULL; }
    return m->entries[m->iterator].value;
}
