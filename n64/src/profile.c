/* A sampling profiler (N64_PROFILE=1, n64/Makefile): a thread woken 1000 times a second by a timer records
 * where the CPU was, the program counter of the thread the timer's interrupt stopped. That's the
 * highest-priority thread ready to run (libultra saved its context to switch to this one); the idle
 * thread when everything waits. With it, the thread's return address register: in a function that
 * calls none (memcpy), its caller. Every 1024 samples it logs them as "prof:" lines of pc:ra, which
 * n64/tools/profile.py names and counts; pc:ra:d for the game's thread while it draws (render_game), pc:ra:m
 * while it draws a player's Mario (geo_process_object), pc:ra:g for it otherwise. */
#ifdef N64_PROFILE
#include <ultra64.h>
#include <stdio.h>
#include "types.h"
#include "macros.h"

/* libultra's list of threads (n64/src/n64_main.c) */
extern struct { OSThread *next; OSPri priority; OSThread *queue; OSThread *tlnext; } __osThreadTail_fix;
#define __osActiveQueue __osThreadTail_fix.tlnext

#define OS_STATE_RUNNABLE 2
#define SAMPLES 1024
#define PER_LINE 8

static OSThread sThread;
static u64 sStack[0x600 / sizeof(u64)];
static OSMesgQueue sQueue;
static OSMesg sMesg;
static OSTimer sTimer;
static u32 sSamples[SAMPLES][3];
u8 gN64ProfileDrawing; /* src/game/area.c's render_game; 2 in a player's Mario (rendering_graph_node.c) */

static void profile_thread(UNUSED void *arg) {
    s32 count = 0;
    osSetTimer(&sTimer, 46875, 46875, &sQueue, NULL); /* 1 ms of the CPU's counter */
    while (TRUE) {
        osRecvMesg(&sQueue, NULL, OS_MESG_BLOCK);
        OSThread *ran = NULL;
        for (OSThread *t = __osActiveQueue; t != NULL && t->priority != -1; t = t->tlnext) {
            if (t != &sThread && t->state == OS_STATE_RUNNABLE && (ran == NULL || t->priority > ran->priority)) {
                ran = t;
            }
        }
        sSamples[count][0] = ran != NULL ? ran->context.pc : 0;
        sSamples[count][1] = ran != NULL ? (u32) ran->context.ra : 0;
        sSamples[count][2] = ran == NULL || ran->id != 5 ? 0 : gN64ProfileDrawing == 2 ? 'm' : gN64ProfileDrawing ? 'd' : 'g';
        count++;
        if (count == SAMPLES) {
            for (s32 i = 0; i < SAMPLES; i += PER_LINE) {
                char line[8 + PER_LINE * 20];
                s32 length = snprintf(line, sizeof(line), "prof:");
                for (s32 j = 0; j < PER_LINE; j++) {
                    length += snprintf(line + length, sizeof(line) - length, " %x:%x", sSamples[i + j][0],
                                       sSamples[i + j][1]);
                    if (sSamples[i + j][2]) { length += snprintf(line + length, sizeof(line) - length, ":%c", sSamples[i + j][2]); }
                }
                printf("%s\n", line);
            }
            count = 0;
        }
    }
}

void n64_profile_init(void) {
    osCreateMesgQueue(&sQueue, &sMesg, 1);
    osCreateThread(&sThread, 9, profile_thread, NULL, sStack + ARRAY_COUNT(sStack), 126);
    osStartThread(&sThread);
}
#endif
