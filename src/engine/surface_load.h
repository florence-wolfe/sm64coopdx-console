#ifndef SURFACE_LOAD_H
#define SURFACE_LOAD_H

#include <PR/ultratypes.h>

#include "surface_collision.h"
#include "types.h"

#define NUM_CELLS       (2 * LEVEL_BOUNDARY_MAX / CELL_SIZE)
#define NUM_CELLS_INDEX (NUM_CELLS - 1)

struct SurfaceNode
{
    struct SurfaceNode *next;
    struct Surface *surface;
#ifdef TARGET_N64
    /* What a search turns most of a list's surfaces down by, here in the node's cache line (16 bytes with
     * these: the node is one) where the surface's own were two more misses each. A floor's or ceiling's: the
     * bounds of its x and z, which hold every point its three edge tests pass (they're the signs of the point's
     * barycentric coordinates, and exact in integers), or every x and z when a vertex is past the level's
     * boundary, where the tests could overflow. A wall's: its lowerY and upperY. */
    union {
        struct { s16 minX, maxX, minZ, maxZ; };
        struct { s16 lowerY, upperY; };
    };
#endif
};

enum
{
    SPATIAL_PARTITION_FLOORS,
    SPATIAL_PARTITION_CEILS,
    SPATIAL_PARTITION_WALLS
};

typedef struct SurfaceNode SpatialPartitionCell[3];

#ifdef TARGET_N64
/* The console's collision cells: a vanilla level's vanilla's, 16 a side of 0x400 (its boundary 0x2000); a pack's
 * level's (n64/src/levels.c) as many and as big as its collision needs (coopdx's are 64 a side of 0x400, its extended
 * bounds' mode 3, src/engine/extended_bounds.h, whose lists would take more memory than the console has: bigger cells
 * keep a level's surfaces in fewer), more than 16 in memory the level lends; a partition's cells z by x. */
extern s32 gN64Cells, gN64CellShift;
extern SpatialPartitionCell *gStaticSurfacePartition;
extern SpatialPartitionCell *gDynamicSurfacePartition;
#undef CELL_SIZE
#define CELL_SIZE (1 << gN64CellShift)
#undef LEVEL_BOUNDARY_MAX
#define LEVEL_BOUNDARY_MAX ((gN64Cells << gN64CellShift) >> 1)
#undef NUM_CELLS
#define NUM_CELLS gN64Cells
#define PARTITION_CELL(partition, z, x) ((partition)[(z) * NUM_CELLS + (x)])
/* a coordinate's cell, and its place in it, the boundary added (so never negative: the shift is the division) */
#define CELL_OF(coord) ((coord) >> gN64CellShift)
#define IN_CELL(coord) ((coord) & (CELL_SIZE - 1))
/* A level's cells, cells a side of 1 << shift (16 and 10: vanilla's), the static and dynamic partitions' at those (NULL:
 * vanilla's own), cleared. */
void n64_surface_cells(s32 cells, s32 shift, SpatialPartitionCell *staticCells, SpatialPartitionCell *dynamicCells);
/* The memory the next level's static surfaces and their nodes come from (count spans, each its start and end; 0: the
 * heap): what it doesn't use (n64/src/levels.c), then the heap's; and a pack's level's how many there are, its pools'
 * sizes (their arrays of pointers otherwise grow by doubling, a copy each time; 0: vanilla's). Taken up as the level
 * allocates its surfaces' pools (alloc_surface_pools). */
void n64_surface_arena(u8 *(*spans)[2], u32 count, u32 surfaces, u32 nodes);
void n64_vanilla_arena(void);
#else
extern SpatialPartitionCell gStaticSurfacePartition[NUM_CELLS][NUM_CELLS];
extern SpatialPartitionCell gDynamicSurfacePartition[NUM_CELLS][NUM_CELLS];
#define PARTITION_CELL(partition, z, x) ((partition)[z][x])
#define CELL_OF(coord) ((coord) / CELL_SIZE)
#define IN_CELL(coord) ((coord) % CELL_SIZE)
#endif

extern s32 gSurfaceNodesAllocated;
extern s32 gSurfacesAllocated;
extern s32 gNumStaticSurfaceNodes;
extern s32 gNumStaticSurfaces;
extern s32 gNumSOCSurfaceNodes;
extern s32 gNumSOCSurfaces;

#define SURFACE_POOL_STATIC  0
#define SURFACE_POOL_DYNAMIC 1
#define SURFACE_POOL_SOC     2

void alloc_surface_pools(void);
struct Surface *alloc_surface(s32 poolType);
void add_surface(struct Surface *surface);
void add_surface_without_hook(struct Surface *surface);
void remove_surface_from_partition(struct Surface *surface);
void delete_surface(struct Surface *surface);
bool swap_and_pop_surface_pool(s32 poolType, struct Surface *surface);

u32 get_area_terrain_size(s16 *data);

void load_area_terrain(s16 index, s16 *data, s8 *surfaceRooms, s16 *macroObjects);
void clear_dynamic_surfaces(void);
/* |description|
Loads the object's collision data into dynamic collision.
You must run this every frame in your object's behavior loop for it to have collision
|descriptionEnd| */
void load_object_collision_model(void);
/* |description|
Loads the object's collision data into static collision.
You may run this only once to capture the object's collision at that frame.
|descriptionEnd| */
struct StaticObjectCollision *load_static_object_collision();
/* |description|Toggles a collection of static object surfaces|descriptionEnd| */
void toggle_static_object_collision(struct StaticObjectCollision *col, bool tangible);
/* |description|Gets a surface corresponding to `index` from the static object collision|descriptionEnd| */
struct Surface *get_static_object_surface(struct StaticObjectCollision *col, u32 index);
/* |description|Removes all surfaces belonging to a static object collision and reclaims the SOC metadata|descriptionEnd| */
void remove_static_object_collision(struct StaticObjectCollision *col);
/* |description|Gets a surface corresponding to `index` from the surface pool buffer|descriptionEnd| */
struct Surface *obj_get_surface_from_index(struct Object *o, u32 index);
/* |description|Checks if a surface has force|descriptionEnd| */
bool surface_has_force(s16 surfaceType);

#endif // SURFACE_LOAD_H
