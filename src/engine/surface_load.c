#include <PR/ultratypes.h>

#include "prevent_bss_reordering.h"

#include "sm64.h"
#include "game/ingame_menu.h"
#include "graph_node.h"
#include "behavior_script.h"
#include "behavior_data.h"
#include "game/memory.h"
#include "game/object_helpers.h"
#include "game/macro_special_objects.h"
#include "surface_collision.h"
#include "game/mario.h"
#include "game/object_list_processor.h"
#include "surface_load.h"
#include "game/game_init.h"
#include "engine/math_util.h"
#include "game/level_update.h"
#include "game/hardcoded.h"
#include "pc/network/network.h"
#include "pc/lua/smlua_hooks.h"

/**
 * Partitions for course and object surfaces. The arrays represent
 * the 16x16 cells that each level is split into.
 */
#ifdef TARGET_N64
/* vanilla's cells, a vanilla level's (n64_surface_cells) */
static SpatialPartitionCell sVanillaStaticCells[16 * 16], sVanillaDynamicCells[16 * 16];
s32 gN64Cells = 16, gN64CellShift = 10;
SpatialPartitionCell *gStaticSurfacePartition = sVanillaStaticCells;
SpatialPartitionCell *gDynamicSurfacePartition = sVanillaDynamicCells;
#else
SpatialPartitionCell gStaticSurfacePartition[NUM_CELLS][NUM_CELLS];
SpatialPartitionCell gDynamicSurfacePartition[NUM_CELLS][NUM_CELLS];
#endif

/**
 * The total number of surface nodes allocated (a node is allocated for each
 * spatial partition cell that a surface intersects).
 */
s32 gSurfaceNodesAllocated;

/**
 * The total number of surfaces allocated.
 */
s32 gSurfacesAllocated;

/**
 * The number of nodes that have been created for static surfaces.
 */
s32 gNumStaticSurfaceNodes;

/**
 * The number of static surfaces in the pool.
 */
s32 gNumStaticSurfaces;

/**
 * The number of nodes that have been created for static object collision surfaces.
 */
s32 gNumSOCSurfaceNodes;

/**
 * The number of static object collision surfaces in the pool.
 */
s32 gNumSOCSurfaces;

/**
 * Pools of data to contain either surface nodes or surfaces.
 */
static struct GrowingArray *sSurfaceStaticNodePool = NULL;
static struct GrowingArray *sSurfaceStaticPool = NULL;
static struct GrowingArray *sSurfaceSOCNodePool = NULL;
static struct GrowingArray *sSurfaceSOCPool = NULL;
static struct GrowingArray *sSurfaceDynamicNodePool = NULL;
static struct GrowingArray *sSurfaceDynamicPool = NULL;

/**
 * Pool of data for static object collisions.
 */
static struct GrowingArray *sSOCPool = NULL;

/**
 * Counter for assigning unique SOC IDs.
 */
static u32 sSOCIdCounter = 0;

/**
 * When true, add_surface skips firing HOOK_ON_ADD_SURFACE.
 */
static bool sSkipAddSurfaceHook = false;

/**
 * Custom free function for StaticObjectCollision entries.
 * Invalidates the Lua CObject, then frees the struct.
 */
static void free_static_object_collision(void *ptr) {
    smlua_free_soc(ptr);
}

#ifdef TARGET_N64
#define DYNAMIC_SURFACE 64 /* a dynamic one's bytes in its pool: whole lines of the data cache (load_dynamic_surface) */

u32 gN64Laters; /* the objects whose surfaces are left for later (leave_for_later) */
static u32 sLaterModelCount;
static void surfaces_all(void); /* theirs made, all of them */

static inline __attribute__((always_inline)) void *arena_alloc(size_t size);

/* The static surfaces' nodes: all of them are in the cells' lists or, done with, in this one, and the pool has only
 * their count (its list of them took a pointer each, 86 KB in a level of Flood's). */
static struct SurfaceNode *sFreeNodes;

static inline __attribute__((always_inline)) struct SurfaceNode *static_node_alloc(void) {
    struct SurfaceNode *node = sFreeNodes;
    if (node != NULL) {
        sFreeNodes = node->next;
    } else if ((node = arena_alloc(sizeof(struct SurfaceNode))) == NULL) {
        return NULL;
    }
    *node = (struct SurfaceNode) { NULL };
    sSurfaceStaticNodePool->count++;
    return node;
}

static void static_node_free(struct SurfaceNode *node) {
    node->next = sFreeNodes;
    sFreeNodes = node;
    sSurfaceStaticNodePool->count--;
}

/* as an area's surfaces go for the next's, in the same level */
static void static_nodes_free(void) {
    for (s32 i = 0; i < NUM_CELLS * NUM_CELLS * 3; i++) {
        struct SurfaceNode *node = gStaticSurfacePartition[i / 3][i % 3].next;
        while (node != NULL) {
            struct SurfaceNode *next = node->next;
            if (node->surface->poolType == SURFACE_POOL_STATIC) { static_node_free(node); }
            node = next;
        }
    }
}
#endif

/**
 * Allocate a surface node from the appropriate pool.
 */
static struct SurfaceNode *alloc_surface_node(s32 poolType) {
    gSurfaceNodesAllocated++;
    struct GrowingArray *pool;
    switch (poolType) {
        case SURFACE_POOL_DYNAMIC: pool = sSurfaceDynamicNodePool; break;
        case SURFACE_POOL_SOC:     pool = sSurfaceSOCNodePool; break;
#ifdef TARGET_N64
        default:                   return static_node_alloc();
#else
        default:                   pool = sSurfaceStaticNodePool; break;
#endif
    }
    return growing_array_alloc(pool, sizeof(struct SurfaceNode));
}

static bool free_surface_node(struct GrowingArray *pool, struct SurfaceNode *node) {
#ifdef TARGET_N64
    if (pool == sSurfaceStaticNodePool) {
        static_node_free(node);
        return true;
    }
#endif
    return growing_array_swap_and_pop(pool, node);
}

/**
 * Allocate a surface from the appropriate pool.
 */
struct Surface *alloc_surface(s32 poolType) {
    gSurfacesAllocated++;
    struct GrowingArray *pool;
    switch (poolType) {
        case SURFACE_POOL_DYNAMIC: pool = sSurfaceDynamicPool; break;
        case SURFACE_POOL_SOC:     pool = sSurfaceSOCPool; break;
        default:                   pool = sSurfaceStaticPool; break;
    }
#ifdef TARGET_N64
    struct Surface *surface = growing_array_alloc(pool, poolType == SURFACE_POOL_DYNAMIC ? DYNAMIC_SURFACE : sizeof(struct Surface));
#else
    struct Surface *surface = growing_array_alloc(pool, sizeof(struct Surface));
#endif
    if (surface != NULL) {
        surface->poolType = poolType;
    }
    return surface;
}

static struct StaticObjectCollision *alloc_static_object_collision(void) {
    return growing_array_alloc(sSOCPool, sizeof(struct StaticObjectCollision));
}

#ifdef TARGET_N64
/* The objects that counted dynamic surfaces since they were last cleared (clear_dynamic_surfaces), the only
 * ones whose counts aren't 0: clearing every one of the pool's objects was a cache miss each, most for
 * nothing. Past the room here, all of them again. */
static struct Object *sCounted[OBJECT_POOL_CAPACITY];
static u32 sCountedCount;
static bool sCountedOverflow;

static void count_object_surfaces(struct Object *obj) {
    if (sCountedCount < ARRAY_COUNT(sCounted)) {
        sCounted[sCountedCount++] = obj;
    } else {
        sCountedOverflow = true;
    }
}

/* The dynamic partition's cells that got a surface since it was last cleared (clear_dynamic_surfaces), the only
 * ones with lists: clearing every cell wrote 6 KB a frame, most of the data cache's 8. Past the room here (a cell
 * emptied by remove_surface_from_partition is put down again when it's next filled; a vanilla level's cells' count,
 * which a pack's level's more cells may pass), all of them again. */
/* And the last node of a dynamic cell's walls, or one before it (NULL: not known), after which the next goes
 * (load_dynamic_surface), and the one put last in its floors and its ceilings (put_in_dynamic_list): in their lists' heads,
 * whose surface nothing reads. */
#define LAST_IN(head) (*(struct SurfaceNode **) &(head)->surface)
#define LAST_WALL(cell) LAST_IN(&(cell)[SPATIAL_PARTITION_WALLS])
static SpatialPartitionCell *sFilled[16 * 16];
static u32 sFilledCount;
static bool sFilledOverflow;

static void fill_dynamic_cell(SpatialPartitionCell *cell) {
    if ((*cell)[SPATIAL_PARTITION_FLOORS].next != NULL || (*cell)[SPATIAL_PARTITION_CEILS].next != NULL
        || (*cell)[SPATIAL_PARTITION_WALLS].next != NULL) {
        return; // put down when it got the first of these
    }
    if (sFilledCount < ARRAY_COUNT(sFilled)) {
        sFilled[sFilledCount++] = cell;
    } else {
        sFilledOverflow = true;
    }
}
#endif

/**
 * Iterates through the entire partition, clearing the surfaces.
 */
static void clear_spatial_partition(SpatialPartitionCell *cells) {
    register s32 i = NUM_CELLS * NUM_CELLS;

    while (i--) {
#ifdef TARGET_N64
        LAST_WALL(*cells) = LAST_IN(&(*cells)[SPATIAL_PARTITION_FLOORS]) = LAST_IN(&(*cells)[SPATIAL_PARTITION_CEILS]) = NULL;
#endif
        (*cells)[SPATIAL_PARTITION_FLOORS].next = NULL;
        (*cells)[SPATIAL_PARTITION_CEILS].next = NULL;
        (*cells)[SPATIAL_PARTITION_WALLS].next = NULL;

        cells++;
    }
}

