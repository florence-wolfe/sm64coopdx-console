/* rdpsim RAM ROOT [-k] [-o [-m MARGIN]] [-t N]: what a frame's display list gives the RDP, from the console's RAM as a frame's drawn
 * (n64sim's DUMP): ROOT is gGfxPools in its build's symbols. By render mode, its triangles, those the RSP drops, the rows and the
 * pixels of the others, how many pixels are drawn, how many triangles and rows nothing is seen of; and about how long the RDP
 * takes. That's from what a console's took for five of Flood's scenes, each drawn three ways (n64/src/rdp_try.c, December
 * 2026), within 2 ms: 190 cycles of its 62.5 MHz a triangle, 54 a row of one, however short, 3.5 a pixel drawn with its depth, 2 a
 * pixel tried in a mode that reads the picture (IM_RD), seen or not, and 6.3 ms a frame besides. -k: hidden is what the whole
 * frame hides, not what was drawn before. -o: a pack's level's pieces left out that are behind the frame's own depths, every 8th pixel's, MARGIN
 * (8) about them, as n64/src/hidden.c does. -t: the N lists of the master list with the most. F3DEX3's commands.
 * n64sim has it too (RDPSIM_IN, its RDP=1): each frame's list drawn as its task begins, for how long that takes and for the depths
 * that hidden.c has copied.
 * cc -O2 -o build/icache/rdpsim n64/tools/icache/rdpsim.c -lm; DUMPS=6 AFTER="fps level 127: measuring" DUMP="frames:=build/scene" FAST=1
 * build/icache/n64sim boot ROM; build/icache/rdpsim build/scene.1 $(sed -n 's/^f*\(8.*\) . gGfxPools$/\1/p' ROM.syms) -t 9 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef int32_t s32;
#define WIDTH 320
#define HEIGHT 240
#define STEP 8 /* hidden.c's */

static u8 *ram;
static u32 segments[16];
static u32 word(u32 a) { a &= 0x7FFFFF; return (u32) ram[a] << 24 | ram[a + 1] << 16 | ram[a + 2] << 8 | ram[a + 3]; }
static s16 half(u32 a) { a &= 0x7FFFFF; return ram[a] << 8 | ram[a + 1]; }
static u32 physical(u32 w) { return w >= 0x80000000u ? w & 0x1FFFFFFF : (segments[w >> 24 & 15] + (w & 0xFFFFFF)) & 0x1FFFFFFF; }

/* ---- the RSP's state ---- */
typedef struct { float m[4][4]; } Matrix;
typedef struct { float x, y, z, w; } Vertex;
static Matrix models[32], projection, both;
static int model;
static bool stale = true;
static Vertex vertices[64];
static float viewScale[3], viewMiddle[3];
static u32 geometry, modeLow, modeHigh, colorImage, depthImage, list;
static int left, top, right = WIDTH, bottom = HEIGHT; /* the scissor */

static Matrix times(const Matrix *a, const Matrix *b) {
    Matrix r;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            r.m[i][j] = 0;
            for (int k = 0; k < 4; k++) { r.m[i][j] += a->m[i][k] * b->m[k][j]; }
        }
    }
    return r;
}
static Matrix matrix_at(u32 a) {
    Matrix r;
    for (int i = 0; i < 16; i++) { r.m[i / 4][i % 4] = (s32) ((u32) (u16) half(a + 2 * i) << 16 | (u16) half(a + 32 + 2 * i)) / 65536.0f; }
    return r;
}
static Vertex transformed(u32 at) {
    if (stale) { both = times(&models[model], &projection); }
    stale = false;
    float in[4] = {half(at), half(at + 2), half(at + 4), 1}, out[4] = {0};
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) { out[j] += in[i] * both.m[i][j]; }
    }
    return (Vertex) {out[0], out[1], out[2], out[3]};
}
static Vertex on_screen(Vertex v) {
    return (Vertex) {viewMiddle[0] + v.x / v.w * viewScale[0], viewMiddle[1] - v.y / v.w * viewScale[1], viewMiddle[2] + v.z / v.w * viewScale[2], v.w};
}

/* ---- what's drawn, by render mode and by list ---- */
typedef struct { u32 key; long triangles, dropped, hidden, rows, hiddenRows, tried, drawn, rects; } Sum;
static Sum modes[256], lists[4096];
static int modeCount, listCount;
static float depths[HEIGHT][WIDTH], kept[HEIGHT][WIDTH];
static bool again;     /* a second time over the same depths (-k) */
static bool leavesOut; /* a second time, without the pieces the first's depths hide (-o) */
static int margin = 8, piecesOut, piecesIn;
static long budget;

