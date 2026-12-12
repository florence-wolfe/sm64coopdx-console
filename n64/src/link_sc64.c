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
 * The cartridge's commands take some 300 us each on a console, a few for each packet, which took the
 * game 5-8 ms a frame with two others in the game; so a thread of the link's own does them, napping while
 * it waits: once a frame (link_flush, at the network update's end, n64/src/net.c) the frame's datagrams for
 * the computer go out in one packet, and the computer's packets come in as the cartridge flags them
 * (fetch_packets), for the next update. The PI is shared with the game's DMAs (the audio streams from
 * ROM), so each register access waits for it to be idle, with interrupts off so that no thread starts a
 * DMA in between, and the packets are copied to and from the cartridge's buffer with one DMA each
 * (buffer_dma), through libultra's PI manager, which queues it behind the audio's: a word at a time, each
 * waiting for the PI, a few datagrams took 2 ms a frame. */
#include <ultra64.h>
#include <stdio.h>
#include <string.h>
#include "macros.h"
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
#define SC64_IRQ UNCACHED(0x1FFF0014)
#define SCR_BUSY (1u << 31)
#define SCR_ERROR (1u << 30)
#define SCR_USB_PENDING (1u << 25) /* a packet has come from the computer since IRQ_USB_CLEAR */
#define IRQ_USB_CLEAR (1u << 29)
#define SC64_ID 0x53437632 /* "SCv2" */
#define SC64_UNLOCK_1 0x5F554E4C
#define SC64_UNLOCK_2 0x4F434B5F

#define CMD_USB_READ 'm'
#define CMD_USB_WRITE 'M'
#define CMD_USB_READ_STATUS 'u'
#define CMD_USB_WRITE_STATUS 'U'
#define CMD_VERSION_GET 'V'
#define VERSION_USB_PENDING ((2 << 16) | 19) /* the firmware that has SCR_USB_PENDING, 2.19: major, minor */
#define USB_BUSY (1u << 31)
#define USB_TYPE 'N' /* our packets' USB data type */

#define RX_BUFFER 0x1FFE0000 /* the cartridge's buffer, as the PI addresses it */
#define TX_BUFFER 0x1FFE1000
#define PACKET_MAX 0x1000 /* bytes in a packet either way: half the cartridge's buffer */
#define FRAME 3 /* a datagram's length and peer */
/* A command the cartridge hasn't finished in this long has failed. */
#define COMMAND_TIMEOUT (46875000 / 20) /* 50 ms of the CPU's count, 46.875 MHz */

static OSTimer sNapTimer;
static OSMesgQueue sNapQueue;
static OSMesg sNapMesg;

/* A wait (of the CPU's count), the CPU the others' meanwhile: the link's thread waits for the PI (the
 * audio's DMAs) and for the cartridge's commands this way rather than spinning. */
#define NAP (46875 / 10) /* 100 us */
static void nap(u32 count) {
    osSetTimer(&sNapTimer, count, 0, &sNapQueue, NULL);
    osRecvMesg(&sNapQueue, NULL, OS_MESG_BLOCK);
}

/* With interrupts off, once the PI is idle (no thread can start a DMA in between): their mask. */
static OSIntMask pi_take(void) {
    for (;;) {
        while (PI_STATUS & PI_STATUS_BUSY) { nap(NAP); }
        OSIntMask mask = __osDisableInt();
        if (!(PI_STATUS & PI_STATUS_BUSY)) { return mask; }
        __osRestoreInt(mask);
    }
}

static u32 pi_read32(u32 address) {
    OSIntMask mask = pi_take();
    u32 value = *(volatile u32 *) address;
    __osRestoreInt(mask);
    return value;
}

static void pi_write32(u32 address, u32 value) {
    OSIntMask mask = pi_take();
    *(volatile u32 *) address = value;
    while (PI_STATUS & PI_STATUS_BUSY) {}
    __osRestoreInt(mask);
}

/* What the link cost since the last report (link_report): the CPU's cycles in link_send and link_recv, in
 * the cartridge's commands (from the first write to the result) and in copying to and from its buffer; the
 * commands (and the ones that failed or didn't finish), the datagrams and the USB packets each way. */
static u32 sSendCycles, sRecvCycles, sThreadCycles, sCommandCycles, sCopyCycles;
static u32 sCommands, sFailed, sSent, sReceived, sPacketsOut, sPacketsIn;

