/* coopdx's objects (src/pc/lua/smlua_cobject.c: a player, an object, a camera...), their fields read and written by
 * Lua's runtime itself (luaV_finishget and luaV_finishset, n64/lua/lvm.c). coopdx's way is a call of its function for
 * each, which looks the field's name up in its object's table and makes or finds the Lua object of what it gives: 25 us
 * here, most of it the caches' misses. So what that found is kept: each field's place and type, by its name's string and
 * its object's type, and the Lua object of each of the game's lately pushed. What isn't kept, or isn't as plain as a
 * number or an object, goes coopdx's way (these return 0), which keeps it for the next time; so nothing here makes
 * anything in Lua's memory, nor fails. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "lprefix.h"
#include "lua.h"
#include "ldo.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"
#include "lvm.h"
#include "pc/lua/smlua.h"
#include "pc/mods/mod.h"
#include "engine/surface_load.h"
#include "lua_host.h"
#include "paging.h"

/* A field, a data cache line's 16 bytes. `mod`: 0, or a mod's own field (define_custom_obj_fields), its index and 1 */
struct Field {
    const TString *key; /* NULL: none */
    u16 lot;
    u16 offset;
    u8 type; /* enum LuaValueType */
    u8 immutable;
    u16 of; /* an object's type (its lot), what the field holds or points to */
    u32 mod;
};
#define FIELDS 256
#define OBJECTS 512
#define WAYS 4 /* the places each can be in: with one or two, some a frame uses put each other out */
#define UNKNOWN 64
struct Kept {
    struct Field fields[FIELDS];
    Udata *objects[OBJECTS];
    const TString *unknown[UNKNOWN]; /* names looked for among coopdx's that aren't */
};
static struct Kept *sKept;
static void *sBlock; /* (sKept in it, at a cache line's start) */
static const Table *sObjects; /* coopdx's objects' metatable: NULL while Lua's off, so nothing's an object */

#define OBJECT(u) ((CObject *) getudatamem(u))

/* the first of a field's places */
static struct Field *field_place(const TString *key, u32 lot) {
    return &sKept->fields[(((u32) key >> 3) ^ ((u32) key >> 11) ^ lot * 29) % (FIELDS / WAYS) * WAYS];
}
static u32 object_place(const void *p, u32 lot) {
    return (((u32) p >> 2) ^ ((u32) p >> 10) ^ lot * 29) % (OBJECTS / WAYS) * WAYS;
}
/* where the object of the game's `p` is; or NULL */
static Udata **object_find(const void *p, u32 lot) {
    Udata **u = &sKept->objects[object_place(p, lot)];
    for (u32 i = 0; i < WAYS; i++, u++) {
        if (*u != NULL && OBJECT(*u)->pointer == p && OBJECT(*u)->lot == lot) { return u; }
    }
    return NULL;
}

/* `t`'s object and its field `key`'s, if it's one of coopdx's and it's kept; else NULL */
static inline struct Field *find(const TValue *t, const TString *key, const CObject **object) {
    Udata *u = uvalue(t);
    if (u->metatable != sObjects) { return NULL; }
    const CObject *o = *object = OBJECT(u);
    struct Field *f = field_place(key, o->lot);
    for (u32 i = 0; f->key != key || f->lot != o->lot; f++) {
        if (++i == WAYS) { return NULL; }
    }
    if (o->freed || (f->mod != 0 && (gLuaActiveMod == NULL || f->mod != gLuaActiveMod->index + 1u))) { return NULL; }
    return f;
}

/* t.key to val (a full userdata's, a short string's): 1; or 0, coopdx's way */
int n64_lua_field_get(const TValue *t, const TString *key, TValue *val) {
    const CObject *o;
    const struct Field *f = find(t, key, &o);
    if (f == NULL) { return 0; }
    const u8 *p = (const u8 *) o->pointer + f->offset;
    const void *to = p;
    switch (f->type) {
        case LVT_F32: setfltvalue(val, *(const f32 *) p); return 1;
        case LVT_S16: setivalue(val, *(const s16 *) p); return 1;
        case LVT_S32: setivalue(val, *(const s32 *) p); return 1;
        case LVT_U32: setivalue(val, *(const u32 *) p); return 1;
        case LVT_U16: setivalue(val, *(const u16 *) p); return 1;
        case LVT_U8: setivalue(val, *p); return 1;
        case LVT_S8: setivalue(val, *(const s8 *) p); return 1;
        case LVT_BOOL: setbvalue(val, *p != 0); return 1;
        case LVT_F32_S16: setfltvalue(val, *(const s16 *) p); return 1;
        case LVT_COBJECT_P:
            to = *(void *const *) p;
            if (to == NULL) {
                setnilvalue(val);
                return 1;
            }
            /* fall through */
        case LVT_COBJECT: {
            Udata **u = object_find(to, f->of);
            if (u == NULL) { return 0; }
            setuvalue(NULL, val, *u);
            return 1;
        }
        default: return 0;
    }
}