#ifdef TARGET_N64
/* A level's static surfaces and nodes, one after another in the memory it lends (n64_surface_arena), then
 * in 8 KB of the heap's at a time: each its own allocation from the heap, as vanilla has them, cost a node twice its bytes.
 * The current level's spans, and the next's, which the current's become once its pools have been freed with the current's. */
#define ARENA_SPANS 8
struct SurfaceArena {
    u8 *spans[ARENA_SPANS][2];
    u32 count;
    u32 surfaces; /* the pool's size */
};
static struct SurfaceArena sArena, sNextArena;
u8 *gN64SurfacesFrom, *gN64SurfacesTo;
static u32 sArenaSpan; /* the next to use */
static u8 *sArenaAt, *sArenaEnd;
#define ARENA_CHUNK 0x1FF0
static struct ArenaChunk {
    struct ArenaChunk *next;
    u32 pad[3];
} *sArenaChunks;

void n64_surface_arena(u8 *(*spans)[2], u32 count, u32 surfaces) {
    sNextArena.count = count < ARENA_SPANS ? count : ARENA_SPANS;
    sNextArena.surfaces = surfaces;
    for (u32 i = 0; i < sNextArena.count; i++) {
        sNextArena.spans[i][0] = spans[i][0];
        sNextArena.spans[i][1] = spans[i][1];
    }
}

static bool __attribute__((noinline)) arena_more(size_t size, uintptr_t align) { /* the next span or chunk with room for that */
    while ((u8 *) (((uintptr_t) sArenaAt + align - 1) & ~(align - 1)) + size > sArenaEnd) {
        if (sArenaSpan < sArena.count) {
            sArenaAt = sArena.spans[sArenaSpan][0];
            sArenaEnd = sArena.spans[sArenaSpan++][1];
            continue;
        }
        struct ArenaChunk *chunk = malloc(ARENA_CHUNK);
        if (chunk == NULL) { return false; }
        chunk->next = sArenaChunks;
        sArenaChunks = chunk;
        sArenaAt = (u8 *) (chunk + 1);
        sArenaEnd = (u8 *) chunk + ARENA_CHUNK;
    }
    return true;
}
static inline __attribute__((always_inline)) void *arena_alloc(size_t size) {
    uintptr_t align = size % 16 == 0 ? 16 : 4; /* a node a data cache line (struct SurfaceNode) */
    if ((u8 *) (((uintptr_t) sArenaAt + align - 1) & ~(align - 1)) + size > sArenaEnd && !arena_more(size, align)) { return NULL; }
    u8 *at = (u8 *) (((uintptr_t) sArenaAt + align - 1) & ~(align - 1));
    sArenaAt = at + size;
    if (gN64SurfacesFrom == NULL || at < gN64SurfacesFrom) { gN64SurfacesFrom = at; }
    if (sArenaAt > gN64SurfacesTo) { gN64SurfacesTo = sArenaAt; }
    return at;
}

/* While a pack's level (one that says how many it has) loads its static surfaces, each goes at the head of its lists, and the lists
 * are put in order once they're all there (sort_static_cells): coopdx's levels' lists, a thousand floors long in CO's
 * cells, took seconds put in order one surface at a time, add_surface walking each list (the watchdog's 3 s passed).
 * The order is add_surface's: a floor's or ceiling's priority, highest first, then the order they came in; a wall's
 * the order it came in. */
static bool sDeferOrder;

static s32 node_priority(struct SurfaceNode *n, s32 listIndex) {
    s32 sortDir = listIndex == SPATIAL_PARTITION_FLOORS ? 1 : -1;
    return (gLevelValues.fixCollisionBugs ? n->surface->upperY : n->surface->vertex1[1]) * sortDir;
}

/* A list of nodes, the last one added first, in add_surface's order: reversed, then merged in runs that double. */
static struct SurfaceNode *order_list(struct SurfaceNode *head, s32 listIndex) {
    struct SurfaceNode *in = NULL;
    while (head != NULL) { /* the order they came in */
        struct SurfaceNode *next = head->next;
        head->next = in;
        in = head;
        head = next;
    }
    if (listIndex == SPATIAL_PARTITION_WALLS) { return in; }
    for (u32 run = 1;; run *= 2) {
        struct SurfaceNode *out = NULL, **tail = &out, *p = in;
        u32 merges = 0;
        while (p != NULL) {
            struct SurfaceNode *q = p;
            u32 pn = 0, qn = run;
            while (pn < run && q != NULL) { q = q->next; pn++; }
            merges++;
            while (pn > 0 || (qn > 0 && q != NULL)) {
                struct SurfaceNode **take;
                if (pn == 0) { take = &q; qn--; }
                else if (qn == 0 || q == NULL) { take = &p; pn--; }
                /* stable: the first run's wins a tie */
                else if (node_priority(q, listIndex) > node_priority(p, listIndex)) { take = &q; qn--; }
                else { take = &p; pn--; }
                struct SurfaceNode *n = *take;
                *take = n->next;
                *tail = n;
                tail = &n->next;
            }
            p = q;
        }
        *tail = NULL;
        in = out;
        if (merges <= 1) { return in; }
    }
}

/* The y a floor is nowhere above, or (its negative) a ceiling below: its corners', and 5 for what's rounded finding its height */
static inline s16 reach_of(const struct Surface *s, bool ceiling) {
    s32 a = s->vertex1[1], b = s->vertex2[1], c = s->vertex3[1];
    return MIN((ceiling ? -MIN(MIN(a, b), c) : MAX(MAX(a, b), c)) + 5, 0x7FFF);
}

static struct SurfaceNode *reversed(struct SurfaceNode *head) {
    struct SurfaceNode *out = NULL;
    while (head != NULL) {
        struct SurfaceNode *next = head->next;
        head->next = out;
        out = head;
        head = next;
    }
    return out;
}

static void sort_static_cells(void) {
    gN64FloorsChanged = true;
    for (s32 i = 0; i < NUM_CELLS * NUM_CELLS; i++) {
        for (s32 k = 0; k < 3; k++) {
            struct SurfaceNode *list = &gStaticSurfacePartition[i][k];
            list->next = order_list(list->next, k);
            if (k == SPATIAL_PARTITION_WALLS) { continue; }
            /* what's after each reaches (struct SurfaceNode), from the last */
            list->next = reversed(list->next);
            s16 reach = -0x8000;
            for (struct SurfaceNode *n = list->next; n != NULL; n = n->next) {
                n->reach = reach = MAX(reach, reach_of(n->surface, k == SPATIAL_PARTITION_CEILS));
                n->first = k == SPATIAL_PARTITION_CEILS ? -n->surface->vertex1[1] : n->surface->vertex1[1];
            }
            list->next = reversed(list->next);
        }
    }
}

/* Nothing's been put in the static cells since they were cleared: a pack's level has 4096 of them, 10 ms to clear, and each level clears
 * them as its cells are given, as its pools are made and as its area's collision is loaded. */
static bool sStaticClear;

void n64_surface_cells(s32 cells, s32 shift, SpatialPartitionCell *staticCells, SpatialPartitionCell *dynamicCells) {
    gN64FloorsChanged = sStaticClear = true;
    gN64Cells = cells;
    gN64CellShift = shift;
    gStaticSurfacePartition = staticCells != NULL ? staticCells : sVanillaStaticCells;
    gDynamicSurfacePartition = dynamicCells != NULL ? dynamicCells : sVanillaDynamicCells;
    clear_spatial_partition(gStaticSurfacePartition);
    clear_spatial_partition(gDynamicSurfacePartition);
    gN64Laters = 0;
    sFilledCount = 0;
    sFilledOverflow = false;
}
#endif

/**
 * Clears the static (level) surface partitions for new use.
 */
static void clear_static_surfaces(void) {
#ifdef TARGET_N64
    gN64FloorsChanged = true;
    if (sStaticClear) { return; }
    sStaticClear = true;
#endif
    clear_spatial_partition(&PARTITION_CELL(gStaticSurfacePartition, 0, 0));

    // Invalidate Lua CObjects for surfaces that are about to be recycled
    if (sSurfaceStaticPool) {
        for (u32 i = 0; i < sSurfaceStaticPool->count; i++) {
            if (sSurfaceStaticPool->buffer[i]) {
                smlua_invalidate_surface(sSurfaceStaticPool->buffer[i]);
            }
        }
        sSurfaceStaticPool->count = 0;
    }
    if (sSurfaceSOCPool) {
        for (u32 i = 0; i < sSurfaceSOCPool->count; i++) {
            if (sSurfaceSOCPool->buffer[i]) {
                smlua_invalidate_surface(sSurfaceSOCPool->buffer[i]);
            }
        }
        sSurfaceSOCPool->count = 0;
    }
    if (sSurfaceStaticNodePool) { sSurfaceStaticNodePool->count = 0; }
    if (sSurfaceSOCNodePool) { sSurfaceSOCNodePool->count = 0; }

    sSOCPool = growing_array_init(sSOCPool, 0x100, malloc, free_static_object_collision);
    sSOCIdCounter = 0;
}

#ifdef TARGET_N64
/* The bounds of the surface that add_surface is adding, for its nodes' boxes (struct SurfaceNode's, a floor's or
 * ceiling's): found once for all its cells. */
static s16 sNodeMinX, sNodeMaxX, sNodeMinZ, sNodeMaxZ;

/* A coordinate's place in cell `cell`, in 256ths of its side, that of one outside it the nearest */
static inline u8 place_in_cell(s32 coord, s32 cell) {
    s32 place = (coord + LEVEL_BOUNDARY_MAX - (cell << gN64CellShift)) >> (gN64CellShift - 8);
    return place < 0 ? 0 : place > 255 ? 255 : place;
}

/* A floor's or ceiling's node, its first and reach set, put in a list (from `list` on), before the first of a lower priority: those
 * before it reach as far as it does, and it as far as those after it */