static Sum *sum_of(Sum *sums, int *count, u32 key) {
    for (int i = 0; i < *count; i++) {
        if (sums[i].key == key) { return &sums[i]; }
    }
    sums[*count].key = key;
    return &sums[(*count)++];
}
#ifdef RDPSIM_IN
static Sum noList;
#define SUM_OF_LIST (&noList) /* (looking each triangle's up is most of the time) */
#else
#define SUM_OF_LIST sum_of(lists, &listCount, list)
#endif
static u32 mode_key(void) { return (modeLow & ~7) | (modeHigh >> 20 & 3); }

static void triangle_drawn(const Vertex *p, Sum *a, Sum *b) {
    float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
    if (area == 0) { return; }
    float across = ((p[1].z - p[0].z) * (p[2].y - p[0].y) - (p[2].z - p[0].z) * (p[1].y - p[0].y)) / area;
    float down = ((p[2].z - p[0].z) * (p[1].x - p[0].x) - (p[1].z - p[0].z) * (p[2].x - p[0].x)) / area;
    float slope = fabsf(across) + fabsf(down);
    float first = fminf(p[0].y, fminf(p[1].y, p[2].y)), last = fmaxf(p[0].y, fmaxf(p[1].y, p[2].y));
    bool compares = modeLow & 0x10, updates = modeLow & 0x20, decal = (modeLow & 0xC00) == 0xC00, through = (modeLow & 0xC00) == 0x800;
    long tried = 0, drawn = 0, rows = 0, hidden = 0;
    for (int y = fmaxf(floorf(first), top); y <= fminf(floorf(last), bottom - 1); y++) {
        float l = 1e9f, r = -1e9f; /* the ends of its four rows of samples */
        for (int k = 0; k < 4; k++) {
            float at = y + k / 4.0f + 0.125f;
            for (int e = 0; e < 3; e++) {
                const Vertex *q = &p[e], *s = &p[(e + 1) % 3];
                if ((q->y <= at) == (s->y <= at)) { continue; }
                float x = q->x + (s->x - q->x) * (at - q->y) / (s->y - q->y);
                l = fminf(l, x), r = fmaxf(r, x);
            }
        }
        int x0 = fmaxf(floorf(l), left), x1 = fminf(ceilf(r) - 1, right - 1);
        if (l > r || x0 > x1) { continue; }
        long before = drawn;
        for (int x = x0; x <= x1; x++) {
            float z = p[0].z + (x + 0.5f - p[0].x) * across + (y + 0.5f - p[0].y) * down, *there = &depths[y][x];
            if (compares && !(decal ? fabsf(z - *there) <= slope + 2 : through ? z < *there : z - slope <= *there + again)) { continue; }
            drawn++;
            if (updates && !again && z < *there + slope) { *there = z; }
        }
        rows++, tried += x1 - x0 + 1, hidden += drawn == before;
    }
    if (rows == 0) { return; }
    for (int i = 0; i < 2; i++, a = b) {
        a->triangles++, a->rows += rows, a->tried += tried, a->drawn += drawn, a->hidden += drawn == 0, a->hiddenRows += hidden;
    }
}

static void triangle(u32 w) {
    Sum *a = sum_of(modes, &modeCount, mode_key()), *b = SUM_OF_LIST;
    Vertex in[3] = {vertices[w >> 17 & 63], vertices[w >> 9 & 63], vertices[w >> 1 & 63]}, out[4];
    int n = 0, away = 31;
    for (int i = 0; i < 3; i++) {
        Vertex *v = &in[i], *next = &in[(i + 1) % 3];
        away &= (v->x > v->w) | (v->x < -v->w) << 1 | (v->y > v->w) << 2 | (v->y < -v->w) << 3 | (v->z > v->w) << 4;
        const float near = 0.01f;
        if (v->w > near) { out[n++] = *v; }
        if ((v->w > near) != (next->w > near)) {
            float t = (near - v->w) / (next->w - v->w);
            out[n++] = (Vertex) {v->x + (next->x - v->x) * t, v->y + (next->y - v->y) * t, v->z + (next->z - v->z) * t, near};
        }
    }
    float area = 0;
    for (int i = 0; i < n; i++) { out[i] = on_screen(out[i]); }
    for (int i = 1; i + 1 < n; i++) { area += (out[i].x - out[0].x) * (out[i + 1].y - out[0].y) - (out[i + 1].x - out[0].x) * (out[i].y - out[0].y); }
    if (away || n < 3 || area == 0 || ((geometry & 0x400) && area > 0) || ((geometry & 0x200) && area < 0)) { /* G_CULL_BACK, G_CULL_FRONT */
        a->dropped++, b->dropped++;
        return;
    }
    for (int i = 1; i + 1 < n; i++) { triangle_drawn((Vertex[3]) {out[0], out[i], out[i + 1]}, a, b); }
}