/* `v` as coopdx's functions take a number for an integer field (smlua_to_integer): its fraction left out */
static inline bool integer(const TValue *v, s32 *i) {
    if (ttisinteger(v)) {
        *i = (s32) ivalue(v); /* (what a field of 32 bits or less has of it) */
        return true;
    }
    if (ttisfloat(v) && fltvalue(v) > -2147483648.0 && fltvalue(v) < 2147483648.0) {
        *i = (s32) fltvalue(v);
        return true;
    }
    return false;
}

/* t.key = v: 1; or 0, coopdx's way */
int n64_lua_field_set(const TValue *t, const TString *key, const TValue *v) {
    const CObject *o;
    const struct Field *f = find(t, key, &o);
    if (f == NULL || f->immutable) { return 0; }
    u8 *p = (u8 *) o->pointer + f->offset;
    if (o->lot == LOT_SURFACE || (u32) (p - gN64SurfacesFrom) < (u32) (gN64SurfacesTo - gN64SurfacesFrom)) { gN64FloorsChanged = true; }
    s32 i;
    switch (f->type) {
        case LVT_F32:
            if (ttisfloat(v)) {
                *(f32 *) p = fltvalue(v);
            } else if (ttisinteger(v) && ivalue(v) == (s32) ivalue(v)) {
                *(f32 *) p = (s32) ivalue(v);
            } else {
                return 0;
            }
            return 1;
        case LVT_S16:
        case LVT_U16:
        case LVT_F32_S16:
            if (!integer(v, &i)) { return 0; }
            *(u16 *) p = i;
            return 1;
        case LVT_S32:
        case LVT_U32:
            if (!integer(v, &i)) { return 0; }
            *(u32 *) p = i;
            return 1;
        case LVT_U8:
        case LVT_S8:
            if (!integer(v, &i)) { return 0; }
            *p = i;
            return 1;
        case LVT_BOOL:
            if (!ttisboolean(v)) { return 0; }
            *p = bvalue(v);
            return 1;
        default: return 0;
    }
}

/* From coopdx's functions for a read or write (smlua__get_field, smlua__set_field: the name their second argument):
 * the field it found */
void n64_lua_field_keep(lua_State *L, u16 lot, const struct LuaObjectField *found) {
    const TValue *key = L->ci->func + 2;
    if (sObjects == NULL || !ttisshrstring(key) || found->valueOffset > 0xFFFF) { return; }
    struct Field f = { .key = tsvalue(key), .lot = lot, .offset = found->valueOffset, .type = found->valueType,
                       .immutable = found->immutable, .of = found->lot };
    if (found->count > 1 || found->valueType == LVT_FUNCTION || found->valueType == LVT_PROPERTY) { return; }
    if (found->key == NULL) { f.mod = gLuaActiveMod->index + 1; } /* (only a mod's own hasn't its name) */
    struct Field *place = field_place(f.key, lot);
    u32 at = 0; /* its own (another mod's of the name), or the last, the longest there */
    while (at < WAYS - 1 && (place[at].key != f.key || place[at].lot != lot)) { at++; }
    for (; at > 0; at--) { place[at] = place[at - 1]; }
    *place = f;
}

/* From the same, before they look it up (some seven pages: the tables, their names): the field, if it's kept (what it
 * holds isn't as plain as this file reads, or is an object that isn't kept) */
