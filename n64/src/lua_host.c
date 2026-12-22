/* The console's Lua: Lua 5.3's runtime (n64/lua), without its interpreter: mods' functions are made C by the app
 * (netplay/app/src/convert/lua_c.rs). Its memory is the heap's (n64/src/libc.c), its small blocks, most of what Lua
 * makes, taken from it by the 4 KB: the heap has 16 bytes of its own before each of its blocks, and looks through the
 * free ones for room. Lua says each block's size as it gives it back, so these have none, and those given back wait in a
 * list of their size's. */
#include <ultra64.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "macros.h"
#include "lua_host.h"
#include "lua_log.h"
#include "lauxlib.h"
#include "lualib.h"
#include "laottable.h"
#include "laotmod.h"
#include "pc/mods/mods.h"

void n64_fatal(const char *message, u32 a, u32 b); /* n64/src/libc.c */

#define SMALL 1024  /* bytes: the biggest small block's: a table's 32 nodes (with 256, those that tables outgrew left the
                       * heap 80 holes of less than 1 KB between the chunks) */
#define CHUNK 0xFF0 /* what small blocks are taken from: 4 KB with the heap's header */
#define CLASS(size) (((size) + 7) / 8) /* sizes by 8 bytes, a double's alignment */

struct Free { struct Free *next; };
static struct Free *sFree[CLASS(SMALL) + 1];
struct Chunk { struct Chunk *next; u32 pad; };
static struct Chunk *sChunks;
static u8 *sRest, *sRestEnd; /* the newest chunk's, not yet taken */
u32 gN64LuaHeap;
u32 gN64LuaMade; /* the bytes it has ever asked for, for the tests */

static void small_free(void *p, u32 class) {
    ((struct Free *) p)->next = sFree[class];
    sFree[class] = p;
}

static void *small_alloc(u32 class) {
    struct Free *p = sFree[class];
    if (p != NULL) {
        sFree[class] = p->next;
        return p;
    }
    if (sRestEnd - sRest < (s32) class * 8) {
        struct Chunk *chunk = malloc(CHUNK);
        if (chunk == NULL) { return NULL; }
        gN64LuaHeap += CHUNK;
        if (sRest != sRestEnd) { small_free(sRest, (sRestEnd - sRest) / 8); }
        chunk->next = sChunks;
        sChunks = chunk;
        sRest = (u8 *) (chunk + 1);
        sRestEnd = (u8 *) chunk + CHUNK;
    }
    void *block = sRest;
    sRest += class * 8;
    return block;
}

/* lua_Alloc: `size` bytes, as `p` had to `old` of them (p NULL: `old` isn't a size); 0: p given back */
static void *lua_alloc(UNUSED void *ud, void *p, size_t old, size_t size) {
    if (p == NULL) { old = 0; }
    if (size == 0) {
        if (old > SMALL) {
            gN64LuaHeap -= old;
            free(p);
        } else if (old != 0) {
            small_free(p, CLASS(old));
        }
        return NULL;
    }
    if (old != 0 && old <= SMALL && size <= SMALL && CLASS(old) == CLASS(size)) { return p; }
    void *block = size <= SMALL ? small_alloc(CLASS(size)) : malloc(size);
    if (block == NULL) { return size <= old ? p : NULL; } /* (Lua takes a block made smaller as always done) */
    if (size > SMALL) { gN64LuaHeap += size; }
    gN64LuaMade += size;
    if (old != 0) {
        memcpy(block, p, MIN(old, size));
        lua_alloc(NULL, p, old, 0);
    }
    return block;
}

static u32 sSaid[64], sSaidCount; /* what n64_lua_log has said, by its hash; none again as Lua starts */
u32 gN64LuaErrors;

