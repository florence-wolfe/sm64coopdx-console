/* The link on a SummerCart64: USB to the computer (SummerCart64 docs 01_memory_map.md, 02_n64_commands.md; as
 * sm64-splitscreen-online's src/link_sc64.c at first).
 *
 * To the computer, each frame's datagrams (link_flush, at the network update's end, n64/src/net.c) go out in one USB packet of
 * type 'N', from the cartridge's 8 KiB buffer that the console reaches over the PI, by the cartridge's own commands (USB_WRITE),
 * each datagram as the app takes them apart (netplay/app/src/link.rs): its length (2 bytes), its peer (n64/src/link.h), its bytes.
 *
 * From it, the app writes the datagrams in the cartridge's memory itself (INBOX, netplay/app/src/sc64.rs), a ring with the count of
 * the bytes ever written before it, and the console copies what's new there once a frame, one DMA. As USB packets, which the
 * console asks the cartridge for, three commands of some 300 us each, a host with two others in the game had four a frame: 40 naps
 * and wakes, 4-5 ms of its game's 33. What hasn't been read by the time the ring comes round is lost (2 seconds of five players'),
 * as UDP's datagrams can be, and coopdx's network sends again what must arrive.
 *
 * A thread of the link's own does both, awake twice a frame and never waiting for a command: once the frame's are to go out, and
 * shortly before the game reads again. The PI is shared with the game's DMAs (the audio streams from ROM), so each register access
 * waits for it to be idle, with interrupts off so that no thread starts a DMA in between, and the packets are copied with a DMA each
 * (buffer_dma), through libultra's PI manager, which queues it behind the audio's. */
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
#define SCR_BUSY (1u << 31)
#define SCR_ERROR (1u << 30)
#define SC64_ID 0x53437632 /* "SCv2" */
#define SC64_UNLOCK_1 0x5F554E4C
#define SC64_UNLOCK_2 0x4F434B5F

#define CMD_USB_WRITE 'M'
#define CMD_USB_WRITE_STATUS 'U'
#define USB_BUSY (1u << 31)
#define USB_TYPE 'N' /* our packets' USB data type */

#define TX_BUFFER 0x1FFE1000 /* the second half of the cartridge's buffer, as the PI addresses it */
#define PACKET_MAX 0x1000    /* bytes in a packet to the computer */
/* The computer's datagrams (netplay/app/src/sc64.rs's INBOX_AT): INBOX_MAGIC, the bytes ever written to the ring, the ring. */
#define INBOX 0x13BC0000
#define INBOX_MAGIC 0x494E4258 /* "INBX" */
#define INBOX_RING (INBOX + 0x40)
#define INBOX_SIZE 0x20000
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
 * the cartridge's commands and in copying to its buffer and from its memory; the commands (and the ones that
 * failed or didn't finish), the datagrams, and the USB packets out and the copies in. */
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

/* Whether the cartridge is done with the command started last, napping until it is; it's started and left otherwise. */
static bool command_done(void) {
    u32 begin = osGetCount();
    u32 scr;
    while (((scr = pi_read32(SC64_SCR)) & SCR_BUSY) && osGetCount() - begin < COMMAND_TIMEOUT) { nap(NAP); }
    sCommandCycles += osGetCount() - begin;
    bool done = !(scr & (SCR_BUSY | SCR_ERROR));
    if (!done) { sFailed++; }
    return done;
}

static void command_start(u32 id, u32 arg0, u32 arg1) {
    command_done();
    u32 begin = osGetCount();
    sCommands++;
    pi_write32(SC64_DATA0, arg0);
    pi_write32(SC64_DATA1, arg1);
    pi_write32(SC64_SCR, id);
    sCommandCycles += osGetCount() - begin;
}

static bool sPresent;

/* Packets to the computer in slots, whose state says whose they are: the game's thread fills them (link_send), the link's
 * (link_thread) sends them. The link's thread is above the game's (else it got too little of the CPU to keep up): what either changes
 * of the slot being filled, it changes with interrupts off. 16-byte aligned, as DMAs and the cache's lines need. */
#define SLOTS 4
enum SlotState { SLOT_FREE, SLOT_FILLING, SLOT_READY };
struct Slot {
    u32 data[PACKET_MAX / 4];
    u32 length;
    volatile u32 state;
} __attribute__((aligned(16)));
static struct Slot sTx[SLOTS];
static volatile u32 sTxFill; /* the outgoing slot the game fills */
static u32 sTxSend;          /* the link thread's next to send */

