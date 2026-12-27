/* coopdx's mod_storage (src/pc/mods/mod_storage.cpp), what a mod keeps under names of its own, for the console: paged. On
 * PC each mod has a file in the player's folder, written at each change; here an entry of the packs' mods' list in the save
 * (n64/src/mod_files.c's), read as the mod first asks for something and in the heap while it's on. Some mods change dozens
 * in a frame, others one every frame, and each takes the whole entry: it's written within a second (n64/src/lua_calls.c). */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "pc/lua/smlua.h"
#include "pc/mods/mods.h"
#include "pc/mods/mod_storage.h"
#include "laotlib.h"
#include "mods.h"

#define HEADER sizeof(struct StorageHeader) /* n64_files_save's, before the names and values */

struct Storage {
    const struct Mod *mod;
    char *entry;        /* HEADER, then each name and its value, each with its 0 */
    u32 size, capacity; /* the names' and values'; the entry's without its header, whole blocks */
    bool changed;
    struct Storage *next;
};
static struct Storage *sStorage;
static char *sCut; /* mod_storage_load's */
bool gN64LuaStorageChanged;

/* its entry's name in the list, not its files' */
static void entry_name(char name[SYS_MAX_PATH + 1], const struct Mod *mod) {
    snprintf(name, SYS_MAX_PATH + 1, "%s=", mod->relativePath);
}

/* the active mod's; NULL: none, or no memory */
static struct Storage *storage(void) {
    const struct Mod *mod = gLuaActiveMod;
    for (struct Storage *s = sStorage; s != NULL; s = s->next) {
        if (s->mod == mod) { return s; }
    }
    struct Storage *s = mod != NULL ? calloc(1, sizeof(*s)) : NULL;
    if (s == NULL) { return NULL; }
    char name[SYS_MAX_PATH + 1];
    entry_name(name, mod);
    u32 size = 0;
    u8 *saved = n64_files_saved(name, &size);
    if (saved != NULL && (size == 0 || saved[size - 1] != 0)) { size = 0; }
    s->capacity = (size + 7) / 8 * 8;
    if ((s->entry = calloc(HEADER + s->capacity, 1)) == NULL) {
        free(saved);
        free(s);
        return NULL;
    }
    memcpy(s->entry + HEADER, saved, size);
    free(saved);
    s->size = size;
    s->mod = mod;
    s->next = sStorage;
    sStorage = s;
    return s;
}

static bool valid(const char *text, bool isKey) {
    if (text == NULL || text[0] == '\0' || strlen(text) > MAX_KEY_VALUE_LENGTH) { return false; }
    for (; *text != '\0'; text++) {
        if ((s8) *text < ' ' || (isKey && (*text == '[' || *text == ']' || *text == '='))) { return false; }
    }
    return true;
}

/* a name as it's kept, without the spaces around it: how long it is */
static u32 trimmed(const char **key) {
    while (**key == ' ') { (*key)++; }
    u32 length = strlen(*key);
    while (length > 0 && (*key)[length - 1] == ' ') { length--; }
    return length;
}

static char *after(char *text) {
    return text + strlen(text) + 1;
}

/* where a name is kept, its value after it; NULL: it isn't */
static char *find(const struct Storage *s, const char *key, u32 length) {
    char *at = s->entry + HEADER, *end = at + s->size;
    for (; at < end; at = after(after(at))) {
        if (strncmp(at, key, length) == 0 && at[length] == '\0') { return at; }
    }
    return NULL;
}

static void drop(struct Storage *s, char *at) {
    char *next = after(after(at)), *end = s->entry + HEADER + s->size;
    memmove(at, next, end - next);
    s->size -= next - at;
    s->changed = gN64LuaStorageChanged = true;
}

bool mod_storage_save(const char *key, const char *value) {
    struct Storage *s = storage();
    if (s == NULL || !valid(key, true) || !valid(value, false)) { return false; }
    u32 length = trimmed(&key), bytes = length + 1 + strlen(value) + 1;
    char *at = find(s, key, length);
    if (at != NULL && strcmp(after(at), value) == 0) { return true; }
    u32 size = s->size + bytes; /* (its old value's too, which goes once there's room) */
    if (size > s->capacity) {
        u32 capacity = (size + 7) / 8 * 8;
        char *entry = realloc(s->entry, HEADER + capacity);
        if (entry == NULL) {
            LOG_LUA_LINE("mod_storage: no memory for %u bytes", capacity);
            return false;
        }
        s->entry = entry;
        s->capacity = capacity;
        at = find(s, key, length);
    }
    if (at != NULL) { drop(s, at); }
    at = s->entry + HEADER + s->size;
    memcpy(at, key, length);
    at[length] = '\0';
    strcpy(at + length + 1, value);
    s->size += bytes;
    s->changed = gN64LuaStorageChanged = true;
    return true;
}