bool n64_lua_field_kept(lua_State *L, struct LuaObjectField *f) {
    const TValue *t = L->ci->func + 1, *key = t + 1;
    const CObject *o;
    if (sObjects == NULL || !ttisshrstring(key)) { return false; }
    const struct Field *k = find(t, tsvalue(key), &o);
    if (k == NULL) { return false; }
    *f = (struct LuaObjectField) { .key = k->mod == 0 ? getstr(tsvalue(key)) : NULL, .valueType = k->type,
                                   .valueOffset = k->offset, .immutable = k->immutable, .lot = k->of };
    return true;
}

/* _G's __index: a name coopdx has in the cartridge (n64/src/lua_globals.c, paged), unless it was looked for lately and
 * isn't one: a script can ask for the same global that's nil each frame */
int n64_lua_global(lua_State *L) {
    int n64_lua_global_find(lua_State *L) __attribute__((long_call));
    const TValue *key = L->ci->func + 2;
    if (sObjects == NULL || !ttisshrstring(key)) { return n64_lua_global_find(L); }
    const TString **unknown = &sKept->unknown[(((u32) tsvalue(key) >> 3) ^ ((u32) tsvalue(key) >> 9)) % UNKNOWN];
    if (*unknown == tsvalue(key)) { return 0; }
    const TString *name = tsvalue(key);
    int results = n64_lua_global_find(L);
    if (results == 0) { *unknown = name; }
    return results;
}

/* (one that wasn't may be now: _G has another metatable) */
void n64_lua_fields_unknown(void) {
    if (sObjects != NULL) { bzero(sKept->unknown, sizeof(sKept->unknown)); }
}

/* Where Lua has had an object of the game's since the level loaded, a bit for those of some 16 bytes: what the game frees
 * each frame, every platform's surfaces, are mostly not, and to find that among all that it has was 6 us each */
static u32 sMade[256];
#define MADE(p) (((u32) (p) >> 4 ^ (u32) (p) >> 17) % (32 * ARRAY_COUNT(sMade)))
void n64_lua_object_made(const void *p) { sMade[MADE(p) / 32] |= 1u << MADE(p) % 32; }
bool n64_lua_object_may(const void *p) { return (sMade[MADE(p) / 32] >> MADE(p) % 32) & 1; }
/* those it has now only (n64_lua_collect) */
void n64_lua_objects_made(lua_State *L) {
    extern int gSmLuaCObjects; /* src/pc/lua/smlua_cobject.c */
    bzero(sMade, sizeof(sMade));
    lua_rawgeti(L, LUA_REGISTRYINDEX, gSmLuaCObjects);
    for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) { n64_lua_object_made(((const CObject *) lua_touserdata(L, -1))->pointer); }
    lua_pop(L, 1);
}

/* From smlua_push_object: the object of the game's `p` pushed, if it's kept; and the one on the stack's top, to keep */
CObject *n64_lua_object_push(lua_State *L, u16 lot, const void *p) {
    if (sObjects == NULL) { return NULL; }
    Udata **u = object_find(p, lot);
    if (u == NULL) { return NULL; }
    setuvalue(L, L->top, *u);
    L->top++;
    return OBJECT(*u);
}
void n64_lua_object_keep(lua_State *L) {
    if (sObjects == NULL) { return; }
    Udata *u = uvalue(L->top - 1);
    const CObject *o = OBJECT(u);
    Udata **kept = object_find(o->pointer, o->lot);
    if (kept != NULL) {
        *kept = u;
        return;
    }
    Udata **place = &sKept->objects[object_place(o->pointer, o->lot)];
    for (u32 i = WAYS - 1; i > 0; i--) { place[i] = place[i - 1]; }
    *place = u;
}
/* A mod's typed functions' (n64/lua/lvm.h): where the game has the object `v` is, if it's one of a `lot`; and Lua's object of
 * the game's `p` to `to`, nil for none */
void *luaV_aotobject(const TValue *v, int lot) {
    if (!ttisfulluserdata(v) || uvalue(v)->metatable != sObjects) { return NULL; }
    const CObject *o = OBJECT(uvalue(v));
    return o->lot == lot && !o->freed ? o->pointer : NULL;
}
void luaV_aotpushobject(lua_State *L, StkId to, void *p, int lot) {
    if (p == NULL) {
        setnilvalue(to);
        return;
    }
    Udata **u = object_find(p, lot);
    if (u != NULL) {
        setuvalue(L, to, *u);
        return;
    }
    ptrdiff_t at = savestack(L, to);
    luaD_checkstack(L, LUA_MINSTACK); /* (a C function's room: its caller is a Lua function) */
    smlua_push_object(L, lot, p, NULL);
    setobjs2s(L, restorestack(L, at), L->top - 1);
    L->top--;
}
/* What its functions take of Lua's: a texture (smlua_to_texture_info), and a vector's three, which go back to where they
 * were (smlua_get_vec3f, smlua_push_vec3f) */
