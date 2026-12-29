/* The game's opening scene where a game starts elsewhere than in the castle's grounds, as a mod's Lua may have it (gLevelValues.entryLevel:
 * a ROM hack's hub). Its letter's paper and Peach's picture under it are in the grounds' own data: copies of them stay in the cartridge
 * (n64/sm64.ld), read into the heap while such a level is there. Its Peach, birds and Lakitu are in the actors' segments that the grounds
 * load: a level that hasn't those has no such scene. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "sm64.h"
#include "segment_symbols.h"
#include "pc/rom_assets.h"
#include "characters.h"

#define ALIGN16(val) (((val) + 0xF) & ~0xF)
bool n64_segment_is(s32 segment, const u8 *src); /* n64/src/segments.c */

/* (the names their level's segment has) */
#define castle_grounds_unused_2 n64_letter_unused
#define castle_grounds_seg7_vertex_0700C968 n64_letter_top_vertices
#define castle_grounds_seg7_vertex_0700C9A8 n64_letter_bottom_vertices
#define castle_grounds_seg7_texture_0700C9E8 n64_letter_top
#define castle_grounds_seg7_texture_0700D9E8 n64_letter_bottom
#define castle_grounds_seg7_dl_0700EA58 n64_letter_paper
#define castle_grounds_seg7_us_texture_0700EAE8 n64_letter_stamp
#define castle_grounds_seg7_us_dl_0700F2E8 n64_letter_picture
#include "levels/castle_grounds/areas/1/12/model.inc.c"
#include "levels/castle_grounds/areas/1/13/model.inc.c"
#undef castle_grounds_seg7_dl_0700EA58
#undef castle_grounds_seg7_us_dl_0700F2E8
extern const Gfx castle_grounds_seg7_dl_0700EA58[], castle_grounds_seg7_us_dl_0700F2E8[];

#define PIECE(of) { of, sizeof(of) }
static const struct { const void *from; u32 size; } sPieces[] = { /* what's drawn first, then what has their addresses */
    PIECE(n64_letter_top_vertices), PIECE(n64_letter_bottom_vertices), PIECE(n64_letter_top), PIECE(n64_letter_bottom), PIECE(n64_letter_stamp),
    PIECE(castle_grounds_seg7_dl_0700E9E8), PIECE(castle_grounds_seg7_dl_0700EA20), PIECE(n64_letter_paper), PIECE(n64_letter_picture),
};
#define LISTS 5 /* the first of the lists */
static u8 *sCopies;

static u8 *copy_of(const void *piece) {
    u8 *at = sCopies;
    for (u32 i = 0; i < ARRAY_COUNT(sPieces); i++) {
        if (sPieces[i].from == piece) { return at; }
        at += ALIGN16(sPieces[i].size);
    }
    return NULL;
}

/* One of the letter's two lists, or its copy; NULL: there's no room for them */
const Gfx *n64_letter_list(const Gfx *list) {
    if (n64_segment_is(0x07, _castle_grounds_segment_7SegmentRomStart)) { return list; }
    if (sCopies == NULL) {
        u32 size = 0;
        for (u32 i = 0; i < ARRAY_COUNT(sPieces); i++) { size += ALIGN16(sPieces[i].size); }
        if ((sCopies = malloc(size)) == NULL) { return NULL; }
        for (u32 i = 0; i < ARRAY_COUNT(sPieces); i++) {
            u32 *at = (u32 *) copy_of(sPieces[i].from);
            memcpy(at, sPieces[i].from, sPieces[i].size);
            for (u32 k = 1; i >= LISTS && k < sPieces[i].size / 4; k += 2) { /* each command's second word, if it's one's address */
                u8 *to = copy_of((const void *) at[k]);
                if (to != NULL) { at[k] = (u32) to; }
            }
        }
        osWritebackDCache(sCopies, size);
    }
    return (const Gfx *) copy_of(list == castle_grounds_seg7_dl_0700EA58 ? n64_letter_paper : n64_letter_picture);
}

/* as the level goes (n64/src/levels.c) */
void n64_letter_forget(void) {
    free(sCopies);
    sCopies = NULL;
}

bool n64_intro_there(void) {
    return n64_segment_is(0x05, _group10_mio0SegmentRomStart) && n64_segment_is(0x06, _group15_mio0SegmentRomStart);
}
