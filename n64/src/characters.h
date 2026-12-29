/* The characters but Mario, which the console loads into its character pool as players pick them
 * (n64/src/characters.c). */
#ifndef N64_CHARACTERS_H
#define N64_CHARACTERS_H

#include <PR/ultratypes.h>
#include "types.h"
#include "macros.h"

struct Instrument;
struct AudioBankSample;

/* A character's voices, in its block (n64/tools/characters.py voice): an instrument for each sound id of the voices'
 * channel (gN64VoiceIds), NULL for those it hasn't, and its note's length (its clip's, in the sound player's ticks)
 * and velocity; its samples, each sample's address its place among its voices' ADPCM (N64CharacterAsset.voiceRom), made
 * the ROM's as it's loaded. */
struct N64VoiceBank {
    u8 instrumentCount, sampleCount;
    struct Instrument **instruments;
    struct AudioBankSample **samples;
    u16 *ticks;
    u8 *velocities;
};

/* A pack: characters as a file (n64/tools/characters.py pack), which the game reads from the ROM. The ROM's own
 * (coopdx's other four, the last thing in it: its characters segment, n64/sm64.ld) is the first, and each other's
 * right after the one before (characters.py append). A pack is this header, a row for each of its characters (struct
 * N64CharacterAsset), a row for each of its levels (struct N64LevelAsset), the names of the game's functions its
 * blocks use (each ended by a 0, in the order the blocks' imports count them), its icons, and from `head` on its blocks
 * and its voices' ADPCM. After the last pack is an end mark, a header with no size, which is where the next one goes. */
#define N64_PACK_MAGIC "N64CPACK"
struct N64PackHeader {
    char magic[8];
    u32 size;         /* the pack's bytes, a multiple of 16; 0: the end mark */
    u32 abi;          /* gN64PackAbi of the game it was made for */
    u32 head;         /* the bytes the game reads as it starts: this header, the rows, the names and the icons */
    u16 characters;
    u16 imports;      /* the names */
    u32 checksum;     /* the CRC-32 of the pack's bytes, with this as 0: what tells a pack from another, and from a
                         damaged copy of itself (characters.py append refuses one; the game doesn't read a pack
                         through to check) */
    u16 levels;       /* its levels' rows, after its characters' (0 in a pack made before packs had levels) */
    u16 mods;         /* its mods' rows, after its levels' (likewise) */
};

/* A character's row in its pack, and in the game's table (n64/src/characters.c), which has the pack's places made the
 * ROM's. Its block is its data, linked at 0, then its relocations (each the offset of a pointer into the data, which
 * its place is added to) and imports (each the offset of a pointer to one of the game's functions, and which of its
 * pack's names that is). */
struct N64CharacterAsset {
    char name[32];
    u8 character;     /* its index in gCharacters (in a pack: coopdx's own character's, or 0 for the next after those
                         the game has) */
    u8 base;          /* the coopdx character it plays as (a pack's: its sounds and the rest) */
    u16 firstImport;  /* its pack's first name among the game's imports (in a pack: 0) */
    u32 rom;          /* its block's place in the ROM (in a pack: in the pack) */
    u32 size;         /* its data's bytes */
    u16 relocs, imports;
    u32 geos[5];      /* its body's and its caps' geo layouts, offsets in the data: the body, the cap, the metal
                         cap, the wing cap and the metal wing cap (gCharacters' model ids in that order); 0 for
                         a cap it hasn't, which is Mario's */
    u32 capEnemy[2];  /* the cap's display lists an enemy wears it as (capEnemyGfx, capEnemyDecalGfx), or 0 for
                         Mario's */
    u32 colorSites;   /* its player colors' table (n64/tools/dynos_to_c.py's n64_color_sites), or 0 */
    u8 hasPalette;
    u16 nodes;        /* its graph nodes' bytes, in 16s (characters.py's graph_nodes): the room they take after its
                         data; 0 in a pack made before rows had it, which is given a quarter of its data */
    u32 palette[8];   /* a pack character's palette (its first), each part's RGB */
    const u8 *icon;   /* a pack character's life icon (16x16 RGBA16), or NULL for its base's (in a pack: its place
                         in the pack, or 0) */
    u32 voiceBank;    /* its voices (struct N64VoiceBank), an offset in its data (with voices) */
    u32 voiceRom;     /* their ADPCM's place in the ROM (in a pack: in the pack) */
    u64 voices;       /* the CharacterSounds it has voices for, a bit each (the others are its base's, or its own) */
};
/* A level's row in its pack (the app's netplay/app/src/convert/level.rs makes it), and in the game's table (n64/src/
 * levels.c), which has the pack's places made the ROM's. Its block is as a character's: its data, linked at 0, then its
 * relocations and imports. */
