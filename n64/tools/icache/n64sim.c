/* n64sim SNAP ROM SYMS TREE [FRAMES] [WARM] [ITRACE] [GFX_MS] [DP_MS]: the console's CPU run from a snapshot of it
 * (snap.py: its registers, TLB and RAM as a frame begins), for WARM frames and then FRAMES that are counted, with its
 * caches and times as Ares has them (n64/src/costs.c measures them; COSTS=console: as a console's were, every line of code that isn't in the cache
 * waited for, a word that's in it had at once), and where the time goes: the tree of calls, each with its instructions and what it
 * waited for (rep.py). ITRACE gets the runs of code, the
 * environment's DTRACE each word read and written: what the placing tools read. PACKETS (its lots by packets.py) is what the
 * link gives it each frame, MAILBOX where. The RCP's timing is made up (a graphics
 * task takes GFX_MS); its interrupts and DMA come, so the OS's threads run as they do. For trace.sh.
 *
 * n64sim boot ROM [PORT]: a ROM from its start, as run_ares.sh would, but with no window, picture or sound: its log on the
 * standard output, at a console's speed, a debug server at PORT with what the tests' tools ask of Ares's (n64/tools/relay.py,
 * snap.py). FAST: as fast as it goes. DUMP=TEXT=FILE: until its log has TEXT, its RAM then in FILE
 * (DUMPS=N AFTER=TEXT: dump_at). Its first controller is there, untouched, and its save's memory, empty, or SAVE=FILE's, kept there.
 * boot.sh is a launcher for ARES_RUN. A display list that would hang the RSP is a FAULT in the log (lists_check).
 *
 * STEP=FILE:K:N: one of N of these, linked consoles in step with each other (step_all).
 * QUICK=64: all but the screen's and the speakers' time that many times as fast: no frame's ever late, nor is anything done in the time that one has left,
 * so a game's the same with any build that does the same in each frame, and what they take can be compared, exactly (PROFILE; its log's times are that many
 * times as long). POLLS: a function that a level's load calls until something has come (n64_net_meanwhile): to what comes next each time, not some
 * hundred million instructions of it.
 * PROFILE=TEXT=NAME: each time its log has TEXT, where the time goes of the FRAMES (240) after it, a tree for rep.py as a snapshot's (profile_begin);
 * TRACE=N[:M]: and one in N of them, of their data's one in M, for the placing tools.
 *
 * RDP=1: each frame's drawn by rdpsim.c, whose estimate of a console's RDP is how long its task takes (times that), and which gives
 * n64/src/hidden.c the depths it asks for: what's hidden is left out as on a console, which it isn't without. */
#include <math.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
#define B16 __builtin_bswap16
#define B32 __builtin_bswap32
#define B64 __builtin_bswap64
#define RAMSIZE 0x800000

static u8 *ram, *rom;
static size_t romsize;
static u64 r[32], hi, lo;
static u32 f[32], fcsr, pc, cp0[32];
static u64 cyc;
static u32 countBase;
static struct {
    u32 mask, hi, lo0, lo1;
} tlb[32];

/* ---- costs ---- */
enum { C_INS, C_IMISS, C_DMISS, C_WB, C_SLOW, C_UNC, C_N };
typedef struct Node {
    struct Node *kids, *next, *up;
    int fn;
    u64 c[C_N];
    u64 calls;
} Node;
static Node *cur, root;
static bool measuring;
static bool ares = true;
static u32 *blockOf, *blockEnd; /* by word of RAM: the block it's a way into (where that begins, and 1), a block's end (compile) */
static u32 ICOST = 48, DCOST = 44, WCOST = 40;
static void cost(int k, u32 n) {
    cyc += n;
    if (measuring) { cur->c[k] += n; }
}
/* The console's own (COSTS=console): what's written past the cache goes out of a buffer of 4, some 20 cycles each, and whatever
 * reads the memory waits for them. */
static u64 written;
static void write_past(void) {
    if (written < cyc) { written = cyc; }
    written += 20;
    if (written > cyc + 80) { cost(C_UNC, written - cyc - 80); }
}
static void waits_for_writes(void) {
    if (!ares && written > cyc) { cost(C_UNC, written - cyc); }
}

/* ---- functions ---- */
static char **names;
static int nnames;
static int name_id(const char *n) {
    for (int i = 0; i < nnames; i++) {
        if (!strcmp(names[i], n)) { return i; }
    }
    names = realloc(names, sizeof(char *) * (nnames + 1));
    names[nnames] = strdup(n);
    return nnames++;
}
static int fn_ram[RAMSIZE / 4];
static int *fn_win; /* the window 0x7F000000.. */
#define WIN 0x7F000000u
#define WINSIZE 0x1000000u
static int fn_of(u32 a) {
    if (a >= 0x80000000u && a < 0x80000000u + RAMSIZE) { return fn_ram[(a & 0x7FFFFF) >> 2]; }
    if (a >= WIN && a < WIN + WINSIZE) { return fn_win[(a - WIN) >> 2]; }
    return 0;
}
static u8 *entry_ram, *entry_win; /* a function's first instruction */
static bool is_entry(u32 a) {
    if (a >= 0x80000000u && a < 0x80000000u + RAMSIZE) { return entry_ram[(a & 0x7FFFFF) >> 2]; }
    if (a >= WIN && a < WIN + WINSIZE) { return entry_win[(a - WIN) >> 2]; }
    return false;
}

/* ---- calls ---- */
typedef struct {
    u32 ra;
    Node *n;
} Frame;
typedef struct {
    u32 thread;
    Frame s[512];
    int n;
} Stack;
static Stack stacks[16];
static int nstacks;
static Stack *st;
static Stack exc;
static Stack *before;
static bool inTlb;
static u32 runningThread; /* &__osRunningThread */
static bool booted;       /* (run from its start: no tree of calls) */
static Node *kid(Node *n, int fn) {
    for (Node **k = &n->kids; *k; k = &(*k)->next) {
        if ((*k)->fn == fn) {
            Node *x = *k;
            *k = x->next;
            x->next = n->kids;
            n->kids = x;
            return x;
        }
    }
    Node *x = calloc(1, sizeof(Node));
    x->fn = fn;
    x->up = n;
    x->next = n->kids;
    n->kids = x;
    return x;
}
static void push(u32 ra, int fn) {
    if (booted) { return; }
    if (st->n == 512) {
        memmove(st->s, st->s + 1, sizeof(Frame) * 511);
        st->n--;
    }
    Node *k = kid(cur, fn);
    if (measuring) { k->calls++; }
    st->s[st->n++] = (Frame){ra, k};
    cur = k;
}
static u32 rd32raw(u32 a) { return B32(*(u32 *)(ram + (a & 0x7FFFFC))); }
static Stack *stack_of(u32 thread) {
    for (int i = 0; i < nstacks; i++) {
        if (stacks[i].thread == thread) { return &stacks[i]; }
    }
    if (nstacks == 16) {
        fprintf(stderr, "too many threads\n");
        exit(1);
    }
    stacks[nstacks].thread = thread;
    stacks[nstacks].n = 0;
    return &stacks[nstacks++];
}
static void went(u32 from, u32 to, bool link, u32 ra) { /* a jump taken */
    if (booted) { return; }
    if (link) {
        push(ra, fn_of(to));
        return;
    }
    for (int k = st->n - 1; k >= 1 && k > st->n - 60; k--) {
        if (st->s[k].ra == to) {
            st->n = k;
            cur = st->s[k - 1].n;
            return;
        }
    }
    if (is_entry(to) && fn_of(to) != fn_of(from) && st->n > 0) { /* a tail call: in its caller's place */
        Node *up = st->n > 1 ? st->s[st->n - 2].n : st->s[0].n->up;
        Node *k = kid(up, fn_of(to));
        if (measuring) { k->calls++; }
        st->s[st->n - 1].n = k;
        cur = k;
    }
}

/* ---- the RCP ---- */
static u32 miIntr, miMask, spStatus = 3, piDram, piCart, siDram, aiFreq = 32000, viOrigin;
static bool sp_held(void);
static u64 evPi, evSi, evVi, evSp, evDp, evAi[2], evTimer;
static int nAi; /* cycle numbers, 0: none */
static u64 viPeriod = 93750000 / 60;
static u32 quick = 1; /* QUICK */
static u32 polls; /* POLLS */
static u32 taskType;
static u64 gfxLeft, gfxCost = 93750 * 8, audCost = 93750 * 2, dpAfter = 93750 * 3;
static bool spRunning;
static u64 spEnd;
static u32 spDram, spMem;
static u64 now_next;
static char isv[65536];
static FILE *logf_;
static bool quiet;
enum { SPI = 1, SII = 2, AII = 4, VII = 8, PII = 16, DPI = 32 };
static u32 lastTaskFlags;
int gFrameNo;
static u64 evStep; /* step_all's next */
static void step_all(void);
static void sched(void) {
    u64 n = ~0ull;
    u64 e[] = {evPi, evSi, evVi, evSp, evDp, nAi ? evAi[0] : 0, evTimer, evStep};
    for (int i = 0; i < 8; i++) {
        if (e[i] && e[i] < n) { n = e[i]; }
    }
    now_next = n;
}
static void events(void) {
    if (evPi && cyc >= evPi) {
        evPi = 0;
        miIntr |= PII;
    }
    if (evSi && cyc >= evSi) {
        evSi = 0;
        miIntr |= SII;
    }
    if (evVi && cyc >= evVi) {
        evVi += viPeriod;
        miIntr |= VII;
    }
    if (evSp && cyc >= evSp && !(taskType == 1 && !(spStatus & 0x80) && sp_held())) {
        evSp = 0;
        spStatus |= 3;
        miIntr |= SPI;
        if (spStatus & 0x80) {
            spStatus |= 0x100; /* (what asked it to stays until the next task: osSpTaskYielded looks for both, or the task is begun anew) */
        } else {
            spStatus |= 0x200;
            if (taskType == 1) { evDp = cyc + dpAfter; }
        }
        spRunning = false;
    }
    if (evDp && cyc >= evDp) {
        evDp = 0;
        miIntr |= DPI;
    }
    if (nAi && cyc >= evAi[0]) {
        evAi[0] = evAi[1];
        nAi--;
        miIntr |= AII;
    }
    if (evTimer && cyc >= evTimer) {
        evTimer = 0;
        cp0[13] |= 0x8000;
    }
    if (evStep && cyc >= evStep) { step_all(); }
    sched();
}
static void timer_set(void) {
    u32 c = countBase + (u32)(cyc / 2 / quick);
    u32 d = cp0[11] - c;
    evTimer = cyc + 2 * (u64)d * quick;
    sched();
}
static u8 noSave[0x8000], *sram = noSave;
static u8 pif[64];
static void joybus(void) { /* what the PIF's 64 bytes ask of the controllers: the first is there, nothing pressed */
    int channel = 0;
    for (int i = 0; i < 62 && pif[i] != 0xFE;) {
        int sent = pif[i] & 0x3F, wanted = pif[i + 1] & 0x3F;
        if (pif[i] == 0 || pif[i] >= 0xFD) {
            channel += pif[i] == 0;
            i++;
            continue;
        }
        u8 *answer = &pif[i + 2 + sent];
        if (channel == 0 && i + 2 + sent + wanted <= 64 && (pif[i + 2] == 0 || pif[i + 2] == 0xFF || pif[i + 2] == 1)) {
            memset(answer, 0, wanted);
            if (pif[i + 2] != 1) { answer[0] = 5; }
        } else {
            pif[i + 1] |= 0x80;
        }
        channel++;
        i += 2 + sent + wanted;
    }
}
static u32 io_read(u32 a) {
    cost(C_UNC, 20);
    if (a >= 0x08000000 && a < 0x08000000 + sizeof(noSave)) { return B32(*(u32 *)(sram + a - 0x08000000)); }
    if (a >= 0x10000000 && a < 0x1FC00000) {
        cost(C_UNC, 100);
        if (a - 0x10000000 + 4 <= romsize) { return B32(*(u32 *)(rom + a - 0x10000000)); }
        if (a == 0x13FF0000) { return 0x49533634; }
        return 0;
    }
    switch (a) {
        case 0x04000FC0: return taskType; /* (snap.py asks) */
        case 0x04040010: return spStatus;
        case 0x04040014: return 0;
        case 0x04040018: return 0;
        case 0x04080000: return 0;
        case 0x0410000C: return 0;
        case 0x04300008: return miIntr;
        case 0x0430000C: return miMask;
        case 0x04400004: return viOrigin;
        case 0x04400010: return (u32)((cyc % viPeriod) * 525 / viPeriod) & ~1u;
        case 0x04500004: return nAi ? (u32)((evAi[0] - cyc) * aiFreq / 93750000 / quick) * 4 & ~7u : 0;
        case 0x0450000C: return (nAi == 2 ? 0x80000001u : 0) | (nAi ? 0x40000000u : 0);
        case 0x04600010: return (evPi ? 1 : 0) | (miIntr & PII ? 8 : 0);
        case 0x04800018: return (evSi ? 1 : 0) | (miIntr & SII ? 0x1000 : 0);
    }
    return 0;
}
double rdpsim_frame(u8 *memory, u32 list);
double rdpsim_rest(void);
static u32 taskList;
static u32 heldAt; /* where the frame's list has the RSP wait: a branch to itself, until the CPU has the rest there */
/* A frame's display list, walked as the RSP does (F3DEX3's commands, with its segments, calls and branches): what in it can't be
 * right, by which a console's RSP is lost and the console hangs, is in the log, as a FAULT. Each list's once, and ten in all. */
