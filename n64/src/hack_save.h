/* A ROM hack's own save, in place of the player's while it's on (n64/src/hack_save.c, which is paged: called long). */
#pragma once
#include <ultra64.h>
#include "types.h"

struct Packet;
struct laot_Mod;
#define HACK_SAVE_CALL __attribute__((long_call))

/* Whose the save in use is (n64/src/save.c): 0, the player's own, or as a guest its host's; else a hack's, a hash of its folder's name, the same on every
 * console. And its first block in the cartridge's save. */
extern u32 gN64SaveOf;
extern u16 gN64SaveAt;

HACK_SAVE_CALL void n64_hack_save_use(const struct laot_Mod *hack); /* NULL: none's */
HACK_SAVE_CALL void n64_hack_save_tell(struct Packet *p);
HACK_SAVE_CALL void n64_hack_save_next(struct Packet *p);
HACK_SAVE_CALL void n64_hack_save_add(u32 of, s32 file, u8 slot, s32 course, u8 stars, u32 flags);
