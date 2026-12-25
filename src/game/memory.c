#include <PR/ultratypes.h>
#include <string.h>

#include "memory.h"
#include "game_init.h" // gMarioAnims
#include "print.h"
#include "pc/debuglog.h"

// Alignment to a data size
#define ALIGN_UP(val, align) (((val) + ((align) - 1)) & ~((align) - 1))

  //////////////////
 // dynamic pool //
//////////////////

struct DynamicPool *gLevelPool = NULL;

struct DynamicPool* dynamic_pool_init(void) {
    struct DynamicPool* pool = malloc(sizeof(struct DynamicPool));
    if (!pool) { return NULL; }
    pool->usedSpace = 0;
    pool->tail = NULL;
    pool->nextFree = NULL;
#ifdef TARGET_N64
    pool->arena = pool->arenaEnd = NULL;
    pool->overflowed = false;
    pool->next = pool->end = NULL;
#endif
    return pool;
}

void* dynamic_pool_alloc(struct DynamicPool *pool, u32 size) {
    if (!pool) { return NULL; }
#ifdef TARGET_N64
    if (pool->arena != NULL) {
        u8 *p = (u8 *) ALIGN_UP((uintptr_t) pool->arena, 8);
        if (p + size > pool->arenaEnd) {
            pool->overflowed = true;
            return NULL;
        }
        pool->arena = p + size;
        pool->usedSpace += size;
        memset(p, 0, size);
        return p;
    }
    // a level's small ones (1500, its graph nodes mostly) from blocks, where each of its own took the heap's 16 bytes and a
    // node more; they go with the pool only
    if (size <= DYNAMIC_POOL_SMALL) {
        size = ALIGN_UP(size, 8);
        if (pool->next == NULL || (u32) (pool->end - pool->next) < size) {
            u8 *block = dynamic_pool_alloc(pool, DYNAMIC_POOL_BLOCK);
            if (!block) { return NULL; }
            pool->next = block;
            pool->end = block + DYNAMIC_POOL_BLOCK;
        }
        void *p = pool->next;
        pool->next += size;
        return p;
    }
#endif

    size_t header = ALIGN_UP(sizeof(struct DynamicPoolNode), sizeof(void*));
    struct DynamicPoolNode* node = malloc(header + size);
    if (!node) { return NULL; }
    node->ptr = (u8*)node + header;
    node->prev = pool->tail;
    node->size = size;

    pool->tail = node;
    pool->usedSpace += size;

    memset(node->ptr, 0, size);
    return node->ptr;
}

void dynamic_pool_free(struct DynamicPool *pool, void* ptr) {
    if (!pool || !ptr) { return; }

    struct DynamicPoolNode* node = pool->tail;
    struct DynamicPoolNode* next = node;

    while (node) {
        struct DynamicPoolNode* prev = node->prev;
        if (node->ptr == ptr) {
            if (pool->tail == node) {
                pool->tail = prev;
            } else {
                next->prev = prev;
            }
            pool->usedSpace -= node->size;
            free(node); // node->ptr is freed here too; it's part of the same allocation
            return;
        }
        next = node;
        node = prev;
    }
    LOG_ERROR("Failed to find memory to free in dynamic pool: %p", ptr);
}

bool dynamic_pool_contains(struct DynamicPool *pool, void* ptr) {
    if (!pool || !ptr) { return false; }

    struct DynamicPoolNode* node = pool->tail;

    while (node) {
        struct DynamicPoolNode* prev = node->prev;
        if (node->ptr == ptr) {
            return true;
        }
        node = prev;
    }
    return false;
}

void dynamic_pool_free_pool(struct DynamicPool *pool) {
    if (!pool) { return; }

    struct DynamicPoolNode* node = pool->nextFree;
    while (node) {
        struct DynamicPoolNode* prev = node->prev;
        free(node); // node->ptr is freed here too; it's part of the same allocation
        node = prev;
    }

    // schedule current pool to be free'd on the next call
    pool->nextFree = pool->tail;
    pool->tail = NULL;
    pool->usedSpace = 0;
#ifdef TARGET_N64
    pool->next = pool->end = NULL;
#endif
}

  //////////////////
 // growing pool //