static inline void put_in_list(struct SurfaceNode *list, struct SurfaceNode *node, s16 priority) {
    struct SurfaceNode *next;
    s16 reach = node->reach;
    while ((next = list->next) != NULL && priority <= next->first) {
        list = next;
        if (list->reach < reach) { list->reach = reach; }
    }
    if (next != NULL && next->reach > reach) { node->reach = next->reach; }
    node->next = next;
    list->next = node;
}

/* The same in a list of moving objects' surfaces, made anew each frame, those of an object mostly of a few heights: from the last
 * one put there on (LAST_IN), if none up to it is of a lower priority (the head's `first`) and it reaches as far. */
static inline void put_in_dynamic_list(struct SurfaceNode *head, struct SurfaceNode *node, s16 priority) {
    struct SurfaceNode *last = LAST_IN(head);
    bool from = last != NULL && priority <= head->first && node->reach <= last->reach;
    LAST_IN(head) = node;
    head->first = MIN(priority, node->first);
    put_in_list(from ? last : head, node, priority);
}

/* Whether no point past a floor's box, `width` its longer side, passes its three edge tests. In a pack's level they're in
 * floats (find_floor_from_list_float), and a product past 2^24 is rounded. The three edges' functions add up to twice the
 * triangle's area whatever the point, so for one a unit past the box or more one of them is -area2 / (2 * width) or less;
 * and the products are of a side and of how far a corner is from the point, which is in a cell the box is in: rounded, 2^-23
 * of that off together. So all but slivers. (Twice the area it takes.) */
static bool box_holds(s32 x1, s32 z1, s32 x2, s32 z2, s32 x3, s32 z3, s32 width) {
    if (LEVEL_BOUNDARY_MAX == 0x2000) { return true; } /* a vanilla level's are in integers */
    f32 wide = width, area2 = absf((f32) (z1 - z2) * (x3 - x2) - (f32) (x1 - x2) * (z3 - z2));
    return area2 > (wide + CELL_SIZE + 64) * wide * wide * (1.0f / (1 << 21));
}

/* The same of a wall's, whose tests are of its y and its x, or its z, in floats in any level */
static bool wall_box_holds(const struct Surface *s, bool byZ) {
    s32 k = byZ ? 2 : 0, a = s->vertex1[k], b = s->vertex2[k], c = s->vertex3[k], ya = s->vertex1[1], yb = s->vertex2[1], yc = s->vertex3[1];
    f32 wide = MAX(MAX(MAX(a, b), c) - MIN(MIN(a, b), c), MAX(MAX(ya, yb), yc) - MIN(MIN(ya, yb), yc));
    f32 area2 = absf((f32) (a - b) * (yc - yb) - (f32) (ya - yb) * (c - b));
    return area2 > (wide + CELL_SIZE + 64) * wide * wide * (1.0f / (1 << 21));
}
#endif

/**
 * Add a surface to the correct cell list of surfaces.
 * @param cellX The X position of the cell in which the surface resides
 * @param cellZ The Z position of the cell in which the surface resides
 * @param surface The surface to add
 */
static void add_surface_to_cell(s16 cellX, s16 cellZ, struct Surface *surface) {
    struct SurfaceNode *newNode = alloc_surface_node(surface->poolType);
    if (newNode == NULL) { return; }
    struct SurfaceNode *list;
    s16 surfacePriority;
    s16 priority;
    s16 sortDir;
    s16 listIndex;

    if (surface->normal.y > gLevelValues.floorNormalMinY) {
        listIndex = SPATIAL_PARTITION_FLOORS;
        sortDir = 1; // highest to lowest, then insertion order
    } else if (surface->normal.y < gLevelValues.ceilNormalMaxY) {
        listIndex = SPATIAL_PARTITION_CEILS;
        sortDir = -1; // lowest to highest, then insertion order
    } else {
        listIndex = SPATIAL_PARTITION_WALLS;
        sortDir = 0; // insertion order

        if (surface->normal.x < -0.707 || surface->normal.x > 0.707) {
            surface->flags |= SURFACE_FLAG_X_PROJECTION;
        }
    }

    //! (Surface Cucking) Surfaces are sorted by the height of their first
    //  vertex. Since vertices aren't ordered by height, this causes many
    //  lower triangles to be sorted higher. This worsens surface cucking since
    //  many functions only use the first triangle in surface order that fits,
    //  missing higher surfaces.
    //  upperY would be a better sort method.
    //  <Fixed when gLevelValues.fixCollisionBugs != 0>

    surfacePriority = gLevelValues.fixCollisionBugs
                    ? (surface->upperY * sortDir)
                    : (surface->vertex1[1] * sortDir);

    newNode->surface = surface;
#ifdef TARGET_N64
    newNode->fromX = place_in_cell(sNodeMinX, cellX);
    newNode->toX = place_in_cell(sNodeMaxX, cellX);
    newNode->fromZ = place_in_cell(sNodeMinZ, cellZ);
    newNode->toZ = place_in_cell(sNodeMaxZ, cellZ);
    if (listIndex == SPATIAL_PARTITION_WALLS) {
        newNode->lowerY = surface->lowerY;
        newNode->upperY = surface->upperY;
    }
#endif

    if (surface->poolType == SURFACE_POOL_DYNAMIC) {
        N64_SURFACES_LOOK(cellX, cellZ);
#ifdef TARGET_N64
        fill_dynamic_cell(&PARTITION_CELL(gDynamicSurfacePartition, cellZ, cellX));
#endif
        list = &PARTITION_CELL(gDynamicSurfacePartition, cellZ, cellX)[listIndex];
    } else {
        list = &PARTITION_CELL(gStaticSurfacePartition, cellZ, cellX)[listIndex];
#ifdef TARGET_N64
        gN64FloorsChanged = true;
#endif
    }

#ifdef TARGET_N64
    if (sDeferOrder && surface->poolType == SURFACE_POOL_STATIC) { /* put in order once all are there */
        newNode->next = list->next;
        list->next = newNode;
        return;
    }
    // A wall goes last, its priority and the others' all 0: found without reading each one's surface, a cache
    // miss each
    if (sortDir == 0) {
        while (list->next != NULL) {
            list = list->next;
        }
    } else {
        newNode->first = surface->vertex1[1] * sortDir;
        newNode->reach = reach_of(surface, listIndex == SPATIAL_PARTITION_CEILS);
        if (surface->poolType == SURFACE_POOL_DYNAMIC) { LAST_IN(list) = NULL; }
        put_in_list(list, newNode, surfacePriority);
        return;
    }
#endif

    // Loop until we find the appropriate place for the surface in the list.
    while (list->next != NULL) {
        priority = list->next->surface->vertex1[1] * sortDir;

        if (surfacePriority > priority) {
            break;
        }

        list = list->next;
    }

    newNode->next = list->next;
    list->next = newNode;
}

/**
 * Returns the lowest of three values.
 */

#define min_3(a0, a1, a2) MIN(MIN(a0, a1), a2)

/**
 * Returns the highest of three values.
 */

#define max_3(a0, a1, a2) MAX(MAX(a0, a1), a2)

/**
 * Every level is split into 16 * 16 cells of surfaces (to limit computing
 * time). This function determines the lower cell for a given x/z position.
 * @param coord The coordinate to test
 */
static s16 lower_cell_index(s32 coord) {
    s16 index;

    // Move from range [-0x2000, 0x2000) to [0, 0x4000)
    coord += LEVEL_BOUNDARY_MAX;
    if (coord < 0) {
        coord = 0;
    }

    // [0, 16)
    index = CELL_OF(coord);

    // Include extra cell if close to boundary
    //! Some wall checks are larger than the buffer, meaning wall checks can
    //  miss walls that are near a cell border.
    if (IN_CELL(coord) < 50) {
        index -= 1;
    }

    if (index < 0) {
        index = 0;
    }

    // Potentially > 15, but since the upper index is <= 15, not exploitable
    return index;
}

/**
 * Every level is split into 16 * 16 cells of surfaces (to limit computing
 * time). This function determines the upper cell for a given x/z position.
 * @param coord The coordinate to test
 */
static s16 upper_cell_index(s32 coord) {
    s16 index;

    // Move from range [-0x2000, 0x2000) to [0, 0x4000)
    coord += LEVEL_BOUNDARY_MAX;
    if (coord < 0) {
        coord = 0;
    }

    // [0, 16)
    index = CELL_OF(coord);

    // Include extra cell if close to boundary
    //! Some wall checks are larger than the buffer, meaning wall checks can
    //  miss walls that are near a cell border.
    if (IN_CELL(coord) > CELL_SIZE - 50) {
        index += 1;
    }

    if (index > NUM_CELLS_INDEX) {
        index = NUM_CELLS_INDEX;
    }

    // Potentially < 0, but since lower index is >= 0, not exploitable
    return index;
}

/**
 * Every level is split into 16x16 cells, this takes a surface, finds
 * the appropriate cells (with a buffer), and adds the surface to those
 * cells.
 * @param surface The surface to add
 */
