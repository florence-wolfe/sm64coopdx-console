/* coopdx's mod_fs (src/pc/mods/mod_fs.cpp), a mod's own files, for the console: paged. On PC they're in a zip file in the
 * player's folder; here in the save, all of a mod's together as an entry of the packs' mods' list there (n64/src/mods.c),
 * read as the mod first asks for them and in the heap while it's on. Each mod has its own only, as nothing makes one's
 * public here; what's written in them is as on a PC, whose numbers' first byte is the least. Of coopdx's functions, those a
 * mod has used so far (n64/tools/lua_functions.txt). */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "macros.h"
#include "pc/lua/smlua.h"
#include "pc/mods/mods.h"
#include "pc/mods/mod_fs.h"
#include "mods.h"

s32 n64_save_read(u16 block, void *buffer, u32 bytes); /* n64/src/save.c */
void n64_save_write(u16 block, const void *buffer, u32 bytes);

/* ---- the save's entries ---- */

#define BLOCKS(size) (1 + ((size) + 7) / 8) /* an entry's, its header's among them */

/* its files' header: under its name with a mark, as its storage (a mod's in C) is under its name */
static struct StorageHeader files_header(const char *mod) {
    u32 h = 0x811C9DC5;
    for (const char *c = mod; *c != '\0'; c++) { h = (h ^ (u8) *c) * 0x01000193; }
    h = (h ^ '/') * 0x01000193 | 1; /* never a place given up's */
    return (struct StorageHeader) { .magic = STORAGE_MAGIC, .mod = h >> 16, .name = h };
}

/* the entry at a block, if the list goes on to there */
static bool saved_at(u32 at, struct StorageHeader *h) {
    return at != 0 && at < STORAGE_END && n64_save_read(at, h, sizeof(*h)) == 0 && h->magic == STORAGE_MAGIC;
}

/* What's saved for a mod, to be freed; NULL: nothing, or not whole */
u8 *n64_files_saved(const char *mod, u32 *size) {
    struct StorageHeader key = files_header(mod), h;
    for (u32 at = n64_storage_list(); saved_at(at, &h); at += BLOCKS(h.size)) {
        if (h.mod != key.mod || h.name != key.name) { continue; }
        u8 *data = malloc(BLOCKS(h.size) * 8), sum = 0;
        if (data == NULL) { return NULL; }
        n64_save_read(at + 1, data, (BLOCKS(h.size) - 1) * 8);
        for (u32 i = 0; i < h.size; i++) { sum += data[i]; }
        *size = h.size;
        if (sum == h.sum) { return data; }
        free(data);
        return NULL;
    }
    return NULL;
}

/* Saves for a mod `size` bytes at `entry` + 8, the header's before them, in whole blocks: in the list's first place that
 * takes them (its own, others given up, or some of those one after another), else at its end. What's left of the place, and
 * its own if that's another, are given up. FALSE: no room, or no save. */
bool n64_files_save(const char *mod, u8 *entry, u32 size) {
    struct StorageHeader key = files_header(mod), h, left = { .magic = STORAGE_MAGIC };
    u32 own = 0, from = 0, end = 0, at = n64_storage_list(), blocks = BLOCKS(size);
    if (at == 0) { return false; }
    for (; saved_at(at, &h); at += BLOCKS(h.size)) {
        bool mine = h.mod == key.mod && h.name == key.name;
        if (mine) { own = at; }
        if (end != 0) { continue; }
        if (!mine && (h.mod != 0 || h.name != 0)) {
            from = 0;
            continue;
        }
        if (from == 0) { from = at; }
        if (at + BLOCKS(h.size) - from >= blocks) { end = at + BLOCKS(h.size); }
    }
    if (from == 0) { from = at; }
    if (from + blocks > STORAGE_END) { return false; }
    if (end > from + blocks) {
        left.size = (end - from - blocks - 1) * 8;
        n64_save_write(from + blocks, &left, sizeof(left));
    }
    key.size = size;
    for (u32 i = 0; i < size; i++) { key.sum += entry[8 + i]; }
    memcpy(entry, &key, sizeof(key));
    n64_save_write(from, entry, blocks * 8);
    if (own != 0 && (own < from || own >= MAX(end, from + blocks))) {
        n64_save_read(own, &h, sizeof(h));
        h.mod = h.name = 0;
        n64_save_write(own, &h, sizeof(h));
    }
    return true;
}