static const TString *sTexture, *sAxes[3]; /* "texture"; "x", "y" and "z" */
bool n64_lua_texture_of(const TValue *v, struct TextureInfo *info);
void *luaV_aottexture(const TValue *v) {
    static struct TextureInfo sInfo;
    return n64_lua_texture_of(v, &sInfo) ? &sInfo : NULL;
}
int luaV_aotvec(const TValue *v, float *out) {
    if (ttisfulluserdata(v)) {
        const f32 *p = luaV_aotobject(v, LOT_VEC3F);
        if (p == NULL) { return 0; }
        for (u32 i = 0; i < 3; i++) { out[i] = p[i]; }
        return 1;
    }
    if (!ttistable(v) || hvalue(v)->metatable != NULL || sAxes[0] == NULL) { return 0; }
    for (u32 i = 0; i < 3; i++) {
        lua_Number n;
        if (!luaV_aotnumber(luaH_getshortstr(hvalue(v), (TString *) sAxes[i]), &n)) { return 0; }
        out[i] = n;
    }
    return 1;
}
void luaV_aotvecback(const TValue *v, const float *in) {
    if (ttisfulluserdata(v)) {
        f32 *p = luaV_aotobject(v, LOT_VEC3F);
        for (u32 i = 0; i < 3; i++) { p[i] = in[i]; }
        return;
    }
    for (u32 i = 0; i < 3; i++) { /* (each is there: luaV_aotvec) */
        TValue *slot = (TValue *) luaH_getshortstr(hvalue(v), (TString *) sAxes[i]);
        setfltvalue(slot, in[i]);
    }
}
/* one that's freed (smlua_cobject_invalidate): a new object of the game's there has another */
void n64_lua_object_forget(const void *p, u16 lot) {
    if (sObjects == NULL) { return; }
    Udata **u = object_find(p, lot);
    if (u != NULL) { *u = NULL; }
}

/* A C function's arguments as coopdx's functions take them (src/pc/lua/smlua_utils.c, whose own do the rest: another
 * type's, its errors), each of which was four to six calls. */
#define PAGED(type, name, ...) extern type n64##name(__VA_ARGS__) __attribute__((long_call))
PAGED(bool, smlua_to_boolean, lua_State *L, int index);
PAGED(lua_Integer, smlua_to_integer, lua_State *L, int index);
PAGED(lua_Number, smlua_to_number, lua_State *L, int index);
PAGED(void *, smlua_to_cobject, lua_State *L, int index, u16 lot);

static inline const TValue *argument(lua_State *L, int index) {
    const TValue *v = index > 0 ? L->ci->func + index : L->top + index;
    return v < L->top && index > LUA_REGISTRYINDEX ? v : luaO_nilobject;
}

bool smlua_to_boolean(lua_State *L, int index) {
    const TValue *v = argument(L, index);
    if (!ttisboolean(v)) { return n64smlua_to_boolean(L, index); }
    gSmLuaConvertSuccess = true;
    return bvalue(v);
}
lua_Integer smlua_to_integer(lua_State *L, int index) {
    const TValue *v = argument(L, index);
    if (!ttisinteger(v)) { return n64smlua_to_integer(L, index); }
    gSmLuaConvertSuccess = true;
    return ivalue(v);
}
lua_Number smlua_to_number(lua_State *L, int index) {
    const TValue *v = argument(L, index);
    if (ttisfloat(v)) {
        gSmLuaConvertSuccess = true;
        return fltvalue(v);
    }
    if (!ttisinteger(v) || ivalue(v) != (s32) ivalue(v)) { return n64smlua_to_number(L, index); }
    gSmLuaConvertSuccess = true;
    return (s32) ivalue(v);
}
void *smlua_to_cobject(lua_State *L, int index, u16 lot) {
    const TValue *v = argument(L, index);
    if (sObjects == NULL || !ttisfulluserdata(v) || uvalue(v)->metatable != sObjects) { return n64smlua_to_cobject(L, index, lot); }
    const CObject *o = OBJECT(uvalue(v));
    if (o->lot != lot || o->pointer == NULL || o->freed) { return n64smlua_to_cobject(L, index, lot); }
    gSmLuaConvertSuccess = true;
    return o->pointer;
}