void add_surface(struct Surface *surface) {
    // minY/maxY maybe? s32 instead of s16, though.
    s16 minX, minZ, maxX, maxZ;

    s16 minCellX, minCellZ, maxCellX, maxCellZ;

    s16 cellZ, cellX;

    if (!sSkipAddSurfaceHook) {
        smlua_call_event_hooks(HOOK_ON_ADD_SURFACE, surface, surface->poolType == SURFACE_POOL_DYNAMIC);
    }

    minX = min_3(surface->vertex1[0], surface->vertex2[0], surface->vertex3[0]);
    minZ = min_3(surface->vertex1[2], surface->vertex2[2], surface->vertex3[2]);
    maxX = max_3(surface->vertex1[0], surface->vertex2[0], surface->vertex3[0]);
    maxZ = max_3(surface->vertex1[2], surface->vertex2[2], surface->vertex3[2]);

#ifdef TARGET_N64
    bool holds;
    if (surface->normal.y > gLevelValues.floorNormalMinY || surface->normal.y < gLevelValues.ceilNormalMaxY) {
        // Past the level's boundary the searches' edge tests, whose products these keep under 2^31, could overflow
        holds = minX >= -LEVEL_BOUNDARY_MAX && maxX <= LEVEL_BOUNDARY_MAX && minZ >= -LEVEL_BOUNDARY_MAX && maxZ <= LEVEL_BOUNDARY_MAX
                && box_holds(surface->vertex1[0], surface->vertex1[2], surface->vertex2[0], surface->vertex2[2], surface->vertex3[0],
                             surface->vertex3[2], MAX(maxX - minX, maxZ - minZ));
    } else {
        holds = wall_box_holds(surface, surface->normal.x < -0.707 || surface->normal.x > 0.707);
    }
    if (!holds) {
        sNodeMinX = sNodeMinZ = -0x8000;
        sNodeMaxX = sNodeMaxZ = 0x7FFF;
    } else {
        sNodeMinX = minX;
        sNodeMaxX = maxX;
        sNodeMinZ = minZ;
        sNodeMaxZ = maxZ;
    }
#endif

    minCellX = lower_cell_index(minX);
    maxCellX = upper_cell_index(maxX);
    minCellZ = lower_cell_index(minZ);
    maxCellZ = upper_cell_index(maxZ);

    for (cellZ = minCellZ; cellZ <= maxCellZ; cellZ++) {
        for (cellX = minCellX; cellX <= maxCellX; cellX++) {
            add_surface_to_cell(cellX, cellZ, surface);
        }
    }

}

/**
 * Add a surface, but don't call HOOK_ON_ADD_SURFACE.
 */
void add_surface_without_hook(struct Surface *surface) {
    sSkipAddSurfaceHook = true;
    add_surface(surface);
    sSkipAddSurfaceHook = false;
}

/**
 * Swap-and-pop a surface out of its owning pool, selected by poolType.
 * Does not touch counters or partitions; the caller is responsible.
 */
bool swap_and_pop_surface_pool(s32 poolType, struct Surface *surface) {
#ifdef TARGET_N64
    surfaces_all();
#endif
    switch (poolType) {
        case SURFACE_POOL_DYNAMIC: return growing_array_swap_and_pop(sSurfaceDynamicPool, surface);
        case SURFACE_POOL_SOC:     return growing_array_swap_and_pop(sSurfaceSOCPool,     surface);
        default:                   return growing_array_swap_and_pop(sSurfaceStaticPool,  surface);
    }
}

/**
 * Removes a surface from the spatial partition, reclaiming any nodes that were allocated for it.
 */
void remove_surface_from_partition(struct Surface *surface) {
    if (surface == NULL) { return; }
#ifdef TARGET_N64
    surfaces_all();
    gN64FloorsChanged = true;
#endif

    s32 poolType = surface->poolType;
    bool isDynamic = (poolType == SURFACE_POOL_DYNAMIC);

#ifdef TARGET_N64
    SpatialPartitionCell *partition = isDynamic ? gDynamicSurfacePartition : gStaticSurfacePartition;
#else
    SpatialPartitionCell (*partition)[NUM_CELLS] = isDynamic
        ? gDynamicSurfacePartition
        : gStaticSurfacePartition;
#endif

    struct GrowingArray *nodePool;

    switch (poolType) {
        case SURFACE_POOL_DYNAMIC: nodePool = sSurfaceDynamicNodePool; break;
        case SURFACE_POOL_SOC:     nodePool = sSurfaceSOCNodePool;     break;
        default:                   nodePool = sSurfaceStaticNodePool;  break;
    }

    for (s32 cellZ = 0; cellZ < NUM_CELLS; cellZ++) {
        for (s32 cellX = 0; cellX < NUM_CELLS; cellX++) {
            for (s32 listIndex = 0; listIndex < 3; listIndex++) {
                struct SurfaceNode *prev = &PARTITION_CELL(partition, cellZ, cellX)[listIndex];
                struct SurfaceNode *node = prev->next;

                while (node != NULL) {
                    if (node->surface != surface) {
                        prev = node;
                        node = node->next;
                        continue;
                    }

                    struct SurfaceNode *next = node->next;
                    if (free_surface_node(nodePool, node)) {
                        prev->next = next;
#ifdef TARGET_N64
                        if (isDynamic) { LAST_IN(&PARTITION_CELL(partition, cellZ, cellX)[listIndex]) = NULL; }
#endif
                        gSurfaceNodesAllocated--;
                        node = next;
                        continue;
                    }

                    prev = node;
                    node = node->next;
                }
            }
        }
    }
}

/**
 * Fully delete a surface: invalidate any Lua CObject reference,
 * remove it from spatial partitions, swap-and-pop it out of its
 * owning pool, and update counters.
 */
void delete_surface(struct Surface *surface) {
    if (surface == NULL) { return; }

    s32 poolType = surface->poolType;

    // Invalidate Lua CObject reference
    smlua_invalidate_surface(surface);

    // Snapshot the relevant node pool count to track how many nodes are reclaimed
    struct GrowingArray *nodePool;
    switch (poolType) {
        case SURFACE_POOL_DYNAMIC: nodePool = sSurfaceDynamicNodePool; break;
        case SURFACE_POOL_SOC:     nodePool = sSurfaceSOCNodePool; break;
        default:                   nodePool = sSurfaceStaticNodePool; break;
    }
    u32 nodesBefore = nodePool ? nodePool->count : 0;

    // Remove from spatial partitions (also reclaims node pool slots)
    remove_surface_from_partition(surface);

    u32 nodesRemoved = nodesBefore - (nodePool ? nodePool->count : 0);

    // Decrement the owning SOC's tracked length
    if (poolType == SURFACE_POOL_SOC && sSOCPool) {
        for (u32 ci = 0; ci < sSOCPool->count; ci++) {
            struct StaticObjectCollision *col = sSOCPool->buffer[ci];
            if (col && col->index == surface->socId) {
                if (col->length > 0) { col->length--; }
                break;
            }
        }
    }

    // Swap-and-pop from the owning pool and update counters
    switch (poolType) {
        case SURFACE_POOL_SOC:
            growing_array_swap_and_pop(sSurfaceSOCPool, surface);
            gNumSOCSurfaces--;
            gNumSOCSurfaceNodes -= nodesRemoved;
            break;
        case SURFACE_POOL_STATIC:
            growing_array_swap_and_pop(sSurfaceStaticPool, surface);
            gNumStaticSurfaces--;
            gNumStaticSurfaceNodes -= nodesRemoved;
            break;
        case SURFACE_POOL_DYNAMIC:
            if (surface->object && surface->object->numSurfaces > 0) {
                surface->object->numSurfaces--;
            }
            growing_array_swap_and_pop(sSurfaceDynamicPool, surface);
            break;
    }
    gSurfacesAllocated--;
}

/**
 * Initializes a Surface struct using the given vertex data
 * @param vertexData The raw data containing vertex positions
 * @param vertexIndices Helper which tells positions in vertexData to start reading vertices
 * @param poolType The pool type to allocate the surface from
 * @return A pointer to the newly allocated surface, or NULL on failure
 */
static struct Surface *read_surface_data(s16 *vertexData, s16 **vertexIndices, s32 poolType) {
    if (vertexData == NULL || vertexIndices == NULL || *vertexIndices == NULL) { return NULL; }

    struct Surface *surface;
    register s32 x1, y1, z1;
    register s32 x2, y2, z2;
    register s32 x3, y3, z3;
    s32 maxY, minY;
    f32 nx, ny, nz;
    f32 mag;
    s32 offset1, offset2, offset3;

    offset1 = 3 * (*vertexIndices)[0];
    offset2 = 3 * (*vertexIndices)[1];
    offset3 = 3 * (*vertexIndices)[2];

    x1 = *(vertexData + offset1 + 0);
    y1 = *(vertexData + offset1 + 1);
    z1 = *(vertexData + offset1 + 2);

    x2 = *(vertexData + offset2 + 0);
    y2 = *(vertexData + offset2 + 1);
    z2 = *(vertexData + offset2 + 2);

    x3 = *(vertexData + offset3 + 0);
    y3 = *(vertexData + offset3 + 1);
    z3 = *(vertexData + offset3 + 2);

    // (v2 - v1) x (v3 - v2)
    nx = (y2 - y1) * (z3 - z2) - (z2 - z1) * (y3 - y2);
    ny = (z2 - z1) * (x3 - x2) - (x2 - x1) * (z3 - z2);
    nz = (x2 - x1) * (y3 - y2) - (y2 - y1) * (x3 - x2);
    mag = sqrtf(nx * nx + ny * ny + nz * nz);

    // Could have used min_3 and max_3 for this...
    minY = y1;
    if (y2 < minY) {
        minY = y2;
    }
    if (y3 < minY) {
        minY = y3;
    }

    maxY = y1;
    if (y2 > maxY) {
        maxY = y2;
    }
    if (y3 > maxY) {
        maxY = y3;
    }

    // Checking to make sure no DIV/0
    if (mag < 0.0001) {
        return NULL;
    }
    mag = (f32)(1.0 / mag);
    nx *= mag;
    ny *= mag;
    nz *= mag;

    surface = alloc_surface(poolType);
    if (surface == NULL) { return NULL; }

#ifndef TARGET_N64
    vec3s_copy(surface->prevVertex1, surface->vertex1);
    vec3s_copy(surface->prevVertex2, surface->vertex2);
    vec3s_copy(surface->prevVertex3, surface->vertex3);
    surface->modifiedTimestamp = gGlobalTimer;
#endif

    surface->vertex1[0] = x1;
    surface->vertex2[0] = x2;
    surface->vertex3[0] = x3;

    surface->vertex1[1] = y1;
    surface->vertex2[1] = y2;
    surface->vertex3[1] = y3;

    surface->vertex1[2] = z1;
    surface->vertex2[2] = z2;
    surface->vertex3[2] = z3;

    surface->normal.x = nx;
    surface->normal.y = ny;
    surface->normal.z = nz;

    surface->originOffset = -(nx * x1 + ny * y1 + nz * z1);