static void rectangle(u32 w0, u32 w1) {
    int more = (modeHigh >> 20 & 3) >= 2; /* the copy and fill modes have their last row and column */
    int x0 = (w1 >> 12 & 0xFFF) / 4, y0 = (w1 & 0xFFF) / 4, x1 = (w0 >> 12 & 0xFFF) / 4 + more, y1 = (w0 & 0xFFF) / 4 + more;
    x0 = x0 < left ? left : x0, y0 = y0 < top ? top : y0, x1 = x1 > right ? right : x1, y1 = y1 > bottom ? bottom : y1;
    if (x1 <= x0 || y1 <= y0) { return; }
    Sum *sums[2] = {sum_of(modes, &modeCount, mode_key() | 4), SUM_OF_LIST};
    for (int i = 0; i < 2; i++) { sums[i]->rects++, sums[i]->rows += y1 - y0, sums[i]->tried += (x1 - x0) * (y1 - y0), sums[i]->drawn += (x1 - x0) * (y1 - y0); }
}

/* Whether a piece's box, 8 corners at `at`, is behind all the depths kept of it and about it. */
static bool behind(u32 at) {
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, nearest = 1e9f;
    for (int i = 0; i < 8; i++) {
        Vertex v = transformed(at + 16 * i);
        if (v.w < 0.05f) { return false; }
        v = on_screen(v);
        x0 = fminf(x0, v.x), x1 = fmaxf(x1, v.x), y0 = fminf(y0, v.y), y1 = fmaxf(y1, v.y), nearest = fminf(nearest, v.z);
    }
    if (x1 < 0 || y1 < 0 || x0 >= WIDTH || y0 >= HEIGHT) { return false; } /* (the RSP drops it) */
    piecesIn++;
    for (int y = fmaxf(floorf((y0 - margin) / STEP), 0); y <= fminf(floorf((y1 + margin) / STEP), HEIGHT / STEP - 1); y++) {
        for (int x = fmaxf(floorf((x0 - margin) / STEP), 0); x <= fminf(floorf((x1 + margin) / STEP), WIDTH / STEP - 1); x++) {
            if (kept[y * STEP + STEP / 2][x * STEP + STEP / 2] >= nearest) { return false; }
        }
    }
    piecesOut++;
    return true;
}

static void set_mode(u32 *mode, u32 w0, u32 w1) {
    u32 n = (w0 & 0xFF) + 1, shift = 32 - (w0 >> 8 & 0xFF) - n, mask = (n == 32 ? ~0u : (1u << n) - 1) << shift;
    *mode = (*mode & ~mask) | (w1 & mask);
}

#ifdef RDPSIM_IN
void n64sim_newer(u32 line); /* the RDP wrote there */
/* hidden.c's copy of every STEPth pixel's depth, 16 bits each as the RDP keeps them */
static void copy_depths(u32 to) {
    for (int y = STEP / 2; y < HEIGHT; y += STEP) {
        for (int x = STEP / 2; x < WIDTH; x += STEP, to += 2) {
            float z = depths[y][x] * 131072 / viewScale[2];
            u32 depth = z < 0 ? 0 : (u32) z, ones = 0;
            while (ones < 7 && (depth & 0x20000 >> ones)) { ones++; }
            u32 kept = depths[y][x] > 1e8f ? 0xFFFC : (ones << 11 | (depth << (ones < 6 ? ones : 6) >> 6 & 0x7FF)) << 2;
            ram[to] = kept >> 8, ram[to + 1] = kept;
            if ((to & 15) == 0) { n64sim_newer(to); }
        }
    }
}
#endif

static u32 held; /* where the list has the RSP wait, a branch to itself (src/game/game_init.c's n64_picture_begin) */