static void lists_check(u32 at) {
    static u32 said[10], count;
    u32 segments[16] = { 0 }, set = 1, back[18], depth = 0;
    for (u32 n = 0; count < 10; n++) {
        u32 w0 = rd32raw(at), w1 = rd32raw(at + 4), op = w0 >> 24, segment = w1 >> 24, to = w1 & 0x1FFFFFFF;
        const char *wrong = NULL;
        if (segment < 16) {
            to = segments[segment] + (w1 & 0xFFFFFF);
            segment = 1u << segment & ~set;
        } else {
            segment = 0;
        }
        bool address = op == 0x01 || op == 0xDA || op == 0xDC || op == 0xDE || op >= 0xFD;
        if (op > 0x0B && op < 0xD3) { wrong = "a command there isn't"; }
        if (address && segment != 0) { wrong = "an address in a segment that's not set"; }
        if (address && segment == 0 && to >= RAMSIZE) { wrong = "an address out of memory"; }
        if (op == 0x01 && ((w0 >> 12 & 0xFF) == 0 || (w0 >> 1 & 127) > 56 || (w0 >> 1 & 127) < (w0 >> 12 & 0xFF))) { wrong = "vertices there's no room for"; }
        if (op == 0xDE && !(w0 >> 16 & 0xFF) && depth == 18) { wrong = "too many lists in each other"; }
        if (n == 200000) { wrong = "no end"; }
        if (wrong != NULL) {
            u32 from = depth != 0 ? back[depth - 1] - 8 : 0;
            for (u32 i = 0; i < count; i++) {
                if (said[i] == from) { return; }
            }
            said[count++] = from;
            printf("FAULT: the frame's display list: %s: %08x %08x at %08x, of the list called at %08x", wrong, w0, w1, 0x80000000 | at, 0x80000000 | from);
            for (u32 i = depth; i-- > 1;) { printf(", %08x", 0x80000000 | (back[i - 1] - 8)); }
            printf("\n");
            return;
        }
        at += 8;
        if ((op == 0xDB || op == 0x0B) && (w0 >> 16 & 0xFF) == 6) {
            segments[(w0 & 0xFFFF) / 4 & 15] = to;
            set |= 1u << ((w0 & 0xFFFF) / 4 & 15);
        } else if (op == 0xDE && to == at - 8) {
            heldAt = to;
            return;
        } else if (op == 0xDE) {
            if (!(w0 >> 16 & 0xFF)) { back[depth++] = at; }
            at = to;
        } else if (op == 0xDF) {
            if (depth == 0) { return; }
            at = back[--depth];
        }
    }
}
static void sp_start(void) {
    static double rdp = -1;
    if (rdp < 0) { rdp = getenv("RDP") ? atof(getenv("RDP")) : 0; }
    u64 c;
    if (taskType == 1) {
        if (!(lastTaskFlags & 1)) { /* a frame's, begun */
            heldAt = 0;
            lists_check(taskList & 0x7FFFFF);
        }
        if (rdp > 0 && !(lastTaskFlags & 1)) {
            double ms = rdpsim_frame(ram, taskList & 0x7FFFFF) * rdp;
            gfxCost = (u64)((ms < 100 ? ms : 100) * 0.93 * 93750), dpAfter = (u64)((ms < 100 ? ms : 100) * 0.07 * 93750);
        }
        c = (lastTaskFlags & 1) && gfxLeft ? gfxLeft : gfxCost;
        gfxLeft = 0;
        spEnd = cyc + c;
    } else {
        c = audCost;
        spEnd = 0;
    }
    evSp = cyc + c;
    spRunning = true;
    sched();
}
/* The RSP is where the list has it wait: true if it still does */
static bool sp_held(void) {
    if (heldAt == 0) { return false; }
    if (rd32raw(heldAt) >> 24 != 0xDE) { /* (all of it's there) */
        double rdp = getenv("RDP") ? atof(getenv("RDP")) : 0, ms = rdp > 0 ? rdpsim_rest() * rdp : 0;
        heldAt = 0;
        lists_check(taskList & 0x7FFFFF);
        evSp = cyc + (u64)(ms * 0.93 * 93750) + 1, dpAfter = (u64)(ms * 0.07 * 93750) + 1000;
        spEnd = evSp;
    } else {
        evSp = cyc + 500;
    }
    return true;
}
static u32 itag[512], dtag[512];
static u8 ddirty[512], dold[512]; /* old: RAM has something newer, by a DMA or a write past the cache */
static void newer(u32 p) {
    if (dtag[p >> 4 & 511] == p >> 4) { dold[p >> 4 & 511] = 1; }
}
void n64sim_newer(u32 line) { newer(line); }
static const char *dumpAt; /* DUMP=TEXT=FILE: the RAM to FILE, and the end, once the log has TEXT; with DUMPS=N to FILE.1, FILE.2, to FILE.N,
                            * each time it has it, from when it has AFTER */
static void dump_at(u32 n) {
    static char tail[1024];
    size_t had = strlen(tail);
    const char *file = strrchr(dumpAt, '=');
    char text[256];
    snprintf(text, sizeof(text), "%.*s", (int)(file - dumpAt), dumpAt);
    if (had + n >= sizeof(tail)) {
        memmove(tail, tail + had - 256, 257);
        had = 256;
    }
    snprintf(tail + had, sizeof(tail) - had, "%.*s", (int)n, (const char *)isv);
    static bool after;
    static int taken;
    const char *from = getenv("AFTER"), *many = getenv("DUMPS");
    if (from && !after) {
        if (!strstr(tail, from)) { return; }
        after = true;
        tail[0] = 0;
    }
    if (!strstr(tail, text)) { return; }
    char name[512];
    snprintf(name, sizeof(name), many ? "%s.%d" : "%s", file + 1, ++taken);
    FILE *o = fopen(name, "wb");
    fwrite(ram, 1, RAMSIZE, o);
    fclose(o);
    tail[0] = 0;
    if (!many || taken == atoi(many)) { exit(0); }
}
/* PROFILE: its log has the text, and its names are wanted (profile_begin) at the next frame's start */
static const char *profileAt;
static bool profileAsked;
static void profile_at(u32 n) {
    static char tail[1024];
    size_t had = strlen(tail);
    char text[256];
    snprintf(text, sizeof(text), "%.*s", (int)(strrchr(profileAt, '=') - profileAt), profileAt);
    if (had + n >= sizeof(tail)) {
        memmove(tail, tail + had - 256, 257);
        had = 256;
    }
    snprintf(tail + had, sizeof(tail) - had, "%.*s", (int)n, (const char *)isv);
    if (strstr(tail, text)) {
        profileAsked = true;
        tail[0] = 0;
    }
}
static void io_write(u32 a, u32 v) {
    cost(C_UNC, 10);
    if (a >= 0x08000000 && a < 0x08000000 + sizeof(noSave)) {
        *(u32 *)(sram + a - 0x08000000) = B32(v);
        return;
    }
    if (a >= 0x13FF0020 && a < 0x13FF0020 + sizeof(isv)) {
        *(u32 *)(isv + (a - 0x13FF0020)) = B32(v);
        return;
    }
    if (a == 0x13FF0014) {
        if (!quiet) { fwrite(isv, 1, v < sizeof(isv) ? v : sizeof(isv), logf_); }
        if (booted) { fflush(logf_); }
        if (dumpAt) { dump_at(v < sizeof(isv) ? v : sizeof(isv)); }
        if (profileAt) { profile_at(v < sizeof(isv) ? v : sizeof(isv)); }
        return;
    }
    if (a >= 0x10000000) { return; }
    switch (a) {
        case 0x04040000: spMem = v; return;
        case 0x04040004: spDram = v; return;
        case 0x04040008: {
            u32 len = (v & 0xFFF) + 1;
            if ((spMem & 0x1FFF) == 0xFC0 && len >= 64) {
                taskType = rd32raw(spDram);
                lastTaskFlags = rd32raw(spDram + 4);
                if (taskType == 1) { taskList = rd32raw(spDram + 0x30); }
            }
            return;
        }
        case 0x04040010: {
            u32 was = spStatus;
            static const u32 bits[][3] = {{0, 1, 1}, {0, 0, 0}};
            (void)bits;
            if (v & 1) { spStatus &= ~1u; }
            if (v & 2) { spStatus |= 1; }
            if (v & 4) { spStatus &= ~2u; }
            if (v & 8) { miIntr &= ~SPI; }
            if (v & 0x10) { miIntr |= SPI; }
            if (v & 0x20) { spStatus &= ~0x20u; }
            if (v & 0x40) { spStatus |= 0x20; }
            if (v & 0x80) { spStatus &= ~0x40u; }
            if (v & 0x100) { spStatus |= 0x40; }
            for (int i = 0; i < 8; i++) {
                if (v & (0x200u << 2 * i)) { spStatus &= ~(0x80u << i); }
                if (v & (0x400u << 2 * i)) { spStatus |= 0x80u << i; }
            }
            if ((was & 1) && !(spStatus & 1)) {
                sp_start();
            } else if (spRunning && taskType == 1 && (spStatus & 0x80) && !(was & 0x80)) {
                gfxLeft = spEnd > cyc ? spEnd - cyc : 1;
                evSp = cyc + 2000;
                sched();
            } /* asked to yield */
            return;
        }
        case 0x04300000:
            if (v & 0x800) { miIntr &= ~DPI; }
            return;
        case 0x0430000C:
            for (int i = 0; i < 6; i++) {
                if (v & (1u << 2 * i)) { miMask &= ~(1u << i); }
                if (v & (2u << 2 * i)) { miMask |= 1u << i; }
            }
            return;
        case 0x04400004: viOrigin = v; return; /* (which picture is on the screen: a test's to look at) */
        case 0x04400010: miIntr &= ~VII; return;
        case 0x04500004:
            if (v && nAi < 2) {
                u64 d = (u64)(v & ~7u) / 4 * 93750000 * quick / aiFreq;
                evAi[nAi] = (nAi ? evAi[nAi - 1] : cyc) + d;
                nAi++;
                sched();
            }
            return;
        case 0x0450000C: miIntr &= ~AII; return;
        case 0x04500010:
            if (v) { aiFreq = 48681812 / (v + 1); }
            return;
        case 0x04600000: piDram = v; return;
        case 0x04600004: piCart = v; return;
        case 0x04600008:
            evPi = cyc + (v + 1) * 20;
            sched();
            return;
        case 0x0460000C: {
            u32 n = v + 1, from = (piCart & 0x1FFFFFFF) - 0x10000000;
            piDram &= 0x7FFFFF;
            if (inTlb && getenv("PAGES")) {
                extern int gFrameNo;
                fprintf(stderr, "page %x %s from %s, frame %d\n", cp0[8] & ~0xFFFu, names[fn_of(cp0[8])],
                        names[fn_of(cp0[14])], gFrameNo);
            }
            if (from < romsize && piDram + n <= RAMSIZE) {
                u32 m = from + n <= romsize ? n : (u32)(romsize - from);
                memcpy(ram + piDram, rom + from, m);
                memset(blockOf + (piDram >> 2), 0, m & ~3u);
                for (u32 k = piDram & ~15u; k < piDram + m; k += 16) { newer(k); }
            }
            evPi = cyc + (u64)n * 20;
            sched();
            return;
        }
        case 0x04600010:
            if (v & 2) { miIntr &= ~PII; }
            return;
        case 0x04800000: siDram = v & 0x7FFFFF; return;
        case 0x04800004: {
            u8 *p = ram + siDram;
            if (booted) {
                joybus();
                memcpy(p, pif, 64);
            }
            for (int i = 0; !booted && i + 8 <= 32; i += 8) {
                if (p[i + 1] == 1 && p[i + 2] == 4) { memset(p + i + 4, 0, 4); }
            }
            evSi = cyc + 60000;
            sched();
            return;
        }
        case 0x04800010:
            memcpy(pif, ram + siDram, 64);
            evSi = cyc + 14000;
            sched();
            return;
        case 0x04800018: miIntr &= ~SII; return;
    }
}