bool mod_storage_save_integer(const char *key, lua_Integer value) {
    char text[24];
    snprintf(text, sizeof(text), "%lld", (long long) value);
    return mod_storage_save(key, text);
}

bool mod_storage_save_number(const char *key, lua_Number value) {
    char text[64];
    snprintf(text, sizeof(text), "%f", (double) value);
    return mod_storage_save(key, text);
}

bool mod_storage_save_bool(const char *key, bool value) {
    return mod_storage_save(key, value ? "true" : "false");
}

/* (Kept until the next change: Lua copies it.) On a PC one of the most there can be comes without its last character, the end's place: a mod that
 * keeps something long in pieces of as many counts on that, as Usamune does its ghosts. */
const char *mod_storage_load(const char *key, const char *defaultValue) {
    struct Storage *s = storage();
    if (s == NULL || !valid(key, true)) { return defaultValue; }
    u32 length = trimmed(&key);
    char *at = find(s, key, length);
    if (at == NULL) { return defaultValue; }
    const char *value = after(at);
    if (strlen(value) < MAX_KEY_VALUE_LENGTH) { return value; }
    if (sCut == NULL && (sCut = malloc(MAX_KEY_VALUE_LENGTH)) == NULL) { return defaultValue; }
    snprintf(sCut, MAX_KEY_VALUE_LENGTH, "%s", value);
    return sCut;
}

lua_Integer mod_storage_load_integer(const char *key, lua_Integer defaultValue) {
    const char *value = mod_storage_load(key, NULL);
    if (value == NULL) { return defaultValue; }
    while (*value == ' ') { value++; }
    bool minus = *value == '-';
    if (minus || *value == '+') { value++; }
    lua_Integer n = 0;
    for (; *value >= '0' && *value <= '9'; value++) { n = n * 10 + (*value - '0'); }
    return minus ? -n : n;
}

lua_Number mod_storage_load_number(const char *key, lua_Number defaultValue) {
    const char *value = mod_storage_load(key, NULL);
    return value != NULL ? laot_strtod(value, NULL) : defaultValue;
}

bool mod_storage_load_bool(const char *key, bool defaultValue) {
    const char *value = mod_storage_load(key, NULL);
    return value != NULL ? strcmp(value, "true") == 0 : defaultValue;
}

bool mod_storage_exists(const char *key) {
    return mod_storage_load(key, NULL) != NULL;
}

LuaTable mod_storage_load_all(void) {
    lua_State *L = gLuaState;
    struct Storage *s = storage();
    if (L == NULL || s == NULL || s->size == 0) { return 0; }
    lua_newtable(L);
    for (char *at = s->entry + HEADER, *end = at + s->size; at < end; at = after(after(at))) {
        lua_pushstring(L, at);
        lua_pushstring(L, after(at));
        lua_settable(L, -3);
    }
    LuaTable table = smlua_to_lua_table(L, -1);
    lua_pop(L, 1);
    return table;
}

bool mod_storage_remove(const char *key) {
    struct Storage *s = storage();
    if (s == NULL || !valid(key, true)) { return false; }
    u32 length = trimmed(&key);
    char *at = find(s, key, length);
    if (at == NULL) { return false; }
    drop(s, at);
    return true;
}

bool mod_storage_clear(void) {
    struct Storage *s = storage();
    if (s == NULL || s->size == 0) { return false; }
    s->size = 0;
    s->changed = gN64LuaStorageChanged = true;
    return true;
}

void n64_lua_storage_write(void) {
    gN64LuaStorageChanged = false;
    for (struct Storage *s = sStorage; s != NULL; s = s->next) {
        if (!s->changed) { continue; }
        s->changed = false;
        char name[SYS_MAX_PATH + 1];
        entry_name(name, s->mod);
        if (!n64_files_save(name, (u8 *) s->entry, s->size)) { printf("lua: %s: no room in the save for its storage's %u bytes\n", s->mod->name, s->size); }
    }
}

void mod_storage_shutdown(void) {
    n64_lua_storage_write();
    free(sCut);
    sCut = NULL;
    while (sStorage != NULL) {
        struct Storage *s = sStorage;
        sStorage = s->next;
        free(s->entry);
        free(s);
    }
}
