/* A test build's restart, asked for by the computer: `sc64deployer upload --reboot` has the running game halt, puts the next
 * ROM in the cartridge and has the game start it (the SummerCart64's docs, 01_memory_map.md, AUX), so a console does test
 * after test with nobody at its reset button. From the faults' thread (n64/src/n64_main.c), so a stopped or hung game does too. */
#include <ultra64.h>
#include "types.h"
#ifdef N64_AUTOPLAY

OSIntMask __osDisableInt(void);
void __osRestoreInt(OSIntMask mask);

#define REG(address) (*(volatile u32 *) (0xA0000000 | (address)))
#define SP_DMEM(at) REG(0x04000000 + (at))
#define SP_STATUS REG(0x04040010)
#define SP_DMA_BUSY REG(0x04040018)
#define DPC_STATUS REG(0x0410000C)
#define MI_MODE REG(0x04300000)
#define MI_INTR_MASK REG(0x0430000C)
#define VI_INTR REG(0x0440000C)
#define VI_CURRENT REG(0x04400010)
#define VI_H_START REG(0x04400024)
#define AI_DRAM_ADDR REG(0x04500000)
#define AI_LEN REG(0x04500004)
#define AI_STATUS REG(0x0450000C)
#define PI_STATUS REG(0x04600010)
#define PI_DOMAIN1(at) REG(0x04600014 + (at)) /* its latency, pulse, page and release */
#define SI_STATUS REG(0x04800018)

#define SC64_SCR 0x1FFF0000
#define SC64_IDENTIFIER 0x1FFF000C
#define SC64_IRQ 0x1FFF0014
#define SC64_AUX 0x1FFF0018
#define SC64_ID 0x53437632 /* "SCv2" */
#define SCR_AUX_PENDING (1u << 23)
#define IRQ_AUX_CLEAR (1u << 28)
#define AUX_HALT 0xFF000001
#define AUX_REBOOT 0xFF000002

static u32 cart_read(u32 address) {
    while (PI_STATUS & 3) {}
    return REG(address);
}

static void cart_write(u32 address, u32 value) {
    while (PI_STATUS & 3) {}
    REG(address) = value;
    while (PI_STATUS & 3) {}
}

/* Whether a register's bits came to be clear, in a tenth of a second at most: a stopped game's RDP may never be done. */
static void wait_clear(volatile u32 *reg, u32 bits) {
    u32 start = osGetCount();
    while ((*reg & bits) && osGetCount() - start < 4687500) {}
}

/* As the console's own boot ROM starts a cartridge: the RCP stopped, the ROM's boot code (IPL3) in the RSP's memory, the
 * registers as it looks for them, and nothing of the last game's in the caches, which would be written over the next. */
static void restart(void) {
    SP_STATUS = 0xAAAAAE; /* halted, its signals and interrupt cleared */
    wait_clear(&SP_DMA_BUSY, 1);
    wait_clear(&DPC_STATUS, 0x160); /* its DMA, commands and pipeline */
    DPC_STATUS = 0x15; /* reading from RDRAM, neither frozen nor flushing */
    wait_clear(&VI_CURRENT, 0x3FE);
    VI_INTR = 0x3FF;
    VI_H_START = 0;
    VI_CURRENT = 0;
    AI_DRAM_ADDR = 0;
    AI_LEN = 0;
    AI_STATUS = 0;
    MI_INTR_MASK = 0x555;
    MI_MODE = 0x800;
    SI_STATUS = 0;
    for (u32 at = 0; at < 0x1000; at += 4) { SP_DMEM(at) = cart_read(0x10000000 + at); }
    /* how the PI reads the cartridge, by the ROM's header, as the PIF's own program sets it: not as the last game had it */
    u32 timing = SP_DMEM(0);
    PI_DOMAIN1(0x0) = timing & 0xFF;
    PI_DOMAIN1(0x4) = timing >> 8 & 0xFF;
    PI_DOMAIN1(0x8) = timing >> 16 & 0xF;
    PI_DOMAIN1(0xC) = timing >> 20 & 3;
    PI_STATUS = 3;
    u32 tv = osTvType;
    osWritebackDCacheAll();
    __asm__ volatile(
        ".set push\n .set noreorder\n .set noat\n"
        "move $20, %0\n"
        "lui $8, 0x3400\n mtc0 $8, $12\n nop\n nop\n nop\n nop\n" /* no interrupts; the FPU's registers in pairs */
        "mtc0 $0, $13\n mtc0 $0, $28\n mtc0 $0, $29\n"
        "lui $8, 0x8000\n addiu $9, $8, 0x2000\n"
        "1: cache 9, 0($8)\n addiu $8, $8, 16\n bne $8, $9, 1b\n nop\n"
        "lui $8, 0x8000\n addiu $9, $8, 0x4000\n"
        "2: cache 8, 0($8)\n addiu $8, $8, 32\n bne $8, $9, 2b\n nop\n"
        "move $19, $0\n move $21, $0\n li $22, 0x3F\n move $23, $0\n" /* s3 to s7: a cartridge, a cold start, a 6102's seed */
        "lui $11, 0xA400\n ori $29, $11, 0x1FF0\n ori $31, $11, 0x1550\n addiu $11, $11, 0x40\n"
        "jr $11\n nop\n"
        ".set pop\n" : : "r"(tv));
    __builtin_unreachable();
}

/* Five times a second: what the computer has asked, answered with the same (the uploader waits half a second for it). */
void n64_restart_poll(void) {
    OSIntMask mask = __osDisableInt();
    bool halted = false;
#ifdef N64_AUTOPLAY_RESTART /* a try of it without the cartridge: once, after this many polls */
    static u32 sPolls;
    if (++sPolls == N64_AUTOPLAY_RESTART) { restart(); }
#endif
    if (cart_read(SC64_IDENTIFIER) == SC64_ID) {
        do {
            if (!(cart_read(SC64_SCR) & SCR_AUX_PENDING)) { continue; }
            cart_write(SC64_IRQ, IRQ_AUX_CLEAR);
            u32 message = cart_read(SC64_AUX);
            cart_write(SC64_AUX, message);
            if (message == AUX_HALT) { halted = true; }
            if (message == AUX_REBOOT) { restart(); }
        } while (halted);
    }
    __osRestoreInt(mask);
}
#endif
