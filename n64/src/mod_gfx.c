/* The display lists a mod's Lua reads and changes: coopdx's gfx_* and vtx_* functions (src/pc/lua/utils/smlua_gfx_utils.c),
 * for the console's commands. A model's list that the mod's scripts name has its commands where coopdx has them
 * (netplay/app/src/convert/model.rs's kept), and stays loaded with its model while the mod is on; one that Lua makes is
 * in the heap. A picture that Lua gives a list is made anew as its tile there wants it, 16-bit colors of the tile's size,
 * and kept while a list has it. gfx_set_command takes those of the GBI's macros that mods set (its IS below). */
#include <ultra64.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "data/dynos.c.h"
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_gfx_utils.h"
#include "laotmod.h"
#include "mod_assets.h"
#include "draws.h"

#define LISTS 24
#define PICTURES 32
#define UNTIL_LEVEL 0xFFFFFFFF

/* the lists Lua made; one it deleted (no name) is there while the RSP may read it (`gone`), or until the level goes */
static struct { char *name; Gfx *gfx; u32 length, gone; } sLists[LISTS];
/* and the vertices, likewise */
static struct { char *name; Vtx *vtx; u32 count, gone; } sVertices[LISTS];
static struct { const struct laot_Texture *of; u16 *texels; u16 w, h; bool unused; } sPictures[PICTURES];
static u32 sTime;

/* ---- lists ---- */

static void list_free(u32 i) {
    free(sLists[i].gfx);
    free(sLists[i].name);
    bzero(&sLists[i], sizeof(sLists[i]));
}

static void list_delete(u32 i, u32 gone) {
    free(sLists[i].name);
    sLists[i].name = NULL;
    sLists[i].gone = gone;
}

static void vertices_free(u32 i) {
    free(sVertices[i].vtx);
    free(sVertices[i].name);
    bzero(&sVertices[i], sizeof(sVertices[i]));
}

static void vertices_delete(u32 i, u32 gone) {
    free(sVertices[i].name);
    sVertices[i].name = NULL;
    sVertices[i].gone = gone;
}

/* Lua stopped: what it drew with is still drawn until the level goes */
static void scroll_off(void);
void n64_mod_gfx_off(void) {
    scroll_off();
    for (u32 i = 0; i < LISTS; i++) {
        if (sLists[i].gfx != NULL) { list_delete(i, UNTIL_LEVEL); }
        if (sVertices[i].vtx != NULL) { vertices_delete(i, UNTIL_LEVEL); }
    }
}

void n64_mod_gfx_level_gone(void) {
    for (u32 i = 0; i < LISTS; i++) {
        if (sLists[i].gfx != NULL && sLists[i].name == NULL) { list_free(i); }
        if (sVertices[i].vtx != NULL && sVertices[i].name == NULL) { vertices_free(i); }
    }
}

#ifdef N64_AUTOPLAY
/* the heap that what Lua drew with has until the level goes */
u32 n64_mod_gfx_waiting(void) {
    u32 bytes = 0;
    for (u32 i = 0; i < LISTS; i++) {
        if (sLists[i].gfx != NULL && sLists[i].name == NULL) { bytes += (sLists[i].length + 1) * sizeof(Gfx) + 32; }
        if (sVertices[i].vtx != NULL && sVertices[i].name == NULL) { bytes += sVertices[i].count * sizeof(Vtx) + 32; }
    }
    for (u32 i = 0; i < PICTURES; i++) {
        if (sPictures[i].texels != NULL) { bytes += sPictures[i].w * sPictures[i].h * sizeof(u16) + 32; }
    }
    return bytes + n64_mod_models_waiting();
}
#endif

static bool picture_used(const u16 *texels) {
    for (u32 i = 0; i < LISTS; i++) {
        for (u32 k = 0; sLists[i].gfx != NULL && k < sLists[i].length; k++) {
            if (sLists[i].gfx[k].words.w1 == (u32) texels) { return true; }
        }
    }
    return false;
}

/* every 32 frames: what's no longer drawn given back, lists deleted and pictures that no list has had since the last time */
void n64_mod_gfx_update(void) {
    sTime++;
    for (u32 i = 0; i < LISTS; i++) {
        if (sLists[i].gfx != NULL && sLists[i].name == NULL && sLists[i].gone < sTime) { list_free(i); }
        if (sVertices[i].vtx != NULL && sVertices[i].name == NULL && sVertices[i].gone < sTime) { vertices_free(i); }
    }
    for (u32 i = 0; i < PICTURES; i++) {
        if (sPictures[i].texels == NULL) { continue; }
        bool unused = !picture_used(sPictures[i].texels);
        if (unused && sPictures[i].unused) {
            free(sPictures[i].texels);
            sPictures[i].texels = NULL;
        }
        sPictures[i].unused = unused;
    }
}