    surface->lowerY = minY - 5;
    surface->upperY = maxY + 5;

    return surface;
}

/**
 * Returns whether a surface has exertion/moves Mario
 * based on the surface type.
 */
bool surface_has_force(s16 surfaceType) {
    return surfaceType == SURFACE_0004 ||
           surfaceType == SURFACE_FLOWING_WATER ||
           surfaceType == SURFACE_HORIZONTAL_WIND ||
           surfaceType == SURFACE_MOVING_QUICKSAND ||
           surfaceType == SURFACE_DEEP_MOVING_QUICKSAND ||
           surfaceType == SURFACE_SHALLOW_MOVING_QUICKSAND ||
           surfaceType == SURFACE_INSTANT_MOVING_QUICKSAND;
}

/**
 * Returns whether a surface should have the
 * SURFACE_FLAG_NO_CAM_COLLISION flag.
 */
static bool surf_has_no_cam_collision(s16 surfaceType) {
    return surfaceType == SURFACE_RAYCAST ||
           surfaceType == SURFACE_NO_CAM_COLLISION ||
           surfaceType == SURFACE_NO_CAM_COLLISION_77 ||
           surfaceType == SURFACE_NO_CAM_COL_VERY_SLIPPERY ||
           surfaceType == SURFACE_VANISH_CAP_WALLS ||
           surfaceType == SURFACE_SWITCH;
}

/**
 * Load in the surfaces for a given surface type. This includes setting the flags,
 * exertion, and room.
 */
static void load_static_surfaces(s16 **data, s16 *vertexData, s16 surfaceType, s8 **surfaceRooms) {
    s32 numSurfaces;
    struct Surface *surface;
    s8 room = 0;
    bool hasForce = surface_has_force(surfaceType);
    s8 flags = surf_has_no_cam_collision(surfaceType) ? SURFACE_FLAG_NO_CAM_COLLISION : 0;

    numSurfaces = *(*data);
    *data += 1;

    for (s32 i = 0; i < numSurfaces; i++) {
        if (*surfaceRooms != NULL) {
            room = *(*surfaceRooms);
            *surfaceRooms += 1;
        }

        surface = read_surface_data(vertexData, data, SURFACE_POOL_STATIC);
        if (surface != NULL) {
            surface->room = room;
            surface->type = surfaceType;
            surface->flags = flags;

            if (hasForce) {
                surface->force = *(*data + 3);
            } else {
                surface->force = 0;
            }

            add_surface(surface);
        }

        *data += 3;
        if (hasForce) {
            *data += 1;
        }
    }
}

/**
 * Read the data for vertices for reference by triangles.
 */
static s16 *read_vertex_data(s16 **data) {
    s32 numVertices;
    s16 *vertexData;

    numVertices = *(*data);
    (*data)++;

    vertexData = *data;
    *data += 3 * numVertices;

    return vertexData;
}

/**
 * Loads in special environmental regions, such as water, poison gas, and JRB fog.
 */
static void load_environmental_regions(s16 **data) {
    s32 numRegions;

    gEnvironmentRegionsLength = 0;
    gEnvironmentRegions = *data;
    numRegions = *(*data)++;
    gEnvironmentRegionsLength++;

    if (numRegions > 20) {
        numRegions = 20;
    }

    for (s32 i = 0; i < numRegions; i++) {
        UNUSED s16 val, loX, loZ, hiX, hiZ;
        s16 height;

        val = *(*data)++;

        loX = *(*data)++;
        hiX = *(*data)++;
        loZ = *(*data)++;
        hiZ = *(*data)++;

        height = *(*data)++;

        gEnvironmentRegionsLength += 6;
        gEnvironmentLevels[i] = height;
    }
}

/**
 * Allocate some of the main pool for surfaces (2300 surf) and for surface nodes (7000 nodes).
 */
void alloc_surface_pools(void) {
    clear_static_surfaces();
    clear_dynamic_surfaces();

#ifdef TARGET_N64
    // from the level's arena (n64_surface_arena): the last level's gone first, as its arena had them
    n64_vanilla_arena();
    sSurfaceStaticNodePool  = growing_array_init(sSurfaceStaticNodePool, 1, NULL, NULL);
    sSurfaceStaticPool      = growing_array_init(sSurfaceStaticPool, MAX(sNextArena.surfaces, 0x400), arena_alloc, smlua_invalidate_surface);
    sFreeNodes = NULL;
    while (sArenaChunks != NULL) {
        struct ArenaChunk *next = sArenaChunks->next;
        free(sArenaChunks);
        sArenaChunks = next;
    }
    sArena = sNextArena;
    sNextArena.count = sNextArena.surfaces = 0;
    sArenaSpan = 0;
    sArenaAt = sArenaEnd = gN64SurfacesFrom = gN64SurfacesTo = NULL;

    // (from their blocks: src/game/memory.h's struct GrowingArray)
    sSurfaceSOCNodePool     = growing_array_init(sSurfaceSOCNodePool, 0x800, NULL, NULL);
    sSurfaceSOCPool         = growing_array_init(sSurfaceSOCPool, 0x200, NULL, smlua_invalidate_surface);

    sSurfaceDynamicNodePool = growing_array_init(sSurfaceDynamicNodePool, 0x1000, NULL, NULL);
    sSurfaceDynamicPool     = growing_array_init(sSurfaceDynamicPool, 0x400, NULL, smlua_invalidate_surface);
    gN64Laters = sLaterModelCount = 0;
#else
    sSurfaceStaticNodePool  = growing_array_init(sSurfaceStaticNodePool, 0x1000, malloc, free);
    sSurfaceStaticPool      = growing_array_init(sSurfaceStaticPool, 0x400, malloc, smlua_free_surface);

    sSurfaceSOCNodePool     = growing_array_init(sSurfaceSOCNodePool, 0x800, malloc, free);
    sSurfaceSOCPool         = growing_array_init(sSurfaceSOCPool, 0x200, malloc, smlua_free_surface);

    sSurfaceDynamicNodePool = growing_array_init(sSurfaceDynamicNodePool, 0x1000, malloc, free);
    sSurfaceDynamicPool     = growing_array_init(sSurfaceDynamicPool, 0x400, malloc, smlua_free_surface);
#endif

    gEnvironmentRegions = NULL;
    gSurfaceNodesAllocated = 0;
    gSurfacesAllocated = 0;
    gNumStaticSurfaceNodes = 0;
    gNumStaticSurfaces = 0;
    gNumSOCSurfaceNodes = 0;
    gNumSOCSurfaces = 0;

    gCCMEnteredSlide = 0;
    reset_red_coins_collected();
}

/**
 * Get the size of the terrain data, to get the correct size when copying later.
 */
u32 get_area_terrain_size(s16 *terrainData) {
    s16 *startPos = terrainData;
    s32 end = FALSE;
    s16 terrainLoadType;
    s32 numVertices;
    s32 numRegions;
    s32 numSurfaces;
    s16 hasForce;
    while (!end) {
        terrainLoadType = *terrainData++;

        switch (terrainLoadType) {
            case TERRAIN_LOAD_VERTICES:
                numVertices = *terrainData++;
                terrainData += 3 * numVertices;
                break;

            case TERRAIN_LOAD_OBJECTS:
                terrainData += get_special_objects_size(terrainData);
                break;

            case TERRAIN_LOAD_ENVIRONMENT:
                numRegions = *terrainData++;
                terrainData += 6 * numRegions;
                break;

            case TERRAIN_LOAD_CONTINUE:
                continue;

            case TERRAIN_LOAD_END:
                end = TRUE;
                break;

            default:
                numSurfaces = *terrainData++;
                hasForce = surface_has_force(terrainLoadType);
                terrainData += (3 + hasForce) * numSurfaces;
                break;
        }
    }

    return terrainData - startPos;
}


/**
 * Process the level file, loading in vertices, surfaces, some objects, and environmental
 * boxes (water, gas, JRB fog).
 */
void load_area_terrain(s16 index, s16 *data, s8 *surfaceRooms, s16 *macroObjects) {
    s16 terrainLoadType = 0;
    s16 *vertexData = NULL;

    // Initialize the data for this.
    gEnvironmentRegions = NULL;
    gSurfaceNodesAllocated = 0;
    gSurfacesAllocated = 0;

#ifdef TARGET_N64
    static_nodes_free();
#endif
    clear_static_surfaces();
#ifdef TARGET_N64
    sStaticClear = false; /* (from here on they're put in) */
    sDeferOrder = sArena.surfaces != 0; /* a pack's level */
#endif

    // A while loop iterating through each section of the level data. Sections of data
    // are prefixed by a terrain "type." This type is reused for surfaces as the surface
    // type.
    while (TRUE) {
        terrainLoadType = *data;
        data++;

        if (TERRAIN_LOAD_IS_SURFACE_TYPE_LOW(terrainLoadType)) {
            load_static_surfaces(&data, vertexData, terrainLoadType, &surfaceRooms);
        } else if (terrainLoadType == TERRAIN_LOAD_VERTICES) {
            vertexData = read_vertex_data(&data);
        } else if (terrainLoadType == TERRAIN_LOAD_OBJECTS) {
            spawn_special_objects(index, &data);
        } else if (terrainLoadType == TERRAIN_LOAD_ENVIRONMENT) {
            load_environmental_regions(&data);
        } else if (terrainLoadType == TERRAIN_LOAD_CONTINUE) {
            continue;
        } else if (terrainLoadType == TERRAIN_LOAD_END) {
            break;
        } else if (TERRAIN_LOAD_IS_SURFACE_TYPE_HIGH(terrainLoadType)) {
            load_static_surfaces(&data, vertexData, terrainLoadType, &surfaceRooms);
            continue;
        }
    }
#ifdef TARGET_N64
    if (sDeferOrder) {
        sort_static_cells();
        sDeferOrder = false;
    }
#endif

    if (macroObjects != NULL && *macroObjects != -1) {
        // If the first macro object presetID is within the range [0, 29].
        // Generally an early spawning method, every object is in BBH (the first level).
        if (0 <= *macroObjects && *macroObjects < 30) {
            spawn_macro_objects_hardcoded(index, macroObjects);
        }
        // A more general version that can spawn more objects.
        else {
            spawn_macro_objects(index, macroObjects);
        }
    }

    gNumStaticSurfaceNodes = gSurfaceNodesAllocated;
    gNumStaticSurfaces = gSurfacesAllocated;
    gNumSOCSurfaceNodes = 0;
    gNumSOCSurfaces = 0;
}

