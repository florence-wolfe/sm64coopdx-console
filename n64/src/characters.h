/* The characters but Mario, which the console loads into its character pool as players pick them
 * (n64/src/characters.c). */
#ifndef N64_CHARACTERS_H
#define N64_CHARACTERS_H

#include <PR/ultratypes.h>

/* A character's block in the characters' ROM segment (n64/tools/characters.py, n64/sm64.ld): its data, linked
 * at 0, then its relocations (each the offset of a pointer into the data, which its place is added to) and
 * imports (each the offset of a pointer to the game's symbol gN64CharacterImports[index], and the index). */
struct N64CharacterAsset {
    const char *name;
    u8 character;     /* its index in gCharacters */
    u8 base;          /* the coopdx character it plays as (a pack's: its sounds and the rest) */
    u32 rom;          /* its block's place in the segment */
    u32 size;         /* its data's bytes */
    u16 relocs, imports;
    u32 geos[5];      /* its body's and its caps' geo layouts, offsets in the data: the body, the cap, the metal
                         cap, the wing cap and the metal wing cap (gCharacters' model ids in that order) */
    u32 capEnemy[2];  /* the cap's display lists an enemy wears it as (capEnemyGfx, capEnemyDecalGfx), or 0 for
                         Mario's */
    u32 colorSites;   /* its player colors' table (n64/tools/dynos_to_c.py's n64_color_sites), or 0 */
    u8 hasPalette;
    u32 palette[8];   /* a pack character's palette (its first), each part's RGB */
    const u8 *icon;   /* a pack character's life icon (16x16 RGBA16), or NULL for its base's */
};

extern const struct N64CharacterAsset gN64CharacterAssets[];
extern const u32 gN64CharacterAssetCount;
extern void *const gN64CharacterImports[];

/* A pack character's model ids: its body's and its caps', where no other model's are (n64/src/models.c gives
 * the level's from 256 up and the session's from 9999 down). */
#define N64_PACK_MODEL_ID(i, k) (5000 + (i) * 5 + (k))

void n64_characters_init(void);
/* The character a player picked, loaded into the pool (and marked used this frame); CT_MARIO while it can't
 * be (the pool full of characters in use, or drawn). Only before the frame's drawing (the network update, the
 * game's logic): a character let go to make room is reused once the frames sent are drawn, and the frame being
 * made may draw it. */
u8 n64_character_use(u8 index);
/* Each frame: frees what was let go a few frames ago (the RSP may still have been drawing it). */
void n64_characters_update(void);
/* The player colors table of the character whose graph node this is (one of its models'), or NULL. */
const u32 *n64_character_color_sites(const void *node);

#endif