Gfx *gfx_get_from_name(const char *name, u32 *length) {
    *length = 0;
    if (name == NULL) { return NULL; }
    for (u32 i = 0; i < LISTS; i++) {
        if (sLists[i].name != NULL && strcmp(sLists[i].name, name) == 0) {
            *length = sLists[i].length;
            return sLists[i].gfx;
        }
    }
    return n64_mod_list(name, length);
}

Gfx *gfx_create(const char *name, u32 length) {
    u32 had;
    if (name == NULL || length == 0) { return NULL; }
    if (gfx_get_from_name(name, &had) != NULL) {
        LOG_LUA_LINE("gfx_create: Display list `%s` already exists", name);
        return NULL;
    }
    for (u32 i = 0; i < LISTS; i++) {
        if (sLists[i].gfx != NULL) { continue; }
        sLists[i].gfx = calloc(length + 1, sizeof(Gfx));
        sLists[i].name = strdup(name);
        if (sLists[i].gfx == NULL || sLists[i].name == NULL) {
            list_free(i);
            break;
        }
        gSPEndDisplayList(&sLists[i].gfx[length]); /* the RSP stops there whatever Lua put before it */
        sLists[i].length = length;
        return sLists[i].gfx;
    }
    LOG_LUA_LINE("gfx_create: Unable to allocate display list");
    return NULL;
}

void gfx_delete(Gfx *gfx) {
    for (u32 i = 0; gfx != NULL && i < LISTS; i++) {
        if (sLists[i].name != NULL && sLists[i].gfx == gfx) {
            list_delete(i, sTime);
            return;
        }
    }
    if (gfx != NULL) { LOG_LUA_LINE("gfx_delete: Display list was not allocated by `gfx_create`"); }
}

void gfx_delete_all(void) {
    for (u32 i = 0; i < LISTS; i++) {
        if (sLists[i].name != NULL) { list_delete(i, sTime); }
    }
}

/* one of Lua's own (a model's is known only by its name) */
const char *gfx_get_name(Gfx *gfx) {
    for (u32 i = 0; gfx != NULL && i < LISTS; i++) {
        if (sLists[i].gfx == gfx) { return sLists[i].name; }
    }
    return NULL;
}

/* the commands from gfx on to its list's end */
u32 gfx_get_length(Gfx *gfx) {
    for (u32 i = 0; gfx != NULL && i < LISTS; i++) {
        if (gfx >= sLists[i].gfx && gfx < sLists[i].gfx + sLists[i].length) { return sLists[i].gfx + sLists[i].length - gfx; }
    }
    return gfx != NULL ? n64_mod_list_rest(gfx) : 0;
}

Gfx *gfx_get_command(Gfx *gfx, u32 offset) {
    return offset < gfx_get_length(gfx) ? &gfx[offset] : NULL;
}

Gfx *gfx_get_next_command(Gfx *gfx) {
    return gfx_get_command(gfx, 1);
}

void gfx_copy(Gfx *dest, Gfx *src, u32 length) {
    if (src == NULL || dest == NULL || length == 0) { return; }
    if (length > gfx_get_length(src) || length > gfx_get_length(dest)) {
        LOG_LUA_LINE("gfx_copy: Cannot copy %u commands from a display list of length %u to one of length %u", length,
                     gfx_get_length(src), gfx_get_length(dest));
        return;
    }
    memmove(dest, src, length * sizeof(Gfx));
}

u32 gfx_get_op(Gfx *cmd) {
    return cmd != NULL ? cmd->words.w0 >> 24 : G_NOOP;
}

Gfx *gfx_get_display_list(Gfx *cmd) {
    return gfx_get_op(cmd) == (u8) G_DL ? (Gfx *) cmd->words.w1 : NULL;
}

Texture *gfx_get_texture(Gfx *cmd) {
    return gfx_get_op(cmd) == G_SETTIMG ? (Texture *) cmd->words.w1 : NULL;
}

/* A command for the call it's given to: not one that Lua has of it each time (smlua_push_object), which took longer than
 * most of those calls do; they're equal all the same */
static void push_command(lua_State *L, Gfx *cmd) {
    CObject *o = lua_newuserdata(L, sizeof(CObject));
    *o = (CObject) { .pointer = cmd, .lot = LOT_GFX };
    lua_rawgeti(L, LUA_REGISTRYINDEX, gSmLuaCObjectMetatable);
    lua_setmetatable(L, -2);
}