static void run(u32 at, int depth) {
    while (budget-- > 0 && depth < 18) {
        u32 w0 = word(at), w1 = word(at + 4);
        at += 8;
        switch (w0 >> 24) {
            case 0x01: /* G_VTX */
                for (u32 i = 0, n = w0 >> 12 & 0xFF, first = (w0 >> 1 & 127) - n; i < n; i++) { vertices[(first + i) & 63] = transformed(physical(w1) + 16 * i); }
                break;
            case 0x03: { /* G_CULLDL */
                int away = 31;
                for (u32 i = (w0 & 0xFFFF) / 2; i <= (w1 & 0xFFFF) / 2; i++) {
                    Vertex *v = &vertices[i & 63];
                    away &= (v->x > v->w) | (v->x < -v->w) << 1 | (v->y > v->w) << 2 | (v->y < -v->w) << 3 | (v->z > v->w) << 4;
                }
                if (away) { return; }
                break;
            }
            case 0x05: triangle(w0); break;
            case 0x06: case 0x07: triangle(w0), triangle(w1); break;
            case 0xD8: model = model > (int) (w1 / 64) ? model - (int) (w1 / 64) : 0, stale = true; break;
            case 0xD9: geometry = (geometry & w0 & 0xFFFFFF) | w1; break;
            case 0xDA: { /* G_MTX: push 1, load 2, the projection's 4 */
                u32 how = (w0 & 0xFF) ^ 3;
                Matrix m = matrix_at(physical(w1));
                if (how & 4) {
                    projection = how & 2 ? m : times(&m, &projection);
                } else {
                    if (how & 1) { models[model + 1] = models[model], model++; }
                    models[model] = how & 2 ? m : times(&m, &models[model]);
                }
                stale = true;
                break;
            }
            case 0xDB: if ((w0 >> 16 & 0xFF) == 6) { segments[(w0 & 0xFFFF) / 4 & 15] = w1 & 0x1FFFFFFF; } break;
            case 0xDC: /* the viewport */
                for (int i = 0; (w0 & 0xFF) == 8 && i < 3; i++) {
                    viewScale[i] = fabsf(half(physical(w1) + 2 * i) / (i == 2 ? 1.0f : 4.0f));
                    viewMiddle[i] = half(physical(w1) + 8 + 2 * i) / (i == 2 ? 1.0f : 4.0f);
                }
                break;
            case 0xDE: {
                u32 to = physical(w1);
                if (depth == 0) { list = w1; }
                if (leavesOut && word(to) == 0x01008010 && word(to + 8) >> 24 == 0x03 && behind(physical(word(to + 4)))) { break; }
                if ((w0 >> 16 & 0xFF) && to == at - 8) {
                    held = to;
                    return;
                }
                if (w0 >> 16 & 0xFF) { at = to; break; }
                run(to, depth + 1);
                if (depth == 0) { list = 0; }
                break;
            }
            case 0xDF: return;
            case 0xE2: set_mode(&modeLow, w0, w1); break;
            case 0xE3: set_mode(&modeHigh, w0, w1); break;
            case 0xEF: modeHigh = w0 & 0xFFFFFF, modeLow = w1; break;
            case 0xE4: case 0xE5: rectangle(w0, w1); break;
            case 0xF6:
                for (int i = 0; colorImage == depthImage && !again && i < WIDTH * HEIGHT; i++) { depths[0][i] = 1e9f; }
                rectangle(w0, w1);
                break;
            case 0xED: left = (w0 >> 12 & 0xFFF) / 4, top = (w0 & 0xFFF) / 4, right = (w1 >> 12 & 0xFFF) / 4, bottom = (w1 & 0xFFF) / 4; break;
            case 0xFE: depthImage = physical(w1); break;
            case 0xFF:
                colorImage = physical(w1);
#ifdef RDPSIM_IN
                if ((w0 & 0xFFF) == WIDTH / STEP - 1) { copy_depths(colorImage); }
#endif
                break;
        }
    }
}

static double cycles(const Sum *s, bool byMode) { /* (a list's as if none read the picture) */
    bool depth = !byMode || s->key & 0x10, fill = byMode && (s->key & 4) && (s->key & 3) >= 2;
    return s->triangles * 190.5 + s->rows * 54.1 + (depth ? s->drawn * 3.5 + (byMode && s->key & 0x40 ? s->tried * 2.0 : 0) : s->tried * (fill ? 0.25 : 1.0));
}
static int by_cycles(const void *a, const void *b) {
    double x = cycles(a, false), y = cycles(b, false);
    return x < y ? 1 : x > y ? -1 : 0;
}

