/* The link on a SummerCart64: USB to the computer, through the cartridge's own commands (SummerCart64
 * docs 01_memory_map.md, 02_n64_commands.md; as sm64-splitscreen-online's src/link_sc64.c does). The
 * cartridge has an 8 KiB buffer that the console reaches over the PI: data from the computer is copied
 * into its first half (USB_READ), and data for the computer is sent from its second half (USB_WRITE).
 *
 * Each USB packet, of type 'N', holds whole datagrams as the app frames them (netplay/app/src/link.rs):
 * each its length (2 bytes), its peer (n64/src/link.h) and its bytes. The cartridge drops data from the
 * computer that the console hasn't taken within a second (a level load comes close), and tells only the
 * computer: datagrams are lost as UDP's can be, and coopdx's network sends again what must arrive.
 *
 * Datagrams for the computer wait in a buffer that goes out in one packet when the last has gone; those
 * sent meanwhile go out together. The PI is shared with the game's DMAs (the audio streams from ROM), so
 * each access waits for it to be idle, with interrupts off so that no thread starts a DMA in between.
 * Not tried on a console yet. */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include "link.h"

OSIntMask __osDisableInt(void);
void __osRestoreInt(OSIntMask mask);

#define UNCACHED(pi) (0xA0000000 | (pi))

#define PI_STATUS (*(volatile u32 *) 0xA4600010)
#define PI_STATUS_BUSY 3 /* DMA busy | IO busy */

#define SC64_SCR UNCACHED(0x1FFF0000)
#define SC64_DATA0 UNCACHED(0x1FFF0004)
#define SC64_DATA1 UNCACHED(0x1FFF0008)
#define SC64_IDENTIFIER UNCACHED(0x1FFF000C)
#define SC64_KEY UNCACHED(0x1FFF0010)
#define SCR_BUSY (1u << 31)
#define SCR_ERROR (1u << 30)
#define SC64_ID 0x53437632 /* "SCv2" */
#define SC64_UNLOCK_1 0x5F554E4C
#define SC64_UNLOCK_2 0x4F434B5F

#define CMD_USB_READ 'm'
#define CMD_USB_WRITE 'M'
#define CMD_USB_READ_STATUS 'u'
#define CMD_USB_WRITE_STATUS 'U'
#define USB_BUSY (1u << 31)
#define USB_TYPE 'N' /* our packets' USB data type */

#define RX_BUFFER 0x1FFE0000 /* the cartridge's buffer, as the PI addresses it */
#define TX_BUFFER 0x1FFE1000
#define PACKET_MAX 0x1000 /* bytes in a packet either way: half the cartridge's buffer */
#define FRAME 3 /* a datagram's length and peer */
/* A command the cartridge hasn't finished in this long has failed. */
#define COMMAND_TIMEOUT (46875000 / 20) /* 50 ms of the CPU's count, 46.875 MHz */

static u32 pi_read32(u32 address) {
    OSIntMask mask = __osDisableInt();
    while (PI_STATUS & PI_STATUS_BUSY) {}
    u32 value = *(volatile u32 *) address;
    __osRestoreInt(mask);
    return value;
}

static void pi_write32(u32 address, u32 value) {
    OSIntMask mask = __osDisableInt();
    while (PI_STATUS & PI_STATUS_BUSY) {}
    *(volatile u32 *) address = value;
    while (PI_STATUS & PI_STATUS_BUSY) {}
    __osRestoreInt(mask);
}

/* Runs a cartridge command and returns its two results; false if it failed or didn't finish. */
static bool command(u32 id, u32 arg0, u32 arg1, u32 result[2]) {
    pi_write32(SC64_DATA0, arg0);
    pi_write32(SC64_DATA1, arg1);
    pi_write32(SC64_SCR, id);
    u32 start = osGetCount();
    u32 scr;
    do {
        scr = pi_read32(SC64_SCR);
        if (osGetCount() - start > COMMAND_TIMEOUT) { return false; }
    } while (scr & SCR_BUSY);
    if (scr & SCR_ERROR) { return false; }
    result[0] = pi_read32(SC64_DATA0);
    result[1] = pi_read32(SC64_DATA1);
    return true;
}