struct N64LevelAsset {
    char name[32];    /* its level script's name (what Lua's level_register names the level by) */
    u32 rom;          /* its block's place in the ROM (in a pack: in the pack) */
    u32 size;         /* its data's bytes */
    u16 relocs, imports;
    u16 firstImport;  /* its pack's first name among the game's imports (in a pack: 0) */
    u8 cells;         /* its collision cells a side (16 or 32: src/engine/surface_load.h) */
    u8 cellShift;     /* and each cell's size, 1 << it (10 to 12) */
    u32 script;       /* its level script, an offset in its data */
    u16 segments;     /* the segments its script loads, a bit each (n64/regions.h's regions it uses) */
    u16 surfaces;     /* its static surfaces (its collision's triangles), at most: their pool's size, which then doesn't
                       * grow (src/engine/surface_load.c) */
    u32 nodes;        /* and their nodes in its cells */
    u32 areas;        /* what its areas have of their own (struct N64LevelArea), an offset in its data; N64_NONE: nothing */
    u32 quads;        /* its moving textures by their names (struct N64LevelQuads), an offset in its data; N64_NONE: it has none */
    u8 instead;       /* the level of the game's that it stands in for while its mod is on, as coopdx has it for one with that
                       * level's script's name (a ROM hack's); 0: none */
};
#define N64_NONE 0xFFFFFFFF
/* What Lua's movtexqc_register asks for by its name, in its file's order; its name NULL: no more. */
struct MovtexQuadCollection;
struct N64LevelQuads {
    const char *name;
    struct MovtexQuadCollection *quads;
};
/* What one of a level's areas has of its own, loaded as it's gone to (n64/src/levels.c's n64_level_area): its skybox, where another
 * area has another, and a part of the level's data, where all of it is more than there's room for: a block, linked right after the
 * level's own data, where each area's part goes in turn. */
struct N64LevelArea {
    u32 area;         /* its index; N64_NONE after the last */
    u8 *skybox;       /* its segment in the ROM, or NULL */
    u32 rom;          /* its part's place, from the level's block's */
    u32 size;         /* and its data's bytes; 0: it has none */
    u16 relocs, imports;
};
/* A mod's row in its pack (the app's netplay/app/src/convert/code.rs makes it): its code (a built-in mod's, n64/src/
 * mods.h), which the game reads into the heap and links there as it reads the pack. Its block is its code and data,
 * linked at 0, then its relocations (struct N64CodeReloc); after its data, its zeroed bytes. Or (paged) a mod's Lua,
 * compiled (n64/lua), which stays in the cartridge, copied in by the page as it's run (n64/src/paging.c): its block is
 * its code and data, linked at 0, then its pages' addresses to make right (n64_paging_add's fixes). */
struct N64ModAsset {
    char name[32];    /* its file's */
    u32 rom;          /* its block's place in the ROM (in a pack: in the pack) */
    u32 size;         /* its code's and data's bytes, a multiple of 16 */
    u32 bss;          /* its zeroed bytes (paged: its assets', in the ROM after its fixes, n64/src/mod_assets.c) */
    u32 relocs;       /* (paged: its fixes, halfwords) */
    u32 mod;          /* its struct BuiltinMod (paged: its struct laot_Mod, n64/lua/laotmod.h), an offset in its data */
    u32 paged;        /* 0 or 1 (0 in a pack made before mods were); 2: characters' moves (n64/src/moves.c) */
};
/* A place in a block of code made what it points to where the block is: an instruction's field of the address, or a
 * word. Its kind is MIPS's relocation's (N64_RELOC_*); what it points to, the block's start or one of its pack's
 * names (the game's), plus the addend. */