//////////////////

struct GrowingPool* growing_pool_init(struct GrowingPool* pool, u32 nodeSize) {
    if (pool) {
        // clear existing pool
        struct GrowingPoolNode* node = pool->tail;
        while (node) {
            node->usedSpace = 0;
            node = node->prev;
        }
        pool->usedSpace = 0;
    } else {
        // allocate a new pool
        pool = malloc(sizeof(struct GrowingPool));
        if (!pool) { return NULL; }
        pool->usedSpace = 0;
        pool->nodeSize = nodeSize;
        pool->tail = NULL;
    }
    return pool;
}

void* growing_pool_alloc(struct GrowingPool *pool, u32 size) {
    if (!pool) { return NULL; }

    // maintain alignment
    size = ALIGN_UP(size, sizeof(void*));

    // check if it's too big for a node
    if (size >= pool->nodeSize) {
        // create a node just for this
        size_t header = ALIGN_UP(sizeof(struct GrowingPoolNode), sizeof(void*));
        struct GrowingPoolNode* node = malloc(header + size);
        if (!node) { return NULL; }
        node->ptr = (u8*) node + header;
        node->prev = pool->tail;
        node->usedSpace = size;

        pool->tail = node;
        pool->usedSpace += size;

        memset(node->ptr, 0, size);
        return node->ptr;
    }

    // search for space in nodes
    struct GrowingPoolNode* node = NULL;
    if (size < pool->nodeSize) {
        node = pool->tail;
        u32 depth = 0;
        while (node && depth < 128) {
            depth++;
            s64 freeSpace = (s64)pool->nodeSize - (s64)node->usedSpace;
            if (freeSpace >= (s64) size) { break; }
            node = node->prev;
        }
        if (depth >= 128) {
            node = NULL;
        }
    }

    // allocate new node
    if (!node) {
        size_t header = ALIGN_UP(sizeof(struct GrowingPoolNode), sizeof(void*));
        node = malloc(header + pool->nodeSize);
        if (!node) { return NULL; }
        node->usedSpace = 0;
        node->ptr = (u8*) node + header;
        node->prev = pool->tail;
        pool->tail = node;
    }

    // retrieve pointer
    void* ptr = ((u8*)node->ptr + node->usedSpace);
    memset(ptr, 0, size);
    node->usedSpace += size;
    pool->usedSpace += size;

    return ptr;
}

void growing_pool_free_pool(struct GrowingPool *pool) {
    if (!pool) { return; }
    struct GrowingPoolNode* node = pool->tail;
    while (node) {
        struct GrowingPoolNode* prev = node->prev;
        free(node); // node->ptr is freed here too; it's part of the same allocation
        node = prev;
    }
    free(pool);
}

  ///////////////////
 // growing array //
///////////////////

#ifdef TARGET_N64
struct GrowingArrayBlock { struct GrowingArrayBlock *prev; u32 pad[3]; };

static void *growing_array_block_alloc(struct GrowingArray *array, u32 size) {
    size = ALIGN_UP(size, 8);
    if (array->next == NULL || (u32) (array->end - array->next) < size) {
        struct GrowingArrayBlock *block = malloc(GROWING_ARRAY_BLOCK);
        if (!block) { return NULL; }
        block->prev = array->blocks;
        array->blocks = block;
        array->next = (u8 *) (block + 1);
        array->end = (u8 *) block + GROWING_ARRAY_BLOCK;
    }
    void *elem = array->next;
    array->next += size;
    return elem;
}

static void growing_array_free_blocks(struct GrowingArray *array) {
    while (array->blocks) {
        struct GrowingArrayBlock *prev = array->blocks->prev;
        free(array->blocks);
        array->blocks = prev;
    }
    array->next = array->end = NULL;
}
#endif