/**
 * If not in time stop, clear the surface partitions.
 */
void clear_dynamic_surfaces(void) {
    if (gTimeStopState & TIME_STOP_ACTIVE) { return; }
#ifdef TARGET_N64
    gN64Laters = 0;
#endif

    if (sSurfaceDynamicPool) {
        // Invalidate Lua CObjects for dynamic surfaces being recycled
        for (u32 i = 0; i < sSurfaceDynamicPool->count; i++) {
            if (sSurfaceDynamicPool->buffer[i]) {
                smlua_invalidate_surface(sSurfaceDynamicPool->buffer[i]);
            }
        }
        sSurfaceDynamicPool->count = 0;
    }

    if (sSurfaceDynamicNodePool) {
        sSurfaceDynamicNodePool->count = 0;
    }

    gSurfacesAllocated = (sSurfaceStaticPool ? sSurfaceStaticPool->count : 0)
                       + (sSurfaceSOCPool    ? sSurfaceSOCPool->count    : 0);

    gSurfaceNodesAllocated = (sSurfaceStaticNodePool ? sSurfaceStaticNodePool->count : 0)
                           + (sSurfaceSOCNodePool    ? sSurfaceSOCNodePool->count    : 0);

#ifdef TARGET_N64
    if (!sFilledOverflow) {
        for (u32 i = 0; i < sFilledCount; i++) {
            (*sFilled[i])[SPATIAL_PARTITION_FLOORS].next = LAST_IN(&(*sFilled[i])[SPATIAL_PARTITION_FLOORS]) = NULL;
            (*sFilled[i])[SPATIAL_PARTITION_CEILS].next = LAST_IN(&(*sFilled[i])[SPATIAL_PARTITION_CEILS]) = NULL;
            (*sFilled[i])[SPATIAL_PARTITION_WALLS].next = NULL;
            LAST_WALL(*sFilled[i]) = NULL;
        }
    } else {
        clear_spatial_partition(&PARTITION_CELL(gDynamicSurfacePartition, 0, 0));
        sFilledOverflow = false;
    }
    sFilledCount = 0;
#else
    clear_spatial_partition(&PARTITION_CELL(gDynamicSurfacePartition, 0, 0));
#endif

#ifdef TARGET_N64
    if (!sCountedOverflow) {
        for (u32 i = 0; i < sCountedCount; i++) { sCounted[i]->numSurfaces = 0; }
        sCountedCount = 0;
        return;
    }
    sCountedCount = 0;
    sCountedOverflow = false;
#endif
    for (u16 i = 0; i < OBJECT_POOL_CAPACITY; i++) {
        gObjectPool[i].numSurfaces = 0;
    }
}

/**
 * Applies an object's transformation to the object's vertices.
 */
void transform_object_vertices(s16 **data, s16 *vertexData) {
    if (!gCurrentObject) { return; }
    register s16 *vertices;
    register f32 vx, vy, vz;
    register s32 numVertices;

    Mat4 *objectTransform;
    Mat4 m;

    objectTransform = &gCurrentObject->transform;

    numVertices = *(*data);
    (*data)++;

    vertices = *data;

    if (gCurrentObject->header.gfx.throwMatrix == NULL) {
        gCurrentObject->header.gfx.throwMatrix = objectTransform;
        obj_build_transform_from_pos_and_angle(gCurrentObject, O_POS_INDEX, O_FACE_ANGLE_INDEX);
    }

    obj_apply_scale_to_matrix(gCurrentObject, m, *objectTransform);

    // Go through all vertices, rotating and translating them to transform the object.
    while (numVertices--) {
        vx = *(vertices++);
        vy = *(vertices++);
        vz = *(vertices++);

        //! No bounds check on vertex data
        *vertexData++ = (s16)(vx * m[0][0] + vy * m[1][0] + vz * m[2][0] + m[3][0]);
        *vertexData++ = (s16)(vx * m[0][1] + vy * m[1][1] + vz * m[2][1] + m[3][1]);
        *vertexData++ = (s16)(vx * m[0][2] + vy * m[1][2] + vz * m[2][2] + m[3][2]);
    }

    *data = vertices;
}

#ifdef TARGET_N64
/* A dynamic pool's next element, its lines not read into the data cache as all of them is written then */
static inline void *dynamic_element(struct GrowingArray *pool, u32 size) {
    u8 *elem = pool->count < pool->capacity ? pool->buffer[pool->count] : NULL;
    if (elem == NULL) { return growing_array_alloc(pool, size); }
    pool->count++;
    for (u32 i = 0; i < size; i += 16) { __asm__ volatile("cache 0xD, 0(%0)" : : "r"(elem + i)); } /* (create dirty exclusive) */
    return elem;
}

/* One of the current object's surfaces, all that load_object_surfaces does of it, as read_surface_data, add_surface and
 * add_surface_to_cell do it (when no mod has a hook on it): platforms are made anew each frame, some hundreds of surfaces in
 * places. FALSE: it's no surface. `surface`: where, of the pool's (make_later); NULL: its next. */
static bool load_dynamic_surface(struct Surface *surface, const s16 *vertexData, const s16 *indices, s32 type, s32 flags, s32 room, s32 force) {
    const s16 *v1 = vertexData + 3 * indices[0], *v2 = vertexData + 3 * indices[1], *v3 = vertexData + 3 * indices[2];
    s32 x1 = v1[0], y1 = v1[1], z1 = v1[2];
    s32 x2 = v2[0], y2 = v2[1], z2 = v2[2];
    s32 x3 = v3[0], y3 = v3[1], z3 = v3[2];
    f32 nx = (y2 - y1) * (z3 - z2) - (z2 - z1) * (y3 - y2);
    f32 ny = (z2 - z1) * (x3 - x2) - (x2 - x1) * (z3 - z2);
    f32 nz = (x2 - x1) * (y3 - y2) - (y2 - y1) * (x3 - x2);
    f32 mag = sqrtf(nx * nx + ny * ny + nz * nz);
    if (mag <= 0.0001f) { return false; } /* (< 0.0001, as doubles) */
    mag = 1.0f / mag; /* (the same as a double's made a float) */
    nx *= mag;
    ny *= mag;
    nz *= mag;

    if (surface == NULL) {
        gSurfacesAllocated++;
        surface = dynamic_element(sSurfaceDynamicPool, DYNAMIC_SURFACE);
        if (surface == NULL) { return false; }
    }
    surface->poolType = SURFACE_POOL_DYNAMIC;
    surface->type = type;
    surface->room = room;
    surface->force = force;
    surface->vertex1[0] = x1;
    surface->vertex1[1] = y1;
    surface->vertex1[2] = z1;
    surface->vertex2[0] = x2;
    surface->vertex2[1] = y2;
    surface->vertex2[2] = z2;
    surface->vertex3[0] = x3;
    surface->vertex3[1] = y3;
    surface->vertex3[2] = z3;
    surface->normal.x = nx;
    surface->normal.y = ny;
    surface->normal.z = nz;
    surface->originOffset = -(nx * x1 + ny * y1 + nz * z1);
    surface->lowerY = min_3(y1, y2, y3) - 5;
    surface->upperY = max_3(y1, y2, y3) + 5;
    surface->socId = 0;
    surface->object = gCurrentObject;

    s32 minX = min_3(x1, x2, x3), maxX = max_3(x1, x2, x3);
    s32 minZ = min_3(z1, z2, z3), maxZ = max_3(z1, z2, z3);
    s32 minCellX = lower_cell_index(minX), maxCellX = upper_cell_index(maxX);
    s32 minCellZ = lower_cell_index(minZ), maxCellZ = upper_cell_index(maxZ);

    s32 listIndex, sortDir;
    if (ny > gLevelValues.floorNormalMinY) {
        listIndex = SPATIAL_PARTITION_FLOORS;
        sortDir = 1;
    } else if (ny < gLevelValues.ceilNormalMaxY) {
        listIndex = SPATIAL_PARTITION_CEILS;
        sortDir = -1;
    } else {
        listIndex = SPATIAL_PARTITION_WALLS;
        sortDir = 0;
        /* (as doubles: < -0.707 or > 0.707) */
        if ((nx <= -0.707f || nx >= 0.707f) && minCellX <= maxCellX && minCellZ <= maxCellZ) { flags |= SURFACE_FLAG_X_PROJECTION; }
    }
    surface->flags = flags;
    s16 surfacePriority = (gLevelValues.fixCollisionBugs ? surface->upperY : y1) * sortDir, first = y1 * sortDir;
    // (as far as any, if no search asks: struct SurfaceNode's reach)
    s16 reach = gLevelValues.fixCollisionBugs ? reach_of(surface, listIndex == SPATIAL_PARTITION_CEILS) : 0x7FFF;
    if (listIndex == SPATIAL_PARTITION_WALLS ? !wall_box_holds(surface, (flags & SURFACE_FLAG_X_PROJECTION) != 0)
        : minX < -LEVEL_BOUNDARY_MAX || maxX > LEVEL_BOUNDARY_MAX || minZ < -LEVEL_BOUNDARY_MAX || maxZ > LEVEL_BOUNDARY_MAX
              || !box_holds(x1, z1, x2, z2, x3, z3, MAX(maxX - minX, maxZ - minZ))) {
        minX = minZ = -0x8000; /* (add_surface) */
        maxX = maxZ = 0x7FFF;
    }

    for (s32 cellZ = minCellZ; cellZ <= maxCellZ; cellZ++) {
        SpatialPartitionCell *cell = &PARTITION_CELL(gDynamicSurfacePartition, cellZ, minCellX);
        for (s32 cellX = minCellX; cellX <= maxCellX; cellX++, cell++) {
            gSurfaceNodesAllocated++;
            struct SurfaceNode *newNode = dynamic_element(sSurfaceDynamicNodePool, sizeof(struct SurfaceNode));
            if (newNode == NULL) { continue; }
            newNode->surface = surface;
            N64_SURFACES_LOOK(cellX, cellZ);
            fill_dynamic_cell(cell);
            struct SurfaceNode *list = &(*cell)[listIndex];
            newNode->fromX = place_in_cell(minX, cellX);
            newNode->toX = place_in_cell(maxX, cellX);
            newNode->fromZ = place_in_cell(minZ, cellZ);
            newNode->toZ = place_in_cell(maxZ, cellZ);
            if (listIndex == SPATIAL_PARTITION_WALLS) {
                newNode->lowerY = surface->lowerY;
                newNode->upperY = surface->upperY;
                if (LAST_WALL(*cell) != NULL) { list = LAST_WALL(*cell); }
                while (list->next != NULL) { list = list->next; }
                LAST_WALL(*cell) = newNode;
            } else {
                newNode->first = first;
                newNode->reach = reach;
                put_in_dynamic_list(list, newNode, surfacePriority);
                continue;
            }
            newNode->next = list->next;
            list->next = newNode;
        }
    }
    return true;
}
#endif

