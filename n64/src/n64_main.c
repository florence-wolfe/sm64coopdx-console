/* The console's start: what coopdx's PC start (src/pc/pc_main.c) does that the game needs, once the game
 * thread has set itself up (thread5_game_loop). As coopdx's single player does, the console hosts its own
 * game (network_init(NT_SERVER)), until its computer has it join another (n64/src/net.c). */
#include <ultra64.h>
#include <PR/os_pfs.h>
#include <stdio.h>
#include "types.h"
#include "macros.h"
#include "buffers/buffers.h"
#include "pc/configfile.h"
#include "pc/dialog_table.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/sync_object.h"
#include "paging.h"

/* libultra's Rumble Pak functions fill a whole OSPfs (src/game/main.h declares it as an s32). */
OSPfs gRumblePakPfs;

extern s16 gCurrSaveFileNum;

/* A thread that handles the threads libultra stops when they fault: an FPU operation the VR4300 leaves
 * to software (n64/src/fpu.c) it does, and resumes the thread; anything else it reports (on the screen
 * and in the log, n64/src/report.c) and leaves the thread stopped. It's also a watchdog: woken every
 * second, if the game hasn't begun a frame for three, nor one of a mod's scripts (gN64Scripts: a few big
 * mods' take longer to load), it reports where every thread is and what the RSP and RDP are doing, once. */
u32 gN64Scripts;
/* libultra's list of threads: its head is a field of the list's tail (n64/lib/src/libultra_internal.h,
 * AVOID_UB), whose priority is -1. */
extern struct { OSThread *next; OSPri priority; OSThread *queue; OSThread *tlnext; } __osThreadTail_fix;
#define __osActiveQueue __osThreadTail_fix.tlnext
static OSThread sFaultThread;
static u64 sFaultStack[0x800 / sizeof(u64)];
static OSMesgQueue sFaultQueue;
static OSMesg sFaultMesgs[4];
static OSTimer sWatchdogTimer;

#define OS_FLAG_CPU_BREAK 1
#define OS_FLAG_FAULT 2
#define EXC_FPE 15
#define MESG_WATCHDOG 3
#define MESG_RESTART 4 /* a test build's (n64/src/restart.c) */
#define COUNTS_PER_SECOND 46875000 /* the CPU's counter, at half its clock */
/* The RSP's and RDP's status registers (libultra's rcp.h, which coopdx's headers lack). */
#define RCP_REG(addr) (*(volatile u32 *) (0xA0000000 | (addr)))
#define SP_STATUS 0x04040010
#define SP_PC 0x04080000
#define DPC_START 0x04100000
#define DPC_END 0x04100004
#define DPC_CURRENT 0x04100008
#define DPC_STATUS 0x0410000C
int n64_fpu_emulate(OSThread *t); /* n64/src/fpu.c */

void n64_report_begin(void); /* n64/src/report.c */
void n64_report(const char *fmt, ...);
void n64_report_callers(u32 sp);
extern u32 gGlobalTimer;
extern s16 gCurrLevelNum, gCurrAreaIndex;

/* A stopped thread's registers (their low words), at to ra, as libultra saved them. */
static void report_registers(OSThread *t) {
    static const char sNames[29][3] = { "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5",
                                        "t6", "t7", "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "gp",
                                        "sp", "s8", "ra" };
    u64 *regs = &t->context.at;
    for (s32 i = 0; i < 29; i += 4) {
        char line[64];
        s32 length = 0;
        for (s32 j = i; j < i + 4 && j < 29; j++) {
            length += snprintf(line + length, sizeof(line) - length, "%s %08x  ", sNames[j], (u32) regs[j]);
        }
        n64_report("%s", line);
    }
}