enum { N64_RELOC_32, N64_RELOC_26, N64_RELOC_HI16, N64_RELOC_LO16 };
#define N64_RELOC_SELF 0xFFFFFFFF
/* The packs' compiled Lua mods, in the order found (NULL: no more), each in the paged window; one more, where its
 * assets are in the ROM and its pack's checksum (FALSE: no room) (n64/src/lua_calls.c). */
struct laot_Mod;
const struct laot_Mod *n64_lua_mod(u32 i);
bool n64_lua_mod_add(const struct laot_Mod *mod, u32 assets, u16 firstImport, u32 checksum);
void n64_rom_read(u8 *dst, u32 rom, u32 size); /* the bytes at `rom`, now (size and dst of 8 bytes, 16 for its cache lines) */
struct N64CodeReloc {
    u32 place;        /* the offset in the block, its kind in the top two bits */
    u32 symbol;       /* N64_RELOC_SELF, or which of its pack's names */
    s32 addend;
};
STATIC_ASSERT(sizeof(struct N64PackHeader) == 32, "characters.py's PACK_HEADER");
STATIC_ASSERT(sizeof(struct N64LevelAsset) == 72, "the app's LEVEL_ROW (netplay/app/src/convert/pack.rs)");
STATIC_ASSERT(sizeof(struct N64LevelArea) == 20, "the app's table of them (netplay/app/src/convert/level.rs)");
STATIC_ASSERT(sizeof(struct N64ModAsset) == 56, "the app's MOD_ROW (netplay/app/src/convert/pack.rs)");
STATIC_ASSERT(sizeof(struct N64CharacterAsset) == 136, "characters.py's PACK_ROW");

/* The game's functions a block may use, by name, and what a pack must have been made for to be read (characters.py's
 * EXPORTS and pack_abi). */
struct N64Export {
    const char *name;
    void *address;
};
extern const struct N64Export gN64Exports[];
extern const u32 gN64ExportCount;
/* What a mod's level may have of the game's besides (n64/tools/builtin_names.py), in its names' order; first how many. Its pack has
 * a '@' before such a name. */
extern const struct N64Builtin {
    const char *name;
    void *address;
    u32 kind;
} gN64Builtins[];
enum { N64_BUILTIN_ACTOR = 1, /* an object's geo layout, which a mod's model of its name is drawn in the place of (n64/src/mod_assets.c) */
       N64_BUILTIN_COLLISION }; /* what smlua_collision_util_get has, too */
const struct N64Builtin *n64_builtin(const char *name); /* or NULL */
extern const u32 gN64PackAbi;
extern const u8 gN64VoiceIds[];   /* each CharacterSound's sound id on the voices' channel */
extern const u16 gN64VoiceScript; /* the voices' channel's script, its offset in the sound player sequence; 0: none */
/* The persistent sequence memory the voices' channel adds to the sound player's (src/audio/heap.c): its script's
 * bytes, aligned (n64/tools/characters.py checks they fit). */
#define N64_VOICE_SCRIPT_ROOM 0x60

/* A pack character's model ids: its body's and its caps', where no other model's are (n64/src/models.c gives
 * the level's from 256 up and the session's from 9999 down). */
#define N64_PACK_MODEL_ID(i, k) (5000 + (i) * 5 + (k))

/* Where the player's computer puts packs while the game runs (netplay/app/src/packs.rs): a place in the cartridge's
 * memory past any ROM of the game's, its address as the ROM's are. They follow each other there up to an end mark,
 * as the ROM's do. Nothing tells what's there otherwise (an earlier game's, or nothing), so the game reads it only
 * once its computer says it put packs there (LINK_PACKS, n64/src/link.h). */
#ifdef N64_AUTOPLAY
extern u32 gN64PacksAt; /* a test's: others are further on in its ROM (n64/tools/characters.py deliver) */
#define N64_PACKS_DELIVERED gN64PacksAt
#else
#define N64_PACKS_DELIVERED 0x02000000
#endif