static void parse(Gfx *cmd, LuaFunction func) {
    lua_State *L = gLuaState;
    for (;; cmd++) {
        u32 op = cmd->words.w0 >> 24;
        if (op == (u8) G_ENDDL) { return; }
        if (op == (u8) G_DL) {
            Gfx *list = (Gfx *) cmd->words.w1;
            if (cmd->words.w0 >> 16 & 1) { cmd = list - 1; } else { parse(list, func); }
            continue;
        }
        lua_rawgeti(L, LUA_REGISTRYINDEX, func);
        push_command(L, cmd);
        lua_pushinteger(L, op);
        if (smlua_pcall(L, 2, 1, 0) != 0) { LOG_LUA("Failed to call the gfx_parse callback: %u", func); }
        bool stop = lua_type(L, -1) == LUA_TBOOLEAN && smlua_to_boolean(L, -1);
        lua_pop(L, 1);
        if (stop) { return; }
    }
}

void gfx_parse(Gfx *cmd, LuaFunction func) {
    if (func == 0) { return; }
    if (cmd != NULL) { parse(cmd, func); }
    luaL_unref(gLuaState, LUA_REGISTRYINDEX, func); /* its binding's, one each call */
}

/* ---- vertices ---- */

Vtx *gfx_get_vertex_buffer(Gfx *cmd) {
    return gfx_get_op(cmd) == G_VTX ? (Vtx *) cmd->words.w1 : NULL;
}

u16 gfx_get_vertex_count(Gfx *cmd) {
    return gfx_get_op(cmd) == G_VTX ? cmd->words.w0 >> 12 & 0xFF : 0;
}

/* (a model's array's end isn't known: its model's) */
u32 vtx_get_count(Vtx *vtx) {
    for (u32 i = 0; vtx != NULL && i < LISTS; i++) {
        if (vtx >= sVertices[i].vtx && vtx < sVertices[i].vtx + sVertices[i].count) { return sVertices[i].vtx + sVertices[i].count - vtx; }
    }
    return vtx != NULL ? n64_mod_model_rest(vtx) / sizeof(Vtx) : 0;
}

Vtx *vtx_get_vertex(Vtx *vtx, u32 offset) {
    return offset < vtx_get_count(vtx) ? &vtx[offset] : NULL;
}

Vtx *vtx_get_next_vertex(Vtx *vtx) {
    return vtx_get_vertex(vtx, 1);
}

/* Lua's own (a model's have no names here) */
Vtx *vtx_get_from_name(const char *name, u32 *count) {
    *count = 0;
    for (u32 i = 0; name != NULL && i < LISTS; i++) {
        if (sVertices[i].name == NULL || strcmp(sVertices[i].name, name) != 0) { continue; }
        *count = sVertices[i].count;
        return sVertices[i].vtx;
    }
    return NULL;
}

const char *vtx_get_name(Vtx *vtx) {
    for (u32 i = 0; vtx != NULL && i < LISTS; i++) {
        if (sVertices[i].vtx == vtx) { return sVertices[i].name; }
    }
    return NULL;
}

Vtx *vtx_create(const char *name, u32 count) {
    u32 had;
    if (name == NULL || count == 0) { return NULL; }
    if (vtx_get_from_name(name, &had) != NULL) {
        LOG_LUA_LINE("vtx_create: Vertex buffer `%s` already exists", name);
        return NULL;
    }
    for (u32 i = 0; i < LISTS; i++) {
        if (sVertices[i].vtx != NULL) { continue; }
        sVertices[i].vtx = calloc(count, sizeof(Vtx));
        sVertices[i].name = strdup(name);
        if (sVertices[i].vtx == NULL || sVertices[i].name == NULL) {
            vertices_free(i);
            break;
        }
        sVertices[i].count = count;
        return sVertices[i].vtx;
    }
    LOG_LUA_LINE("vtx_create: Unable to allocate vertex buffer");
    return NULL;
}

void vtx_copy(Vtx *dest, Vtx *src, u32 count) {
    if (src == NULL || dest == NULL || count == 0) { return; }
    if (count > vtx_get_count(src) || count > vtx_get_count(dest)) {
        LOG_LUA_LINE("vtx_copy: Cannot copy %u vertices from a vertex buffer of count %u to one of count %u", count,
                     vtx_get_count(src), vtx_get_count(dest));
        return;
    }
    memmove(dest, src, count * sizeof(Vtx));
}

void vtx_delete(Vtx *vtx) {
    for (u32 i = 0; vtx != NULL && i < LISTS; i++) {
        if (sVertices[i].name != NULL && sVertices[i].vtx == vtx) {
            vertices_delete(i, sTime);
            return;
        }
    }
    if (vtx != NULL) { LOG_LUA_LINE("vtx_delete: Vertex buffer was not allocated by `vtx_create`"); }
}

void vtx_delete_all(void) {
    for (u32 i = 0; i < LISTS; i++) {
        if (sVertices[i].name != NULL) { vertices_delete(i, sTime); }
    }
}