/* The computer's datagrams as in its ring, the last of them: INBOX_SIZE is a multiple of its size, so both go round together. The
 * bytes ever fetched there (the link's thread's) and read (the game's), as the computer counts them. Only DMAs write it. */
#define RX_SIZE 0x4000
static u8 sRx[RX_SIZE] __attribute__((aligned(16)));
static volatile u32 sFetched, sRead;
static bool sInbox; /* the computer's ring is there */

static OSMesgQueue sDmaQueue, sWakeQueue;
static OSMesg sDmaMesg, sWakeMesgs[4];
static OSTimer sFetchTimer;
/* What wakes the link's thread: the frame's datagrams to send (link_flush), and the timer it sets then, for FETCH_EARLY before the
 * game is to read again (what comes later it reads a frame on). */
#define WAKE_FETCH ((OSMesg) 0)
#define WAKE_FLUSH ((OSMesg) 1)
#define FETCH_EARLY (46875 * 3)
static u32 sUpdateBegan; /* the game's last reading */
static bool sFlushed = true;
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

/* Sends the ready packets, each once the last has gone, which is asked before the game reads again (sAsked) and known by the next.
 * One the computer hasn't taken in 50 ms it isn't reading (no app has the cartridge open): asking on at every wake was 2000 commands
 * and 4000 naps a second for as long as nobody read, and the game's own work took twice as long meanwhile. From then (sTxStuck) the
 * thread asks once a frame, until the packet has gone. */
static bool sTxStuck, sGoing, sAsked; /* the last isn't known to have gone; it's been asked about */

static void ask_gone(void) {
    if (sGoing && !sAsked) {
        command_start(CMD_USB_WRITE_STATUS, 0, 0);
        sAsked = true;
    }
}

static bool last_gone(void) {
    ask_gone();
    if (sAsked) {
        sAsked = false;
        sGoing = !command_done() || (pi_read32(SC64_DATA0) & USB_BUSY);
    }
    return !sGoing;
}

static void send_ready(void) {
    while (sTx[sTxSend].state == SLOT_READY) {
        struct Slot *slot = &sTx[sTxSend];
        u32 start = osGetCount();
        while (!last_gone()) {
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
        command_start(CMD_USB_WRITE, TX_BUFFER, (USB_TYPE << 24) | slot->length);
        sGoing = true;
        sPacketsOut++;
        slot->state = SLOT_FREE;
        sTxSend = (sTxSend + 1) % SLOTS;
    }
}

/* The bytes the computer has ever written: read until it's the same twice, as the PI has it in two halves, and the computer may
 * write it between them. */
static u32 inbox_written(void) {
    u32 one, two = pi_read32(UNCACHED(INBOX + 4));
    do {
        one = two;
        two = pi_read32(UNCACHED(INBOX + 4));
    } while (one != two);
    return two & ~15;
}

/* What the computer has written since, as much as there's room for. */
static void fetch(void) {
    if (!sInbox) { /* (no app has been there since the cartridge was switched on: the first starts the ring) */
        if (pi_read32(UNCACHED(INBOX)) != INBOX_MAGIC) { return; }
        sInbox = true;
    }
    u32 written = inbox_written();
    if (written - sFetched > INBOX_SIZE - PACKET_MAX) { /* come round before it was read */
        if (sRead != sFetched) { return; }
        printf("link: %u bytes from the computer lost\n", written - sFetched);
        sRead = sFetched = written;
    }
    while (sFetched != written) {
        u32 at = sFetched % RX_SIZE;
        u32 length = MIN(written - sFetched, MIN(RX_SIZE - at, RX_SIZE - (sFetched - sRead)));
        if (length == 0) { return; }
        u32 begin = osGetCount();
        buffer_dma(OS_READ, INBOX_RING + sFetched % INBOX_SIZE, sRx + at, length);
        sCopyCycles += osGetCount() - begin;
        sFetched += length;
        sPacketsIn++;
    }
}

static void link_thread(UNUSED void *arg) {
    bool fetching = false; /* sFetchTimer's set */
    while (TRUE) {
        OSMesg why;
        osRecvMesg(&sWakeQueue, &why, OS_MESG_BLOCK);
        u32 begin = osGetCount();
        if (why == WAKE_FLUSH) {
            extern u32 gN64FramePeriod; /* n64/src/frame.c */
            s32 until = gN64FramePeriod - (begin - sUpdateBegan) - FETCH_EARLY;
            bool late = fetching; /* the frame was shorter than the one before: the game read before the timer was up */
            if (!late) { osSetTimer(&sFetchTimer, MIN(MAX(until, 46875), 46875 * 40), 0, &sWakeQueue, WAKE_FETCH); } /* (1 ms to 40: not a level's load) */
            fetching = true;
            take_filling();
            send_ready();
            if (late) { fetch(); }
        } else {
            fetching = false;
            fetch();
            ask_gone();
        }
        sThreadCycles += osGetCount() - begin;
    }
}

/* How the PI reads the cartridge: a ROM's header has it as any cartridge could take it, and so slow. The SummerCart64 has the next 8 bytes read ahead,
 * so it takes the shorter pulses that libcart has for it: 256 ns for 2 bytes, not 368 (a page of the code's comes in 0.64 ms, not 0.88). How long an
 * address waits for its first bytes stays as it was: the cartridge's memory may have the computer's to take then. */
#define PI_DOMAIN1_PULSE (*(volatile u32 *) 0xA4600018)
#define PI_DOMAIN1_RELEASE (*(volatile u32 *) 0xA4600020)
static void read_faster(void) {
    OSIntMask mask = pi_take();
    PI_DOMAIN1_PULSE = 0x0C;
    PI_DOMAIN1_RELEASE = 2;
    __osRestoreInt(mask);
}

/* The cartridge's registers are locked at power-on and reset. What the computer wrote before, an earlier game's, isn't this one's. */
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
    read_faster();
    sInbox = pi_read32(UNCACHED(INBOX)) == INBOX_MAGIC;
    if (sInbox) { sRead = sFetched = inbox_written(); }
    osCreateMesgQueue(&sDmaQueue, &sDmaMesg, 1);
    osCreateMesgQueue(&sWakeQueue, sWakeMesgs, ARRAY_COUNT(sWakeMesgs));
    osCreateThread(&sThread, 7, link_thread, NULL, sStack + ARRAY_COUNT(sStack), 15); /* the game's 10, the sound's 20 */
    osStartThread(&sThread);
}

