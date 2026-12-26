/* The console's model manager: DynOS's (data/dynos_mgr_models.cpp), which keeps the loaded models in C++
 * maps, here in arrays. A model is a geo layout or display list processed into a graph node in one of
 * the model pools; its id is what objects spawn with. An id can have several models (a level's over the
 * permanent one): the latest is used, and clearing a pool brings back what was under it. */
#include <ultra64.h>
#include "types.h"
#include "model_ids.h"
#include "engine/geo_layout.h"
#include "engine/graph_node.h"
#include "game/memory.h"
#include "data/dynos.c.h"
#include "pc/lua/utils/smlua_model_utils.h"
#include "mod_assets.h"

void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */

struct ModelInfo {
    u32 id;
    void *asset;
    struct GraphNode *graphNode;
    enum ModelPool modelPool;
};

#define MAX_MODELS 512        /* every pool's together */
#define MAX_POOL_ASSETS 256   /* one pool's */
#define MAX_OVERWRITES 64

static struct DynamicPool *sModelPools[MODEL_POOL_MAX];
/* Each pool's assets and the model each became (DynOS's sAssetMap). */
static struct ModelInfo sAssets[MODEL_POOL_MAX][MAX_POOL_ASSETS];
static u32 sAssetCount[MODEL_POOL_MAX];
/* Every model, oldest first (DynOS's sIdMap: an id's models in the order they were loaded). */
static struct ModelInfo sModels[MAX_MODELS];
static u32 sModelCount;
/* Ids that stand for another (DynOS's sOverwriteMap). */
static struct { u32 from, to; } sOverwrites[MAX_OVERWRITES];
static u32 sOverwriteCount;
u32 gN64LevelsGone; /* the levels whose models have been cleared: whatever a level had is gone by then */

/* The last lookups' answers, until a model is loaded, an id overwritten or a pool cleared (lookups_changed):
 * a hidden box or a purple switch loads and sets its model every frame, a particle's spawn gets its model's
 * (some 13 a frame with three players in WDW's water), and each searched every asset and model. */
#define LOOKUPS 16
static struct { void *asset; struct ModelInfo *info; } sAssetLookups[MODEL_POOL_MAX][LOOKUPS];
static struct { u32 id; struct GraphNode *graphNode; } sGeoLookups[LOOKUPS];
static struct { const struct GraphNode *graphNode; u32 id; } sNodeLookups[LOOKUPS]; /* (each looks at every model's id for each, 0.6 ms) */

static void lookups_changed(void) {
    bzero(sAssetLookups, sizeof(sAssetLookups));
    bzero(sGeoLookups, sizeof(sGeoLookups));
    bzero(sNodeLookups, sizeof(sNodeLookups));
}

static struct ModelInfo *asset_find(enum ModelPool pool, void *asset) {
    u32 slot = ((u32) asset >> 4) % LOOKUPS;
    if (asset != NULL && sAssetLookups[pool][slot].asset == asset) { return sAssetLookups[pool][slot].info; }
    struct ModelInfo *found = NULL;
    for (u32 i = 0; i < sAssetCount[pool]; i++) {
        if (sAssets[pool][i].asset == asset) { found = &sAssets[pool][i]; break; }
    }
    sAssetLookups[pool][slot].asset = asset;
    sAssetLookups[pool][slot].info = found;
    return found;
}

/* An id's latest model. */
static struct ModelInfo *model_latest(u32 id) {
    for (s32 i = (s32) sModelCount - 1; i >= 0; i--) {
        if (sModels[i].id == id) { return &sModels[i]; }
    }
    return NULL;
}

static u32 model_count(u32 id) {
    u32 count = 0;
    for (u32 i = 0; i < sModelCount; i++) {
        count += sModels[i].id == id;
    }
    return count;
}

static void overwrite_set(u32 from, u32 to) {
    lookups_changed();
    for (u32 i = 0; i < sOverwriteCount; i++) {
        if (sOverwrites[i].from == from) { sOverwrites[i].to = to; return; }
    }
    if (sOverwriteCount == MAX_OVERWRITES) { n64_fatal("models: too many overwritten ids", from, to); }
    sOverwrites[sOverwriteCount].from = from;
    sOverwrites[sOverwriteCount].to = to;
    sOverwriteCount++;
}

static u32 find_empty_id(bool permanent) {
    u32 id = permanent ? 9999 : VANILLA_ID_END + 1;
    s32 dir = permanent ? -1 : 1;
    while (TRUE) {
        if (id != 9999 && model_latest(id) == NULL) { return id; }
        id += dir;
    }
}

static struct GraphNode *check_pool(enum ModelPool pool, u32 *aId, void *aAsset, bool aDeDuplicate) {
    if (!aDeDuplicate) { return NULL; }
    struct ModelInfo *found = asset_find(pool, aAsset);
    if (found == NULL) { return NULL; }
    if (pool != MODEL_POOL_PERMANENT) {
        if (*aId && *aId != found->id) { overwrite_set(*aId, found->id); }
        *aId = found->id;
        return found->graphNode;
    }
    if (!*aId || *aId == found->id) {
        if (!*aId) { *aId = found->id; }
        return found->graphNode;
    }
    return NULL;
}