/* ---- the mods' files ---- */

struct Files {
    struct ModFs fs;
    struct Files *next;
};
static struct Files *sFiles;
static bool sHideErrors;

/* an error doesn't stop the script: it's said, and what was asked for is false, 0 or nil */
#define FAIL(...) { if (!sHideErrors) { LOG_LUA_LINE("mod_fs: " __VA_ARGS__); } }

static bool is_fs(const struct ModFs *fs) {
    for (struct Files *f = sFiles; f != NULL; f = f->next) {
        if (&f->fs == fs) { return true; }
    }
    FAIL("not a modfs (any more)");
    return false;
}

static bool is_file(const struct ModFsFile *file) {
    for (struct Files *f = sFiles; f != NULL; f = f->next) {
        for (u32 i = 0; i < f->fs.numFiles; i++) {
            if (f->fs.files[i] == file) { return true; }
        }
    }
    FAIL("not a modfs file (any more)");
    return false;
}

static struct ModFs *new_fs(const char *path) {
    struct Files *f = calloc(1, sizeof(struct Files));
    if (f == NULL) {
        FAIL("no memory for a modfs");
        return NULL;
    }
    f->fs.mod = gLuaActiveMod;
    snprintf(f->fs.modPath, sizeof(f->fs.modPath), "%s", path);
    f->next = sFiles;
    sFiles = f;
    return &f->fs;
}

static struct ModFsFile *new_file(struct ModFs *fs, const char *path, u32 length, bool text) {
    struct ModFsFile *file = calloc(1, sizeof(struct ModFsFile));
    struct ModFsFile **files = file != NULL ? realloc(fs->files, (fs->numFiles + 1) * sizeof(*files)) : NULL;
    if (files == NULL) {
        FAIL("no memory for a file");
        free(file);
        return NULL;
    }
    fs->files = files;
    files[fs->numFiles++] = file;
    file->modFs = fs;
    memcpy(file->filepath, path, length);
    file->isText = text;
    file->compressionLevel = MOD_FS_COMPRESSION_DEFAULT;
    return file;
}

/* Where `size` bytes go, the file as long as that takes; a 0 is kept after its last, for what's read of it as a string */
static u8 *file_room(struct ModFsFile *file, u32 size) {
    u32 end = MAX(file->offset + size, file->size);
    if (end >= file->capacity) {
        u32 capacity = MAX(file->capacity * 2, end + 1);
        u8 *data = realloc(file->data.bin, capacity);
        if (data == NULL) {
            FAIL("%s: no memory for %u bytes", file->filepath, capacity);
            return NULL;
        }
        file->data.bin = data;
        file->capacity = capacity;
    }
    file->modFs->totalSize += end - file->size;
    file->size = end;
    file->data.bin[end] = 0;
    file->offset += size;
    return file->data.bin + file->offset - size;
}

/* its files in an entry of the save: each whether it's text, its name's length, its size (two bytes), its name, its data */
struct Saved {
    u8 text, name;
    u16 size;
};

/* the script's mod's name for its files, as coopdx has it */
static void mod_path(char path[SYS_MAX_PATH]) {
    snprintf(path, SYS_MAX_PATH, "%s", gLuaActiveMod->relativePath);
    char *ext = strstr(path, ".lua");
    if (ext != NULL) { *ext = '\0'; }
}

struct ModFs *mod_fs_get(const char *modPath) {
    char path[SYS_MAX_PATH];
    mod_path(path);
    if (modPath != NULL && strcmp(modPath, path) != 0) { return NULL; }
    for (struct Files *f = sFiles; f != NULL; f = f->next) {
        if (f->fs.mod == gLuaActiveMod) { return &f->fs; }
    }
    u32 size;
    u8 *data = n64_files_saved(path, &size);
    struct ModFs *fs = data != NULL ? new_fs(path) : NULL;
    for (u32 at = 0; fs != NULL && at < size;) {
        struct Saved s;
        memcpy(&s, data + at, sizeof(s));
        struct ModFsFile *file = new_file(fs, (char *) data + at + sizeof(s), s.name, s.text);
        u8 *to = file != NULL ? file_room(file, s.size) : NULL;
        if (to == NULL) { break; }
        memcpy(to, data + at + sizeof(s) + s.name, s.size);
        file->offset = 0;
        at += sizeof(s) + s.name + s.size;
    }
    free(data);
    return fs;
}

