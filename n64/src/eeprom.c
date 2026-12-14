/* The console's EEPROM, written a block a frame. A save is its file's two copies and the menu's data, 22
 * blocks of 8 bytes, and libultra's write takes 12 ms a block (osEepromLongWrite): written when saved, a
 * star stopped the host's game for 0.4 s (a player's star, whose save comes to the host, for 0.27 s), and
 * with it all the host passes on to its players; and the racing penguin, whose race follows the clock (the
 * area's timer), made up the time in the frame after. So the game's saves (src/game/save_file.c) and the
 * mods' storage (n64/src/mods.c) go to an image of the chip, and from there to the chip only the blocks that
 * changed, one each frame (src/game/game_init.c's display_and_vsync). A block is read from the chip once.
 * The console's settings (n64/src/settings.c) are written whole when a pause panel closes, as they were. */
#include <ultra64.h>
#include <string.h>
#include "game/main.h"
#include "game/rumble_init.h"

#define KNOWN 1 /* read from the chip, or written here */
#define TO_WRITE 2

static u8 sImage[EEP16K_MAXBLOCKS][EEPROM_BLOCK_SIZE]; /* the chip's blocks, as it has them once those to write are */
static u8 sState[EEP16K_MAXBLOCKS];
static u16 sToWrite; /* how many */

/* whole blocks: the image's, from the chip the first time */
s32 n64_eeprom_read(u16 block, void *buffer, u32 bytes) {
    for (u8 *to = buffer; bytes > 0; block++, to += EEPROM_BLOCK_SIZE, bytes -= EEPROM_BLOCK_SIZE) {
        if (!(sState[block] & KNOWN)) {
            s32 status = osEepromLongRead(&gSIEventMesgQueue, block, sImage[block], EEPROM_BLOCK_SIZE);
            if (status != 0) { return status; }
            sState[block] = KNOWN;
        }
        memcpy(to, sImage[block], EEPROM_BLOCK_SIZE);
    }
    return 0;
}

/* whole blocks: those the chip hasn't as they are, to write */
void n64_eeprom_write(u16 block, const void *buffer, u32 bytes) {
    for (const u8 *from = buffer; bytes > 0; block++, from += EEPROM_BLOCK_SIZE, bytes -= EEPROM_BLOCK_SIZE) {
        if ((sState[block] & KNOWN) && memcmp(sImage[block], from, EEPROM_BLOCK_SIZE) == 0) { continue; }
        memcpy(sImage[block], from, EEPROM_BLOCK_SIZE);
        if (!(sState[block] & TO_WRITE)) { sToWrite++; }
        sState[block] = KNOWN | TO_WRITE;
    }
}

/* Each frame: the first block to write, which the chip is done with by the next frame (libultra's own writes
 * wait 12 ms after each, and before any for the chip to say it's ready). One that fails is tried four times,
 * as vanilla tries a save, and then is the chip's own again. */
void n64_eeprom_update(void) {
    static u8 sFailed;
    if (sToWrite == 0) { return; }
    u16 block = 0;
    while (!(sState[block] & TO_WRITE)) { block++; }
    block_until_rumble_pak_free(); /* the frame's controller read, if it's going on (src/game/game_init.c) */
    s32 status = osEepromWrite(&gSIEventMesgQueue, block, sImage[block]);
    if (status != 0 && ++sFailed < 4) { return; }
    sState[block] = status == 0 ? KNOWN : 0;
    sToWrite--;
    sFailed = 0;
}