static bool sPresent;
static u32 sTx[PACKET_MAX / 4]; /* the datagrams for the computer that haven't gone out */
static u32 sTxLength;
static u32 sRx[PACKET_MAX / 4]; /* the packet from the computer being taken apart */
static u32 sRxLength;
static u32 sRxAt;

/* The cartridge's registers are locked at power-on and reset. */
void link_init(void) {
    pi_write32(SC64_KEY, 0);
    pi_write32(SC64_KEY, SC64_UNLOCK_1);
    pi_write32(SC64_KEY, SC64_UNLOCK_2);
    u32 id = pi_read32(SC64_IDENTIFIER);
    sPresent = id == SC64_ID;
    sTxLength = sRxLength = sRxAt = 0;
    if (!sPresent) { printf("link: no SummerCart64 (identifier %x)\n", id); }
}

/* Sends the waiting datagrams, unless the last packet is still going out. */
static void flush(void) {
    u32 status[2];
    if (sTxLength == 0) { return; }
    if (!command(CMD_USB_WRITE_STATUS, 0, 0, status) || (status[0] & USB_BUSY)) { return; }
    for (u32 i = 0; i < (sTxLength + 3) / 4; i++) {
        pi_write32(UNCACHED(TX_BUFFER) + 4 * i, sTx[i]);
    }
    if (command(CMD_USB_WRITE, TX_BUFFER, (USB_TYPE << 24) | sTxLength, status)) { sTxLength = 0; }
}

bool link_send(u8 peer, const u8 *data, u16 length) {
    if (!sPresent || FRAME + length > PACKET_MAX) { return false; }
    if (sTxLength + FRAME + length > PACKET_MAX) {
        flush();
        if (sTxLength + FRAME + length > PACKET_MAX) { return false; }
    }
    u8 *out = (u8 *) sTx + sTxLength;
    out[0] = length >> 8;
    out[1] = length;
    out[2] = peer;
    memcpy(out + FRAME, data, length);
    sTxLength += FRAME + length;
    flush();
    return true;
}

/* Takes the packet waiting from the computer, if any. */
static void take_packet(void) {
    u32 status[2];
    if (!command(CMD_USB_READ_STATUS, 0, 0, status) || status[1] == 0) { return; }
    u32 type = status[0] & 0xFF;
    u32 length = status[1] & 0xFFFFFF;
    if (length > PACKET_MAX) { length = PACKET_MAX; } /* the computer never sends that much */
    if (!command(CMD_USB_READ, RX_BUFFER, length, status)) { return; }
    u32 start = osGetCount();
    do {
        if (!command(CMD_USB_READ_STATUS, 0, 0, status) || osGetCount() - start > COMMAND_TIMEOUT) { return; }
    } while (status[0] & USB_BUSY);
    if (type != USB_TYPE) {
        printf("link: unexpected USB packet type %u, length %u\n", type, length);
        return;
    }
    for (u32 i = 0; i < (length + 3) / 4; i++) {
        sRx[i] = pi_read32(UNCACHED(RX_BUFFER) + 4 * i);
    }
    sRxLength = length;
    sRxAt = 0;
}

u16 link_recv(u8 *peer, u8 *data, u16 max) {
    if (!sPresent) { return 0; }
    flush(); /* called every frame: what waited for a busy cartridge goes out */
    for (;;) {
        if (sRxAt >= sRxLength) {
            sRxLength = sRxAt = 0;
            take_packet();
            if (sRxLength == 0) { return 0; }
        }
        u8 *in = (u8 *) sRx + sRxAt;
        u32 left = sRxLength - sRxAt;
        u16 length = left < FRAME ? 0 : in[0] << 8 | in[1];
        if (left < FRAME || left < FRAME + length) { /* the app sends whole datagrams */
            sRxAt = sRxLength;
            continue;
        }
        sRxAt += FRAME + length;
        if (length == 0) { continue; } /* a length of 0 is no datagram to the caller */
        *peer = in[2];
        memcpy(data, in + FRAME, length < max ? length : max);
        return length;
    }
}