static void growing_array_free_elements(struct GrowingArray *array) {
    if (array) {
        if (array->buffer) {
            for (u32 i = 0; i != array->capacity; ++i) {
                if (array->buffer[i]) {
#ifdef TARGET_N64
                    if (array->free != NULL)
#endif
                    array->free(array->buffer[i]);
                }
            }
#ifdef TARGET_N64
            growing_array_free_blocks(array);
#endif
            memset(array->buffer, 0, sizeof(void *) * array->capacity);
        }
        array->count = 0;
    }
}

struct GrowingArray *growing_array_init(struct GrowingArray *array, u32 capacity, GrowingArrayAllocFunc alloc, GrowingArrayFreeFunc free) {
    growing_array_free_elements(array);

    // reuse buffer if array was already allocated
    if (array) {
        if (!array->buffer || array->capacity != capacity) {
            void **buffer = realloc(array->buffer, sizeof(void *) * capacity);

            // if realloc fails, destroy the array and create a new one
            if (!buffer) {
                growing_array_free(&array);
                return growing_array_init(NULL, capacity, alloc, free);
            }

            memset(buffer, 0, sizeof(void *) * capacity);
            array->buffer = buffer;
        }
    } else {
        array = malloc(sizeof(struct GrowingArray));
        if (!array) { return NULL; }
        array->buffer = calloc(capacity, sizeof(void *));
        if (!array->buffer) {
            free(array);
            return NULL;
        }
#ifdef TARGET_N64
        array->blocks = NULL;
        array->next = array->end = NULL;
#endif
    }

    array->capacity = capacity;
    array->count = 0;
    array->alloc = alloc;
    array->free = free;
    return array;
}

void *growing_array_alloc(struct GrowingArray *array, u32 size) {
    if (array && array->buffer) {

        // Increase capacity if needed
        while (array->count >= array->capacity) {
            u32 newCapacity = array->capacity * 2;
            void **newBuffer = realloc(array->buffer, newCapacity * sizeof(void *));
            if (!newBuffer) { return NULL; }
            memset(newBuffer + array->capacity, 0, (newCapacity - array->capacity) * sizeof(void *));
            array->buffer = newBuffer;
            array->capacity = newCapacity;
        }

        // Alloc element if needed
        void **elem = &array->buffer[array->count++];
        if (!*elem) {
#ifdef TARGET_N64
            array->count--; // not one more before it's there: with no room for it, a mod's call ends here with an error
            *elem = N64_GET(array->alloc != NULL ? array->alloc(size) : growing_array_block_alloc(array, size));
            array->count++;
#else
            *elem = array->alloc(size);
#endif
        }
#ifdef TARGET_N64
        // the console's: a frame's dynamic surfaces and their nodes are more than its data cache holds, so
        // these mostly aren't in it, and are zeroed without reading them into it first
        void n64_zero_new(void *dst, size_t n); /* n64/src/libc.c */
        n64_zero_new(*elem, size);
#else
        memset(*elem, 0, size);
#endif
        return *elem;
    }
    return NULL;
}

void growing_array_move(struct GrowingArray *array, u32 from, u32 to, u32 count) {
    if (array && array->buffer && count > 0 &&
        (to < from || to > from + count) &&
        (from + count) <= array->count && to <= array->count) {

        void **temp = malloc(sizeof(void *) * count);
        if (!temp) { return; }

        // Copy elements to move to temporary buffer
        memcpy(temp, array->buffer + from, sizeof(void *) * count);

        // Remove copied elements from the array
        memmove(array->buffer + from, array->buffer + (from + count), sizeof(void *) * (array->count - (from + count)));

        // Make place for the copied elements
        // If moving left to right, account for the removed elements
        if (to > from) { to -= count; }
        memmove(array->buffer + (to + count), array->buffer + to, sizeof(void *) * (array->count - (to + count)));

        // Insert copied elements
        memcpy(array->buffer + to, temp, sizeof(void *) * count);

        free(temp);
    }
}