/* ---- the BmFont library's (netplay/app/src/convert/bmfont_private.lua) ----
 * The HUD's font functions, which take a font of a mod's too: a table, its text laid out by the library's Lua.
 * bind: smlua_bind_function(L, "n64_font_functions", smlua_func_n64_font_functions);
 *       smlua_bind_function(L, "n64_font_set", smlua_func_n64_font_set);
 *       smlua_bind_function(L, "n64_font_get", smlua_func_n64_font_get);
 *       smlua_bind_function(L, "n64_font_print", smlua_func_n64_font_print);
 *       smlua_bind_function(L, "n64_font_print_interpolated", smlua_func_n64_font_print_interpolated);
 *       smlua_bind_function(L, "n64_font_measure", smlua_func_n64_font_measure); (n64/tools/lua_globals.py) */
int smlua_func_djui_hud_set_font(lua_State *L); /* src/pc/lua/smlua_functions_autogen.c, smlua_functions.c */
int smlua_func_djui_hud_get_font(lua_State *L);
int smlua_func_djui_hud_measure_text(lua_State *L);
int smlua_func_djui_hud_print_text(lua_State *L);
int smlua_func_djui_hud_print_text_interpolated(lua_State *L);
#define FONT "n64_font" /* in Lua's registry: the font that's set, while it's a mod's (gN64HudModFont) */
#define FONT_PRINT "n64_font_print"
#define FONT_MEASURE "n64_font_measure"

/* n64_font_functions(print, measure): the library's, for a font of a mod's */
int smlua_func_n64_font_functions(lua_State *L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_settop(L, 2);
    lua_setfield(L, LUA_REGISTRYINDEX, FONT_MEASURE);
    lua_setfield(L, LUA_REGISTRYINDEX, FONT_PRINT);
    gN64HudModFont = false;
    return 0;
}

int smlua_func_n64_font_set(lua_State *L) {
    gN64HudModFont = false;
    lua_settop(L, 1);
    if (lua_type(L, 1) == LUA_TNUMBER) { return smlua_func_djui_hud_set_font(L); }
    if (lua_isnil(L, 1)) { return 0; }
    lua_getfield(L, 1, "texture");
    if (!lua_isnil(L, -1)) {
        lua_pushvalue(L, 1);
        lua_setfield(L, LUA_REGISTRYINDEX, FONT);
        gN64HudModFont = true;
        n64_drew_no_more(); /* (its Lua's to draw with) */
    }
    return 0;
}

int smlua_func_n64_font_get(lua_State *L) {
    lua_settop(L, 0);
    if (!gN64HudModFont) { return smlua_func_djui_hud_get_font(L); }
    lua_getfield(L, LUA_REGISTRYINDEX, FONT);
    return 1;
}

/* The library's function called with this one's arguments */
static int font_call(lua_State *L, const char *function, int results) {
    lua_getfield(L, LUA_REGISTRYINDEX, function);
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, results);
    return results;
}

int smlua_func_n64_font_print(lua_State *L) {
    lua_settop(L, 4);
    if (!gN64HudModFont) { return smlua_func_djui_hud_print_text(L); }
    return lua_type(L, 1) == LUA_TSTRING ? font_call(L, FONT_PRINT, 0) : 0;
}

int smlua_func_n64_font_print_interpolated(lua_State *L) {
    lua_settop(L, 7);
    if (!gN64HudModFont) { return smlua_func_djui_hud_print_text_interpolated(L); }
    for (u32 i = 0; i < 3; i++) { lua_remove(L, 2); } /* (where it was: the console shows where it is) */
    return lua_type(L, 1) == LUA_TSTRING ? font_call(L, FONT_PRINT, 0) : 0;
}

int smlua_func_n64_font_measure(lua_State *L) {
    lua_settop(L, 1);
    if (!gN64HudModFont) { return smlua_func_djui_hud_measure_text(L); }
    if (lua_type(L, 1) == LUA_TSTRING) { return font_call(L, FONT_MEASURE, 1); }
    lua_pushinteger(L, 0);
    return 1;
}

/* ---- the UV scroll library's (netplay/app/src/convert/uv_scroll.lua) ----
 * A list's vertices, in chunks (those that triangles join), each with the texture coordinates it was made with and those
 * it has: the mod's callback changes these each frame, and each chunk's are put back near 0 by whole steps of SHIFT.
 * bind: smlua_bind_function(L, "n64_uv_scroll", smlua_func_n64_uv_scroll);
 *       smlua_bind_function(L, "n64_uv_scroll_update", smlua_func_n64_uv_scroll_update); (n64/tools/lua_globals.py) */