/* ---- memory ---- */
static u32 excPc; /* the instruction running, for an exception */
static void old(const char *what, u32 a) { /* the console would have had something else there than here, where RAM is all there is */
    static int told;
    if (told++ < 40) { fprintf(stderr, "CACHE: %s at %08x, by %08x\n", what, a, excPc); }
}
static bool delay;
static bool excepted, jumped;
static FILE *itrace;
static bool tracing = true, tracingData = true; /* (a profile's: every few of its frames) */
static int traceEvery, traceEveryData;
static u32 *dpc; /* misses of the data cache by instruction (RAM), and the window's */
static u32 *dpcw, *ipcm;
static struct {
    u64 n;
} dregion[RAMSIZE >> 8];
static void exception(int code, u32 vec) {
    if (!(cp0[12] & 2)) {
        cp0[14] = delay ? excPc - 4 : excPc;
        cp0[13] = (cp0[13] & ~0x80000000u) | (delay ? 0x80000000u : 0);
    }
    cp0[13] = (cp0[13] & ~0x7Cu) | code << 2;
    cp0[12] |= 2;
    pc = vec;
    excepted = jumped = true;
    if (booted) { return; }
    if (vec == 0x80000000u || (code == 2 && (cp0[8] >> 24) == 0x7F)) {
        inTlb = true;
        static int miss;
        if (miss == 0) { miss = name_id("(TLB miss)"); }
        push(0, miss);
    } else {
        before = st;
        exc.n = 0;
        st = &exc;
        static int others;
        if (others == 0) { others = name_id("(exceptions)"); }
        cur = kid(&root, others);
        if (measuring) { cur->calls++; }
        st->s[st->n++] = (Frame){0, cur};
    }
}
/* ---- Ares's compiled code (v148) ----
 * It looks a line of the code cache up where one begins and where a block of its code does, so what isn't waited for is a line
 * that a branch goes to the middle of, in its own block, or that a call comes back to the middle of. A block is from where a jump
 * goes to (or a branch out of its own) to the next j or jr, or the 4 KB's end. */
static u32 blockAt, blockTo;    /* the one running */
static void compile(u32 p) {
    static u32 ways[2050];
    u32 to = (p | 4095) + 1, n = 0;
    for (u32 q = p; q < to; q += 4) {
        u32 w = B32(*(u32 *)(ram + q)), op = w >> 26, rs = w >> 21 & 31;
        if (op == 2 || (op == 0 && (w & 63) == 8)) {
            if (q + 8 < to) { to = q + 8; }
        } else if (op == 1 || (op >= 4 && op < 8) || (op >= 20 && op < 24) || (op == 17 && rs == 8)) {
            ways[n++] = q + 4 + (s16)w * 4;
            ways[n++] = q + 8;
        } else if (op == 3) {
            ways[n++] = q + 8;
        }
    }
    blockOf[p >> 2] = p + 1;
    blockEnd[p >> 2] = to;
    while (n--) {
        if (ways[n] > p && ways[n] < to && !blockOf[ways[n] >> 2]) { blockOf[ways[n] >> 2] = p + 1; }
    }
}
static bool looks_up(u32 p) {
    bool into = jumped || p < blockAt || p >= blockTo;
    jumped = false;
    if (into) {
        if (!blockOf[p >> 2]) { compile(p); }
        blockAt = blockOf[p >> 2] - 1;
        blockTo = blockEnd[blockAt >> 2];
    }
    return !(p & 31) || (into && p == blockAt);
}
static u32 tlbMiss;
static bool translate(u32 a, u32 *p, bool *cached, bool store) {
    if (a >= 0x80000000u && a < 0xC0000000u) {
        *p = a & 0x1FFFFFFF;
        *cached = a < 0xA0000000u;
        return true;
    }
    static int last;
    for (int k = 0; k < 33; k++) {
        int i = k == 0 ? last : k - 1;
        u32 m = tlb[i].mask | 0x1FFF;
        if ((a & ~m) != (tlb[i].hi & ~m)) { continue; }
        u32 half = (m + 1) >> 1, l = a & half ? tlb[i].lo1 : tlb[i].lo0;
        if (!(l & 2)) {
            cp0[8] = a;
            cp0[10] = a & ~0x1FFFu;
            exception(store ? 3 : 2, 0x80000180u);
            return false;
        }
        *p = (l >> 6 << 12) + (a & (half - 1));
        *cached = (l >> 3 & 7) != 2;
        last = i;
        return true;
    }
    cp0[8] = a;
    cp0[10] = a & ~0x1FFFu;
    tlbMiss++;
    exception(store ? 3 : 2, cp0[12] & 2 ? 0x80000180u : 0x80000000u);
    return false;
}
static FILE *dtrace;
static void dtouch(u32 a, u32 p, bool store) {
    if (dtrace && measuring && tracingData) {
        u32 x[2] = {(a & 0x7FFFFFFFu) >> 2 | (store ? 0x80000000u : 0), excPc};
        fwrite(x, 4, 2, dtrace);
    }
    u32 i = a >> 4 & 511, t = p >> 4;
    if (dtag[i] == t) {
        if (ares) { cost(C_INS, 1); }
        if (dold[i]) {
            old(store ? "an old line written to" : "an old line read", a);
            dold[i] = 0;
        }
    } else {
        if (ddirty[i]) {
            cost(C_WB, WCOST);
            ddirty[i] = 0;
            if (dold[i]) { old("an old line written back over what's newer", dtag[i] << 4); }
        }
        dold[i] = 0;
        waits_for_writes();
        cost(C_DMISS, DCOST);
        dtag[i] = t;
        if (measuring) {
            if (excPc >= 0x80000000u) {
                dpc[(excPc & 0x7FFFFF) >> 2]++;
            } else {
                dpcw[(excPc - WIN & WINSIZE - 1) >> 2]++;
            }
            if (p < RAMSIZE) { dregion[p >> 8].n++; }
        }
    }
    if (store) { ddirty[i] = 1; }
}
#define LOADER(T, name, conv)                                                                                          \
    static bool name(u32 a, T *v) {                                                                                    \
        u32 p;                                                                                                         \
        bool c;                                                                                                        \
        if (!translate(a, &p, &c, false)) { return false; }                                                            \
        if (p + sizeof(T) <= RAMSIZE) {                                                                                \
            if (c) {                                                                                                   \
                dtouch(a, p, false);                                                                                   \
            } else {                                                                                                   \
                waits_for_writes();                                                                                    \
                cost(C_UNC, ares ? 4 : 37);                                                                            \
            }                                                                                                          \
            T x;                                                                                                       \
            memcpy(&x, ram + p, sizeof(T));                                                                            \
            *v = conv(x);                                                                                              \
            return true;                                                                                               \
        }                                                                                                              \
        if (sizeof(T) == 4) {                                                                                          \
            *v = (T)io_read(p);                                                                                        \
        } else if (sizeof(T) == 8) {                                                                                   \
            *v = (T)((u64)io_read(p) << 32 | io_read(p + 4));                                                          \
        } else {                                                                                                       \
            u32 w = io_read(p & ~3u);                                                                                  \
            *v = (T)(w >> (8 * (4 - sizeof(T) - (p & 3))));                                                            \
        }                                                                                                              \
        return true;                                                                                                   \
    }
#define ID(x) (x)
LOADER(u8, l8, ID)
LOADER(u16, l16, B16) LOADER(u32, l32, B32) LOADER(u64, l64, B64)
#define STORER(T, name, conv)                                                                                          \
    static bool name(u32 a, T v) {                                                                                     \
        u32 p;                                                                                                         \
        bool c;                                                                                                        \
        if (!translate(a, &p, &c, true)) { return false; }                                                             \
        if (p + sizeof(T) <= RAMSIZE) {                                                                                \
            if (c) {                                                                                                   \
                dtouch(a, p, true);                                                                                    \
            } else {                                                                                                   \
                if (ares) { cost(C_UNC, 4); } else { write_past(); }                                                   \
                newer(p);                                                                                              \
            }                                                                                                          \
            T x = conv(v);                                                                                             \
            memcpy(ram + p, &x, sizeof(T));                                                                            \
            return true;                                                                                               \
        }                                                                                                              \
        if (sizeof(T) == 4) {                                                                                          \
            io_write(p, (u32)v);                                                                                       \
        } else if (sizeof(T) == 8) {                                                                                   \
            io_write(p, (u32)((u64)v >> 32));                                                                          \
            io_write(p + 4, (u32)v);                                                                                   \
        }                                                                                                              \
        return true;                                                                                                   \
    }
    STORER(u8, s8_, ID) STORER(u16, s16_, B16) STORER(u32, s32_, B32) STORER(u64, s64_, B64)

    /* ---- the FPU (FR 0: a double in two) ---- */
    static float fs(int i) {
    float x;
    memcpy(&x, &f[i], 4);
    return x;
}
static double fd(int i) {
    u64 v = (u64)f[i | 1] << 32 | f[i & ~1];
    double x;
    memcpy(&x, &v, 8);
    return x;
}
static void fsset(int i, float x) {
    if (x != x) {
        u32 v = 0x7FBFFFFF;
        f[i] = v;
        return;
    }
    if (fabsf(x) < 1.17549435e-38f && x != 0) { x = x < 0 ? -0.0f : 0.0f; }
    memcpy(&f[i], &x, 4);
}
static void fdset(int i, double x) {
    u64 v;
    memcpy(&v, &x, 8);
    if (x != x) { v = 0x7FF7FFFFFFFFFFFFull; }
    f[i | 1] = (u32)(v >> 32);
    f[i & ~1] = (u32)v;
}
static u64 fl(int i) { return (u64)f[i | 1] << 32 | f[i & ~1]; }
static void flset(int i, u64 v) {
    f[i | 1] = (u32)(v >> 32);
    f[i & ~1] = (u32)v;
}
static double rnd(double x, int mode) {
    return mode == 0 ? nearbyint(x) : mode == 1 ? trunc(x) : mode == 2 ? ceil(x) : floor(x);
}