/**
 * Swap-and-pop the entry at position `index` out of the array.
 * The slot is filled by the last live entry, and the count is decremented.
 * Returns true if the index was valid.
 */
bool growing_array_swap_and_pop_index(struct GrowingArray *array, u32 index) {
    if (!array || index >= array->count) { return false; }
    array->count--;
    void *tmp            = array->buffer[index];
    array->buffer[index] = array->buffer[array->count];
    array->buffer[array->count] = tmp;
    return true;
}

/**
 * Swap-and-pop the first slot whose pointer equals `ptr`.
 * Returns true if the entry was found and removed.
 */
bool growing_array_swap_and_pop(struct GrowingArray *array, void *ptr) {
    if (!array) { return false; }
    for (u32 i = 0; i < array->count; i++) {
        if (array->buffer[i] == ptr) {
            return growing_array_swap_and_pop_index(array, i);
        }
    }
    return false;
}

void growing_array_free(struct GrowingArray **array) {
    if (*array) {
        growing_array_free_elements(*array);
        free((*array)->buffer);
        free(*array);
        *array = NULL;
    }
}

void growing_array_debug_print(struct GrowingArray *array, const char *name, s32 x, s32 y) {
    char text[256];
    u32 allocated = 0; for (u32 i = 0; i != array->capacity; ++i) { allocated += (array->buffer[i] != NULL); }
    snprintf(text, 256, "%-12s %5u/%5u/%5u", name, array->count, allocated, array->capacity);
    print_text(x, y, text);
}

  ///////////////////
 // display lists //
///////////////////

static struct GrowingPool* sDisplayListPool = NULL;

void alloc_display_list_reset(void) {
#ifndef TARGET_N64
    sDisplayListPool = growing_pool_init(sDisplayListPool, 100000);
#endif
}

#ifdef TARGET_N64
// vanilla's: from the end of the frame's gfx pool, which the RSP still reads while the next frame is
// built in the other one. Not zeroed, for what's written whole (n64/src/gu.c's matrices).
static u8 *sEnd, *sClaimed; // the pool's end as it was left, and the last line claimed (below)

static void pool_room(u32 size) {
    if (gGfxPoolEnd - size < (u8 *) N64_IN_CACHE(gDisplayListHead) + 16) { // (no line of the cache with some of each)
        // coopdx's callers mostly don't expect NULL (its PC pool grows): say so rather than crash later
        void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */
        n64_fatal("alloc_display_list: the frame's gfx pool is full (size, pool)", size, sizeof(gGfxPool->buffer));
    }
}

void *n64_alloc_display_list_uninit(u32 size) {
    size = (size + 7) & ~7;
    pool_room(size);
    // The data cache's lines (16 bytes) this is the first to take are claimed without their read from RAM
    // (the CPU's Create Dirty Exclusive): what they'd read is an earlier frame's, and gets written over. Not the
    // line the pool's end is in, which what follows the pool may share.
    if (gGfxPoolEnd != sEnd) { sClaimed = (u8 *) ((uintptr_t) gGfxPoolEnd & ~15); } // a new frame's pool
    gGfxPoolEnd -= size;
    sEnd = gGfxPoolEnd;
    u8 *first = (u8 *) ((uintptr_t) gGfxPoolEnd & ~15);
    while (sClaimed > first) {
        sClaimed -= 16;
        __asm__ volatile("cache 0xD, 0(%0)" : : "r"(sClaimed));
    }
    return gGfxPoolEnd;
}

// The same past the data cache, in lines of it of its own (16 bytes)
void *n64_alloc_past_cache(u32 size) {
    size = (size + 15) & ~15;
    gGfxPoolEnd = (u8 *) ((uintptr_t) gGfxPoolEnd & ~15);
    pool_room(size);
    gGfxPoolEnd -= size;
    sEnd = sClaimed = gGfxPoolEnd;
    return N64_PAST_CACHE(gGfxPoolEnd);
}