#define SCROLLS 8
#define SHIFT 8191
struct ScrollVertex { s16 made[2]; u16 chunk; f32 now[2]; };
static struct Scroll {
    char *name;
    LuaFunction callback;
    Vtx *vtx;
    struct ScrollVertex *vertices; /* chunk NONE: no triangle's */
    u16 count, looked[2];
    f32 gave[2][2]; /* what the callback made of these two the last time all were done */
    bool done;
} sScrolls[SCROLLS];
#define NONE 0xFFFF
#define FAR(x) ((x) < 0 ? -(x) : (x))

static void scroll_free(struct Scroll *s) {
    free(s->name);
    free(s->vertices);
    bzero(s, sizeof(*s));
}

static void scroll_off(void) {
    for (u32 i = 0; i < SCROLLS; i++) { scroll_free(&sScrolls[i]); }
}

static u16 chunk_of(const struct ScrollVertex *v, u16 i) {
    while (v[i].chunk != i) { i = v[i].chunk; }
    return i;
}

#ifndef G_TRI2
#define G_TRI2 0x100 /* (Fast3D has none, nor are mods' lists its: those of netplay/app are F3DEX3's) */
#endif

/* Each triangle's vertices of list gfx: the lowest and highest, or joined, each then of the chunk of its first */
static void scroll_triangles(struct Scroll *s, const Gfx *gfx, u32 length, Vtx **low, Vtx **high) {
    Vtx *slots[64] = { NULL };
    for (; length != 0; length--, gfx++) {
        u32 op = gfx->words.w0 >> 24;
        if (op == G_VTX) {
            u32 n = gfx->words.w0 >> 12 & 0xFF, end = gfx->words.w0 >> 1 & 0x7F;
            for (u32 i = 0; i < n && end - n + i < ARRAY_COUNT(slots); i++) { slots[end - n + i] = (Vtx *) gfx->words.w1 + i; }
        }
        for (u32 t = 0; t < (op == G_TRI1 ? 1 : op == G_TRI2 ? 2 : 0); t++) {
            u32 w = t == 0 ? gfx->words.w0 : gfx->words.w1;
            Vtx *v[3] = { slots[w >> 17 & 63], slots[w >> 9 & 63], slots[w >> 1 & 63] };
            if (v[0] == NULL || v[1] == NULL || v[2] == NULL) { continue; }
            for (u32 k = 0; k < 3; k++) {
                if (s == NULL) {
                    if (*low == NULL || v[k] < *low) { *low = v[k]; }
                    if (v[k] > *high) { *high = v[k]; }
                    continue;
                }
                u16 i = v[k] - s->vtx;
                if (s->vertices[i].chunk == NONE) { s->vertices[i].chunk = i; }
                u16 a = chunk_of(s->vertices, v[0] - s->vtx), b = chunk_of(s->vertices, i);
                s->vertices[MAX(a, b)].chunk = MIN(a, b);
            }
        }
    }
}