struct ModFs *mod_fs_create(void) {
    char path[SYS_MAX_PATH];
    mod_path(path);
    if (mod_fs_get(NULL) != NULL) {
        FAIL("the mod has a modfs: `mod_fs_get()` gets it");
        return NULL;
    }
    return new_fs(path);
}

struct ModFsFile *mod_fs_get_file(struct ModFs *modFs, const char *filepath) {
    if (!is_fs(modFs)) { return NULL; }
    for (u32 i = 0; i < modFs->numFiles; i++) {
        if (strcmp(modFs->files[i]->filepath, filepath) == 0) { return modFs->files[i]; }
    }
    return NULL;
}

struct ModFsFile *mod_fs_create_file(struct ModFs *modFs, const char *filepath, bool text) {
    if (!is_fs(modFs)) { return NULL; }
    u32 length = strlen(filepath);
    if (length == 0 || length >= MOD_FS_MAX_PATH || mod_fs_get_file(modFs, filepath) != NULL) {
        FAIL("%s: no name for a new file", filepath);
        return NULL;
    }
    return new_file(modFs, filepath, length, text);
}

static void files_free(struct ModFs *fs) {
    for (u32 i = 0; i < fs->numFiles; i++) {
        free(fs->files[i]->data.bin);
        free(fs->files[i]);
    }
    free(fs->files);
    fs->files = NULL;
    fs->numFiles = 0;
    fs->totalSize = 0;
}

bool mod_fs_clear(struct ModFs *modFs) {
    if (!is_fs(modFs)) { return false; }
    files_free(modFs);
    return true;
}

bool mod_fs_save(struct ModFs *modFs) {
    if (!is_fs(modFs)) { return false; }
    u32 size = 0;
    for (u32 i = 0; i < modFs->numFiles; i++) {
        size += sizeof(struct Saved) + strlen(modFs->files[i]->filepath) + modFs->files[i]->size;
    }
    u8 *entry = calloc(BLOCKS(size), 8);
    u8 *to = entry + 8;
    for (u32 i = 0; entry != NULL && i < modFs->numFiles; i++) {
        struct ModFsFile *file = modFs->files[i];
        struct Saved s = { .text = file->isText, .name = strlen(file->filepath), .size = file->size };
        memcpy(to, &s, sizeof(s));
        memcpy(to + sizeof(s), file->filepath, s.name);
        memcpy(to + sizeof(s) + s.name, file->data.bin, file->size);
        to += sizeof(s) + s.name + file->size;
    }
    bool saved = entry != NULL && n64_files_save(modFs->modPath, entry, size);
    free(entry);
    if (!saved) { FAIL("%s: no room to save %u bytes", modFs->modPath, size); }
    return saved;
}

void mod_fs_hide_errors(bool hide) {
    sHideErrors = hide;
}

void mod_fs_shutdown(void) {
    while (sFiles != NULL) {
        struct Files *f = sFiles;
        sFiles = f->next;
        files_free(&f->fs);
        free(f);
    }
    sHideErrors = false;
}

/* ---- a file's data ---- */

/* one whose numbers can be read or written, of a kind (an INT_TYPE_* or FLOAT_TYPE_*) that there is */
static bool is_binary(const struct ModFsFile *file, u32 kind, u32 kinds) {
    if (!is_file(file)) { return false; }
    if (file->isText) { FAIL("%s: a number in a text file", file->filepath); }
    if (kind >= kinds) { FAIL("%s: no kind of number: %u", file->filepath, kind); }
    return !file->isText && kind < kinds;
}