#define SX(v) ((u64)(s64)(s32)(v))
static u32 ZframeBegin;
/* What the link's mailbox in RAM (n64/src/link_ares.c, at MAILBOX) is given as each frame begins: PACKETS' next lot (its
 * bytes' count, then its bytes), from the first again after the last; and what the console sent is taken. */
static u8 *packets;
static size_t packetsSize, packetsAt;
static u32 mailbox;
static void link_frame(void) {
    if (packets == NULL) { return; }
    u32 *m = (u32 *)(ram + mailbox), head = B32(m[3]), n = B32(*(u32 *)(packets + packetsAt));
    m[2] = m[1];
    for (u32 k = 0; k < n; k++) { ram[mailbox + 32 + 0x4000 + (head + k) % 0x4000] = packets[packetsAt + 4 + k]; }
    m[3] = B32(head + n);
    packetsAt += 4 + n;
    if (packetsAt >= packetsSize) { packetsAt = 0; }
}

/* ---- linked consoles in step ----
 * STEP=FILE:K:N: console K of N (0 hosts, the others join it, each LATE seconds of theirs, 5, after the one before), each a process of its own, their
 * links' datagrams passed as relay.py passes them, through FILE, which all of them map. Every 2 ms of theirs each waits for the others, and what one
 * sends has come DELAY of those later (4). So a game with several players is the same each time, however busy the computer is, and as quick as it can
 * run it. MAILBOX: the ROM's gN64LinkMailbox. PASS=0: the host's computer passes nothing on itself, as the app up to v0.2.0 (step_pass). (step.sh runs them.) */
enum { STEP_MOST = 8, STEP_RING = 1 << 20, STEP_CYCLES = 187500 };
struct Step {
    _Atomic u32 reached[STEP_MOST];
    struct StepRing { /* what one has sent another: when it's to come (4 bytes), its length (2), peer (1), 0, and its bytes */
        _Atomic u32 head;
        u8 bytes[STEP_RING];
    } sent[STEP_MOST][STEP_MOST];
};
static struct Step *stepped;
static int stepMe, stepCount;
static u32 stepNow, stepDelay = 4, stepTails[STEP_MOST], stepOut, stepIn;
static u64 stepJoins;
static bool stepReady, stepPassNone;
static u8 stepWaits[1 << 20]; /* what's to go into this one's ring, as it's there */
static size_t stepWaiting;
static void step_wait(u8 peer, const u8 *d, u32 n) {
    if (stepWaiting + 3 + n > sizeof(stepWaits)) { return; }
    u8 *to = stepWaits + stepWaiting;
    to[0] = n >> 8, to[1] = n, to[2] = peer;
    memcpy(to + 3, d, n);
    stepWaiting += 3 + n;
}
static void step_put(int to, u8 peer, const u8 *d, u32 n) {
    struct StepRing *ring = &stepped->sent[stepMe][to];
    u32 head = atomic_load(&ring->head), due = stepNow + stepDelay;
    u8 before[8] = {due >> 24, due >> 16, due >> 8, due, n >> 8, n, peer};
    for (u32 i = 0; i < 8 + n; i++) { ring->bytes[(head + i) % STEP_RING] = i < 8 ? before[i] : d[i - 8]; }
    atomic_store(&ring->head, head + 8 + n);
}
static u32 stepTypes[256], stepBytes; /* what it has sent this second, by coopdx's packets' types (src/pc/network/packets/packet.h) */
static void step_send(int to, u8 peer, const u8 *d, u32 n) {
    stepTypes[n != 0 ? d[0] : 255]++;
    stepBytes += n;
    step_put(to, peer, d, n);
}
/* What the host's app passes on itself of what a guest sends (netplay/app/src/passing.rs): where its player is, to those in the same area, the host's console's
 * no more to be passed on by it; and the guests' pings of each other, which it doesn't have (false) */
static struct { bool in, known, asked[STEP_MOST]; u8 area[5], player, sent[STEP_MOST][8]; } stepGuests[STEP_MOST];
static bool step_pass(int from, u8 *d, u32 n) {
    if (n == 17 && (d[0] == 25 || d[0] == 26)) { /* to a level, an area */
        u8 to[5] = {d[6], d[8], d[9], d[10], d[12]};
        memcpy(stepGuests[from].area, to, 5);
        stepGuests[from].in = true;
    } else if (n > 14 && !memcmp(d, "\1\0\0\3\377", 5)) {
        memcpy(stepGuests[from].area, d + 5, 5);
        stepGuests[from].player = d[10];
        stepGuests[from].in = stepGuests[from].known = true;
        for (int k = 1; k < stepCount; k++) {
            if (k != from && stepGuests[k].in && !memcmp(stepGuests[k].area, d + 5, 5)) { step_put(k, 0, d, n); }
        }
        d[3] ^= 2, d[n - 4] ^= 2;
    } else if (n == 18 && !memcmp(d, "\26\0\0", 3) && d[4] != 0) {
        for (int k = 1; k < stepCount; k++) {
            if (!stepGuests[k].known || stepGuests[k].player != d[4]) { continue; }
            memcpy(stepGuests[k].sent[from], d + 6, 8);
            stepGuests[k].asked[from] = true;
            step_put(k, 0, d, n);
        }
        return false;
    } else if (n == 18 && !memcmp(d, "\27\0\0", 3)) {
        for (int k = 1; k < stepCount; k++) {
            if (!stepGuests[from].asked[k] || memcmp(stepGuests[from].sent[k], d + 6, 8)) { continue; }
            stepGuests[from].asked[k] = false;
            step_put(k, 0, d, n);
            return false;
        }
    }
    return true;
}
static void step_exchange(void) { /* relay.py's Console.exchange, and its routing */
    u32 *m = (u32 *)(ram + mailbox);
    if (B32(m[0]) != 0x434C4E4B) {
        stepReady = false;
        return;
    }
    if (!stepReady) {
        if (cyc < stepJoins) { return; }
        stepReady = true;
        stepOut = B32(m[2]), stepIn = B32(m[3]);
        stepWaiting = 0;
        char role[16];
        int n = snprintf(role, sizeof(role), stepMe == 0 ? "\2host" : "\3join%d", stepMe);
        step_wait(0xFE, (u8 *)role, n);
        step_wait(0xFE, (u8 *)"\6K7QX-2M4P", 10);
    }
    const u8 *out = ram + mailbox + 32;
    u8 *in = ram + mailbox + 32 + 0x4000;
    for (u32 head = B32(m[1]); stepOut != head;) {
        u8 d[0x4000];
        u32 n = out[stepOut % 0x4000] << 8 | out[(stepOut + 1) % 0x4000];
        u8 peer = out[(stepOut + 2) % 0x4000];
        for (u32 i = 0; i < n && i < sizeof(d); i++) { d[i] = out[(stepOut + 3 + i) % 0x4000]; }
        stepOut += 3 + n;
        if (peer == 0xFE) { continue; } /* the computer's */
        if (stepMe != 0) {
            step_send(0, stepMe, d, n);
        } else if (peer == 0xFD) { /* for several: how many, which, and it */
            for (u32 i = 0; i < d[0]; i++) {
                if (d[1 + i] < stepCount) { step_send(d[1 + i], 0, d + 1 + d[0], n - 1 - d[0]); }
            }
        } else if (peer < stepCount) {
            step_send(peer, 0, d, n);
        }
    }
    m[2] = B32(stepOut);
    size_t at = 0;
    for (u32 n; at < stepWaiting && 0x4000 - (stepIn - B32(m[4])) >= (n = 3 + (stepWaits[at] << 8 | stepWaits[at + 1])); at += n, stepIn += n) {
        for (u32 i = 0; i < n; i++) { in[(stepIn + i) % 0x4000] = stepWaits[at + i]; }
    }
    m[3] = B32(stepIn);
    memmove(stepWaits, stepWaits + at, stepWaiting -= at);
}
static void step_all(void) {
    evStep += (u64)STEP_CYCLES * quick;
    stepNow++;
    for (int from = 0; from < stepCount; from++) { /* what has come by now, sent before the others waited here last */
        struct StepRing *ring = &stepped->sent[from][stepMe];
        for (u32 head = atomic_load(&ring->head); stepTails[from] != head;) {
            u8 before[8], d[0x4000];
            for (u32 i = 0; i < 8; i++) { before[i] = ring->bytes[(stepTails[from] + i) % STEP_RING]; }
            u32 due = before[0] << 24 | before[1] << 16 | before[2] << 8 | before[3], n = before[4] << 8 | before[5];
            if (due > stepNow) { break; }
            for (u32 i = 0; i < n; i++) { d[i] = ring->bytes[(stepTails[from] + 8 + i) % STEP_RING]; }
            stepTails[from] += 8 + n;
            if (stepReady && (stepMe != 0 || stepPassNone || step_pass(from, d, n))) { step_wait(before[6], d, n); }
        }
    }
    step_exchange();
    if (stepNow % 16 == 0) { fflush(logf_); }
    if (stepNow % 500 == 0) {
        fprintf(logf_, "step: second %u, sent %u bytes:", stepNow / 500, stepBytes);
        for (int k = 0; k < 256; k++) {
            if (stepTypes[k] != 0) { fprintf(logf_, " %d:%u", k, stepTypes[k]); }
        }
        fprintf(logf_, "\n");
        memset(stepTypes, 0, sizeof(stepTypes));
        stepBytes = 0;
    }
    atomic_store(&stepped->reached[stepMe], stepNow);
    for (int k = 0; k < stepCount; k++) {
        for (u32 i = 0; atomic_load(&stepped->reached[k]) < stepNow; i++) { /* (a sleep is some ms, however short it's asked to be) */
            if (i > 200000) {
                usleep(50);
            } else if (i > 2000) {
                sched_yield();
            }
        }
    }
}
static void step_begin(void) {
    char file[1024];
    if (getenv("STEP") == NULL || sscanf(getenv("STEP"), "%1023[^:]:%d:%d", file, &stepMe, &stepCount) != 3 || stepCount > STEP_MOST) { return; }
    int f = open(file, O_RDWR | O_CREAT, 0644);
    if (f < 0 || ftruncate(f, sizeof(struct Step)) != 0) {
        perror(file);
        exit(1);
    }
    stepped = mmap(NULL, sizeof(struct Step), PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
    mailbox = strtoul(getenv("MAILBOX"), NULL, 16) & 0x7FFFFF;
    if (getenv("DELAY")) { stepDelay = atoi(getenv("DELAY")); }
    stepPassNone = getenv("PASS") && atoi(getenv("PASS")) == 0;
    stepJoins = (u64)((getenv("LATE") ? atof(getenv("LATE")) : 5) * stepMe * 93750000) * quick;
    evStep = cyc + (u64)STEP_CYCLES * quick;
}

static int frames, warm;
static u64 frameStart[256];
static int nbegun;
static u64 idle, limit = 93750000ull * 12;
static void bad(u32 w, const char *why) {
    fprintf(stderr, "%s: %08x at %08x (%s), cycle %llu\n", why, w, excPc, names[fn_of(excPc)], cyc);
    for (int i = st->n - 1; i >= 0 && i > st->n - 12; i--) {
        fprintf(stderr, "  %s from %08x\n", names[st->s[i].n->fn], st->s[i].ra);
    }
    exit(1);
}

/* ---- the debug server, as much as the tests' tools ask of Ares's (GDB's protocol) ---- */
static int listener = -1, client = -1;
static char asked[1 << 16];
static size_t nasked;
static u32 breaks[8];
static int nbreaks;
static bool halted, step;
static u64 looked, began; /* when it last looked, in cycles; the clock's time as it started, in ns */
static u64 clock_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000ull + t.tv_nsec;
}
static void serve_at(int port) {
    struct sockaddr_in6 a = {.sin6_family = AF_INET6, .sin6_port = htons(port), .sin6_addr = in6addr_loopback};
    int on = 1;
    listener = socket(AF_INET6, SOCK_STREAM, 0);
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    if (bind(listener, (struct sockaddr *)&a, sizeof(a)) || listen(listener, 4)) {
        perror("the debug server's port");
        exit(1);
    }
    fcntl(listener, F_SETFL, O_NONBLOCK);
}
static void answer(const char *body) {
    static char out[1 << 16];
    u8 sum = 0;
    for (const char *c = body; *c; c++) { sum += *c; }
    size_t n = snprintf(out, sizeof(out), "$%s#%02x", body, sum), at = 0;
    while (at < n) {
        ssize_t k = write(client, out + at, n - at);
        if (k > 0) {
            at += k;
        } else if (errno != EAGAIN) {
            return;
        }
    }
}
static u8 peek(u32 a) {
    a &= 0x1FFFFFFF;
    return a < RAMSIZE ? ram[a] : 0;
}
static void request(char *q) {
    static char out[1 << 16];
    u32 a = 0, n = 0;
    char *o = out;
    *o = 0;
    switch (q[0]) {
        case 'c': halted = false; return;
        case 's':
            halted = false;
            step = true;
            return;
        case 'q': answer("PacketSize=4000"); return;
        case 'm':
            sscanf(q, "m%x,%x", &a, &n);
            if ((a & 0x1FFFFFFF) >= RAMSIZE && n == 4) {
                sprintf(out, "%08x", io_read(a & 0x1FFFFFFF));
            } else {
                for (u32 k = 0; k < n && k < 0x4000; k++) { o += sprintf(o, "%02x", peek(a + k)); }
            }
            answer(out);
            return;
        case 'M': {
            char *d = strchr(q, ':');
            sscanf(q, "M%x,%x", &a, &n);
            for (u32 k = 0; d && k < n; k++) {
                unsigned v;
                sscanf(d + 1 + 2 * k, "%2x", &v);
                if ((a + k & 0x1FFFFFFF) < RAMSIZE) { ram[a + k & 0x1FFFFFFF] = v; }
            }
            answer("OK");
            return;
        }
        case 'Z':
            sscanf(q, "Z0,%x", &a);
            if (nbreaks < 8) { breaks[nbreaks++] = a; }
            answer("OK");
            return;
        case 'z':
            sscanf(q, "z0,%x", &a);
            for (int k = 0; k < nbreaks; k++) {
                if (breaks[k] == a) { breaks[k--] = breaks[--nbreaks]; }
            }
            answer("OK");
            return;
        case 'p': /* (only its place is asked) */
            sprintf(out, "%016llx", SX(pc));
            answer(out);
            return;
        case 'g': {
            u64 x[71];
            for (int k = 0; k < 32; k++) { x[k] = r[k]; }
            u64 others[] = {cp0[12], lo, hi, SX(cp0[8]), cp0[13], SX(pc)};
            for (int k = 0; k < 6; k++) { x[32 + k] = others[k]; }
            for (int k = 0; k < 32; k++) { x[38 + k] = k % 2 == 0 ? fl(k) : 0; }
            x[70] = fcsr;
            for (int k = 0; k < 71; k++) { o += sprintf(o, "%016llx", x[k]); }
            answer(out);
            return;
        }
        default: answer("");
    }
}
/* what has come; and the console no faster than it is */
static void look(void) {
    looked = cyc;
    do {
        int next = accept(listener, NULL, NULL);
        if (next >= 0) {
            int on = 1;
            if (client >= 0) { close(client); }
            client = next;
            nasked = 0;
            setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
            fcntl(client, F_SETFL, O_NONBLOCK);
        }
        ssize_t n = client >= 0 ? read(client, asked + nasked, sizeof(asked) - 1 - nasked) : -1;
        if (n == 0) { /* gone: it runs on */
            close(client);
            client = -1;
            halted = false;
        } else if (n > 0) {
            nasked += n;
            asked[nasked] = 0;
            for (;;) {
                char *a = memchr(asked, '$', nasked), *z = a ? memchr(a, '#', asked + nasked - a) : NULL;
                if (z == NULL || z + 3 > asked + nasked) { break; }
                *z = 0;
                request(a + 1);
                nasked -= z + 3 - asked;
                memmove(asked, z + 3, nasked + 1);
            }
        } else if (halted) {
            usleep(200);
        }
    } while (halted);
    if (step || getenv("FAST")) { return; }
    s64 ahead = (s64)((double)cyc / 0.09375) - (s64)(clock_ns() - began);
    if (ahead > 1000000) {
        usleep(ahead / 1000);
    } else if (ahead < -100000000) { /* (it was held up: no hurrying after) */
        began -= ahead;
    }
}