/* n64_uv_scroll(name, callback): whether there's such a list, with triangles */
int smlua_func_n64_uv_scroll(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    struct Scroll *s = NULL;
    u32 length;
    luaL_checktype(L, 2, LUA_TFUNCTION);
    for (u32 i = 0; i < SCROLLS; i++) {
        if (sScrolls[i].name == NULL) {
            if (s == NULL) { s = &sScrolls[i]; }
        } else if (strcmp(sScrolls[i].name, name) == 0) {
            s = &sScrolls[i];
            break;
        }
    }
    if (s != NULL && s->name == NULL) {
        Gfx *gfx = gfx_get_from_name(name, &length);
        Vtx *low = NULL, *high = NULL;
        if (gfx != NULL) { scroll_triangles(NULL, gfx, length, &low, &high); }
        u32 count = low != NULL ? high - low + 1 : 0;
        if (count != 0 && count < NONE && count <= vtx_get_count(low)) {
            s->name = strdup(name);
            s->vertices = malloc(count * sizeof(*s->vertices));
        }
        if (s->name == NULL || s->vertices == NULL) {
            scroll_free(s);
            s = NULL;
        } else {
            s->vtx = low;
            s->count = count;
            for (u32 i = 0; i < count; i++) {
                for (u32 k = 0; k < 2; k++) { s->vertices[i].now[k] = s->vertices[i].made[k] = low[i].v.tc[k]; }
                s->vertices[i].chunk = NONE;
            }
            scroll_triangles(s, gfx, length, NULL, NULL);
            s->looked[0] = s->looked[1] = NONE; /* the farthest across and down: what changes any changes them */
            for (u32 i = 0; i < count; i++) {
                if (s->vertices[i].chunk == NONE) { continue; }
                s->vertices[i].chunk = chunk_of(s->vertices, i);
                for (u32 k = 0; k < 2; k++) {
                    if (s->looked[k] == NONE || FAR(s->vertices[i].made[k]) > FAR(s->vertices[s->looked[k]].made[k])) { s->looked[k] = i; }
                }
            }
        }
    }
    if (s != NULL && s->callback != 0) { /* (Flood gives the same for each object that loads) */
        lua_rawgeti(L, LUA_REGISTRYINDEX, s->callback);
        if (!lua_rawequal(L, 2, -1)) {
            luaL_unref(L, LUA_REGISTRYINDEX, s->callback);
            s->callback = 0;
        }
    }
    if (s != NULL && s->callback == 0) {
        lua_pushvalue(L, 2);
        s->callback = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    lua_pushboolean(L, s != NULL);
    return 1;
}

/* the callback called with vertex i, its coordinates as made and as they are, in the two tables at `tables`: these after */
static void scroll_call(lua_State *L, struct Scroll *s, u32 i, int tables, f32 to[2]) {
    static Vtx sVertex; /* the one it's given, in turn each: an object of Lua's each took 90 KB for a flood's 537 */
    struct ScrollVertex *v = &s->vertices[i];
    sVertex = s->vtx[i];
    for (u32 k = 0; k < 2; k++) {
        lua_pushinteger(L, v->made[k]);
        lua_rawseti(L, tables, k + 1);
        if (v->now[k] == (s32) v->now[k]) { lua_pushinteger(L, (s32) v->now[k]); } else { lua_pushnumber(L, v->now[k]); }
        lua_rawseti(L, tables + 1, k + 1);
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, s->callback);
    smlua_push_object(L, LOT_VTX, &sVertex, NULL);
    lua_pushvalue(L, tables);
    lua_pushvalue(L, tables + 1);
    lua_call(L, 3, 0); /* (its error the hook's) */
    s->vtx[i] = sVertex;
    for (u32 k = 0; k < 2; k++) {
        lua_rawgeti(L, tables + 1, k + 1);
        to[k] = lua_tonumber(L, -1);
        lua_pop(L, 1);
    }
}

/* n64_uv_scroll_update(): each frame's. A callback that gives two vertices what it did when all were last done gives the
 * others theirs again: they're left as they are. */
int smlua_func_n64_uv_scroll_update(lua_State *L) {
    int tables = lua_gettop(L) + 1;
    for (struct Scroll *s = sScrolls; s < sScrolls + SCROLLS; s++) {
        f32 gave[2][2];
        if (s->name == NULL) { continue; }
        if (lua_gettop(L) < tables) {
            lua_createtable(L, 2, 0);
            lua_createtable(L, 2, 0);
        }
        for (u32 k = 0; k < 2; k++) { scroll_call(L, s, s->looked[k], tables, gave[k]); }
        if (s->done && gave[0][0] == s->gave[0][0] && gave[0][1] == s->gave[0][1] && gave[1][0] == s->gave[1][0]
            && gave[1][1] == s->gave[1][1]) { continue; }
        bcopy(gave, s->gave, sizeof(gave));
        for (u32 i = 0; i < s->count; i++) {
            if (s->vertices[i].chunk != NONE) { scroll_call(L, s, i, tables, s->vertices[i].now); }
        }
        /* (a chunk is its lowest vertex's number, so comes first) */
        for (u32 c = 0; c < s->count; c++) {
            if (s->vertices[c].chunk != c) { continue; }
            f32 low[2] = { 1e9f, 1e9f }, high[2] = { -1e9f, -1e9f }, by[2];
            for (u32 i = c; i < s->count; i++) {
                for (u32 k = 0; s->vertices[i].chunk == c && k < 2; k++) {
                    low[k] = MIN(low[k], s->vertices[i].now[k]);
                    high[k] = MAX(high[k], s->vertices[i].now[k]);
                }
            }
            for (u32 k = 0; k < 2; k++) { by[k] = SHIFT * floorf((low[k] + high[k]) / (2 * SHIFT)); }
            for (u32 i = c; i < s->count; i++) {
                for (u32 k = 0; s->vertices[i].chunk == c && k < 2; k++) {
                    s->vertices[i].now[k] -= by[k];
                    s->vtx[i].v.tc[k] = (s32) s->vertices[i].now[k];
                }
            }
        }
        s->done = true;
    }
    return 0;
}

/* ---- commands ---- */

/* a texture's picture, w by h RGBA16 texels: each the mean of those of it there */
static u16 *picture(const struct laot_Texture *t, u32 w, u32 h) {
    u32 free_ = PICTURES;
    for (u32 i = 0; i < PICTURES; i++) {
        if (sPictures[i].texels == NULL) {
            free_ = i;
        } else if (sPictures[i].of == t && sPictures[i].w == w && sPictures[i].h == h) {
            return sPictures[i].texels;
        }
    }
    u16 *texels = free_ != PICTURES ? malloc(w * h * sizeof(u16)) : NULL;
    if (texels == NULL) { return NULL; }
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            u32 x0 = x * t->w / w, y0 = y * t->h / h, x1 = MAX((x + 1) * t->w / w, x0 + 1), y1 = MAX((y + 1) * t->h / h, y0 + 1);
            u32 r = 0, g = 0, b = 0, seen = 0, count = (x1 - x0) * (y1 - y0);
            for (u32 v = y0; v < y1; v++) {
                for (u32 u = x0; u < x1; u++) {
                    s32 c = n64_mod_texel(t, u, v);
                    if (c < 0) {
                        free(texels);
                        return NULL;
                    }
                    if (c & 1) { r += c >> 11, g += c >> 6 & 31, b += c >> 1 & 31, seen++; }
                }
            }
            u32 half = seen / 2;
            texels[y * w + x] = seen * 2 < count || seen == 0 ? 0 : (r + half) / seen << 11 | (g + half) / seen << 6 | (b + half) / seen << 1 | 1;
        }
    }
    sPictures[free_].of = t;
    sPictures[free_].texels = texels;
    sPictures[free_].w = w;
    sPictures[free_].h = h;
    sPictures[free_].unused = false;
    return texels;
}