static void report_hang(void) {
    n64_report_begin();
    n64_report("HANG: no frame for 3 seconds; frame %u, level %d area %d", gGlobalTimer, gCurrLevelNum,
               gCurrAreaIndex);
    n64_report("RSP status %08x pc %03x", RCP_REG(SP_STATUS), RCP_REG(SP_PC));
    n64_report("RDP status %08x start %08x current %08x end %08x", RCP_REG(DPC_STATUS), RCP_REG(DPC_START),
               RCP_REG(DPC_CURRENT), RCP_REG(DPC_END));
    for (s32 game = 1; game >= 0; game--) { /* the game's thread (5) first */
        for (OSThread *t = __osActiveQueue; t != NULL && t->priority != -1; t = t->tlnext) {
            if (t == &sFaultThread || (t->id == 5) != game) { continue; }
            n64_report("thread %d priority %d state %d pc %08x ra %08x sp %08x", (int) t->id, (int) t->priority,
                       (int) t->state, t->context.pc, (u32) t->context.ra, (u32) t->context.sp);
            n64_report_callers((u32) t->context.sp);
        }
    }
    u32 n64_stack_used(u8 *stack, u32 size); /* n64/src/frame.c */
    n64_report("stacks: the game thread's deepest %u bytes of %u, the sound thread's %u",
               n64_stack_used(gThread5Stack, THREAD5_STACK_SIZE), THREAD5_STACK_SIZE, n64_stack_used(gThread4Stack, 0x2000));
    /* the RDP's commands (8 bytes each) up to where it's reading, and the next */
    u32 current = RCP_REG(DPC_CURRENT) & ~7;
    for (u32 at = current - 48; at < current + 16; at += 8) {
        n64_report("  rdp %06x: %08x %08x", at, RCP_REG(at), RCP_REG(at + 4));
    }
    /* the scheduler's tasks (src/game/main.c): the one on the RSP, then the audio and display tasks it has,
     * current and next */
    extern struct SPTask *gActiveSPTask, *sCurrentAudioSPTask, *sCurrentDisplaySPTask, *sNextAudioSPTask,
        *sNextDisplaySPTask;
    struct SPTask *tasks[5] = { gActiveSPTask, sCurrentAudioSPTask, sCurrentDisplaySPTask, sNextAudioSPTask,
                                sNextDisplaySPTask };
    for (s32 i = 0; i < 5; i++) {
        if (tasks[i] == NULL) { n64_report("  task %d: none", (int) i); continue; }
        n64_report("  task %d: %08x type %u state %d flags %x data %08x", (int) i, (u32) tasks[i],
                   tasks[i]->task.t.type, (int) tasks[i]->state, tasks[i]->task.t.flags,
                   (u32) tasks[i]->task.t.data_ptr);
    }
}

static void watchdog(void) {
    extern u32 gN64Frame; /* n64/src/frame.c */
    static u32 sLastFrame, sStillSeconds;
    if (gN64Frame + gN64Scripts != sLastFrame) {
        sLastFrame = gN64Frame + gN64Scripts;
        sStillSeconds = 0;
    } else if (++sStillSeconds == 3) {
        report_hang();
    }
}

static void fault_thread(UNUSED void *arg) {
    /* its first use of the FPU (n64_fpu_emulate's) is an exception, as each thread's (libultra lets it have it then): now,
     * as the others', not in a game: Ares's debugger stops for it as for nothing else but a reset, which the app took it for */
    __asm__ volatile("mfc1 $zero, $f0");
    osSetEventMesg(OS_EVENT_CPU_BREAK, &sFaultQueue, (OSMesg) 1);
    osSetEventMesg(OS_EVENT_FAULT, &sFaultQueue, (OSMesg) 2);
    osSetTimer(&sWatchdogTimer, COUNTS_PER_SECOND, COUNTS_PER_SECOND, &sFaultQueue, (OSMesg) MESG_WATCHDOG);
#ifdef N64_AUTOPLAY
    void n64_restart_poll(void);
    static OSTimer sRestartTimer;
    osSetTimer(&sRestartTimer, COUNTS_PER_SECOND / 5, COUNTS_PER_SECOND / 5, &sFaultQueue, (OSMesg) MESG_RESTART);
#endif
    while (TRUE) {
        OSMesg mesg;
        osRecvMesg(&sFaultQueue, &mesg, OS_MESG_BLOCK);
        if ((u32) mesg == MESG_WATCHDOG) {
            watchdog();
            continue;
        }
#ifdef N64_AUTOPLAY
        if ((u32) mesg == MESG_RESTART) {
            n64_restart_poll();
            continue;
        }
#endif
        for (OSThread *t = __osActiveQueue; t != NULL && t->priority != -1; t = t->tlnext) {
            if (!(t->flags & (OS_FLAG_FAULT | OS_FLAG_CPU_BREAK))) { continue; }
            if (((t->context.cause >> 2) & 31) == EXC_FPE && n64_fpu_emulate(t)) {
                t->flags &= ~(OS_FLAG_FAULT | OS_FLAG_CPU_BREAK);
                osStartThread(t);
                continue;
            }
            n64_report_begin();
            n64_report("FAULT: thread %d pc %08x cause %08x address %08x", (int) t->id, t->context.pc,
                       t->context.cause, t->context.badvaddr);
            n64_report("frame %u, level %d area %d; fpcsr %08x ra %08x sp %08x", gGlobalTimer, gCurrLevelNum,
                       gCurrAreaIndex, t->context.fpcsr, (u32) t->context.ra, (u32) t->context.sp);
            n64_report_callers((u32) t->context.sp);
            report_registers(t);
            t->flags &= ~(OS_FLAG_FAULT | OS_FLAG_CPU_BREAK); /* reported once */
        }
    }
}