static void names_load(const char *path);
static int profiles;
/* The names of its functions, those of the mods' scripts too, as they are now: names.py makes them of its RAM, in DIR/NAME-K.syms, and says where a
 * frame begins and which thread runs */
static void profile_begin(void) {
    const char *name = strrchr(profileAt, '=') + 1;
    char path[600], what[1400];
    profileAsked = false;
    profiles++;
    snprintf(path, sizeof(path), "%s-%d.ram", name, profiles);
    FILE *o = fopen(path, "wb");
    fwrite(ram, 1, RAMSIZE, o);
    fclose(o);
    snprintf(what, sizeof(what), "%s %s-%d", getenv("PROFILE_SYMS"), name, profiles);
    FILE *i = popen(what, "r");
    if (i == NULL || fscanf(i, "%x %x", &ZframeBegin, &runningThread) != 2) { fprintf(stderr, "no names: %s\n", what), exit(1); }
    pclose(i);
    snprintf(path, sizeof(path), "%s-%d.syms", name, profiles);
    names_load(path);
    if (getenv("TRACE")) { /* one in so many of its frames for the placing tools, as trace.sh's */
        traceEvery = traceEveryData = atoi(getenv("TRACE"));
        if (strchr(getenv("TRACE"), ':')) { traceEveryData = atoi(strchr(getenv("TRACE"), ':') + 1); }
        tracing = tracingData = false;
        snprintf(path, sizeof(path), "%s-%d.itrace", name, profiles);
        itrace = fopen(path, "wb");
        snprintf(path, sizeof(path), "%s-%d.dtrace", name, profiles);
        dtrace = fopen(path, "wb");
    }
}
static void run(void) {
    bool take = false, pendingLink = false, pendingJump = false;
    u32 target = 0, pendingRa = 0; /* a branch's, its delay slot running */
    for (;;) {
        if (cyc >= now_next) {
            events();
            if (profileAsked && booted) { profile_begin(); }
        }
        if (pc == polls && !take && now_next > cyc) { cyc = now_next; }
        if (listener >= 0 && !take) {
            bool stop = step;
            step = false;
            for (int k = 0; k < nbreaks; k++) { stop |= pc == breaks[k]; }
            if (stop) {
                halted = true;
                answer("S05");
            }
            if (stop || cyc - looked > 30000) {
                u32 was = pc;
                look();
                if (stop && step && was == pc) { /* one instruction, wherever it leads, and then this again */
                }
            }
        }
        if (cyc > limit) {
            fprintf(stderr,
                    "past the limit: at %08x %s, thread %s, frames %d; mi %x mask %x status %08x cause %08x; events pi "
                    "%llu si %llu vi %llu sp %llu dp %llu ai %d\n",
                    pc, names[fn_of(pc)], names[st->s[0].n->fn], nbegun, miIntr, miMask, cp0[12], cp0[13], evPi, evSi,
                    evVi, evSp, evDp, nAi);
            bad(0, "limit");
        }
        if (!take && (cp0[12] & 7) == 1) {
            u32 ip = cp0[13] & 0x8300;
            if (miIntr & miMask) { ip |= 0x400; }
            if (ip & cp0[12] & 0xFF00) {
                delay = false;
                excPc = pc;
                cp0[13] = (cp0[13] & ~0x7C00u) | (ip & 0x7C00);
                exception(0, 0x80000180u);
                excepted = false;
                continue;
            }
        }
        if (!take && pc == ZframeBegin && st != &exc) {
            if (booted) { /* a profile's first */
                booted = false;
                memset(&root, 0, sizeof(root));
                root.fn = name_id("all");
                nstacks = nbegun = 0;
                st = stack_of(rd32raw(runningThread));
                cur = kid(&root, name_id("thread 5: the game's"));
                st->s[st->n++] = (Frame){0, cur};
                frames = getenv("FRAMES") ? atoi(getenv("FRAMES")) : 240;
                warm = 1;
            }
            if (nbegun < 256) { frameStart[nbegun] = cyc; }
            nbegun++;
            gFrameNo = nbegun;
            link_frame();
            if (itrace && measuring && tracing) {
                u32 z[2] = {0, 0};
                fwrite(z, 4, 2, itrace);
            }
            if (traceEvery != 0) {
                tracing = nbegun > warm && (nbegun - warm - 1) % traceEvery == 0;
                tracingData = nbegun > warm && (nbegun - warm - 1) % traceEveryData == 0;
            }
            if (nbegun == warm + 1) {
                measuring = true;
                idle = 0;
            }
            if (nbegun == warm + frames + 1) { return; }
        }
        excPc = pc;
        delay = take;
        excepted = false;
        u32 p;
        bool c;
        if (!translate(pc, &p, &c, false)) {
            take = false;
            continue;
        }
        u32 ii = pc >> 5 & 511;
        if ((!ares || looks_up(p)) && itag[ii] != p >> 5) {
            itag[ii] = p >> 5;
            waits_for_writes();
            cost(C_IMISS, ICOST);
            if (measuring && pc >= 0x80000000u) { ipcm[(pc & 0x7FFFFF) >> 2]++; }
        }
        if (itrace && measuring && tracing) {
            static u32 run[2];
            if (run[1] != pc) {
                if (run[0]) { fwrite(run, 4, 2, itrace); }
                run[0] = pc;
            }
            run[1] = pc + 4;
        }
        u32 w = B32(*(u32 *)(ram + p));
        if (w == 0x1000FFFF && !take && *(u32 *)(ram + p + 4) == 0 && now_next > cyc + 2) { /* the idle thread's `for (;;)`: to what's next */
            u64 wait = now_next - cyc;
            u32 most = listener >= 0 ? 20000 : 100000000; /* (who asks waits for no longer) */
            cost(C_INS, (wait < most ? wait : most) & ~1u);
            continue;
        }
        cost(C_INS, 1);
        u32 op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31;
        if (!ares) { /* a word used by what's next after its load (or in its place there), a load or store right after a store */
            static u32 loaded, stored;
            if (loaded && (rs == loaded || rt == loaded) && op != 17) { cost(C_INS, 1); }
            if (stored && op >= 32) { cost(C_INS, 1); }
            loaded = op >= 32 && op < 40 || op == 55 ? rt : 0;
            stored = op >= 40 && op < 47 || op == 57 || op == 61 || op == 63;
        }
        s32 im = (s16)w;
        u32 ui = w & 0xFFFF;
        u32 next = pc + 4, ea = (u32)r[rs] + im;
        bool br = false, likelyNot = false;
        u32 bt = pc + 4 + im * 4;
        bool linked = false;
#define BR(cond)                                                                                                       \
    { br = (cond); }
        if ((op == 17 || op == 49 || op == 53 || op == 57 || op == 61) && !(cp0[12] & 0x20000000)) {
            exception(11, 0x80000180u); /* a thread's first use of the FPU, by which its registers are kept from then */
            cp0[13] = (cp0[13] & ~0x30000000u) | 0x10000000;
            take = false;
            continue;
        }
        switch (op) {
            case 0:
                switch (w & 63) {
                    case 0: r[rd] = SX((u32)r[rt] << sa); break;
                    case 2: r[rd] = SX((u32)r[rt] >> sa); break;
                    case 3: r[rd] = SX((s64)r[rt] >> sa); break;
                    case 4: r[rd] = SX((u32)r[rt] << (r[rs] & 31)); break;
                    case 6: r[rd] = SX((u32)r[rt] >> (r[rs] & 31)); break;
                    case 7: r[rd] = SX((s64)r[rt] >> (r[rs] & 31)); break;
                    case 8:
                        br = true;
                        bt = (u32)r[rs];
                        break;
                    case 9: {
                        u32 t = (u32)r[rs];
                        r[rd] = SX(pc + 8);
                        br = true;
                        bt = t;
                        linked = true;
                        break;
                    }
                    case 12: exception(8, 0x80000180u); break;
                    case 13: bad(w, "break");
                    case 15: break;
                    case 16: r[rd] = hi; break;
                    case 17: hi = r[rs]; break;
                    case 18: r[rd] = lo; break;
                    case 19: lo = r[rs]; break;
                    case 20: r[rd] = r[rt] << (r[rs] & 63); break;
                    case 22: r[rd] = r[rt] >> (r[rs] & 63); break;
                    case 23: r[rd] = (u64)((s64)r[rt] >> (r[rs] & 63)); break;
                    case 24: {
                        s64 v = (s64)(s32)r[rs] * (s32)r[rt];
                        lo = SX(v);
                        hi = SX(v >> 32);
                        cost(C_SLOW, 4);
                        break;
                    }
                    case 25: {
                        u64 v = (u64)(u32)r[rs] * (u32)r[rt];
                        lo = SX(v);
                        hi = SX(v >> 32);
                        cost(C_SLOW, 4);
                        break;
                    }
                    case 26: {
                        s32 a = (s32)r[rs], b = (s32)r[rt];
                        if (b == 0) {
                            lo = SX(a < 0 ? 1 : -1);
                            hi = SX(a);
                        } else {
                            lo = SX((s64)a / b);
                            hi = SX((s64)a % b);
                        }
                        cost(C_SLOW, 36);
                        break;
                    }
                    case 27: {
                        u32 a = (u32)r[rs], b = (u32)r[rt];
                        if (b == 0) {
                            lo = SX(-1);
                            hi = SX(a);
                        } else {
                            lo = SX(a / b);
                            hi = SX(a % b);
                        }
                        cost(C_SLOW, 36);
                        break;
                    }
                    case 28: {
                        __int128 v = (__int128)(s64)r[rs] * (s64)r[rt];
                        lo = (u64)v;
                        hi = (u64)(v >> 64);
                        cost(C_SLOW, 7);
                        break;
                    }
                    case 29: {
                        unsigned __int128 v = (unsigned __int128)r[rs] * r[rt];
                        lo = (u64)v;
                        hi = (u64)(v >> 64);
                        cost(C_SLOW, 7);
                        break;
                    }
                    case 30: {
                        s64 a = (s64)r[rs], b = (s64)r[rt];
                        if (b == 0) {
                            lo = a < 0 ? 1 : -1;
                            hi = a;
                        } else if (a == INT64_MIN && b == -1) {
                            lo = a;
                            hi = 0;
                        } else {
                            lo = a / b;
                            hi = a % b;
                        }
                        cost(C_SLOW, 68);
                        break;
                    }
                    case 31: {
                        u64 a = r[rs], b = r[rt];
                        if (b == 0) {
                            lo = -1;
                            hi = a;
                        } else {
                            lo = a / b;
                            hi = a % b;
                        }
                        cost(C_SLOW, 68);
                        break;
                    }
                    case 32:
                    case 33: r[rd] = SX((u32)r[rs] + (u32)r[rt]); break;
                    case 34:
                    case 35: r[rd] = SX((u32)r[rs] - (u32)r[rt]); break;
                    case 36: r[rd] = r[rs] & r[rt]; break;
                    case 37: r[rd] = r[rs] | r[rt]; break;
                    case 38: r[rd] = r[rs] ^ r[rt]; break;
                    case 39: r[rd] = ~(r[rs] | r[rt]); break;
                    case 42: r[rd] = (s64)r[rs] < (s64)r[rt]; break;
                    case 43: r[rd] = r[rs] < r[rt]; break;
                    case 44:
                    case 45: r[rd] = r[rs] + r[rt]; break;
                    case 46:
                    case 47: r[rd] = r[rs] - r[rt]; break;
                    case 48:
                        if ((s64)r[rs] >= (s64)r[rt]) { bad(w, "trap"); }
                        break;
                    case 52:
                        if (r[rs] == r[rt]) { bad(w, "trap"); }
                        break;
                    case 56: r[rd] = r[rt] << sa; break;
                    case 58: r[rd] = r[rt] >> sa; break;
                    case 59: r[rd] = (u64)((s64)r[rt] >> sa); break;
                    case 60: r[rd] = r[rt] << (sa + 32); break;
                    case 62: r[rd] = r[rt] >> (sa + 32); break;
                    case 63: r[rd] = (u64)((s64)r[rt] >> (sa + 32)); break;
                    default: bad(w, "unknown special");
                }
                break;
            case 1: {
                bool t = (rt & 1) ? (s64)r[rs] >= 0 : (s64)r[rs] < 0;
                if (rt & 16) {
                    r[31] = SX(pc + 8);
                    linked = true;
                }
                br = t;
                if ((rt & 2) && !t) { likelyNot = true; }
                if (rt & 0xC) { bad(w, "unknown regimm"); }
                break;
            }
            case 2:
                br = true;
                bt = (pc + 4 & 0xF0000000u) | (w & 0x3FFFFFF) << 2;
                break;
            case 3:
                br = true;
                bt = (pc + 4 & 0xF0000000u) | (w & 0x3FFFFFF) << 2;
                r[31] = SX(pc + 8);
                linked = true;
                break;
            case 4: BR(r[rs] == r[rt]) break;
            case 5: BR(r[rs] != r[rt]) break;
            case 6: BR((s64)r[rs] <= 0) break;
            case 7: BR((s64)r[rs] > 0) break;
            case 20: BR(r[rs] == r[rt]) likelyNot = !br; break;
            case 21: BR(r[rs] != r[rt]) likelyNot = !br; break;
            case 22: BR((s64)r[rs] <= 0) likelyNot = !br; break;
            case 23: BR((s64)r[rs] > 0) likelyNot = !br; break;
            case 8:
            case 9: r[rt] = SX((u32)r[rs] + im); break;
            case 10: r[rt] = (s64)r[rs] < (s64)im; break;
            case 11: r[rt] = r[rs] < (u64)(s64)im; break;
            case 12: r[rt] = r[rs] & ui; break;
            case 13: r[rt] = r[rs] | ui; break;
            case 14: r[rt] = r[rs] ^ ui; break;
            case 15: r[rt] = SX(ui << 16); break;
            case 16:
                switch (rs) {
                    case 0:
                    case 1:
                        if (rd == 9) {
                            r[rt] = SX(countBase + (u32)(cyc / 2 / quick));
                        } else {
                            u32 v = cp0[rd];
                            if (rd == 13 && (miIntr & miMask)) { v |= 0x400; }
                            r[rt] = SX(v);
                        }
                        break;
                    case 4:
                    case 5:
                        cp0[rd] = (u32)r[rt];
                        if (rd == 9) { countBase = (u32)r[rt] - (u32)(cyc / 2 / quick); }
                        if (rd == 11) {
                            cp0[13] &= ~0x8000u;
                            timer_set();
                        }
                        break;
                    default:
                        switch (w & 63) {
                            case 1: {
                                int i = cp0[0] & 31;
                                cp0[5] = tlb[i].mask;
                                cp0[10] = tlb[i].hi;
                                cp0[2] = tlb[i].lo0;
                                cp0[3] = tlb[i].lo1;
                                break;
                            }
                            case 2:
                            case 6: {
                                int i = (w & 63) == 2 ? cp0[0] & 31 : rand() & 31;
                                tlb[i].mask = cp0[5];
                                tlb[i].hi = cp0[10];
                                tlb[i].lo0 = cp0[2];
                                tlb[i].lo1 = cp0[3];
                                break;
                            }
                            case 8: {
                                cp0[0] = 0x80000000u;
                                for (int i = 0; i < 32; i++) {
                                    u32 m = tlb[i].mask | 0x1FFF;
                                    if ((cp0[10] & ~m) == (tlb[i].hi & ~m)) { cp0[0] = i; }
                                }
                                break;
                            }
                            case 24:
                                pc = cp0[14];
                                jumped = true;
                                cp0[12] &= ~2u;
                                take = false;
                                if (booted) { continue; }
                                if (inTlb) {
                                    inTlb = false;
                                    st->n--;
                                    cur = st->s[st->n - 1].n;
                                } else {
                                    st = stack_of(rd32raw(runningThread));
                                    if (st->n == 0) {
                                        char b[64];
                                        snprintf(b, 64, "thread %u: %s", rd32raw(st->thread + 0x14), names[fn_of(pc)]);
                                        cur = kid(&root, name_id(b));
                                        st->s[st->n++] = (Frame){0, cur};
                                    }
                                    cur = st->s[st->n - 1].n;
                                }
                                continue;
                            default: bad(w, "unknown cop0");
                        }
                }
                break;
            case 17: {
                int fmt = rs, ft = rt, fsr = rd, fdr = sa;
                if (fmt == 0) {
                    r[rt] = SX(f[fsr]);
                    break;
                }
                if (fmt == 1) {
                    r[rt] = fl(fsr);
                    break;
                }
                if (fmt == 2) {
                    r[rt] = fsr == 31 ? SX(fcsr) : 0xB00;
                    break;
                }
                if (fmt == 4) {
                    f[fsr] = (u32)r[rt];
                    break;
                }
                if (fmt == 5) {
                    flset(fsr, r[rt]);
                    break;
                }
                if (fmt == 6) {
                    if (fsr == 31) { fcsr = (u32)r[rt]; }
                    break;
                }
                if (fmt == 8) {
                    bool cc = fcsr >> 23 & 1;
                    br = (rt & 1) ? cc : !cc;
                    if ((rt & 2) && !br) { likelyNot = true; }
                    break;
                }
                int fn = w & 63;
                if (fmt == 16) {
                    float a = fs(fsr), b = fs(ft);
                    switch (fn) {
                        case 0:
                            fsset(fdr, a + b);
                            cost(C_SLOW, ares ? 4 : 2);
                            break;
                        case 1:
                            fsset(fdr, a - b);
                            cost(C_SLOW, ares ? 4 : 2);
                            break;
                        case 2:
                            fsset(fdr, a * b);
                            cost(C_SLOW, 4);
                            break;
                        case 3:
                            fsset(fdr, a / b);
                            cost(C_SLOW, 28);
                            break;
                        case 4:
                            fsset(fdr, sqrtf(a));
                            cost(C_SLOW, 28);
                            break;
                        case 5: f[fdr] = f[fsr] & 0x7FFFFFFF; break;
                        case 6: f[fdr] = f[fsr]; break;
                        case 7: f[fdr] = f[fsr] ^ 0x80000000u; break;
                        case 8:
                        case 9:
                        case 10:
                        case 11:
                            flset(fdr, (u64)(s64)rnd(a, fn & 3));
                            cost(C_SLOW, 4);
                            break;
                        case 12:
                        case 13:
                        case 14:
                        case 15:
                            f[fdr] = (u32)(s32)rnd(a, fn & 3);
                            cost(C_SLOW, 4);
                            break;
                        case 33: fdset(fdr, a); break;
                        case 36:
                            f[fdr] = (u32)(s32)rnd(a, fcsr & 3);
                            cost(C_SLOW, 4);
                            break;
                        case 37:
                            flset(fdr, (u64)(s64)rnd(a, fcsr & 3));
                            cost(C_SLOW, 4);
                            break;
                        default:
                            if (fn >= 48) {
                                bool un = a != a || b != b, eq = !un && a == b, lt = !un && a < b;
                                bool v = ((fn & 1) && un) || ((fn & 2) && eq) || ((fn & 4) && lt);
                                fcsr = v ? fcsr | 1u << 23 : fcsr & ~(1u << 23);
                                if (ares) { cost(C_SLOW, 2); }
                                break;
                            }
                            bad(w, "unknown fpu s");
                    }
                    break;
                }
                if (fmt == 17) {
                    double a = fd(fsr), b = fd(ft);
                    switch (fn) {
                        case 0:
                            fdset(fdr, a + b);
                            cost(C_SLOW, ares ? 4 : 2);
                            break;
                        case 1:
                            fdset(fdr, a - b);
                            cost(C_SLOW, ares ? 4 : 2);
                            break;
                        case 2:
                            fdset(fdr, a * b);
                            cost(C_SLOW, ares ? 9 : 7);
                            break;
                        case 3:
                            fdset(fdr, a / b);
                            cost(C_SLOW, 57);
                            break;
                        case 4:
                            fdset(fdr, sqrt(a));
                            cost(C_SLOW, 57);
                            break;
                        case 5: {
                            u32 l = f[fsr & ~1], h = f[fsr | 1];
                            f[fdr & ~1] = l;
                            f[fdr | 1] = h & 0x7FFFFFFF;
                            break;
                        }
                        case 6: {
                            u64 v = fl(fsr);
                            flset(fdr, v);
                            break;
                        }
                        case 7: {
                            u64 v = fl(fsr);
                            flset(fdr, v ^ 1ull << 63);
                            break;
                        }
                        case 8:
                        case 9:
                        case 10:
                        case 11:
                            flset(fdr, (u64)(s64)rnd(a, fn & 3));
                            cost(C_SLOW, 4);
                            break;
                        case 12:
                        case 13:
                        case 14:
                        case 15:
                            f[fdr] = (u32)(s32)rnd(a, fn & 3);
                            cost(C_SLOW, 4);
                            break;
                        case 32:
                            fsset(fdr, (float)a);
                            cost(C_SLOW, 1);
                            break;
                        case 36:
                            f[fdr] = (u32)(s32)rnd(a, fcsr & 3);
                            cost(C_SLOW, 4);
                            break;
                        case 37:
                            flset(fdr, (u64)(s64)rnd(a, fcsr & 3));
                            cost(C_SLOW, 4);
                            break;
                        default:
                            if (fn >= 48) {
                                bool un = a != a || b != b, eq = !un && a == b, lt = !un && a < b;
                                bool v = ((fn & 1) && un) || ((fn & 2) && eq) || ((fn & 4) && lt);
                                fcsr = v ? fcsr | 1u << 23 : fcsr & ~(1u << 23);
                                if (ares) { cost(C_SLOW, 2); }
                                break;
                            }
                            bad(w, "unknown fpu d");
                    }
                    break;
                }
                if (fmt == 20) {
                    s32 a = (s32)f[fsr];
                    if (fn == 32) {
                        fsset(fdr, (float)a);
                    } else if (fn == 33) {
                        fdset(fdr, a);
                    } else {
                        bad(w, "unknown fpu w");
                    }
                    cost(C_SLOW, 4);
                    break;
                }
                if (fmt == 21) {
                    s64 a = (s64)fl(fsr);
                    if (fn == 32) {
                        fsset(fdr, (float)a);
                    } else if (fn == 33) {
                        fdset(fdr, (double)a);
                    } else {
                        bad(w, "unknown fpu l");
                    }
                    cost(C_SLOW, 4);
                    break;
                }
                bad(w, "unknown fpu");
            }
            case 24:
            case 25: r[rt] = r[rs] + (s64)im; break;
            case 26: {
                u64 v;
                if (l64(ea & ~7u, &v)) {
                    int s = 8 * (ea & 7);
                    r[rt] = s ? (v << s) | (r[rt] & ((1ull << s) - 1)) : v;
                }
                break;
            }
            case 27: {
                u64 v;
                if (l64(ea & ~7u, &v)) {
                    int s = 8 * (7 - (ea & 7));
                    r[rt] = s ? (v >> s) | (r[rt] & ~(~0ull >> s)) : v;
                }
                break;
            }
            case 32: {
                u8 v;
                if (l8(ea, &v)) { r[rt] = (u64)(s64)(s8)v; }
                break;
            }
            case 36: {
                u8 v;
                if (l8(ea, &v)) { r[rt] = v; }
                break;
            }
            case 33: {
                u16 v;
                if (ea & 1) { bad(w, "unaligned"); }
                if (l16(ea, &v)) { r[rt] = (u64)(s64)(s16)v; }
                break;
            }
            case 37: {
                u16 v;
                if (ea & 1) { bad(w, "unaligned"); }
                if (l16(ea, &v)) { r[rt] = v; }
                break;
            }
            case 35: {
                u32 v;
                if (ea & 3) { bad(w, "unaligned"); }
                if (l32(ea, &v)) { r[rt] = SX(v); }
                break;
            }
            case 39: {
                u32 v;
                if (l32(ea, &v)) { r[rt] = v; }
                break;
            }
            case 34: {
                u32 v;
                if (l32(ea & ~3u, &v)) {
                    int s = 8 * (ea & 3);
                    r[rt] = SX((v << s) | ((u32)r[rt] & ((1u << s) - 1)));
                }
                break;
            }
            case 38: {
                u32 v;
                if (l32(ea & ~3u, &v)) {
                    int s = 8 * (3 - (ea & 3));
                    u32 m = s ? ~(0xFFFFFFFFu >> s) : 0;
                    r[rt] = SX((v >> s) | ((u32)r[rt] & m));
                }
                break;
            }
            case 55: {
                u64 v;
                if (ea & 7) { bad(w, "unaligned"); }
                if (l64(ea, &v)) { r[rt] = v; }
                break;
            }
            case 40: s8_(ea, (u8)r[rt]); break;
            case 41:
                if (ea & 1) { bad(w, "unaligned"); }
                s16_(ea, (u16)r[rt]);
                break;
            case 43:
                if (ea & 3) { bad(w, "unaligned"); }
                s32_(ea, (u32)r[rt]);
                break;
            case 63: s64_(ea, r[rt]); break;
            case 42: {
                u32 v;
                if (l32(ea & ~3u, &v)) {
                    int s = 8 * (ea & 3);
                    u32 m = 0xFFFFFFFFu >> s;
                    s32_(ea & ~3u, (v & ~m) | ((u32)r[rt] >> s));
                }
                break;
            }
            case 46: {
                u32 v;
                if (l32(ea & ~3u, &v)) {
                    int s = 8 * (3 - (ea & 3));
                    u32 m = 0xFFFFFFFFu << s;
                    s32_(ea & ~3u, (v & ~m) | ((u32)r[rt] << s));
                }
                break;
            }
            case 44: {
                u64 v;
                if (l64(ea & ~7u, &v)) {
                    int s = 8 * (ea & 7);
                    u64 m = ~0ull >> s;
                    s64_(ea & ~7u, (v & ~m) | (r[rt] >> s));
                }
                break;
            }
            case 45: {
                u64 v;
                if (l64(ea & ~7u, &v)) {
                    int s = 8 * (7 - (ea & 7));
                    u64 m = ~0ull << s;
                    s64_(ea & ~7u, (v & ~m) | (r[rt] << s));
                }
                break;
            }
            case 47: {
                u32 p2;
                bool c2;
                int which = rt & 3, how = rt >> 2;
                if (which == 1) {
                    u32 i = ea >> 4 & 511;
                    if (how >= 4) {
                        if (!translate(ea, &p2, &c2, false)) { break; }
                        if (dtag[i] != p2 >> 4 && how != 3) { break; }
                    }
                    if (how == 0 || how == 5 || how == 6) {
                        if (ddirty[i]) {
                            cost(C_WB, WCOST);
                            if (dold[i]) { old("an old line written back over what's newer", dtag[i] << 4); }
                            dold[i] = 0;
                        }
                        ddirty[i] = 0;
                        if (how != 6) { dtag[i] = ~0u; }
                    } else if (how == 4) {
                        ddirty[i] = 0;
                        dtag[i] = ~0u;
                    } else if (how == 3) {
                        if (translate(ea, &p2, &c2, false)) {
                            if (dtag[i] != p2 >> 4 && ddirty[i]) {
                                cost(C_WB, WCOST);
                                if (dold[i]) { old("an old line written back over what's newer", dtag[i] << 4); }
                            }
                            dold[i] = 0;
                            dtag[i] = p2 >> 4;
                            ddirty[i] = 1;
                        }
                    }
                } else if (which == 0) {
                    u32 i = ea >> 5 & 511;
                    if (how == 0) {
                        itag[i] = ~0u;
                    } else if (how == 4) {
                        if (translate(ea, &p2, &c2, false)) {
                            if (itag[i] == p2 >> 5) { itag[i] = ~0u; }
                            memset(blockOf + ((p2 & 0x7FFFE0) >> 2), 0, 32);
                        }
                    }
                }
                break;
            }
            case 49: {
                u32 v;
                if (l32(ea, &v)) { f[rt] = v; }
                break;
            }
            case 53: {
                u64 v;
                if (l64(ea, &v)) { flset(rt, v); }
                break;
            }
            case 57: s32_(ea, f[rt]); break;
            case 61: s64_(ea, fl(rt)); break;
            default: bad(w, "unknown");
        }
        r[0] = 0;
        if (excepted) {
            take = false;
            continue;
        }
        if (take) { /* that was the delay slot */
            u32 from = pc;
            pc = target;
            take = false;
            jumped = pendingJump;
            went(from, target, pendingLink, pendingRa);
            continue;
        }
        if (br) {
            take = true;
            target = bt;
            pendingLink = linked;
            pendingJump = op == 2 || op == 3 || op == 0;
            pendingRa = pc + 8;
            pc = next;
            continue;
        }
        if (likelyNot) {
            pc += 8;
            cost(C_INS, 0);
            continue;
        }
        pc = next;
    }
}

