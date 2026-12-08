/* The console's start: what coopdx's PC start (src/pc/pc_main.c) does that the game needs, once the game
 * thread has set itself up (thread5_game_loop). As coopdx's single player does, the console hosts its own
 * game (network_init(NT_SERVER)), with no one to join it yet. */
#include <ultra64.h>
#include <PR/os_pfs.h>
#include <stdio.h>
#include "types.h"
#include "macros.h"
#include "pc/configfile.h"
#include "pc/dialog_table.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/sync_object.h"

/* libultra's Rumble Pak functions fill a whole OSPfs (src/game/main.h declares it as an s32). */
OSPfs gRumblePakPfs;

extern s16 gCurrSaveFileNum;

/* A thread that handles the threads libultra stops when they fault: an FPU operation the VR4300 leaves
 * to software (n64/src/fpu.c) it does, and resumes the thread; anything else it logs, for the
 * IS-Viewer (Ares shows it), and leaves the thread stopped. */
/* libultra's list of threads: its head is a field of the list's tail (n64/lib/src/libultra_internal.h,
 * AVOID_UB), whose priority is -1. */
extern struct { OSThread *next; OSPri priority; OSThread *queue; OSThread *tlnext; } __osThreadTail_fix;
#define __osActiveQueue __osThreadTail_fix.tlnext
static OSThread sFaultThread;
static u64 sFaultStack[0x400 / sizeof(u64)];
static OSMesgQueue sFaultQueue;
static OSMesg sFaultMesg;

#define OS_FLAG_CPU_BREAK 1
#define OS_FLAG_FAULT 2
#define EXC_FPE 15
int n64_fpu_emulate(OSThread *t); /* n64/src/fpu.c */

static void fault_thread(UNUSED void *arg) {
    osSetEventMesg(OS_EVENT_CPU_BREAK, &sFaultQueue, (OSMesg) 1);
    osSetEventMesg(OS_EVENT_FAULT, &sFaultQueue, (OSMesg) 2);
    while (TRUE) {
        osRecvMesg(&sFaultQueue, NULL, OS_MESG_BLOCK);
        for (OSThread *t = __osActiveQueue; t != NULL && t->priority != -1; t = t->tlnext) {
            if (!(t->flags & (OS_FLAG_FAULT | OS_FLAG_CPU_BREAK))) { continue; }
            if (((t->context.cause >> 2) & 31) == EXC_FPE && n64_fpu_emulate(t)) {
                t->flags &= ~(OS_FLAG_FAULT | OS_FLAG_CPU_BREAK);
                osStartThread(t);
                continue;
            }
            extern u32 gGlobalTimer;
            printf("FAULT: thread %d pc %08x cause %08x badvaddr %08x fpcsr %08x ra %08x sp %08x frame %u\n",
                   (int) t->id, t->context.pc, t->context.cause, t->context.badvaddr, t->context.fpcsr,
                   (u32) t->context.ra, (u32) t->context.sp, gGlobalTimer);
            t->flags &= ~(OS_FLAG_FAULT | OS_FLAG_CPU_BREAK); /* logged once */
        }
    }
}

/* coopdx's AT_STARTUP functions: C constructors, which run before main on PC (hardcoded.c's sets the
 * game's values). */
extern void (*__init_array_start[])(void);
extern void (*__init_array_end[])(void);

static void run_constructors(void) {
    for (void (**f)(void) = __init_array_start; f < __init_array_end; f++) {
        (*f)();
    }
}

/* At the start of the game thread (thread5_game_loop). */
void n64_crash_init(void) {
    run_constructors();
    osCreateMesgQueue(&sFaultQueue, &sFaultMesg, 1);
    osCreateThread(&sFaultThread, 2, fault_thread, NULL, sFaultStack + ARRAY_COUNT(sFaultStack), 127);
    osStartThread(&sFaultThread);
}

void n64_game_init(void) {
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

    gNetworkType = NT_SERVER;
    gCurrSaveFileNum = 1;
    network_player_connected(NPT_LOCAL, 0, 0, &configPlayerPalette, "Player", "0");
}
