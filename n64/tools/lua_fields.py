#!/usr/bin/env python3
"""lua_fields.py AUTOGEN OUT: coopdx's tables of its objects' fields for Lua (AUTOGEN, src/pc/lua/
smlua_cobject_autogen.c) as the console's structures have them: coopdx's generator writes each field's type as a PC's (a
pointer's number and a size 8 bytes, a vertex's place floats), and a read or write of another size than the field's would
take in or spoil what's beside it. After them, a check of each field's size and kind as the compiler has it, so that one
of a coopdx to come that isn't so stops the build. And the tables once more, to find a field in by its name's hash."""
import re
import sys

CONSOLES = {
    ("Gfx", "w0"): "LVT_U32", ("Gfx", "w1"): "LVT_U32", ("Mod", "size"): "LVT_U32", ("Object", "bhvStack"): "LVT_U32",
    ("Vtx", "x"): "LVT_F32_S16", ("Vtx", "y"): "LVT_F32_S16", ("Vtx", "z"): "LVT_F32_S16",
}
SIZES = {"U8": 1, "S8": 1, "BOOL": 1, "U16": 2, "S16": 2, "F32_S16": 2, "U32": 4, "S32": 4, "F32": 4, "U64": 8}
ROW = re.compile(r'^(\s*\{ "(\w+)",\s*)(LVT_\w+)(,\s*offsetof\((.+?), (\w+)\),\s*\w+,\s*\w+(?:,\s*(\S+),\s*(sizeof\(.+?\)))?\s*\},?)\s*$')

CHECK = """
/* each field, as the compiler has it (n64/tools/lua_fields.py) */
#define IS_F32(x) _Generic((x), f32: 1, default: 0)
#define FIELD(type, field, size, first, f32s) \\
    _Static_assert(sizeof(((type *) 8)->field) == (size) && IS_F32(((type *) 8)->field first) == (f32s), \\
                   "Lua's " #type "." #field " isn't the console's (n64/tools/lua_fields.py)")
"""


FIND = """
/* The same to find a field in (n64/tools/lua_fields.py): coopdx's way, by halves through its object's names, reads some ten of them, each on a
 * page of the cartridge's (n64/src/paging.c), and as many rows. These are its object's by their names' hash, 48 bits, which no two of an object's
 * have the same, nor, as good as surely, one that isn't its. Each is read by itself, some 10 microseconds, where a page's copy
 * takes 640 and a name wanted three. A function's or a list's is coopdx's own row, the `offset`th. */
struct Found {
    u32 hash;
    u16 more, offset, lot;
    u8 type, immutable;
};
#define COOPDXS 0xFF
_Static_assert(LVT_MAX < COOPDXS, "a type's a byte in Found");
static const struct Found sFound[] = {
%s
};
static const u16 sFoundFrom[] = { %s };
const void *n64_paging_peek(const void *from, u32 size); /* n64/src/paging.h */
struct LuaObjectField *n64_lua_field_find(u16 lot, const char *key, struct LuaObjectField *found) {
    if (lot <= LOT_AUTOGEN_MIN || lot >= LOT_AUTOGEN_MAX) { return smlua_get_object_field(lot, key); }
    u32 of = lot - LOT_AUTOGEN_MIN - 1, hash = 0x811C9DC5, more = 0;
    for (const char *c = key; *c != '\\0'; c++) {
        hash = (hash ^ (u8) *c) * 0x01000193;
        more = more * 31 + (u8) *c;
    }
    static struct Lately { struct LuaObjectField *row; u32 hash; u16 more, lot; } sLately[8]; /* coopdx's, which aren't kept (n64/src/lua_fields.c) */
    struct Lately *l = &sLately[hash & 7];
    if (l->hash == hash && l->more == (u16) more && l->lot == lot) { return l->row; }
    const u16 *from = n64_paging_peek(&sFoundFrom[of], 2 * sizeof(*from));
    u32 low = from[0], high = from[1];
    while (low < high) {
        u32 at = (low + high) / 2;
        const struct Found *f = n64_paging_peek(&sFound[at], sizeof(*f));
        if (f->hash == hash) {
            if (f->more != (u16) more) { return NULL; }
            if (f->type == COOPDXS) {
                u32 row = f->offset;
                const struct LuaObjectTable *table = n64_paging_peek(&sLuaObjectAutogenTable[of], sizeof(*table));
                *l = (struct Lately) { &table->fields[row], hash, more, lot };
                return l->row;
            }
            *found = (struct LuaObjectField) { .key = key, .valueType = f->type, .valueOffset = f->offset, .immutable = f->immutable, .lot = f->lot };
            return found;
        }
        if (f->hash < hash) { low = at + 1; } else { high = at; }
    }
    return NULL;
}
"""