void link_report(void) {
    printf("link: us/frame: send %u, recv %u; its thread %u, of which commands %u, copies %u; per frame: commands %u.%u (%u failed), "
           "datagrams out %u.%u in %u.%u, packets out %u.%u in %u.%u\n",
           sSendCycles / 60 / 47, sRecvCycles / 60 / 47, sThreadCycles / 60 / 47, sCommandCycles / 60 / 47,
           sCopyCycles / 60 / 47,
           sCommands / 60, sCommands % 60 / 6, sFailed, sSent / 60, sSent % 60 / 6, sReceived / 60, sReceived % 60 / 6,
           sPacketsOut / 60, sPacketsOut % 60 / 6, sPacketsIn / 60, sPacketsIn % 60 / 6);
    sSendCycles = sRecvCycles = sThreadCycles = sCommandCycles = sCopyCycles = 0;
    sCommands = sFailed = sSent = sReceived = sPacketsOut = sPacketsIn = 0;
}

/* Runs a cartridge command and returns its two results; false if it failed or didn't finish. */
static bool command(u32 id, u32 arg0, u32 arg1, u32 result[2]) {
    u32 begin = osGetCount();
    sCommands++;
    pi_write32(SC64_DATA0, arg0);
    pi_write32(SC64_DATA1, arg1);
    pi_write32(SC64_SCR, id);
    u32 start = osGetCount();
    u32 scr;
    /* its first look after 300 us, a command's time: looking from the start was 8 more naps a frame, and
     * 0.3 to 0.7 ms a frame of the game's own work */
    nap(NAP * 3);
    while ((scr = pi_read32(SC64_SCR)) & SCR_BUSY) {
        if (osGetCount() - start > COMMAND_TIMEOUT) { sFailed++; return false; }
        nap(NAP);
    }
    if (scr & SCR_ERROR) { sFailed++; return false; }
    result[0] = pi_read32(SC64_DATA0);
    result[1] = pi_read32(SC64_DATA1);
    sCommandCycles += osGetCount() - begin;
    return true;
}

static bool sPresent;

/* Packets each way in slots, whose state says whose they are. The game's thread fills outgoing ones
 * (link_send) and empties incoming ones (link_recv); the link's (link_thread) sends and fetches them. The
 * link's thread is above the game's (else it got too little of the CPU to keep up), and naps through its
 * waits: what either changes of the slot being filled, it changes with interrupts off. An incoming slot is
 * the game's while it's ready, the link's while it's free. 16-byte aligned, as DMAs and the cache's lines
 * need. */
#define SLOTS 4
enum SlotState { SLOT_FREE, SLOT_FILLING, SLOT_READY };
struct Slot {
    u32 data[PACKET_MAX / 4];
    u32 length;
    volatile u32 state;
} __attribute__((aligned(16)));
static struct Slot sTx[SLOTS], sRx[SLOTS];
static volatile u32 sTxFill; /* the outgoing slot the game fills */
static u32 sTxSend;          /* the link thread's next to send */
static u32 sRxFetch;         /* the link thread's next to fetch into */
static u32 sRxTake, sRxAt;   /* the incoming slot the game takes apart, and where */

static OSMesgQueue sDmaQueue, sWakeQueue;
static OSMesg sDmaMesg, sWakeMesgs[4];
static OSTimer sTickTimer;
/* What wakes the link's thread: the frame's datagrams to send (link_flush), or a tick (TICK, 4 ms). */
#define WAKE_TICK ((OSMesg) 0)
#define WAKE_FLUSH ((OSMesg) 1)
#define TICK (46875 * 4)
static OSIoMesg sDmaIo;
static OSThread sThread;
static u64 sStack[0x1000 / sizeof(u64)];

/* Copies between the cartridge's buffer (its PI address) and RDRAM with one DMA, in whole 8 bytes. */
static void buffer_dma(s32 direction, u32 address, void *data, u32 length) {
    length = (length + 7) & ~7;
    if (direction == OS_WRITE) {
        osWritebackDCache(data, length);
    } else {
        osInvalDCache(data, length);
    }
    osPiStartDma(&sDmaIo, OS_MESG_PRI_NORMAL, direction, address - 0x10000000, data, length, &sDmaQueue); /* osRomBase's */
    osRecvMesg(&sDmaQueue, NULL, OS_MESG_BLOCK);
}

