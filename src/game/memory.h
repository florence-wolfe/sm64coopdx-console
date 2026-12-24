#ifndef MEMORY_H
#define MEMORY_H

#include <PR/ultratypes.h>

#include "types.h"

#define MEMORY_POOL_LEFT  0
#define MEMORY_POOL_RIGHT 1

#ifdef TARGET_N64
// commands: 160kB (Vanilla: 6400, 50kB). The most a frame of any of n64/src/autoplay.c's tests uses is 92kB (five players in
// Flood; 125kB once, three in BOB): coopdx draws more, and each matrix is a float and a fixed-point copy.
#define GFX_POOL_SIZE        0x5000
#else
#define GFX_POOL_SIZE      0x400000 //  4MB (Vanilla: 512kB)
#endif
#define DEFAULT_POOL_SIZE 0x2000000 // 32MB (Vanilla: ~11MB)

struct DynamicPool
{
    u32 usedSpace;
    struct DynamicPoolNode* nextFree;
    struct DynamicPoolNode* tail;
#ifdef TARGET_N64
    // An arena its allocations are taken from in turn, if it has one, which is never freed by the pool: a
    // character's graph nodes, in its block (n64/src/characters.c). One that doesn't fit gets NULL, and the pool
    // is marked overflowed.
    u8 *arena, *arenaEnd;
    bool overflowed;
    u8 *next, *end; // the last block's rest, for its small allocations (dynamic_pool_alloc)
#endif
};

#ifdef TARGET_N64
#define DYNAMIC_POOL_BLOCK 2000 // 2 KB with its node and the heap's header
#define DYNAMIC_POOL_SMALL 256
#endif

struct DynamicPoolNode
{
    void* ptr;
    u32 size;
    struct DynamicPoolNode* prev;
};

struct GrowingPool
{
    u32 usedSpace;
    u32 nodeSize;
    struct GrowingPoolNode* tail;
};

struct GrowingPoolNode
{
    u32 usedSpace;
    void* ptr;
    struct GrowingPoolNode* prev;
};

typedef void *(*GrowingArrayAllocFunc)(size_t);
typedef void (*GrowingArrayFreeFunc)(void *);

struct GrowingArray
{
    void **buffer;
    u32 count;
    u32 capacity;
    GrowingArrayAllocFunc alloc;
    GrowingArrayFreeFunc free;
#ifdef TARGET_N64
    // With no alloc: its elements (all of a size) are from blocks of its own, GROWING_ARRAY_BLOCK bytes each, freed with
    // them, as a course's collision's 6000 took the heap's 16 bytes more each, 100 KB; free is only told of each then.
    struct GrowingArrayBlock* blocks;
    u8 *next, *end; // the newest block's, not yet elements
#endif
};
#ifdef TARGET_N64
#define GROWING_ARRAY_BLOCK 2032 // 2 KB with the heap's header
#endif

struct MarioAnimation;
struct Animation;

extern struct DynamicPool *gLevelPool;

uintptr_t set_segment_base_addr(s32 segment, void *addr);
void *segmented_to_virtual(const void *addr);
void *virtual_to_segmented(u32 segment, const void *addr);

#define load_segment(...)
#define load_to_fixed_pool_addr(...)
#ifdef TARGET_N64
// the console loads its assets into their regions of RAM (n64/regions.h, n64/src/segments.c)
void load_segment_decompress(s32 segment, u8 *srcStart, u8 *srcEnd);
#define load_segment_decompress_heap load_segment_decompress
#else
#define load_segment_decompress(...)
#define load_segment_decompress_heap(...)
#endif
#define load_engine_code_segment(...)

struct DynamicPool* dynamic_pool_init(void);
void* dynamic_pool_alloc(struct DynamicPool *pool, u32 size);
void dynamic_pool_free(struct DynamicPool *pool, void* ptr);
void dynamic_pool_free_pool(struct DynamicPool *pool);

struct GrowingPool* growing_pool_init(struct GrowingPool* pool, u32 nodeSize);
void* growing_pool_alloc(struct GrowingPool *pool, u32 size);
void growing_pool_free_pool(struct GrowingPool *pool);

struct GrowingArray *growing_array_init(struct GrowingArray *array, u32 capacity, GrowingArrayAllocFunc alloc, GrowingArrayFreeFunc free);
void *growing_array_alloc(struct GrowingArray *array, u32 size);
void growing_array_move(struct GrowingArray *array, u32 from, u32 to, u32 count);
bool growing_array_swap_and_pop_index(struct GrowingArray *array, u32 index);
bool growing_array_swap_and_pop(struct GrowingArray *array, void *ptr);
void growing_array_free(struct GrowingArray **array);
void growing_array_debug_print(struct GrowingArray *array, const char *name, s32 x, s32 y);

#define growing_array_for_each_(array, type, item) \
    for (type **_head_ = (type **)((array) != NULL ? (array)->buffer : NULL), \
              **_tail_ = _head_ + ((array) != NULL ? (array)->count : 0), \
               * item  = NULL; \
        _head_ != NULL && _head_ != _tail_ && (item = *_head_, TRUE); \
        _head_++)

void alloc_display_list_reset(void);
void *alloc_display_list(u32 size);
#ifdef TARGET_N64
void *n64_alloc_display_list_uninit(u32 size);
// An address past the data cache, and that in it. What's written once, a word at a time, and only the RCP reads (the frame's
// commands and matrices, the sound's commands: 40 KB a frame, five times the cache) is written past it: it doesn't put out
// what the game has there, nor is it read in and written back 16 bytes at a time
#define N64_PAST_CACHE(p) ((__typeof__(p)) ((uintptr_t) (p) | 0x20000000))
#define N64_IN_CACHE(p) ((__typeof__(p)) ((uintptr_t) (p) & ~0x20000000))
void *n64_alloc_past_cache(u32 size);
void *n64_read_back(const void *past, u32 size);
// for what its caller then writes every byte of: not zeroed first on the console
#define alloc_display_list_whole(size) n64_alloc_display_list_uninit(size)
#else
#define alloc_display_list_whole(size) alloc_display_list(size)
#endif

void alloc_anim_dma_table(struct MarioAnimation* marioAnim, void *b, struct Animation *targetAnim);
s32 load_patchable_table(struct MarioAnimation *a, u32 b, bool isAnim);

#endif // MEMORY_H