bool link_send_two(u8 peer, const u8 *first, u16 firstLength, const u8 *data, u16 length) {
    u16 whole = firstLength + length;
    if (!sPresent || FRAME + whole > PACKET_MAX) { return false; }
    u32 begin = osGetCount();
    OSIntMask mask = __osDisableInt();
    struct Slot *slot = &sTx[sTxFill];
    if (slot->state == SLOT_FILLING && slot->length + FRAME + whole > PACKET_MAX) { /* full: on to the next */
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
    out[0] = whole >> 8;
    out[1] = whole;
    out[2] = peer;
    memcpy(out + FRAME, first, firstLength);
    memcpy(out + FRAME + firstLength, data, length);
    slot->length += FRAME + whole;
    __osRestoreInt(mask);
    sSent++;
    sSendCycles += osGetCount() - begin;
    return true;
}

bool link_send(u8 peer, const u8 *data, u16 length) {
    return link_send_two(peer, NULL, 0, data, length);
}

void link_flush(void) {
    if (!sPresent) { return; }
    sFlushed = true;
    osSendMesg(&sWakeQueue, WAKE_FLUSH, OS_MESG_NOBLOCK);
}

u16 link_recv(u8 *peer, u8 *data, u16 max) {
    if (!sPresent) { return 0; }
    u32 begin = osGetCount();
    if (sFlushed) { /* a frame's first */
        sFlushed = false;
        sUpdateBegan = begin;
    }
    while (sRead != sFetched) {
        u32 at = sRead % RX_SIZE; /* whole 8 bytes: its length and peer don't go round the end */
        u16 length = sRx[at] << 8 | sRx[at + 1];
        if (length == 0) { /* what fills a writing's last line */
            sRead += 8;
            continue;
        }
        u32 whole = (FRAME + length + 7) & ~7;
        if (whole > sFetched - sRead) { /* (the rest not fetched yet, for want of room: the app writes whole ones) */
            if (whole <= RX_SIZE) { break; }
            printf("link: a datagram of %u bytes?\n", length);
            sRead = sFetched;
            break;
        }
        *peer = sRx[at + 2];
        u32 size = length < max ? length : max, first = MIN(size, RX_SIZE - (at + FRAME));
        memcpy(data, sRx + at + FRAME, first);
        memcpy(data + first, sRx, size - first);
        sRead += whole;
        sReceived++;
        sRecvCycles += osGetCount() - begin;
        return length;
    }
    sRecvCycles += osGetCount() - begin;
    return 0;
}