enum ModelLoadType { MLT_GEO, MLT_DL, MLT_STORE };

static struct GraphNode *load(u32 *aId, enum ModelPool aModelPool, void *aAsset, u8 aLayer,
                              struct GraphNode *aGraphNode, bool aDeDuplicate, enum ModelLoadType mlt) {
    if (aModelPool >= MODEL_POOL_MAX) { return NULL; }
    // The session's models (smlua_model_util_load's, loaded when an object first needs one) last across
    // levels on PC, where every asset is always in memory. On the console a model's display lists are in
    // its group's region, which the next level refills (n64/regions.h): they're the level's.
    if (aModelPool == MODEL_POOL_SESSION) { aModelPool = MODEL_POOL_LEVEL; }
    if (!sModelPools[aModelPool]) { sModelPools[aModelPool] = dynamic_pool_init(); }

    struct GraphNode *node;
    void *aGeo;
    if ((node = check_pool(MODEL_POOL_PERMANENT, aId, aAsset, aDeDuplicate)) != NULL) { return node; }
    if (aModelPool == MODEL_POOL_SESSION) {
        if ((node = check_pool(MODEL_POOL_SESSION, aId, aAsset, aDeDuplicate)) != NULL) { return node; }
        if ((node = check_pool(MODEL_POOL_LEVEL, aId, aAsset, aDeDuplicate)) != NULL) { return node; }
    }
    if (aModelPool == MODEL_POOL_LEVEL) {
        if ((node = check_pool(MODEL_POOL_LEVEL, aId, aAsset, aDeDuplicate)) != NULL) { return node; }
    }

    switch (mlt) {
        case MLT_GEO:
            aGeo = n64_mod_model_geo(aAsset); /* a Lua mod's, its block read now */
            node = aGeo != NULL ? process_geo_layout(sModelPools[aModelPool], aGeo) : NULL;
            break;
        case MLT_DL:
            node = (struct GraphNode *) init_graph_node_display_list(sModelPools[aModelPool], NULL, aLayer, aAsset);
            break;
        case MLT_STORE:
            node = aGraphNode;
            break;
    }
    if (!node) { return NULL; }
    if (!*aId) { *aId = find_empty_id(aModelPool == MODEL_POOL_PERMANENT); }

    struct ModelInfo info = { .id = *aId, .asset = aAsset, .graphNode = node, .modelPool = aModelPool };
    if (sModelCount == MAX_MODELS) { n64_fatal("models: too many models", *aId, (u32) aAsset); }
    sModels[sModelCount++] = info;
    struct ModelInfo *existing = asset_find(aModelPool, aAsset);
    if (existing) {
        *existing = info;
    } else {
        if (sAssetCount[aModelPool] == MAX_POOL_ASSETS) { n64_fatal("models: too many in a pool", aModelPool, *aId); }
        sAssets[aModelPool][sAssetCount[aModelPool]++] = info;
    }
    lookups_changed();
    return node;
}

static struct GraphNode *load_and_register(u32 *aId, enum ModelPool aModelPool, void *aAsset, u8 aLayer,
                                           struct GraphNode *aGraphNode, bool aDeDuplicate,
                                           enum ModelLoadType mlt) {
    struct GraphNode *node = load(aId, aModelPool, aAsset, aLayer, aGraphNode, aDeDuplicate, mlt);
    smlua_model_util_register_model_id(*aId, aAsset);
    return node;
}

struct GraphNode *dynos_model_load_geo(u32 *aId, enum ModelPool aModelPool, void *aAsset, bool aDeDuplicate) {
    const void *n64_vanilla_copy(const void *original); /* n64/src/levels.c: another level's object's, in a pack's */
    u32 character = n64_mod_character_model(aAsset);
    if (character != 0) {
        *aId = character;
        return dynos_model_get_geo(character);
    }
    aAsset = (void *) n64_vanilla_copy(aAsset);
    return load_and_register(aId, aModelPool, aAsset, 0, NULL, aDeDuplicate, MLT_GEO);
}

struct GraphNode *dynos_model_load_dl(u32 *aId, enum ModelPool aModelPool, u8 aLayer, void *aAsset) {
    return load_and_register(aId, aModelPool, aAsset, aLayer, NULL, true, MLT_DL);
}

struct GraphNode *dynos_model_store_geo(u32 *aId, enum ModelPool aModelPool, void *aAsset, struct GraphNode *aGraphNode) {
    return load_and_register(aId, aModelPool, aAsset, 0, aGraphNode, true, MLT_STORE);
}