bool n64_lua_log(const char *kind, const char *format, ...) {
    char text[256];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    gN64LuaErrors++;
    u32 h = 0x811C9DC5;
    for (const char *c = text; *c != '\0'; c++) { h = (h ^ (u8) *c) * 0x01000193; }
    for (u32 i = 0; i < sSaidCount; i++) {
        if (sSaid[i] == h) { return false; }
    }
    if (sSaidCount == ARRAY_COUNT(sSaid)) { return false; }
    sSaid[sSaidCount++] = h;
    printf("[LUA] %s%s\n", kind, text);
    if (sSaidCount == ARRAY_COUNT(sSaid)) { printf("[LUA] no more is said\n"); }
    return true;
}

/* An error no pcall is there for. */
static int lua_panic(lua_State *L) {
    const char *message = lua_tostring(L, -1);
    n64_fatal(message != NULL ? message : "Lua: an error with no message", 0, 0);
    return 0;
}

/* How its collector goes, in percents: how much there is when it starts again, of what the last time left, and how fast
 * it is. While scripts load, soon: what they leave would take as much of the heap as they do, in chunks they share. */
#define PAUSE_LOADING 105
#define SPEED_LOADING 1000
#define PAUSE 110
#define SPEED 800

lua_State *n64_lua_open(void) {
    sSaidCount = 0;
    extern u8 laot_table[]; /* n64/lua/laottable.c: where the link should have it */
    if ((u32) laot_table != LAOT_TABLE) { n64_fatal("Lua's functions misplaced", (u32) laot_table, LAOT_TABLE); }
    static const luaL_Reg sLibraries[] = {
        { "_G", luaopen_base },
        { LUA_TABLIBNAME, luaopen_table },
        { LUA_STRLIBNAME, luaopen_string },
        { LUA_MATHLIBNAME, luaopen_math },
        { LUA_UTF8LIBNAME, luaopen_utf8 },
    };
    lua_State *L = lua_newstate(lua_alloc, NULL);
    if (L == NULL) { return NULL; }
    lua_atpanic(L, lua_panic);
    lua_gc(L, LUA_GCSETPAUSE, PAUSE_LOADING);
    lua_gc(L, LUA_GCSETSTEPMUL, SPEED_LOADING);
    for (u32 i = 0; i < ARRAY_COUNT(sLibraries); i++) {
        luaL_requiref(L, sLibraries[i].name, sLibraries[i].func, 1);
        lua_pop(L, 1);
    }
    return L;
}

/* The chunks none of whose blocks is Lua's any more given back to the heap */
static void trim(void) {
    u32 count = 0;
    for (struct Chunk *c = sChunks; c != NULL; c = c->next) { count++; }
    struct Count { struct Chunk *chunk; u32 free; } *chunks = malloc(count * sizeof(*chunks));
    if (chunks == NULL) { return; }
    u32 n = 0;
    for (struct Chunk *c = sChunks; c != NULL; c = c->next) { /* by their addresses */
        u32 i = n++;
        for (; i > 0 && chunks[i - 1].chunk > c; i--) { chunks[i] = chunks[i - 1]; }
        chunks[i].chunk = c;
        chunks[i].free = 0;
    }
#define CHUNK_OF(p) ({                                                                  \
        u32 low = 0, high = n;                                                          \
        while (high - low > 1) {                                                        \
            u32 middle = (low + high) / 2;                                              \
            if ((void *) chunks[middle].chunk <= (void *) (p)) { low = middle; } else { high = middle; } \
        }                                                                               \
        &chunks[low];                                                                   \
    })
#define EMPTY(c) ((c)->free == CHUNK - sizeof(struct Chunk))
    for (u32 class = 1; class < ARRAY_COUNT(sFree); class++) {
        for (struct Free *p = sFree[class]; p != NULL; p = p->next) { CHUNK_OF(p)->free += class * 8; }
    }
    for (u32 class = 1; class < ARRAY_COUNT(sFree); class++) {
        for (struct Free **p = &sFree[class]; *p != NULL;) {
            if (EMPTY(CHUNK_OF(*p))) { *p = (*p)->next; } else { p = &(*p)->next; }
        }
    }
    for (struct Chunk **c = &sChunks; *c != NULL;) {
        struct Chunk *chunk = *c;
        if (!EMPTY(CHUNK_OF(chunk))) {
            c = &chunk->next;
            continue;
        }
        *c = chunk->next;
        free(chunk);
        gN64LuaHeap -= CHUNK;
    }
    free(chunks);
}