/* The slot being filled, with what the game has sent, is the link's to send. */
static void take_filling(void) {
    OSIntMask mask = __osDisableInt();
    struct Slot *slot = &sTx[sTxFill];
    if (slot->state == SLOT_FILLING) {
        slot->state = SLOT_READY;
        sTxFill = (sTxFill + 1) % SLOTS;
    }
    __osRestoreInt(mask);
}

/* Sends the ready packets, each once the last has gone. One the computer hasn't taken in 50 ms it isn't
 * reading (no app has the cartridge open): asking on at every wake was 2000 commands and 4000 naps a second
 * for as long as nobody read, and the game's own work took twice as long meanwhile. From then (sTxStuck) the
 * thread asks once a frame, until the packet has gone. */
static bool sTxStuck;

static void send_ready(bool flush) {
    u32 status[2];
    if (sTxStuck && !flush) { return; }
    while (sTx[sTxSend].state == SLOT_READY) {
        struct Slot *slot = &sTx[sTxSend];
        u32 start = osGetCount();
        for (;;) {
            if (!command(CMD_USB_WRITE_STATUS, 0, 0, status)) { return; }
            if (!(status[0] & USB_BUSY)) { break; }
            if (sTxStuck || osGetCount() - start > COMMAND_TIMEOUT) {
                sTxStuck = true;
                return;
            }
            nap(NAP);
        }
        sTxStuck = false;
        u32 begin = osGetCount();
        buffer_dma(OS_WRITE, TX_BUFFER, slot->data, slot->length);
        sCopyCycles += osGetCount() - begin;
        if (!command(CMD_USB_WRITE, TX_BUFFER, (USB_TYPE << 24) | slot->length, status)) { return; }
        sPacketsOut++;
        slot->state = SLOT_FREE;
        sTxSend = (sTxSend + 1) % SLOTS;
    }
}

/* Whether the cartridge may have a packet from the computer. It says when one has come (SCR_USB_PENDING,
 * which it sets as it takes a packet's header from the computer, and it takes the next one's only once the
 * console has read the last), so its commands, each a few naps, are for when there's one: asking at every
 * wake was two thirds of the link's commands, 16 naps a frame, and took the game's own work 1.8 ms a frame
 * (0.4 of it the link's thread's). Firmware before 2.19 doesn't say (sRxFlags, link_init): every wake asks
 * it. */
static bool sRxWaiting = true;
static bool sRxFlags;

/* Fetches the computer's waiting packets into the free slots. */
static void fetch_packets(void) {
    u32 status[2];
    while (sRx[sRxFetch].state == SLOT_FREE) {
        struct Slot *slot = &sRx[sRxFetch];
        if (pi_read32(SC64_SCR) & SCR_USB_PENDING) {
            pi_write32(SC64_IRQ, IRQ_USB_CLEAR); /* before asking: a packet that comes after sets it again */
            sRxWaiting = true;
        }
        if (!sRxWaiting && sRxFlags) { return; }
        if (!command(CMD_USB_READ_STATUS, 0, 0, status)) { return; }
        if (status[1] == 0) {
            sRxWaiting = false;
            return;
        }
        u32 type = status[0] & 0xFF;
        u32 waiting = status[1] & 0xFFFFFF;
        u32 length = waiting > PACKET_MAX ? PACKET_MAX : waiting; /* the computer never sends that much */
        if (!command(CMD_USB_READ, RX_BUFFER, length, status)) { return; }
        u32 start = osGetCount();
        for (;;) {
            if (!command(CMD_USB_READ_STATUS, 0, 0, status) || osGetCount() - start > COMMAND_TIMEOUT) { return; }
            if (!(status[0] & USB_BUSY)) { break; }
            nap(NAP);
        }
        sRxWaiting = length < waiting; /* the rest of it: the next packet is flagged */
        if (type != USB_TYPE) {
            printf("link: unexpected USB packet type %u, length %u\n", type, length);
            continue;
        }
        u32 begin = osGetCount();
        buffer_dma(OS_READ, RX_BUFFER, slot->data, length);
        sCopyCycles += osGetCount() - begin;
        slot->length = length;
        slot->state = SLOT_READY;
        sRxFetch = (sRxFetch + 1) % SLOTS;
        sPacketsIn++;
    }
}

/* Sends the frame's datagrams when link_flush wakes it, once a frame, and fetches the computer's packets
 * every tick too: the cartridge holds one at a time from the computer and takes nothing more from it until
 * it's read, so a fetch once a frame left a second guest's packets waiting, and the app's writes with them. */