/* Before the collector frees what it hasn't marked (lgc.c's atomic, as Lua's own cache of strings): what's kept of it */
void n64_lua_fields_clear(void) {
    if (sObjects == NULL) { return; }
    for (u32 i = 0; i < FIELDS; i++) {
        struct Field *f = &sKept->fields[i];
        if (f->key != NULL && iswhite(f->key)) { f->key = NULL; }
    }
    for (u32 i = 0; i < UNKNOWN; i++) {
        if (sKept->unknown[i] != NULL && iswhite(sKept->unknown[i])) { sKept->unknown[i] = NULL; }
    }
    for (u32 i = 0; i < OBJECTS; i++) {
        if (sKept->objects[i] != NULL && iswhite(sKept->objects[i])) { sKept->objects[i] = NULL; }
    }
}

struct n64_LuaSyncTables gN64LuaSyncTables;

/* coopdx's own Lua has run (src/pc/lua/smlua_constants_autogen.c, which makes the metatables): the functions the runtime
 * does itself, kept from the collector */
static const Table *sPointers; /* coopdx's pointers' metatable (smlua_cobject.c) */

/* coopdx's smlua_to_texture_info of a table get_texture_info gave (or one with its `texture`); FALSE: it's something else,
 * for coopdx's own to look at */
bool n64_lua_texture(lua_State *L, int index, struct TextureInfo *info) {
    const TValue *v = L->ci->func + index;
    if (index <= 0 || v >= L->top) { return false; }
    if (sPointers == NULL) { /* (made after its libraries) */
        luaL_getmetatable(L, "CPointer");
        if (ttistable(L->top - 1)) { sPointers = hvalue(L->top - 1); }
        lua_pop(L, 1);
    }
    return n64_lua_texture_of(v, info);
}
bool n64_lua_texture_of(const TValue *v, struct TextureInfo *info) {
    if (!ttistable(v) || sTexture == NULL || sPointers == NULL) { return false; }
    v = luaH_getshortstr(hvalue(v), (TString *) sTexture);
    if (!ttisfulluserdata(v) || uvalue(v)->metatable != sPointers) { return false; }
    const CPointer *p = (const CPointer *) getudatamem(uvalue(v));
    return p->lvt == LVT_TEXTURE_P && p->pointer != NULL && dynos_texture_get_from_data(p->pointer, info);
}

/* The list at `index` that its script wrote out, if it's in the cartridge still (n64/lua/lobject.h): where its numbers are */
const u16 *n64_lua_numbers(lua_State *L, int index, u32 *count) {
    const TValue *v = L->ci->func + index;
    const laot_Numbers *list = ttistable(v) ? luaH_numbers(hvalue(v)) : NULL;
    if (list == NULL) { return NULL; }
    *count = ((const laot_Numbers *) n64_paging_peek(list, sizeof(*list)))->count;
    return list->of;
}

/* coopdx's table_copy of the table at `index`, pushed */
void n64_lua_table_copy(lua_State *L, int index) {
    lua_newtable(L);
    Table *t = hvalue(L->top - 1);
    luaH_copy(L, hvalue(L->ci->func + index), t);
    if (isblack(obj2gco(t))) { luaC_barrierback_(L, t); }
}