void n64_lua_collect(void) {
    extern lua_State *gLuaState; /* src/pc/lua/smlua.c */
    if (gLuaState == NULL) { return; }
    lua_gc(gLuaState, LUA_GCSETPAUSE, PAUSE);
    lua_gc(gLuaState, LUA_GCSETSTEPMUL, SPEED);
    lua_gc(gLuaState, LUA_GCCOLLECT, 0);
    trim();
}

static const struct laot_Mod *const *sActive; /* gActiveMods' mods' */

/* `mod`'s strings are its pack's, which nothing writes */
bool n64_lua_activate(const struct laot_Mod *const *mods, u32 count) {
    for (u32 i = 0; i < gActiveMods.entryCount; i++) {
        free(gActiveMods.entries[i]->files);
        free(gActiveMods.entries[i]);
    }
    free(gActiveMods.entries);
    gActiveMods.entryCount = 0;
    gActiveMods.entries = count != 0 ? calloc(count, sizeof(struct Mod *)) : NULL;
    sActive = mods;
    if (count != 0 && gActiveMods.entries == NULL) { return false; }
    for (u32 i = 0; i < count; i++) {
        const struct laot_Mod *from = mods[i];
        struct Mod *mod = calloc(1, sizeof(struct Mod));
        struct ModFile *files = calloc(from->count, sizeof(struct ModFile));
        if (mod == NULL || files == NULL) {
            free(mod);
            free(files);
            return false;
        }
        snprintf(mod->name, sizeof(mod->name), "%s", from->name);
        mod->description = (char *) from->description;
        mod->category = (char *) from->category;
        mod->incompatible = (char *) from->incompatible;
        snprintf(mod->relativePath, sizeof(mod->relativePath), "%s", from->path);
        mod->files = files;
        mod->index = i;
        mod->fileCount = mod->fileCapacity = from->count;
        mod->isDirectory = mod->enabled = mod->selectable = true;
        mod->pausable = from->pausable;
        mod->ignoreScriptWarnings = from->ignore_warnings;
        for (u32 k = 0; k < from->count; k++) {
            snprintf(files[k].relativePath, sizeof(files[k].relativePath), "%s", from->scripts[k].file);
            files[k].cachedPath = files[k].relativePath;
        }
        gActiveMods.entries[gActiveMods.entryCount++] = mod;
    }
    return true;
}

int n64_lua_load_file(lua_State *L, struct Mod *mod, struct ModFile *file) {
    extern u32 gN64Scripts; /* n64/src/n64_main.c's watchdog's */
    gN64Scripts++;
    return sActive[mod->index]->scripts[file - mod->files].load(L);
}

/* every mod's has the same: the first's */
void n64_lua_prelude(lua_State *L) {
    if (sActive[0]->prelude(L) != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
        printf("lua: coopdx's own didn't run: %s\n", lua_tostring(L, -1));
        lua_pop(L, 1);
        return;
    }
    n64_lua_sync_tables_start(L);
}

void n64_lua_close(lua_State *L) {
    n64_lua_fields_start(NULL);
    lua_close(L);
    void n64_lua_code_stop(void); /* n64/src/lua_code.c */
    n64_lua_code_stop();
    while (sChunks != NULL) {
        struct Chunk *next = sChunks->next;
        free(sChunks);
        gN64LuaHeap -= CHUNK;
        sChunks = next;
    }
    memset(sFree, 0, sizeof(sFree));
    sRest = sRestEnd = NULL;
}