struct GraphNode *dynos_model_get_geo(u32 aId) {
    if (!aId) { return NULL; }
    u32 slot = aId % LOOKUPS, id = aId;
    if (sGeoLookups[slot].id == id) { return sGeoLookups[slot].graphNode; }
    for (u32 i = 0; i < sOverwriteCount; i++) {
        if (sOverwrites[i].from == aId) { aId = sOverwrites[i].to; break; }
    }
    struct ModelInfo *info = model_latest(aId);
    if (info == NULL) { info = model_latest(MODEL_ERROR_MODEL); }
    sGeoLookups[slot].id = id;
    sGeoLookups[slot].graphNode = info ? info->graphNode : NULL;
    return sGeoLookups[slot].graphNode;
}

void dynos_model_overwrite_slot(u32 srcSlot, u32 dstSlot) {
    overwrite_set(srcSlot, dstSlot);
}

/* The lowest id whose latest model is this graph node, or one with its geo layout. */
u32 dynos_model_get_id_from_graph_node(struct GraphNode *aNode) {
    u32 slot = (u32) aNode / 16 % LOOKUPS;
    if (aNode != NULL && sNodeLookups[slot].graphNode == aNode) { return sNodeLookups[slot].id; }
    u32 lowest = 9999;
    const void *georef = NULL;
    for (u32 i = 0; i < sModelCount; i++) {
        struct ModelInfo *latest = model_latest(sModels[i].id);
        if (latest == &sModels[i] && latest->graphNode == aNode && latest->id < lowest) {
            lowest = latest->id;
            georef = latest->graphNode->georef;
        }
    }
    if (georef) {
        for (u32 i = 0; i < sModelCount; i++) {
            struct ModelInfo *latest = model_latest(sModels[i].id);
            if (latest == &sModels[i] && latest->graphNode->georef == georef && latest->id < lowest) {
                lowest = latest->id;
            }
        }
    }
    sNodeLookups[slot].graphNode = aNode;
    sNodeLookups[slot].id = lowest < 9999 ? lowest : MODEL_ERROR_MODEL;
    return sNodeLookups[slot].id;
}

u32 dynos_model_get_id_from_asset(void *asset) {
    if (!asset) { return MODEL_NONE; }
    u32 lowest = 9999;
    for (s32 pool = 0; pool < MODEL_POOL_MAX; pool++) {
        struct ModelInfo *info = asset_find(pool, asset);
        if (info == NULL) { continue; }
        u32 id = info->id;
        if (id < lowest) { lowest = id; }
        for (u32 i = 0; i < sOverwriteCount; i++) {
            if (sOverwrites[i].from == id) {
                if (sOverwrites[i].to < lowest) { lowest = sOverwrites[i].to; }
                break;
            }
        }
    }
    return lowest < 9999 ? lowest : MODEL_ERROR_MODEL;
}

/* Every model whose asset or graph node is between start and end, forgotten: a character's block let go
 * (n64/src/characters.c). An id asked for after gets the error model. */
void n64_models_forget(void *start, void *end) {
    u8 *s = start, *e = end;
#define IN_RANGE(info) (((u8 *) (info)->asset >= s && (u8 *) (info)->asset < e) \
                        || ((u8 *) (info)->graphNode >= s && (u8 *) (info)->graphNode < e))
    u32 kept = 0;
    for (u32 i = 0; i < sModelCount; i++) {
        if (!IN_RANGE(&sModels[i])) { sModels[kept++] = sModels[i]; }
    }
    sModelCount = kept;
    for (s32 pool = 0; pool < MODEL_POOL_MAX; pool++) {
        kept = 0;
        for (u32 i = 0; i < sAssetCount[pool]; i++) {
            if (!IN_RANGE(&sAssets[pool][i])) { sAssets[pool][kept++] = sAssets[pool][i]; }
        }
        sAssetCount[pool] = kept;
    }
#undef IN_RANGE
    lookups_changed();
}

void dynos_model_clear_pool(enum ModelPool aModelPool) {
    if (!sModelPools[aModelPool]) { return; }
    dynamic_pool_free_pool(sModelPools[aModelPool]);
    if (aModelPool == MODEL_POOL_LEVEL) {
        sOverwriteCount = 0;
        n64_mod_models_free();
        gN64LevelsGone++;
    }

    for (u32 a = 0; a < sAssetCount[aModelPool]; a++) {
        struct ModelInfo *info = &sAssets[aModelPool][a];
        // preventing clearing permanent vanilla model slot
        if (info->id <= VANILLA_ID_END && model_count(info->id) <= 1
            && asset_find(MODEL_POOL_PERMANENT, info->asset) != NULL) {
            continue;
        }
        u32 kept = 0;
        for (u32 i = 0; i < sModelCount; i++) {
            if (!(sModels[i].id == info->id && sModels[i].modelPool == aModelPool)) {
                sModels[kept++] = sModels[i];
            }
        }
        sModelCount = kept;
    }
    sAssetCount[aModelPool] = 0;
    lookups_changed();
}
