/* The console's save: the cartridge's 32 KB of SRAM (which the ROM's header asks for, n64/asm/rom_header.s), in blocks
 * of 8 bytes as the 16 kbit EEPROM before it had them: vanilla's save from block 0 (src/game/save_file.c), the
 * console's settings from 64 (n64/src/settings.c), the mods' storage from 72 (n64/src/mods.c). Read and written a word
 * at a time through the PI (this libultra has no DMA for it: its PI manager's reaches the ROM only, and a DMA past it
 * would tell the manager its own was done), holding the PI's access as the manager's DMAs do. A write takes
 * microseconds, not the EEPROM's 12 ms a block, so it's done as it's asked; a SummerCart64 saves the SRAM to its SD
 * card a second after the last. While a ROM hack's on, the save in use isn't vanilla's: the hack's own, in the mods' (n64/src/hack_save.c). */
#include <ultra64.h>
#include <stdbool.h>
#include <string.h>
#include "PR/rcp.h"
#include "macros.h"
#include "hack_save.h"

#define SAVE_BYTES 0x8000
u32 gN64SaveOf;
u16 gN64SaveAt;

void __osPiGetAccess(void); /* n64/lib/src/__osPiCreateAccessQueue.c */
void __osPiRelAccess(void);
s32 osEPiRawReadIo(OSPiHandle *pihandle, u32 devAddr, u32 *data); /* n64/lib/src (not in this libultra's headers) */
s32 osEPiRawWriteIo(OSPiHandle *pihandle, u32 devAddr, u32 data);

/* domain 2, at commercial games' SRAM timings (nothing else of the game's is on it) */
static OSPiHandle sSram = { .type = DEVICE_TYPE_SRAM, .latency = 0x05, .pulse = 0x0C, .pageSize = 0x0D,
                            .relDuration = 0x02, .domain = 1 /* PI_DOMAIN2 */, .baseAddress = PHYS_TO_K1(0x08000000) };

static void get_access(void) {
    static bool sTimed;
    __osPiGetAccess();
    if (!sTimed) {
        while (IO_READ(PI_STATUS_REG) & (PI_STATUS_DMA_BUSY | PI_STATUS_IO_BUSY)) {}
        IO_WRITE(PI_BSD_DOM2_LAT_REG, sSram.latency);
        IO_WRITE(PI_BSD_DOM2_PWD_REG, sSram.pulse);
        IO_WRITE(PI_BSD_DOM2_PGS_REG, sSram.pageSize);
        IO_WRITE(PI_BSD_DOM2_RLS_REG, sSram.relDuration);
        sTimed = TRUE;
    }
}

/* whole words (blocks); -1 past the SRAM */
s32 n64_save_read(u16 block, void *buffer, u32 bytes) {
    if (block * 8 + bytes > SAVE_BYTES) { return -1; }
    get_access();
    for (u32 i = 0; i < bytes; i += 4) {
        u32 word;
        osEPiRawReadIo(&sSram, block * 8 + i, &word);
        memcpy((u8 *) buffer + i, &word, 4);
    }
    __osPiRelAccess();
    return 0;
}

void n64_save_write(u16 block, const void *buffer, u32 bytes) {
    if (block * 8 + bytes > SAVE_BYTES) { return; }
    get_access();
    for (u32 i = 0; i < bytes; i += 4) {
        u32 word;
        memcpy(&word, (const u8 *) buffer + i, 4);
        osEPiRawWriteIo(&sSram, block * 8 + i, word);
    }
    __osPiRelAccess();
}

/* Whether the cartridge keeps what's written there: SRAM, as the header asks (not a flashcart told another save type).
 * Its last block written another way and then back. */
bool n64_save_probe(void) {
    u32 was[2], other[2], now[2];
    n64_save_read(SAVE_BYTES / 8 - 1, was, sizeof(was));
    other[0] = ~was[0];
    other[1] = was[1] ^ 0x5A5A5A5A;
    n64_save_write(SAVE_BYTES / 8 - 1, other, sizeof(other));
    n64_save_read(SAVE_BYTES / 8 - 1, now, sizeof(now));
    n64_save_write(SAVE_BYTES / 8 - 1, was, sizeof(was));
    return memcmp(now, other, sizeof(now)) == 0;
}