static void link_thread(UNUSED void *arg) {
    while (TRUE) {
        OSMesg why;
        osRecvMesg(&sWakeQueue, &why, OS_MESG_BLOCK);
        u32 begin = osGetCount();
        if (why == WAKE_FLUSH) { take_filling(); }
        send_ready(why == WAKE_FLUSH);
        fetch_packets();
        sThreadCycles += osGetCount() - begin;
    }
}

/* The cartridge's registers are locked at power-on and reset. */
void link_init(void) {
    osCreateMesgQueue(&sNapQueue, &sNapMesg, 1);
    pi_write32(SC64_KEY, 0);
    pi_write32(SC64_KEY, SC64_UNLOCK_1);
    pi_write32(SC64_KEY, SC64_UNLOCK_2);
    u32 id = pi_read32(SC64_IDENTIFIER);
    sPresent = id == SC64_ID;
    if (!sPresent) {
        printf("link: no SummerCart64 (identifier %x)\n", id);
        return;
    }
    u32 version[2];
    sRxFlags = command(CMD_VERSION_GET, 0, 0, version) && version[0] >= VERSION_USB_PENDING;
    if (!sRxFlags) { printf("link: the SummerCart64's firmware is older than 2.19: asking it for packets at every wake\n"); }
    osCreateMesgQueue(&sDmaQueue, &sDmaMesg, 1);
    osCreateMesgQueue(&sWakeQueue, sWakeMesgs, ARRAY_COUNT(sWakeMesgs));
    osSetTimer(&sTickTimer, TICK, TICK, &sWakeQueue, WAKE_TICK);
    osCreateThread(&sThread, 7, link_thread, NULL, sStack + ARRAY_COUNT(sStack), 15); /* the game's 10, the sound's 20 */
    osStartThread(&sThread);
}

bool link_send(u8 peer, const u8 *data, u16 length) {
    if (!sPresent || FRAME + length > PACKET_MAX) { return false; }
    u32 begin = osGetCount();
    OSIntMask mask = __osDisableInt();
    struct Slot *slot = &sTx[sTxFill];
    if (slot->state == SLOT_FILLING && slot->length + FRAME + length > PACKET_MAX) { /* full: on to the next */
        slot->state = SLOT_READY;
        sTxFill = (sTxFill + 1) % SLOTS;
        slot = &sTx[sTxFill];
    }
    if (slot->state == SLOT_FREE) {
        slot->length = 0;
        slot->state = SLOT_FILLING;
    }
    if (slot->state != SLOT_FILLING) { /* every slot waiting to go out */
        __osRestoreInt(mask);
        sSendCycles += osGetCount() - begin;
        return false;
    }
    u8 *out = (u8 *) slot->data + slot->length;
    out[0] = length >> 8;
    out[1] = length;
    out[2] = peer;
    memcpy(out + FRAME, data, length);
    slot->length += FRAME + length;
    __osRestoreInt(mask);
    sSent++;
    sSendCycles += osGetCount() - begin;
    return true;
}

void link_flush(void) {
    if (sPresent) { osSendMesg(&sWakeQueue, WAKE_FLUSH, OS_MESG_NOBLOCK); }
}

u16 link_recv(u8 *peer, u8 *data, u16 max) {
    if (!sPresent) { return 0; }
    u32 begin = osGetCount();
    for (;;) {
        struct Slot *slot = &sRx[sRxTake];
        if (slot->state != SLOT_READY) {
            sRecvCycles += osGetCount() - begin;
            return 0;
        }
        u8 *in = (u8 *) slot->data + sRxAt;
        u32 left = slot->length - sRxAt;
        u16 length = left < FRAME ? 0 : in[0] << 8 | in[1];
        if (left < FRAME || left < FRAME + length) { /* the packet's done (the app sends whole datagrams) */
            sRxAt = 0;
            slot->state = SLOT_FREE;
            sRxTake = (sRxTake + 1) % SLOTS;
            continue;
        }
        sRxAt += FRAME + length;
        if (length == 0) { continue; } /* a length of 0 is no datagram to the caller */
        *peer = in[2];
        memcpy(data, in + FRAME, length < max ? length : max);
        sReceived++;
        sRecvCycles += osGetCount() - begin;
        return length;
    }
}
