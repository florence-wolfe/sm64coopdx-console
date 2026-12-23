/* n64sim SNAP ROM SYMS TREE [FRAMES] [WARM] [ITRACE] [GFX_MS] [DP_MS]: the console's CPU run from a snapshot of it
 * (snap.py: its registers, TLB and RAM as a frame begins), for WARM frames and then FRAMES that are counted, with its
 * caches and times as Ares has them, and where the time goes: the tree of calls, each with its instructions and what it
 * waited for (rep.py). Some 8% below what Ares takes for the same frames, evenly. ITRACE gets the runs of code, the
 * environment's DTRACE each word read and written: what the placing tools read. The RCP's timing is made up (a graphics
 * task takes GFX_MS); its interrupts and DMA come, so the OS's threads run as they do. For trace.sh. */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
static u32 ICOST = 48, DCOST = 40, WCOST = 40;
static void cost(int k, u32 n) {
    cyc += n;
    if (measuring) { cur->c[k] += n; }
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
static u32 miIntr, miMask, spStatus = 3, piDram, piCart, siDram, aiFreq = 32000;
static u64 evPi, evSi, evVi, evSp, evDp, evAi[2], evTimer;
static int nAi; /* cycle numbers, 0: none */
static u64 viPeriod = 93750000 / 60;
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
static void sched(void) {
    u64 n = ~0ull;
    u64 e[] = {evPi, evSi, evVi, evSp, evDp, nAi ? evAi[0] : 0, evTimer};
    for (int i = 0; i < 7; i++) {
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
    if (evSp && cyc >= evSp) {
        evSp = 0;
        spStatus |= 3;
        miIntr |= SPI;
        if (spStatus & 0x80) {
            spStatus |= 0x100;
            spStatus &= ~0x80u;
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
    sched();
}
static void timer_set(void) {
    u32 c = countBase + (u32)(cyc / 2);
    u32 d = cp0[11] - c;
    evTimer = cyc + 2 * (u64)d;
    sched();
}
static u32 io_read(u32 a) {
    cost(C_UNC, 20);
    if (a >= 0x10000000 && a < 0x1FC00000) {
        cost(C_UNC, 100);
        if (a - 0x10000000 + 4 <= romsize) { return B32(*(u32 *)(rom + a - 0x10000000)); }
        if (a == 0x13FF0000) { return 0x49533634; }
        return 0;
    }
    switch (a) {
        case 0x04040010: return spStatus;
        case 0x04040014: return 0;
        case 0x04040018: return 0;
        case 0x04080000: return 0;
        case 0x0410000C: return 0;
        case 0x04300008: return miIntr;
        case 0x0430000C: return miMask;
        case 0x04400010: return (u32)((cyc % viPeriod) * 525 / viPeriod) & ~1u;
        case 0x04500004: return nAi ? (u32)((evAi[0] - cyc) * aiFreq / 93750000) * 4 & ~7u : 0;
        case 0x0450000C: return (nAi == 2 ? 0x80000001u : 0) | (nAi ? 0x40000000u : 0);
        case 0x04600010: return (evPi ? 1 : 0) | (miIntr & PII ? 8 : 0);
        case 0x04800018: return (evSi ? 1 : 0) | (miIntr & SII ? 0x1000 : 0);
    }
    return 0;
}
static void sp_start(void) {
    u64 c;
    if (taskType == 1) {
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
static void io_write(u32 a, u32 v) {
    cost(C_UNC, 10);
    if (a >= 0x13FF0020 && a < 0x13FF0020 + sizeof(isv)) {
        *(u32 *)(isv + (a - 0x13FF0020)) = B32(v);
        return;
    }
    if (a == 0x13FF0014) {
        if (!quiet) { fwrite(isv, 1, v < sizeof(isv) ? v : sizeof(isv), logf_); }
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
        case 0x04400010: miIntr &= ~VII; return;
        case 0x04500004:
            if (v && nAi < 2) {
                u64 d = (u64)(v & ~7u) / 4 * 93750000 / aiFreq;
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
            for (int i = 0; i + 8 <= 32; i += 8) {
                if (p[i + 1] == 1 && p[i + 2] == 4) { memset(p + i + 4, 0, 4); }
            }
            evSi = cyc + 60000;
            sched();
            return;
        }
        case 0x04800010:
            evSi = cyc + 14000;
            sched();
            return;
        case 0x04800018: miIntr &= ~SII; return;
    }
}

/* ---- memory ---- */
static u32 itag[512], dtag[512];
static u8 ddirty[512];
static bool delay;
static u32 excPc; /* the instruction running, for an exception */
static bool excepted;
static FILE *itrace;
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
    excepted = true;
    if (vec == 0x80000000u || (code == 2 && (cp0[8] >> 24) == 0x7F)) {
        inTlb = true;
        push(0, name_id("(TLB miss)"));
    } else {
        before = st;
        exc.n = 0;
        st = &exc;
        cur = kid(&root, name_id("(exceptions)"));
        if (measuring) { cur->calls++; }
        st->s[st->n++] = (Frame){0, cur};
    }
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
    if (dtrace && measuring) {
        u32 x[2] = {(a & 0x7FFFFFFFu) >> 2 | (store ? 0x80000000u : 0), excPc};
        fwrite(x, 4, 2, dtrace);
    }
    u32 i = a >> 4 & 511, t = p >> 4;
    if (dtag[i] != t) {
        if (ddirty[i]) {
            cost(C_WB, WCOST);
            ddirty[i] = 0;
        }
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
                cost(C_UNC, 30);                                                                                       \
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
                cost(C_UNC, 5);                                                                                        \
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

static void run(void) {
    bool take = false, pendingLink = false;
    u32 target = 0, pendingRa = 0; /* a branch's, its delay slot running */
    for (;;) {
        if (cyc >= now_next) { events(); }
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
            if (nbegun < 256) { frameStart[nbegun] = cyc; }
            nbegun++;
            gFrameNo = nbegun;
            if (itrace && measuring) {
                u32 z[2] = {0, 0};
                fwrite(z, 4, 2, itrace);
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
        if (itag[ii] != p >> 5) {
            itag[ii] = p >> 5;
            cost(C_IMISS, ICOST);
            if (measuring && pc >= 0x80000000u) { ipcm[(pc & 0x7FFFFF) >> 2]++; }
        }
        if (itrace && measuring) {
            static u32 run[2];
            if (run[1] != pc) {
                if (run[0]) { fwrite(run, 4, 2, itrace); }
                run[0] = pc;
            }
            run[1] = pc + 4;
        }
        u32 w = B32(*(u32 *)(ram + p));
        cost(C_INS, 1);
        u32 op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31;
        s32 im = (s16)w;
        u32 ui = w & 0xFFFF;
        u32 next = pc + 4, ea = (u32)r[rs] + im;
        bool br = false, likelyNot = false;
        u32 bt = pc + 4 + im * 4;
        bool linked = false;
#define BR(cond)                                                                                                       \
    { br = (cond); }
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
                            r[rt] = SX(countBase + (u32)(cyc / 2));
                        } else {
                            u32 v = cp0[rd];
                            if (rd == 13 && (miIntr & miMask)) { v |= 0x400; }
                            r[rt] = SX(v);
                        }
                        break;
                    case 4:
                    case 5:
                        cp0[rd] = (u32)r[rt];
                        if (rd == 9) { countBase = (u32)r[rt] - (u32)(cyc / 2); }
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
                                cp0[12] &= ~2u;
                                take = false;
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
                            cost(C_SLOW, 2);
                            break;
                        case 1:
                            fsset(fdr, a - b);
                            cost(C_SLOW, 2);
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
                            cost(C_SLOW, 2);
                            break;
                        case 1:
                            fdset(fdr, a - b);
                            cost(C_SLOW, 2);
                            break;
                        case 2:
                            fdset(fdr, a * b);
                            cost(C_SLOW, 7);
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
                        if (ddirty[i]) { cost(C_WB, WCOST); }
                        ddirty[i] = 0;
                        if (how != 6) { dtag[i] = ~0u; }
                    } else if (how == 4) {
                        ddirty[i] = 0;
                        dtag[i] = ~0u;
                    } else if (how == 3) {
                        if (translate(ea, &p2, &c2, false)) {
                            if (dtag[i] != p2 >> 4 && ddirty[i]) { cost(C_WB, WCOST); }
                            dtag[i] = p2 >> 4;
                            ddirty[i] = 1;
                        }
                    }
                } else if (which == 0) {
                    u32 i = ea >> 5 & 511;
                    if (how == 0) {
                        itag[i] = ~0u;
                    } else if (how == 4) {
                        if (translate(ea, &p2, &c2, false) && itag[i] == p2 >> 5) { itag[i] = ~0u; }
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
            went(from, target, pendingLink, pendingRa);
            continue;
        }
        if (br) {
            take = true;
            target = bt;
            pendingLink = linked;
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
int main(int argc, char **argv) { /* SNAP ROM SYMS OUT.tree [frames] [warm] [itrace] [gfx ms] [dp ms] */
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
    if (g64(i) & 1) { evPi = 5000; }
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
    entry_ram = calloc(RAMSIZE / 4, 1);
    entry_win = calloc(WINSIZE / 4, 1);
    dpc = calloc(RAMSIZE / 4, 4);
    dpcw = calloc(WINSIZE / 4, 4);
    ipcm = calloc(RAMSIZE / 4, 4);
    name_id("?");
    char line[512];
    i = fopen(argv[3], "r");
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
    frames = argc > 5 ? atoi(argv[5]) : 1;
    warm = argc > 6 ? atoi(argv[6]) : 1;
    if (argc > 7 && argv[7][0] != '-') { itrace = fopen(argv[7], "wb"); }
    if (argc > 8) { gfxCost = (u64)(atof(argv[8]) * 93750); }
    if (argc > 9) { dpAfter = (u64)(atof(argv[9]) * 93750); }
    if (getenv("DTRACE")) { dtrace = fopen(getenv("DTRACE"), "wb"); }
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
    evDp = 0;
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