def hashes(name):
    h, more = 0x811C9DC5, 0
    for c in name.encode():
        h = (h ^ c) * 0x01000193 & 0xFFFFFFFF
        more = more * 31 + c & 0xFFFF
    return h, more


def find(lines):
    """FIND's, of the console's tables, in the order of sLuaObjectAutogenTable's"""
    fields, table, order = {}, None, []
    for line in lines:
        m = re.match(r"static struct LuaObjectField (s\w+Fields)\[", line)
        if m:
            table = fields.setdefault(m[1], [])
        elif line.startswith("};"):
            table = None
        elif m := re.match(r"    \{ LOT_\w+,\s*(s\w+Fields),", line):
            order.append(m[1])
        elif table is not None and (m := re.match(r'\s*\{ "(\w+)",\s*(LVT_\w+),\s*(.*?)\s*\},?$', line)):
            name, lvt, rest = m.groups()
            plain = re.match(r"(offsetof\(.+?, \w+\)),\s*(true|false),\s*(LOT_\w+)$", rest)
            table.append((*hashes(name), f"{plain[1]}, {plain[3]}, {lvt}, {plain[2]}" if plain else f"{len(table)}, 0, COOPDXS, 0", name))
    rows, starts = [], []
    for t in order:
        assert len({h for h, *_ in fields[t]}) == len(fields[t]), f"{t}: two names with one hash"
        starts.append(len(rows))
        rows += [f"    {{ 0x{h:08X}, 0x{more:04X}, {rest} }}, /* {t[1:-6]}.{name} */" for h, more, rest, name in sorted(fields[t])]
    return FIND % ("\n".join(rows), ", ".join(map(str, [*starts, len(rows)])))


def main():
    source, out = sys.argv[1:]
    lines, checks, fixed, struct, offsets = [], [], set(), None, 0
    for line in open(source):
        line = line.rstrip("\n")
        table = re.match(r"static struct LuaObjectField s(\w+)Fields\[", line)
        if table:
            struct = table[1]
        offsets += line.lstrip().startswith("{ ") and "offsetof(" in line
        m = ROW.match(line)
        if m:
            start, name, lvt, rest, ctype, field, count, size = m.groups()
            if (struct, name) in CONSOLES:
                lvt = CONSOLES[struct, name]
                fixed.add((struct, name))
                line = start + lvt + rest
            kind = lvt[4:]
            each = SIZES.get(kind, 4 if kind.endswith("_P") else None)
            if count and each and kind in SIZES:
                size = each
            bytes_ = f"({count}) * {size or each}" if count else each
            if bytes_ is not None:
                checks.append(f"FIELD({ctype}, {field}, {bytes_}, {'[0]' if count else ''}, {int(kind == 'F32')});")
        lines.append(line)
    assert fixed == set(CONSOLES), f"not there now: {set(CONSOLES) - fixed}"
    assert offsets == sum(1 for line in lines if ROW.match(line)), "a field's row this doesn't read"
    open(out, "w").write("\n".join(lines) + "\n" + CHECK + "\n".join(checks) + "\n" + find(lines))


main()