#ifdef RDPSIM_IN
/* A frame's list drawn, or as much of it as there is before the RSP is to wait: how many ms the RDP takes, as it does alone. */
static double whole(void) {
    double all = 393816;
    for (int i = 0; i < modeCount; i++) { all += cycles(&modes[i], true); }
    return all / 62500;
}
double rdpsim_frame(u8 *memory, u32 root) {
    ram = memory;
    memset(modes, 0, sizeof(modes)), memset(segments, 0, sizeof(segments));
    modeCount = model = 0;
    geometry = modeLow = modeHigh = list = 0;
    left = top = 0, right = WIDTH, bottom = HEIGHT;
    stale = true;
    budget = 400000;
    held = 0;
    run(root, 0);
    return whole();
}
/* and the rest */
double rdpsim_rest(void) {
    double was = whole();
    if (held != 0) { run(held + 8, 0); }
    return whole() - was;
}
#else
int main(int argc, char **argv) {
    int most = 0;
    bool all = false, pieces = false;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-k")) { all = true; }
        if (!strcmp(argv[i], "-o")) { pieces = true; }
        if (!strcmp(argv[i], "-m")) { margin = atoi(argv[++i]); }
        if (!strcmp(argv[i], "-t")) { most = atoi(argv[++i]); }
    }
    ram = malloc(0x800010);
    FILE *in = argc > 2 ? fopen(argv[1], "rb") : NULL;
    if (!in || fread(ram, 1, 0x800000, in) != 0x800000) {
        fprintf(stderr, "usage: rdpsim RAM ROOT [-k] [-o [-m MARGIN]] [-t N]\n");
        return 1;
    }
    for (int time = 0; time <= pieces + all; time++) {
        leavesOut = pieces && time > 0;
        again = all && time == pieces + all;
        if (leavesOut && time == 1) { memcpy(kept, depths, sizeof(kept)); }
        piecesOut = piecesIn = 0;
        memset(modes, 0, sizeof(modes)), memset(lists, 0, sizeof(lists)), memset(segments, 0, sizeof(segments));
        modeCount = listCount = model = 0;
        geometry = modeLow = modeHigh = list = 0;
        budget = 400000;
        run(strtoul(argv[2], NULL, 16) & 0x7FFFFF, 0);
    }
    Sum t = {0};
    double whole = 393816;
    printf("%-8s %6s %9s %7s %7s %6s %7s %7s %8s %8s\n", "mode", "cycles", "triangles", "dropped", "hidden", "rects", "rows", "hidden", "tried", "drawn");
    qsort(modes, modeCount, sizeof(Sum), by_cycles);
    for (int i = 0; i < modeCount; i++) {
        Sum *s = &modes[i];
        printf("%08x %6d %9ld %7ld %7ld %6ld %7ld %7ld %8ld %8ld\n", s->key & ~7, (s->key & 3) + 1, s->triangles, s->dropped, s->hidden, s->rects, s->rows, s->hiddenRows, s->tried, s->drawn);
        t.triangles += s->triangles, t.dropped += s->dropped, t.hidden += s->hidden, t.rects += s->rects, t.rows += s->rows, t.hiddenRows += s->hiddenRows, t.tried += s->tried, t.drawn += s->drawn;
        whole += cycles(s, true);
    }
    printf("%-15s %9ld %7ld %7ld %6ld %7ld %7ld %8ld %8ld\n", "all", t.triangles, t.dropped, t.hidden, t.rects, t.rows, t.hiddenRows, t.tried, t.drawn);
    printf("about %.1f ms of the RDP's", whole / 62500);
    if (leavesOut) { printf("; %d of the %d pieces on the screen left out", piecesOut, piecesIn); }
    printf("\n");
    qsort(lists, listCount, sizeof(Sum), by_cycles);
    for (int i = 0; i < most && i < listCount; i++) {
        Sum *s = &lists[i];
        printf("list %08x: %.2f ms; %ld triangles (%ld hidden), %ld rows (%ld hidden), %ld pixels, %ld drawn\n", s->key, cycles(s, false) / 62500, s->triangles, s->hidden, s->rows, s->hiddenRows, s->tried, s->drawn);
    }
    return 0;
}
#endif