void n64_lua_sync_tables_start(lua_State *L) {
    lua_pushstring(L, "texture");
    sTexture = tsvalue(L->top - 1);
    luaL_ref(L, LUA_REGISTRYINDEX);
    static const char *const sNames[3] = { "x", "y", "z" };
    for (u32 i = 0; i < 3; i++) {
        lua_pushstring(L, sNames[i]);
        sAxes[i] = tsvalue(L->top - 1);
        luaL_ref(L, LUA_REGISTRYINDEX);
    }
    sPointers = NULL;
    static const char *const sWhich[3][2] = { { "_SyncTable", "__index" }, { "_ReadOnlyTable", "__index" }, { "_SyncTable", "__newindex" } };
    const void *f[3] = { NULL };
    for (u32 i = 0; i < 3; i++) {
        if (lua_getglobal(L, sWhich[i][0]) == LUA_TTABLE) {
            lua_getfield(L, -1, sWhich[i][1]);
            f[i] = gcvalue(L->top - 1);
            luaL_ref(L, LUA_REGISTRYINDEX);
        }
        lua_pop(L, 1);
    }
    lua_pushstring(L, "_table");
    gN64LuaSyncTables = (struct n64_LuaSyncTables) { f[0], f[1], f[2], tsvalue(L->top - 1) };
    tsvalue(L->top - 1)->extra |= AOT_TABLE; /* (n64/lua/lvm.c's luaV_aotwrites) */
    luaL_ref(L, LUA_REGISTRYINDEX);
}

/* Lua's started (its objects' metatable on the stack's top), or stopping (NULL); with no room, coopdx's way only */
void n64_lua_fields_start(lua_State *L) {
    sObjects = NULL;
    if (L == NULL) { /* (they start before this: n64_lua_prelude) */
        bzero(&gN64LuaSyncTables, sizeof(gN64LuaSyncTables));
        sTexture = sAxes[0] = NULL;
    }
    free(sBlock);
    sBlock = NULL;
    if (L == NULL || (sBlock = calloc(1, sizeof(struct Kept) + 15)) == NULL) { return; }
    sKept = (struct Kept *) (((u32) sBlock + 15) & ~15);
    sObjects = hvalue(L->top - 1);
}

#ifdef N64_AUTOPLAY /* the luamod test (n64/src/autoplay.c) */
#include <stdio.h>
#include "lauxlib.h"
#include "game/camera.h"
#include "game/hardcoded.h"
#include "game/level_update.h"
#include "pc/network/network_player.h"

/* coopdx's own functions: t.key's value pushed; and t.key = the value on the top, which it pops */
static void coopdx_get(lua_State *L, int t, const char *key) {
    luaL_getmetatable(L, "CObject");
    lua_getfield(L, -1, "__index");
    lua_remove(L, -2);
    lua_pushvalue(L, t);
    lua_pushstring(L, key);
    lua_call(L, 2, 1);
}
static void coopdx_set(lua_State *L, int t, const char *key) {
    luaL_getmetatable(L, "CObject");
    lua_getfield(L, -1, "__newindex");
    lua_remove(L, -2);
    lua_pushvalue(L, t);
    lua_pushstring(L, key);
    lua_pushvalue(L, -4);
    lua_call(L, 3, 0);
    lua_pop(L, 1);
}

static u32 field_size(const struct LuaObjectField *f) {
    switch (f->valueType) {
        case LVT_BOOL: case LVT_U8: case LVT_S8: return 1;
        case LVT_U16: case LVT_S16: case LVT_F32_S16: return 2;
        case LVT_COBJECT: case LVT_STRING: return 0; /* (not copied: not written) */
        default: return 4;
    }
}

/* Every field of `p`'s (a `lot`): what this file reads and writes of it is what coopdx's functions do, those written in
 * a copy of it. How many aren't; `direct`, how many reads and writes were compared. */