static bool is_past(struct ModFsFile *file, u32 size) {
    if (file->offset + size <= file->size) { return false; }
    file->offset = file->size;
    FAIL("%s: reached end of file", file->filepath);
    return true;
}

/* a number's bytes, the least first; 0 past the end */
static u64 read_bytes(struct ModFsFile *file, u32 size) {
    u64 value = 0;
    if (is_past(file, size)) { return 0; }
    for (u32 i = 0; i < size; i++) { value |= (u64) file->data.bin[file->offset++] << (8 * i); }
    return value;
}

static bool write_bytes(struct ModFsFile *file, u64 value, u32 size) {
    u8 *to = file_room(file, size);
    for (u32 i = 0; to != NULL && i < size; i++) { to[i] = value >> (8 * i); }
    return to != NULL;
}

bool mod_fs_file_read_bool(struct ModFsFile *file) {
    return is_binary(file, 0, 1) && read_bytes(file, 1) != 0;
}

lua_Integer mod_fs_file_read_integer(struct ModFsFile *file, enum ModFsFileIntType intType) {
    if (!is_binary(file, intType, INT_TYPE_MAX)) { return 0; }
    u32 size = 1 << (intType % INT_TYPE_S8), above = 64 - 8 * size; /* the signed ones after the others, as many */
    u64 value = read_bytes(file, size);
    return intType >= INT_TYPE_S8 ? (s64) (value << above) >> above : (s64) value;
}

lua_Number mod_fs_file_read_number(struct ModFsFile *file, enum ModFsFileFloatType floatType) {
    union { u32 i; f32 f; } single;
    union { u64 i; f64 f; } twice;
    if (!is_binary(file, floatType, FLOAT_TYPE_MAX)) { return 0; }
    if (floatType == FLOAT_TYPE_F32) {
        single.i = read_bytes(file, 4);
        return single.f;
    }
    twice.i = read_bytes(file, 8);
    return twice.f;
}

/* a text file's rest, a binary one's next string */
const char *mod_fs_file_read_string(struct ModFsFile *file) {
    if (!is_file(file) || is_past(file, 1)) { return NULL; }
    const char *text = file->data.text + file->offset;
    file->offset = file->isText ? file->size : MIN(file->offset + strlen(text) + 1, file->size);
    return text;
}

bool mod_fs_file_write_bool(struct ModFsFile *file, bool value) {
    return is_binary(file, 0, 1) && write_bytes(file, value, 1);
}

bool mod_fs_file_write_integer(struct ModFsFile *file, lua_Integer value, enum ModFsFileIntType intType) {
    return is_binary(file, intType, INT_TYPE_MAX) && write_bytes(file, value, 1 << (intType % INT_TYPE_S8));
}

bool mod_fs_file_write_number(struct ModFsFile *file, lua_Number value, enum ModFsFileFloatType floatType) {
    union { f32 f; u32 i; } single = { value };
    union { f64 f; u64 i; } twice = { value };
    if (!is_binary(file, floatType, FLOAT_TYPE_MAX)) { return false; }
    return floatType == FLOAT_TYPE_F32 ? write_bytes(file, single.i, 4) : write_bytes(file, twice.i, 8);
}

bool mod_fs_file_write_string(struct ModFsFile *file, const char *str) {
    if (!is_file(file)) { return false; }
    u32 size = strlen(str) + !file->isText; /* a binary one's with its 0 */
    u8 *to = file_room(file, size);
    if (to != NULL) { memcpy(to, str, size); }
    return to != NULL;
}

bool mod_fs_file_rewind(struct ModFsFile *file) {
    if (!is_file(file)) { return false; }
    file->offset = 0;
    return true;
}

bool mod_fs_file_is_eof(struct ModFsFile *file) {
    return is_file(file) && file->offset >= file->size;
}

/* the next `length` bytes taken out */
bool mod_fs_file_erase(struct ModFsFile *file, u32 length) {
    if (!is_file(file)) { return false; }
    length = MIN(length, file->size - file->offset);
    if (length == 0) { return true; }
    u8 *at = file->data.bin + file->offset;
    memmove(at, at + length, file->size - file->offset - length + 1);
    file->size -= length;
    file->modFs->totalSize -= length;
    return true;
}