/* the tile that a texture's image is read through: after its load, the lists called there (a command that's several here)
 * in their places */
struct Tile { u32 texels, w, h; bool rgba16; };
static void tile_after(const Gfx *cmd, u32 rest, struct Tile *t) {
    for (; rest != 0 && t->w == 0; rest--, cmd++) {
        u32 op = cmd->words.w0 >> 24, w0 = cmd->words.w0, w1 = cmd->words.w1;
        if (op == (u8) G_ENDDL) { return; }
        if (op == (u8) G_DL && w1 >> 24 == 0x80) {
            tile_after((const Gfx *) w1, 16, t);
        } else if (op == G_LOADBLOCK) {
            t->texels = (w1 >> 12 & 0xFFF) + 1;
        } else if (op == G_SETTILE && t->texels != 0) {
            t->rgba16 = (w0 >> 19 & 31) == (G_IM_FMT_RGBA << 2 | G_IM_SIZ_16b);
        } else if (op == G_SETTILESIZE && t->texels != 0) {
            t->w = ((w1 >> 12 & 0xFFF) - (w0 >> 12 & 0xFFF)) / 4 + 1;
            t->h = ((w1 & 0xFFF) - (w0 & 0xFFF)) / 4 + 1;
        }
    }
}

/* A texture's image, in the place of the command's: as the tile it's read through has it. */
static const char *set_image(Gfx *cmd, const struct laot_Texture *t) {
    struct Tile tile = { 0 };
    if (t == NULL || !n64_is_mod_texture(t)) { return "a texture that isn't one get_texture_info gives"; }
    if (gfx_get_op(cmd) != G_SETTIMG) { return "not in the place of another texture image"; }
    tile_after(cmd + 1, gfx_get_length(cmd) - 1, &tile);
    if (!tile.rgba16 || tile.w == 0 || tile.w * tile.h != tile.texels) { return "a texture image whose tile isn't 16-bit colors, the whole of it"; }
    u16 *image = picture(t, tile.w, tile.h);
    if (image != NULL) { cmd->words.w1 = (u32) image; } /* (else the one it had: there's no room now) */
    return NULL;
}

/* One of a combine's 16 inputs by its name: the color's or the alpha's (the second four of each eight); less than 0: it's none */
static s32 combine_input(const char *name, u32 length, bool alpha) {
    static const struct { const char *name; s8 color, alpha; } sInputs[] = {
        { "0", 31, 7 }, { "1", 6, 6 }, { "COMBINED", 0, 0 }, { "TEXEL0", 1, 1 }, { "TEXEL1", 2, 2 }, { "PRIMITIVE", 3, 3 }, { "SHADE", 4, 4 },
        { "ENVIRONMENT", 5, 5 }, { "CENTER", 6, -1 }, { "SCALE", 6, -1 }, { "COMBINED_ALPHA", 7, -1 }, { "NOISE", 7, -1 }, { "K4", 7, -1 },
        { "TEXEL0_ALPHA", 8, -1 }, { "TEXEL1_ALPHA", 9, -1 }, { "PRIMITIVE_ALPHA", 10, -1 }, { "SHADE_ALPHA", 11, -1 }, { "ENV_ALPHA", 12, -1 },
        { "LOD_FRACTION", 13, 0 }, { "PRIM_LOD_FRAC", 14, 6 }, { "K5", 15, -1 },
    };
    for (u32 i = 0; i < ARRAY_COUNT(sInputs); i++) {
        if (strlen(sInputs[i].name) == length && strncmp(sInputs[i].name, name, length) == 0) { return alpha ? sInputs[i].alpha : sInputs[i].color; }
    }
    return -1;
}