static u32 test_fields(lua_State *L, u16 lot, void *p, u32 *direct) {
    extern struct LuaObjectTable sLuaObjectTable[], sLuaObjectAutogenTable[];
    const struct LuaObjectTable *table = lot > LOT_AUTOGEN_MIN ? &sLuaObjectAutogenTable[lot - LOT_AUTOGEN_MIN - 1] : &sLuaObjectTable[lot];
    u32 wrong = 0, size = 0;
    for (u32 i = 0; i < table->fieldCount; i++) {
        const struct LuaObjectField *f = &table->fields[i];
        if (f->valueType != LVT_FUNCTION && f->valueType != LVT_PROPERTY) { size = MAX(size, f->valueOffset + field_size(f)); }
    }
    size = (size + 7) & ~7;
    u8 *copy = malloc(size), *theirs = malloc(size);
    s32 top = lua_gettop(L);
    smlua_push_object(L, lot, p, NULL);
    smlua_push_object(L, lot, copy, NULL);
    for (u32 i = 0; i < table->fieldCount; i++) {
        const struct LuaObjectField *f = &table->fields[i];
        bool object = f->valueType == LVT_COBJECT || f->valueType == LVT_COBJECT_P;
        bool number = f->valueType <= LVT_F32 && f->valueType % 2 == 0 && f->valueType != LVT_BOOL;
        number |= f->valueType == LVT_F32_S16;
        if (f->count > 1 || !(object || number || f->valueType == LVT_BOOL)) { continue; }
        TValue got;
        coopdx_get(L, top + 1, f->key);
        lua_pushstring(L, f->key);
        const TValue *key = L->top - 1, *object_ = L->ci->func + top + 1;
        if (!ttisshrstring(key)) { /* a long name's: coopdx's way always */
            lua_settop(L, top + 2);
            continue;
        }
        bool ok = n64_lua_field_get(object_, tsvalue(key), &got) && luaV_rawequalobj(&got, L->top - 2);
        (*direct)++;
        for (u32 v = 0; ok && !object && !f->immutable && v < (number ? 5 : 2); v++) {
            static const f64 sNumbers[] = { 5, -3, 70000, 2.75, -2.75 };
            for (u32 way = 0; way < 2; way++) {
                memcpy(copy, p, size);
                if (!number) { lua_pushboolean(L, v); } else if (v < 3) { lua_pushinteger(L, sNumbers[v]); } else { lua_pushnumber(L, sNumbers[v]); }
                if (way == 0) {
                    coopdx_set(L, top + 2, f->key);
                    memcpy(theirs, copy, size);
                } else {
                    ok = n64_lua_field_set(L->ci->func + top + 2, tsvalue(L->top - 2), L->top - 1) && memcmp(copy, theirs, size) == 0;
                    lua_pop(L, 1);
                    (*direct)++;
                }
            }
        }
        if (!ok) {
            printf("lua: %u's %s isn't as coopdx's\n", lot, f->key);
            wrong++;
        }
        lua_settop(L, top + 2);
    }
    /* one freed: coopdx's way, which says so */
    lua_pushstring(L, table->fields[0].key);
    TValue got;
    smlua_cobject_invalidate(copy, lot);
    wrong += n64_lua_field_get(L->ci->func + top + 2, tsvalue(L->top - 1), &got);
    lua_settop(L, top);
    free(copy);
    free(theirs);
    return wrong;
}

/* one structure of the game's each call, all of them twice (FALSE: done) */
bool n64_lua_fields_test(u32 step, u32 *wrong, u32 *direct) {
    lua_State *L = gLuaState;
    struct MarioState *m = &gMarioStates[0];
    static Vtx sVertex;
    static Vec3f sFloats = { 1.5f, -2, 3 };
    static Vec3s sShorts = { 1, -2, 3 };
    static Color sColor = { 1, 200, 3 };
    const struct { u16 lot; void *p; } objects[] = {
        { LOT_MARIOSTATE, m }, { LOT_OBJECT, m->marioObj }, { LOT_NETWORKPLAYER, &gNetworkPlayers[0] },
        { LOT_LAKITUSTATE, &gLakituState }, { LOT_AREA, m->area }, { LOT_CAMERA, m->area->camera },
        { LOT_CONTROLLER, m->controller }, { LOT_MARIOBODYSTATE, m->marioBodyState }, { LOT_SURFACE, m->floor },
        { LOT_GRAPHNODEOBJECT, &m->marioObj->header.gfx }, { LOT_ANIMINFO, &m->marioObj->header.gfx.animInfo },
        { LOT_LEVELVALUES, &gLevelValues }, { LOT_SERVERSETTINGS, &gServerSettings },
        { LOT_VTX, &sVertex }, { LOT_VEC3F, sFloats }, { LOT_VEC3S, sShorts }, { LOT_COLOR, sColor },
    };
    u32 i = step % ARRAY_COUNT(objects);
    sVertex.v.ob[0] = -300;
    *wrong += test_fields(L, objects[i].lot, objects[i].p, direct);
    if (i % 4 == 3) { lua_gc(L, LUA_GCCOLLECT, 0); } /* what's kept of what's freed goes with it */
    return step + 1 < 2 * ARRAY_COUNT(objects);
}
#endif