/* ---- the report ---- */
static void dump(Node *n, FILE *o, int depth) { /* the tree: depth, calls, own costs, name */
    fprintf(o, "%d %llu", depth, n->calls);
    for (int i = 0; i < C_N; i++) { fprintf(o, " %llu", n->c[i]); }
    fprintf(o, " %s\n", names[n->fn]);
    for (Node *k = n->kids; k; k = k->next) { dump(k, o, depth + 1); }
}
static u64 g64(FILE *i) {
    u64 v;
    if (fread(&v, 8, 1, i) != 1) { exit(1); }
    return v;
}
static void costs_set(void) {
    blockOf = calloc(RAMSIZE / 4, 4);
    blockEnd = calloc(RAMSIZE / 4, 4);
    if (getenv("COSTS") && !strcmp(getenv("COSTS"), "console")) {
        ares = false;
        DCOST = 40, WCOST = 36;
    }
}
static void names_load(const char *path) {
    char line[512];
    FILE *i = fopen(path, "r");
    if (entry_ram == NULL) {
        entry_ram = calloc(RAMSIZE / 4, 1);
        entry_win = calloc(WINSIZE / 4, 1);
    } else { /* (the last profile's: a mod's function may be elsewhere) */
        memset(fn_ram, 0, sizeof(fn_ram));
        memset(fn_win, 0, WINSIZE);
        memset(entry_ram, 0, RAMSIZE / 4);
        memset(entry_win, 0, WINSIZE / 4);
    }
    while (fgets(line, sizeof(line), i)) {
        u32 a, z;
        char n[400];
        if (sscanf(line, "%x %x %399[^\n]", &a, &z, n) != 3) { continue; } /* each name once: its ids by hand */
        names = realloc(names, sizeof(char *) * (nnames + 1));
        names[nnames] = strdup(n);
        int id = nnames++;
        for (u32 x = a; x < z; x += 4) {
            if (x >= 0x80000000u && x < 0x80000000u + RAMSIZE) {
                fn_ram[(x & 0x7FFFFF) >> 2] = id;
                if (x == a) { entry_ram[(x & 0x7FFFFF) >> 2] = 1; }
            } else if (x >= WIN && x < WIN + WINSIZE) {
                fn_win[(x - WIN) >> 2] = id;
                if (x == a) { entry_win[(x - WIN) >> 2] = 1; }
            }
        }
    }
    fclose(i);
}
static int boot(const char *path, int port) { /* as the boot code leaves it: the ROM's first megabyte at its entry point */
    FILE *i = fopen(path, "rb");
    if (i == NULL) { return 1; }
    fseek(i, 0, SEEK_END);
    romsize = ftell(i);
    rewind(i);
    rom = malloc(romsize + 8);
    if (fread(rom, 1, romsize, i) != romsize) { return 1; }
    fclose(i);
    int save = getenv("SAVE") ? open(getenv("SAVE"), O_RDWR | O_CREAT, 0644) : -1;
    if (save >= 0 && ftruncate(save, sizeof(noSave)) == 0) { sram = mmap(NULL, sizeof(noSave), PROT_READ | PROT_WRITE, MAP_SHARED, save, 0); }
    ram = calloc(1, RAMSIZE + 16);
    fn_win = calloc(WINSIZE / 4, 4);
    costs_set();
    dpc = calloc(RAMSIZE / 4, 4);
    dpcw = calloc(WINSIZE / 4, 4);
    ipcm = calloc(RAMSIZE / 4, 4);
    name_id("?");
    booted = true;
    logf_ = stdout;
    limit = ~0ull;
    pc = B32(*(u32 *)(rom + 8));
    memcpy(ram + (pc & 0x7FFFFF), rom + 0x1000, 0x100000);
    u32 globals[] = {1, 0, 0xB0000000, 0, 0, 0, RAMSIZE}; /* osTvType on */
    for (int k = 0; k < 7; k++) { *(u32 *)(ram + 0x300 + 4 * k) = B32(globals[k]); }
    r[20] = 1;
    r[29] = SX(0xA4001FF0u);
    cp0[12] = 0x34000000;
    for (int k = 0; k < 512; k++) { itag[k] = dtag[k] = ~0u; }
    for (int k = 0; k < 32; k++) { tlb[k].hi = 0x80000000u + k * 0x2000; }
    cyc = 2;
    polls = getenv("POLLS") ? strtoul(getenv("POLLS"), NULL, 16) : 1; /* (none's there) */
    if (getenv("QUICK")) { viPeriod *= quick = atoi(getenv("QUICK")); }
    evVi = cyc + viPeriod + (getenv("SKEW") ? atoi(getenv("SKEW")) : 0);
    dumpAt = getenv("DUMP");
    step_begin();
    sched();
    if (port) { serve_at(port); }
    began = clock_ns();
    profileAt = getenv("PROFILE");
    for (;;) { /* (until a profile's end) */
        run();
        char name[600];
        snprintf(name, sizeof(name), "%s-%d.tree", strrchr(profileAt, '=') + 1, profiles);
        FILE *o = fopen(name, "w");
        fprintf(o, "frames %d\n", frames);
        dump(&root, o, 0);
        fclose(o);
        if (itrace) { fclose(itrace), itrace = NULL; }
        if (dtrace) { fclose(dtrace), dtrace = NULL; }
        booted = true;
        measuring = false;
        ZframeBegin = 0;
        st = NULL;
    }
}
int main(int argc, char **argv) { /* SNAP ROM SYMS OUT.tree [frames] [warm] [itrace] [gfx ms] [dp ms] */
    if (argc > 2 && !strcmp(argv[1], "boot")) { return boot(argv[2], argc > 3 ? atoi(argv[3]) : 0); }
    FILE *i = fopen(argv[1], "rb");
    ram = malloc(RAMSIZE + 16);
    for (int k = 0; k < 32; k++) { r[k] = g64(i); }
    cp0[12] = (u32)g64(i);
    lo = g64(i);
    hi = g64(i);
    cp0[8] = (u32)g64(i);
    cp0[13] = (u32)g64(i);
    pc = (u32)g64(i);
    for (int k = 0; k < 32; k += 1) {
        u64 v = g64(i);
        if (k % 2 == 0) {
            f[k] = (u32)v;
            f[k + 1] = (u32)(v >> 32);
        }
    }
    fcsr = (u32)g64(i);
    cp0[13] &= ~0xFF00u;
    miMask = (u32)g64(i);
    miIntr = (u32)g64(i) & 0x3F;
    countBase = (u32)g64(i);
    u32 ai = (u32)g64(i);
    runningThread = (u32)g64(i);
    ZframeBegin = (u32)g64(i);
    u32 pairs = (u32)g64(i), los = (u32)g64(i);
    spStatus = (u32)g64(i) & 0x7FE3;
    taskType = (u32)g64(i);
    g64(i);
    u32 busy = (u32)g64(i); /* the PI, and the RDP with the last frame */
    if (busy & 1) { evPi = 5000; }
    fprintf(stderr, "at %08x: sp %x, task %u, mi %x of %x, ai %u at %u Hz\n", pc, spStatus, taskType, miIntr, miMask,
            ai, aiFreq);
    if (fread(ram, 1, RAMSIZE, i) != RAMSIZE) { return 1; }
    fclose(i);
    i = fopen(argv[2], "rb");
    fseek(i, 0, SEEK_END);
    romsize = ftell(i);
    rewind(i);
    rom = malloc(romsize + 8);
    if (fread(rom, 1, romsize, i) != romsize) { return 1; }
    fclose(i);
    fn_win = calloc(WINSIZE / 4, 4);
    costs_set();
    dpc = calloc(RAMSIZE / 4, 4);
    dpcw = calloc(WINSIZE / 4, 4);
    ipcm = calloc(RAMSIZE / 4, 4);
    name_id("?");
    char line[512];
    names_load(argv[3]);
    frames = argc > 5 ? atoi(argv[5]) : 1;
    warm = argc > 6 ? atoi(argv[6]) : 1;
    if (argc > 7 && argv[7][0] != '-') { itrace = fopen(argv[7], "wb"); }
    if (argc > 8) { gfxCost = (u64)(atof(argv[8]) * 93750); }
    if (argc > 9) { dpAfter = (u64)(atof(argv[9]) * 93750); }
    if (getenv("DTRACE")) { dtrace = fopen(getenv("DTRACE"), "wb"); }
    if (getenv("PACKETS") && (i = fopen(getenv("PACKETS"), "rb"))) {
        mailbox = strtoul(getenv("MAILBOX"), NULL, 16) & 0x7FFFFF;
        packets = malloc(1 << 20);
        packetsSize = fread(packets, 1, 1 << 20, i);
        fclose(i);
        if (packetsSize == 0) { packets = NULL; }
    }
    logf_ = stderr;
    for (int k = 0; k < 512; k++) { itag[k] = dtag[k] = ~0u; }
    for (int k = 0; k < 32; k++) {
        tlb[k].hi = pairs ? rd32raw(pairs + 4 * k) : 0;
        if (tlb[k].hi == 0) { tlb[k].hi = 0x80000000u + k * 0x2000; }
        tlb[k].lo0 = los ? rd32raw(los + 8 * k) : 1;
        tlb[k].lo1 = los ? rd32raw(los + 8 * k + 4) : 1;
    }
    cyc = 2;
    evVi = cyc + viPeriod / 2;
    if (ai) {
        nAi = 1;
        evAi[0] = cyc + (u64)ai / 4 * 93750000 / aiFreq;
    }
    if (!(spStatus & 1)) {
        spRunning = true;
        spEnd = evSp = cyc + 93750;
    }
    evDp = busy & 2 ? cyc + 93750 : 0;
    sched();
    root.fn = name_id("all");
    st = stack_of(rd32raw(runningThread));
    cur = kid(&root, name_id("thread 5: the game's"));
    st->s[st->n++] = (Frame){0, cur};
    run();
    FILE *o = fopen(argv[4], "w");
    fprintf(o, "frames %d", frames);
    for (int k = 0; k < nbegun && k < 256; k++) { fprintf(o, " %llu", frameStart[k]); }
    fprintf(o, "\n");
    dump(&root, o, 0);
    fclose(o);
    snprintf(line, sizeof(line), "%s.dmiss", argv[4]);
    o = fopen(line, "w");
    for (u32 k = 0; k < RAMSIZE / 4; k++) {
        if (dpc[k] || ipcm[k]) { fprintf(o, "%x %u %u\n", 0x80000000u + 4 * k, dpc[k], ipcm[k]); }
    }
    for (u32 k = 0; k < WINSIZE / 4; k++) {
        if (dpcw[k]) { fprintf(o, "%x %u 0\n", WIN + 4 * k, dpcw[k]); }
    }
    fclose(o);
    snprintf(line, sizeof(line), "%s.regions", argv[4]);
    o = fopen(line, "w");
    for (u32 k = 0; k < RAMSIZE >> 8; k++) {
        if (dregion[k].n) { fprintf(o, "%x %llu\n", 0x80000000u + (k << 8), dregion[k].n); }
    }
    fclose(o);
    fprintf(stderr, "%u TLB misses\n", tlbMiss);
    return 0;
}
