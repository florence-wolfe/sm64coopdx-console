/* The characters but Mario, which the console loads into its character pool as players pick them
 * (n64/src/characters.c). */
#ifndef N64_CHARACTERS_H
#define N64_CHARACTERS_H

#include <PR/ultratypes.h>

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
    u32 voiceBank;    /* its voices (struct N64VoiceBank), an offset in its data (with voices) */
    u32 voiceRom;     /* their ADPCM's place in the characters' ROM segment */
    u64 voices;       /* the CharacterSounds it has voices for, a bit each (the others are its base's, or its own) */
};

extern const struct N64CharacterAsset gN64CharacterAssets[];
extern const u32 gN64CharacterAssetCount;
extern void *const gN64CharacterImports[];
extern const u8 gN64VoiceIds[];   /* each CharacterSound's sound id on the voices' channel */
extern const u16 gN64VoiceScript; /* the voices' channel's script, its offset in the sound player sequence; 0: none */
/* The persistent sequence memory the voices' channel adds to the sound player's (src/audio/heap.c): its script's
 * bytes, aligned (n64/tools/characters.py checks they fit). */
#define N64_VOICE_SCRIPT_ROOM 0x40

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
/* On the sound thread, as a voice on the voices' channel starts (src/audio/external.c): the voices of the character
 * whose Mario the sound is at (its position), or NULL. */
const struct N64VoiceBank *n64_character_voice(const f32 *pos);
/* Whether a voice of the character's sounds (a note plays one of its samples). */
bool n64_character_voice_sounding(u8 character);
/* Whether p is in the character pool (a loaded character's voices' instruments, src/audio/seqplayer.c). */
bool n64_character_memory(const void *p);

#endif