#ifdef TARGET_N64
/* The surfaces of a big moving object (Dorrie's 152, 3 ms of each of HMC's frames from wherever Mario is) are left until
 * something looks at a cell they may be in, which mostly nothing does. All is then as if they'd been made at once: they have
 * their places in the pool, and their corners are where the object was (its matrix kept); and those left before them are made
 * first, as they are before a surface is put in a cell of theirs, so the cells' lists have the same order. */
#define LATER_LEAST 32 /* surfaces */
static struct LaterModel { /* a collision model: how many surfaces, its box, and its triangles' least altitude, squared */
    const s16 *data;
    s32 surfaces;
    f32 middle[3], half[3], altitude;
} sLaterModels[16];
static struct Later {
    struct Object *object;
    const s16 *data;
    u32 first; /* of the pool's */
    s16 fromX, toX, fromZ, toZ; /* cells */
    Mat4 m;
} sLaters[8];

static f32 length_squared(const s16 *a, const s16 *b) {
    f32 x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

static const struct LaterModel *later_model(const s16 *data) {
    struct LaterModel *model = sLaterModels;
    while (model < sLaterModels + sLaterModelCount && model->data != data) { model++; }
    if (model < sLaterModels + sLaterModelCount) { return model; }
    if (sLaterModelCount == ARRAY_COUNT(sLaterModels)) { return NULL; }
    sLaterModelCount++;
    model->data = data;
    model->surfaces = 0;
    model->altitude = 1e30f;
    s32 count = *data++;
    const s16 *corners = data;
    for (s32 k = 0; k < 3; k++) {
        s32 from = 0x7FFF, to = -0x8000;
        for (s32 i = 0; i < count; i++) {
            from = MIN(from, corners[3 * i + k]);
            to = MAX(to, corners[3 * i + k]);
        }
        model->middle[k] = (from + to) * 0.5f;
        model->half[k] = (to - from) * 0.5f;
    }
    for (data += 3 * count; *data != TERRAIN_LOAD_CONTINUE;) {
        s32 each = surface_has_force(data[0]) ? 4 : 3, triangles = data[1];
        data += 2;
        for (s32 i = 0; i < triangles; i++, data += each) {
            const s16 *a = corners + 3 * data[0], *b = corners + 3 * data[1], *c = corners + 3 * data[2];
            f32 ab = length_squared(a, b), bc = length_squared(b, c), ca = length_squared(c, a), most = MAX(MAX(ab, bc), ca);
            f32 area = (2.0f * (ab * bc + bc * ca + ca * ab) - ab * ab - bc * bc - ca * ca) * 0.25f; /* twice it, squared (Heron) */
            model->altitude = MIN(model->altitude, most > 0.0f ? area / most : 0.0f);
        }
        model->surfaces += triangles;
    }
    return model;
}

/* The current object's, whose collision model has its corners at `data`: FALSE if they're to be made now */
static bool leave_for_later(const s16 *data) {
    bool n64_add_surface_hooked(void); // n64/src/mods.c
    struct Object *o = gCurrentObject;
    if (2 * data[0] < LATER_LEAST || gN64Laters == ARRAY_COUNT(sLaters) || n64_add_surface_hooked()
        || o->behavior == segmented_to_virtual(smlua_override_behavior(bhvDddWarp))) { return false; }
    const struct LaterModel *model = later_model(data);
    if (model == NULL || model->surfaces < LATER_LEAST) { return false; }

    struct Later *l = &sLaters[gN64Laters];
    f32 (*m)[4] = l->m;
    if (o->header.gfx.throwMatrix == NULL) { // (transform_object_vertices)
        o->header.gfx.throwMatrix = &o->transform;
        obj_build_transform_from_pos_and_angle(o, O_POS_INDEX, O_FACE_ANGLE_INDEX);
    }
    obj_apply_scale_to_matrix(o, m, o->transform);
    // One that's no surface (load_dynamic_surface) would have no place in the pool: none can be, its corners put on whole
    // numbers, that is 8 or more high. The matrix makes no length shorter than by the square root of this
    f32 xy = absf(vec3f_dot(m[0], m[1])), yz = absf(vec3f_dot(m[1], m[2])), zx = absf(vec3f_dot(m[2], m[0]));
    f32 shortens = MIN(MIN(vec3f_dot(m[0], m[0]) - xy - zx, vec3f_dot(m[1], m[1]) - xy - yz), vec3f_dot(m[2], m[2]) - yz - zx);
    if (!(shortens > 0.0f && model->altitude * shortens >= 64.0f)) { return false; }
    s16 cells[3][2];
    for (s32 k = 0; k < 3; k++) {
        f32 middle = m[0][k] * model->middle[0] + m[1][k] * model->middle[1] + m[2][k] * model->middle[2] + m[3][k];
        f32 half = absf(m[0][k]) * model->half[0] + absf(m[1][k]) * model->half[1] + absf(m[2][k]) * model->half[2] + 2.0f;
        if (!(absf(middle) + half < 32000.0f)) { return false; }
        cells[k][0] = lower_cell_index(middle - half);
        cells[k][1] = upper_cell_index(middle + half);
    }

    struct GrowingArray *pool = sSurfaceDynamicPool;
    u32 end = pool->count + model->surfaces;
    l->first = pool->count;
    while (pool->count < end) {
        if (end <= pool->capacity && pool->buffer[end - 1] != NULL) { // (and so all before it)
            pool->count = end;
        } else if (growing_array_alloc(pool, DYNAMIC_SURFACE) == NULL) {
            pool->count = l->first;
            return false;
        }
    }
    gSurfacesAllocated += model->surfaces;
    if (o->numSurfaces == 0) { count_object_surfaces(o); }
    o->numSurfaces += model->surfaces;
    l->object = o;
    l->data = data;
    l->fromX = cells[0][0];
    l->toX = cells[0][1];
    l->fromZ = cells[2][0];
    l->toZ = cells[2][1];
    gN64Laters++;
    return true;
}

static void make_later(struct Later *l) {
    static s16 *sCorners;
    static s32 sRoom;
    const s16 *data = l->data;
    s32 count = *data++;
    if (count > sRoom) {
        free(sCorners);
        sCorners = malloc(3 * count * sizeof(s16));
        sRoom = count;
    }
    f32 (*m)[4] = l->m;
    for (s16 *to = sCorners; to < sCorners + 3 * count; to += 3, data += 3) { // (transform_object_vertices)
        f32 vx = data[0], vy = data[1], vz = data[2];
        to[0] = (s16)(vx * m[0][0] + vy * m[1][0] + vz * m[2][0] + m[3][0]);
        to[1] = (s16)(vx * m[0][1] + vy * m[1][1] + vz * m[2][1] + m[3][1]);
        to[2] = (s16)(vx * m[0][2] + vy * m[1][2] + vz * m[2][2] + m[3][2]);
    }
    struct Object *current = gCurrentObject;
    gCurrentObject = l->object;
    void **places = sSurfaceDynamicPool->buffer + l->first;
    while (*data != TERRAIN_LOAD_CONTINUE) { // (load_object_surfaces)
        s32 type = data[0], triangles = data[1];
        bool force = surface_has_force(type);
        s32 flags = (surf_has_no_cam_collision(type) ? SURFACE_FLAG_NO_CAM_COLLISION : 0) | SURFACE_FLAG_DYNAMIC;
        data += 2;
        for (s32 i = 0; i < triangles; i++, data += force ? 4 : 3) {
            load_dynamic_surface(*places++, sCorners, data, type, flags, 0, force ? data[3] : 0);
        }
    }
    gCurrentObject = current;
}

static void make_laters(u32 made) {
    u32 count = gN64Laters;
    gN64Laters = 0; // (what they put in their cells doesn't look there first)
    for (u32 i = 0; i < made; i++) { make_later(&sLaters[i]); }
    for (u32 i = made; i < count; i++) { sLaters[i - made] = sLaters[i]; }
    gN64Laters = count - made;
}

static void surfaces_all(void) {
    if (gN64Laters != 0) { make_laters(gN64Laters); }
}

void n64_surfaces_look(s32 cellX, s32 cellZ) {
    u32 made = 0;
    for (u32 i = 0; i < gN64Laters; i++) {
        struct Later *l = &sLaters[i];
        if (cellX >= l->fromX && cellX <= l->toX && cellZ >= l->fromZ && cellZ <= l->toZ) { made = i + 1; }
    }
    if (made != 0) { make_laters(made); }
}
#endif

/**
 * Load in the surfaces for the gCurrentObject. This includes setting the flags, exertion, and room.
 */
void load_object_surfaces(s16** data, s16* vertexData, bool isSOC) {
    if (!gCurrentObject) { return; }
    s32 surfaceType;
    s32 i;
    s32 numSurfaces;
    s16 hasForce;
    s16 flags;
    s16 room;

    surfaceType = *(*data);
    (*data)++;

    numSurfaces = *(*data);
    (*data)++;

    hasForce = surface_has_force(surfaceType);

    flags = surf_has_no_cam_collision(surfaceType) ? SURFACE_FLAG_NO_CAM_COLLISION : 0;
    if (!isSOC) {
        flags |= SURFACE_FLAG_DYNAMIC;
    }

    // The DDD warp is initially loaded at the origin and moved to the proper
    // position in paintings.c and doesn't update its room, so set it here.
    if (gCurrentObject->behavior == segmented_to_virtual(smlua_override_behavior(bhvDddWarp))) {
        room = 5;
    } else {
        room = 0;
    }

#ifdef TARGET_N64
    bool n64_add_surface_hooked(void); // n64/src/mods.c
    if (!isSOC && !n64_add_surface_hooked()) {
        u32 added = 0;
        for (i = 0; i < numSurfaces; i++, *data += hasForce ? 4 : 3) {
            added += load_dynamic_surface(NULL, vertexData, *data, surfaceType, flags, room, hasForce ? (*data)[3] : 0);
        }
        if (gCurrentObject->numSurfaces == 0 && added != 0) { count_object_surfaces(gCurrentObject); }
        gCurrentObject->numSurfaces += added;
        return;
    }
#endif

    for (i = 0; i < numSurfaces; i++) {
        s32 poolType = isSOC ? SURFACE_POOL_SOC : SURFACE_POOL_DYNAMIC;
        struct Surface* surface = read_surface_data(vertexData, data, poolType);

        if (surface != NULL) {
            surface->object = gCurrentObject;
            surface->type = surfaceType;

            if (hasForce) {
                surface->force = *(*data + 3);
            } else {
                surface->force = 0;
            }

            surface->flags |= flags;
            surface->room = (s8)room;
            add_surface(surface);

            if (!isSOC) {
#ifdef TARGET_N64
                if (gCurrentObject->numSurfaces == 0) { count_object_surfaces(gCurrentObject); }
#endif
                gCurrentObject->numSurfaces++;
            }
        }

        if (hasForce) {
            *data += 4;
        } else {
            *data += 3;
        }
    }
}

/**
 * Transform an object's vertices, reload them, and render the object.
 */
static void load_object_collision_model_internal(bool isSOC) {
    static bool sIsLoadingCollision = false;

    if (!gCurrentObject) { return; }
#ifdef TARGET_N64
    // in a pack's level, an object whose collision is another vanilla level's has its copy's (n64/src/levels.c)
    const void *n64_vanilla_copy(const void *original);
    SET_CHANGED(gCurrentObject->collisionData, (Collision *) n64_vanilla_copy(gCurrentObject->collisionData));
#endif
    if (gCurrentObject->collisionData == NULL) { return; }
    if (sIsLoadingCollision) { return; }

    s32 numVertices = 64;
    if (gCurrentObject->collisionData[0] == COL_INIT()) {
        numVertices = gCurrentObject->collisionData[1];
    }
    if (numVertices <= 0) {
        LOG_ERROR("Object collisions had invalid vertex count");
        return;
    }
    if (numVertices >= 4096) {
        LOG_ERROR("Object collisions had too many vertices");
        return;
    }

    static s32 sVertexDataCount = 0;
    static s16* sVertexData = NULL;

    // start loading collision
    sIsLoadingCollision = true;

    // allocate vertex data
    if (numVertices > sVertexDataCount || sVertexData == NULL) {
        if (sVertexData) { free(sVertexData); }
        sVertexDataCount = numVertices;
        if (sVertexDataCount < 64) { sVertexDataCount = 64; }
        sVertexData = malloc((3 * sVertexDataCount + 1) * sizeof(s16));
        LOG_INFO("Reallocating object vertex data: %u", sVertexDataCount);
    }

    s16* collisionData = gCurrentObject->collisionData;

    u8 anyPlayerInTangibleRange = FALSE;
    if (!isSOC) {
        f32 tangibleDist = gCurrentObject->oCollisionDistance;

        for (s32 i = 0; i < MAX_PLAYERS; i++) {
            if (network_player_slot_empty(i)) { continue; }
            f32 dist = dist_between_objects(gCurrentObject, gMarioStates[i].marioObj);
            if (dist < tangibleDist) {
                anyPlayerInTangibleRange = TRUE;
                break;
            }
        }

        // If the object collision is supposed to be loaded more than the
        // drawing distance of 4000, extend the drawing range.
        if (gCurrentObject->oCollisionDistance > 4000.0f) {
            SET_CHANGED_F32(gCurrentObject->oDrawingDistance, gCurrentObject->oCollisionDistance);
        }
    }

    // Update if no Time Stop, in range, and in the current room. (or if static)
    if (isSOC ||
        (!(gTimeStopState & TIME_STOP_ACTIVE)
        && (anyPlayerInTangibleRange)
        && !(gCurrentObject->activeFlags & ACTIVE_FLAG_IN_DIFFERENT_ROOM))
    ) {
        collisionData++;
        bool later = false;
#ifdef TARGET_N64
        later = !isSOC && leave_for_later(collisionData);
#endif
        if (!later) {
            transform_object_vertices(&collisionData, sVertexData);

            // TERRAIN_LOAD_CONTINUE acts as an "end" to the terrain data.
            while (*collisionData != TERRAIN_LOAD_CONTINUE) {
                load_object_surfaces(&collisionData, sVertexData, isSOC);
            }
        }
    }

    if (!isSOC) {
        f32 marioDist = dist_between_objects(gCurrentObject, gMarioStates[gViewPlayerIndex].marioObj);
        if (draw_distance_scalar_is_infinite() ||
            marioDist < gCurrentObject->oDrawingDistance * draw_distance_scalar()
        ) {
            SET_CHANGED(gCurrentObject->header.gfx.node.flags, gCurrentObject->header.gfx.node.flags | GRAPH_RENDER_ACTIVE);
        } else {
            SET_CHANGED(gCurrentObject->header.gfx.node.flags, gCurrentObject->header.gfx.node.flags & ~GRAPH_RENDER_ACTIVE);
        }
    }

    // stop loading collision
    sIsLoadingCollision = false;
}

void load_object_collision_model(void) {
    load_object_collision_model_internal(false);
}

struct StaticObjectCollision *load_static_object_collision() {
    u32 startCount    = sSurfaceSOCPool->count;
    u32 startNodeCount = sSurfaceSOCNodePool->count;

    load_object_collision_model_internal(true);

    u32 addedSurfaces = sSurfaceSOCPool->count - startCount;
    u32 addedNodes    = sSurfaceSOCNodePool->count - startNodeCount;

    gNumSOCSurfaces     += addedSurfaces;
    gNumSOCSurfaceNodes += addedNodes;

    struct StaticObjectCollision *col = alloc_static_object_collision();
    col->index  = ++sSOCIdCounter;
    col->length = addedSurfaces;

    // Tag each new surface with this SOC's unique ID
    for (u32 i = 0; i < addedSurfaces; i++) {
        struct Surface *surf = sSurfaceSOCPool->buffer[startCount + i];
        if (surf) { surf->socId = col->index; }
    }

    return col;
}

void toggle_static_object_collision(struct StaticObjectCollision *col, bool tangible) {
    if (!col || !sSurfaceSOCPool) { return; }
#ifdef TARGET_N64
    gN64FloorsChanged = true;
#endif

    for (u32 i = 0; i < sSurfaceSOCPool->count; i++) {
        struct Surface *surf = sSurfaceSOCPool->buffer[i];

        if (!surf || surf->socId != col->index) { continue; }

        if (tangible) {
            surf->flags &= ~SURFACE_FLAG_INTANGIBLE;
        } else {
            surf->flags |= SURFACE_FLAG_INTANGIBLE;
        }
    }
}

struct Surface *get_static_object_surface(struct StaticObjectCollision *col, u32 index) {
    if (!col || !sSurfaceSOCPool) { return NULL; }

    u32 count = 0;

    for (u32 i = 0; i < sSurfaceSOCPool->count; i++) {
        struct Surface *surf = sSurfaceSOCPool->buffer[i];
        if (!surf || surf->socId != col->index) { continue; }
        if (count == index) { return surf; }
        count++;
    }

    return NULL;
}

void remove_static_object_collision(struct StaticObjectCollision *col) {
    if (!col || !sSurfaceSOCPool) { return; }

    // delete_surface uses swap-and-pop, so after deleting buffer[i] the slot
    // is filled by the former last element (and must be checked again)
    u32 i = 0;
    while (i < sSurfaceSOCPool->count) {
        struct Surface *surf = sSurfaceSOCPool->buffer[i];
        if (surf && surf->socId == col->index) {
            delete_surface(surf);
        } else {
            i++;
        }
    }

    col->length = 0;
    col->index = 0;

    // reclaim the SOC metadata from the pool
    smlua_cobject_invalidate(col, LOT_STATICOBJECTCOLLISION);
    growing_array_swap_and_pop(sSOCPool, col);
}

struct Surface *obj_get_surface_from_index(struct Object *o, u32 index) {
    if (!o || !sSurfaceDynamicPool) { return NULL; }
#ifdef TARGET_N64
    surfaces_all();
#endif

    u32 count = 0;
    for (u32 i = 0; i < sSurfaceDynamicPool->count; i++) {
        struct Surface *surf = sSurfaceDynamicPool->buffer[i];
        if (surf && surf->object == o) {
            if (count == index) {
                return surf;
            }
            count++;
        }
    }

    return NULL;
}