// What was written past it, to be read: its address in the data cache, which has nothing older of it now
void *n64_read_back(const void *past, u32 size) {
    u8 *at = (u8 *) N64_IN_CACHE(past);
    for (u8 *line = (u8 *) ((uintptr_t) at & ~15); line < at + size; line += 16) {
        __asm__ volatile("cache 0x15, 0(%0)" : : "r"(line)); // (what's in it only written back first: Hit Writeback Invalidate)
    }
    return at;
}
#endif

void *alloc_display_list(u32 size) {
#ifdef TARGET_N64
    void *p = n64_alloc_display_list_uninit(size);
    memset(p, 0, (size + 7) & ~7); // zeroed, as coopdx's pool is
    return p;
#else
    return growing_pool_alloc(sDisplayListPool, size);
#endif
}

  //////////////
 // segments //
//////////////

uintptr_t sSegmentTable[32] = { 0 };

uintptr_t set_segment_base_addr(s32 segment, void *addr) {
    sSegmentTable[segment] = (uintptr_t) addr & 0x1FFFFFFF;
    return sSegmentTable[segment];
}

void *segmented_to_virtual(const void *addr) {
    return (void *) addr;
}

void *virtual_to_segmented(UNUSED u32 segment, const void *addr) {
    return (void *) addr;
}

  /////////////////////
 // anim dma tables //
/////////////////////

static struct MarioAnimDmaRelatedThing* func_802789F0(u8* srcAddr) {
    u32 count = 0;
    memcpy(&count, srcAddr, sizeof(u32));
    u32 size = sizeof(u32) + (sizeof(u8 *) - sizeof(u32)) + sizeof(u8 *) + count * sizeof(struct OffsetSizePair);

    struct MarioAnimDmaRelatedThing *sp1C = malloc(size);
    memcpy(sp1C, srcAddr, size);
    sp1C->srcAddr = srcAddr;
    return sp1C;
}

void alloc_anim_dma_table(struct MarioAnimation* marioAnim, void* srcAddr, struct Animation* targetAnim) {
    if (srcAddr) {
        if (marioAnim->animDmaTable) {
            free(marioAnim->animDmaTable);
            marioAnim->animDmaTable = NULL;
        }
        marioAnim->animDmaTable = func_802789F0(srcAddr);
    }
    marioAnim->currentAnimAddr = NULL;
    marioAnim->targetAnim = targetAnim;
}

s32 load_patchable_table(struct MarioAnimation *a, u32 index, bool isAnim) {
    if (isAnim) {
        static struct MarioAnimDmaRelatedThing *marioAnims = (struct MarioAnimDmaRelatedThing *) gMarioAnims;
        if (index < marioAnims->count) {
            u8* addr = gMarioAnims + marioAnims->anim[index].offset;

            if (a->currentAnimAddr != addr) {
                a->targetAnim = (struct Animation *) addr;
                a->currentAnimAddr = addr;

                if ((uintptr_t) a->targetAnim->values < (uintptr_t) a->targetAnim) {
                    a->targetAnim->values = (void *) VIRTUAL_TO_PHYSICAL((u8 *) a->targetAnim + (uintptr_t) a->targetAnim->values);
                }
                if ((uintptr_t) a->targetAnim->index < (uintptr_t) a->targetAnim) {
                    a->targetAnim->index = (void *) VIRTUAL_TO_PHYSICAL((u8 *) a->targetAnim + (uintptr_t) a->targetAnim->index);
                }
            }
        }
    } else {
        struct MarioAnimDmaRelatedThing *sp20 = a->animDmaTable;
        if (index < sp20->count) {
            u8* addr = sp20->srcAddr + sp20->anim[index].offset;
            u32 size = sp20->anim[index].size;

            if (a->targetAnim && a->currentAnimAddr != addr) {
                memcpy(a->targetAnim, addr, size);
                a->currentAnimAddr = addr;
                return TRUE;
            }
        }
    }

    return FALSE;
}