/* gsDPSetCombineLERP's, its two cycles' a, b, c and d of the color and of the alpha */
static const char *set_combine(Gfx *cmd, const char *const *names) {
    u32 in[16];
    for (u32 i = 0; i < 16; i++) {
        u32 length = 0;
        while (strchr(" ,)", names[i][length]) == NULL) { length++; } /* (or its end, a string's too) */
        s32 input = combine_input(names[i], length, i & 4);
        if (input < 0) { return "an input that a combine there hasn't"; }
        in[i] = input;
    }
    cmd->words.w0 = _SHIFTL(G_SETCOMBINE, 24, 8) | _SHIFTL(GCCc0w0(in[0], in[2], in[4], in[6]) | GCCc1w0(in[8], in[10]), 0, 24);
    cmd->words.w1 = GCCc0w1(in[1], in[3], in[5], in[7]) | GCCc1w1(in[9], in[12], in[14], in[11], in[13], in[15]);
    return NULL;
}

/* gfx_set_command(cmd, "gsDPSetFogColor(%i, %i, %i, %i)", ...): a macro of the GBI's by its name, its arguments numbers,
 * or each % the next of Lua's */
int smlua_func_gfx_set_command(lua_State *L) {
    const char *error = NULL;
    Gfx *cmd = smlua_to_cobject(L, 1, LOT_GFX);
    if (!gSmLuaConvertSuccess || cmd == NULL) {
        LOG_LUA_LINE("gfx_set_command: Failed to convert parameter %u", 1);
        return 0;
    }
    const char *command = smlua_to_string(L, 2);
    if (!gSmLuaConvertSuccess || command == NULL) {
        LOG_LUA_LINE("gfx_set_command: Failed to convert parameter %u", 2);
        return 0;
    }
    s32 args[16] = { 0 };
    const char *names[16];
    const void *texture = NULL;
    Gfx *list = NULL;
    u32 count = 0;
    int next = 3;
    const char *open = strchr(command, '('), *at = open;
    while (at != NULL && count < ARRAY_COUNT(args)) {
        at++;
        while (*at == ' ') { at++; }
        names[count] = at;
        if (at[0] == '%' && at[1] == 't') {
            texture = smlua_to_cpointer(L, next++, LVT_TEXTURE_P);
        } else if (at[0] == '%' && at[1] == 'g') {
            list = smlua_to_cobject(L, next++, LOT_GFX);
        } else if (at[0] == '%') {
            args[count] = smlua_to_integer(L, next++);
        } else { /* (a constant's name 0: only a texture image has any, its format, which is the tile's here, and a combine) */
            for (const char *c = *at == '-' ? at + 1 : at; *c >= '0' && *c <= '9'; c++) { args[count] = args[count] * 10 + *c - '0'; }
            if (*at == '-') { args[count] = -args[count]; }
        }
        if (!gSmLuaConvertSuccess) {
            LOG_LUA_LINE("gfx_set_command: Failed to convert parameter %u", next - 1);
            return 0;
        }
        count++;
        at = strchr(at, ',');
    }
    u32 name = open != NULL ? open - command : 0;
#define IS(macro, n) (name == sizeof(macro) - 1 && strncmp(command, macro, name) == 0 && count == (n))
    if (IS("gsDPSetTextureImage", 4)) {
        error = set_image(cmd, texture);
    } else if (IS("gsSPFogPosition", 2) && args[0] != args[1]) {
        gSPFogPosition(cmd, args[0], args[1]);
    } else if (IS("gsDPSetFogColor", 4)) {
        gDPSetFogColor(cmd, args[0], args[1], args[2], args[3]);
    } else if (IS("gsDPSetPrimColor", 6)) {
        gDPSetPrimColor(cmd, args[0], args[1], args[2], args[3], args[4], args[5]);
    } else if (IS("gsDPSetEnvColor", 4)) {
        gDPSetEnvColor(cmd, args[0], args[1], args[2], args[3]);
    } else if (IS("gsDPSetCombineLERP", 16)) {
        error = set_combine(cmd, names);
    } else if (IS("gsSPDisplayList", 1) && list != NULL) {
        gSPDisplayList(cmd, list);
    } else {
        error = "not a command the console's mods can set";
    }
    if (error != NULL) { LOG_LUA_LINE("gfx_set_command: Command \"%s\": %s", command, error); }
    return error == NULL;
}