/* coopdx's AT_STARTUP functions: C constructors, which run before main on PC (hardcoded.c's sets the
 * game's values). The main segment aligns each file's table to 16 bytes (n64/sm64.ld's SUBALIGN), so
 * zeros can come before and between them. */
extern void (*__init_array_start[])(void);
extern void (*__init_array_end[])(void);

static void run_constructors(void) {
    for (void (**f)(void) = __init_array_start; f < __init_array_end; f++) {
        if (*f != NULL) { (*f)(); }
    }
}

/* At the start of the game thread (thread5_game_loop). */
void n64_crash_init(void) {
    run_constructors();
    osCreateMesgQueue(&sFaultQueue, sFaultMesgs, ARRAY_COUNT(sFaultMesgs));
    osCreateThread(&sFaultThread, 2, fault_thread, NULL, sFaultStack + ARRAY_COUNT(sFaultStack), 127);
    osStartThread(&sFaultThread);
#ifdef N64_PROFILE
    void n64_profile_init(void); /* n64/src/profile.c */
    n64_profile_init();
#endif
}

/* levels/entry.c: whether the console boots into vanilla's title screen and file select, its lobby (1), or
 * straight into the castle grounds on file 1, as coopdx after its own menu: the test builds' tours, which
 * start there (n64/src/autoplay.c's gN64AutoplayMenus: the lobby's test has the menus). */
s32 lvl_n64_menus(UNUSED s16 arg, UNUSED s32 unused) {
#ifdef N64_AUTOPLAY
    extern bool gN64AutoplayMenus;
    bool menus = gN64AutoplayMenus;
#else
    bool menus = TRUE;
#endif
    void n64_lobby_menus_begin(void); /* n64/src/lobby.c */
    if (menus) { n64_lobby_menus_begin(); }
    return menus;
}

/* The frames of 4 KB of the heap's for what's paged in from the cartridge as it's read (n64/src/paging.c). What the title
 * screen's frames draw takes some 30. */
#define PAGING_FRAMES 64

void n64_game_init(void) {
    extern u8 _pagedSegmentRomStart[], _pagedSegmentRomEnd[];
    n64_paging_init((u32) _pagedSegmentRomStart, _pagedSegmentRomEnd - _pagedSegmentRomStart, PAGING_FRAMES);
    void n64_mods_list(void); /* n64/src/mods.c: the game's mods, before its packs' */
    n64_mods_list();
    void n64_characters_init(void); /* n64/src/characters.c */
    n64_characters_init();
    dialog_table_init();
    sync_objects_init_system();
    network_player_init();

    // coopdx's defaults (src/pc/configfile.c)
    gServerSettings.playerInteractions = PLAYER_INTERACTIONS_SOLID;
    gServerSettings.bouncyLevelBounds = BOUNCY_LEVEL_BOUNDS_OFF;
    gServerSettings.pvpType = PLAYER_PVP_CLASSIC;
    gServerSettings.stayInLevelAfterStar = STAR_LEAVE_LEVEL;
    gServerSettings.playerKnockbackStrength = 25;
    gServerSettings.skipIntro = FALSE;
    gServerSettings.bubbleDeath = TRUE;
    gServerSettings.enablePlayersInLevelDisplay = TRUE;
    gServerSettings.enablePlayerList = TRUE;
    gServerSettings.nametags = TRUE;
    gServerSettings.maxPlayers = MAX_PLAYERS;
    gServerSettings.pauseAnywhere = FALSE;

    void link_init(void);        /* n64/src/link.h */
    void n64_network_host(void); /* n64/src/net.c */
    void djui_init(void);        /* n64/src/djui_n64.c */
    void n64_settings_load(void); /* n64/src/settings.c */
    void n64_host_settings_keep(void); /* n64/src/host_settings.c */
    djui_init();
#ifdef N64_AUTOPLAY
    void n64_autoplay_timers(void); /* n64/src/autoplay.c: libultra's timers tried, before the link's are set */
    n64_autoplay_timers();
#endif
    link_init();
    n64_host_settings_keep(); /* the defaults, unless the save has the console's own */
    n64_settings_load();
    void n64_mods_init(void); /* n64/src/mods.c: their storage */
    n64_mods_init();
    gCurrSaveFileNum = 1;
    /* in its menus before it has a player: its own, and one whose join the first frame's network update
     * answers, ahead of the level script (levels/entry.c), are at the "Main Menu" (n64/src/lobby.c) */
    lvl_n64_menus(0, 0);
    n64_network_host();
}