/* The packs' characters, from the ROM: each coopdx character's row, and gCharacters made as long as the characters
 * there are (CT_MAX, src/game/characters.h), each other one after coopdx's in the order found. A player's pick
 * this console has no character for is Mario. */
void n64_characters_init(void);
/* The delivered packs' characters, levels and mods too, after the ROM's (or, delivered FALSE, no longer): the game's
 * tables made again, the ROM's characters staying loaded. A pick that's no character any more is Mario, and a game that had
 * a Lua mod of theirs on starts over. False while it can't be done yet (a delivered character still drawn, or its voice
 * sounding, a mod's level not left): asked again the next frame. Only before the frame's drawing, as n64_character_use. */
bool n64_characters_deliver(bool delivered);
/* The delivered packs the game has, in their order: their checksums, and how many (the first
 * N64_PACKS_DELIVERED_MAX's; not one with a mod it had no room for). */
#define N64_PACKS_DELIVERED_MAX 64
u32 n64_characters_delivered(const u32 **checksums);
/* A character's row, or NULL (Mario). */
const struct N64CharacterAsset *n64_character_asset(u8 character);
/* Its pack's checksum; and the first character of that pack's (CT_MARIO: none here), as a mod's list of its characters has
 * them (n64/lua/laotmod.h's laot_Character). */
u32 n64_character_pack(u8 character);
u8 n64_character_of_pack(u32 checksum);
/* The packs' levels' rows: a level's, or NULL. A mod's own is numbered by Lua (level_register), or from CUSTOM_LEVEL_NUM_START on in the
 * order found; one of the game's is the one that stands in for it, of a mod that's on. */
const struct N64LevelAsset *n64_level_asset(s16 levelNum);
/* The one that's loaded; NULL: a level of the game's own is. */
extern const struct N64LevelAsset *gN64PackLevel;
bool n64_level_has(const void *data); /* whether that's in its block */
bool n64_levels_instead(u32 checksum); /* whether a pack has levels that stand in for the game's */
/* The level script of the last one loaded (n64/src/levels.c). */
const LevelScript *n64_custom_level_script(void);
/* A block (a character's, a level's) read from the ROM into at, with its tables after its data, and its pointers made
 * to point where it is: its relocations, and its imports (from firstImport on in the game's list of the packs' names). */
void n64_block_load(u8 *at, u32 rom, u32 size, u16 relocs, u16 imports, u16 firstImport);
bool n64_drawn_all_sent(void); /* the RSP and RDP have drawn every frame sent, waited for */
/* A node's function as its geo layout has it: a character's mod's in Lua is that function's name there, which the node keeps
 * (its luaTokenIndex: `name`), and its function this one (src/engine/geo_layout.c). */
struct GraphNode;
Gfx *n64_lua_geo(s32 callContext, struct GraphNode *node, void *context);
void *n64_geo_function(void *function, u32 *name);
u32 n64_mods_heap(void); /* the heap the packs' mods' code takes */
/* The character a player picked, loaded into the pool (and marked used this frame); CT_MARIO while it can't
 * be (the pool full of characters in use, or drawn). Only before the frame's drawing (the network update, the
 * game's logic): a character let go to make room is reused once the frames sent are drawn, and the frame being
 * made may draw it. */
u8 n64_character_use(u8 index);
/* Each frame: frees what was let go a few frames ago (the RSP may still have been drawing it). */
void n64_characters_update(void);
/* The player colors table of the character whose graph node this is (one of its models'), or NULL. */
const u32 *n64_character_color_sites(const void *node);
/* On the sound thread, as a voice on the voices' channel starts (src/audio/external.c): the voices of the character
 * whose Mario the sound is at (its position), or NULL. */
const struct N64VoiceBank *n64_character_voice(const f32 *pos);
/* Whether a voice of the character's sounds (a note plays one of its samples). */
bool n64_character_voice_sounding(u8 character);
/* Whether p is in the character pool (a loaded character's voices' instruments, src/audio/seqplayer.c). */
bool n64_character_memory(const void *p);

#endif
