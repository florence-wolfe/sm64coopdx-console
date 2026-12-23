/* place.c: the best places in a cache for things of some lines each, by the accesses frames made to them in time; for
 * traces.py. What a move costs is exact: each of the cache's 512 lines has the accesses to what's there, as the frames
 * made them. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;
#define SETS 512
static u32 nlines, ntouch;
static u32 *tstart;
static u32 *times;
static float *weight; /* a time's weight (its frame's) */
typedef struct {
    u32 *t, *l;
    u32 n, cap;
} Set;
static Set sets[SETS];

void place_init(const u32 *seq, const float *w, u32 n, u32 lines) {
    nlines = lines;
    ntouch = n;
    tstart = calloc(lines + 2, 4);
    times = malloc(4 * (size_t)n + 4);
    weight = malloc(4 * (size_t)n + 4);
    memcpy(weight, w, 4 * (size_t)n);
    for (u32 i = 0; i < n; i++) { tstart[seq[i] + 1]++; }
    for (u32 i = 0; i < lines; i++) { tstart[i + 1] += tstart[i]; }
    u32 *at = malloc(4 * (size_t)(lines + 1));
    memcpy(at, tstart, 4 * (size_t)(lines + 1));
    for (u32 i = 0; i < n; i++) { times[at[seq[i]]++] = i; }
    free(at);
    for (int s = 0; s < SETS; s++) {
        free(sets[s].t);
        free(sets[s].l);
        memset(&sets[s], 0, sizeof(Set));
    }
}
void place_add(u32 s, u32 l) {
    Set *x = &sets[s];
    u32 n = tstart[l + 1] - tstart[l], *t = &times[tstart[l]];
    if (n == 0) { return; }
    u32 *nt = malloc(4 * (size_t)(x->n + n)), *nl = malloc(4 * (size_t)(x->n + n)), i = 0, j = 0, k = 0;
    while (i < x->n || j < n) {
        if (j == n || (i < x->n && x->t[i] < t[j])) {
            nt[k] = x->t[i];
            nl[k++] = x->l[i++];
        } else {
            nt[k] = t[j++];
            nl[k++] = l;
        }
    }
    free(x->t);
    free(x->l);
    x->t = nt;
    x->l = nl;
    x->n = k;
}
void place_remove(u32 s, u32 l) {
    Set *x = &sets[s];
    u32 k = 0;
    for (u32 i = 0; i < x->n; i++) {
        if (x->l[i] != l) {
            x->t[k] = x->t[i];
            x->l[k++] = x->l[i];
        }
    }
    x->n = k;
}
double place_misses(u32 s) {
    Set *x = &sets[s];
    double m = 0;
    u32 last = ~0u;
    for (u32 i = 0; i < x->n; i++) {
        if (x->l[i] != last) {
            m += weight[x->t[i]];
            last = x->l[i];
        }
    }
    return m;
}
/* the first of x's at or after t, from i on */
static u32 from(const Set *x, u32 i, u32 t) {
    u32 step = 1, n = x->n;
    if (i >= n || x->t[i] >= t) { return i; }
    while (i + step < n && x->t[i + step] < t) {
        i += step;
        step *= 2;
    }
    u32 lo = i, hi = i + step < n ? i + step : n;
    while (lo + 1 < hi) {
        u32 m = (lo + hi) / 2;
        if (x->t[m] < t) {
            lo = m;
        } else {
            hi = m;
        }
    }
    return hi;
}
/* the misses more with line l in set s too */
static double cost(const Set *x, u32 l) {
    u32 a = tstart[l], z = tstart[l + 1], i = 0;
    double m = 0;
    u32 lasti = ~0u;
    for (u32 k = a; k < z; k++) {
        u32 t = times[k];
        i = from(x, i, t);
        if (k == a || i != lasti) {
            m += weight[t];
            if (i > 0 && i < x->n && x->l[i - 1] == x->l[i]) { m += weight[x->t[i]]; }
        }
        lasti = i;
    }
    return m;
}
typedef struct {
    const u32 *lines;
    u32 n;
    int s0, s1;
    double *out;
} Job;
static void *work(void *p) {
    Job *j = p;
    for (int s = j->s0; s < j->s1; s++) {
        for (u32 k = 0; k < j->n; k++) { j->out[k * SETS + s] = cost(&sets[s], j->lines[k]); }
    }
    return NULL;
}
/* out: for each place 0..511 of a function's first line, the misses more; lines: its (none of them in a set) */
void place_costs(const u32 *lines, u32 n, double *out, int threads) {
    double *c = malloc(sizeof(double) * n * SETS);
    u64 touches = 0;
    for (u32 k = 0; k < n; k++) { touches += tstart[lines[k] + 1] - tstart[lines[k]]; }
    if (touches * 40 < 100000) { threads = 1; }
    pthread_t t[16];
    Job j[16];
    for (int i = 0; i < threads; i++) {
        j[i] = (Job){lines, n, SETS * i / threads, SETS * (i + 1) / threads, c};
        if (i > 0) { pthread_create(&t[i], NULL, work, &j[i]); }
    }
    work(&j[0]);
    for (int i = 1; i < threads; i++) { pthread_join(t[i], NULL); }
    for (int o = 0; o < SETS; o++) {
        double m = 0;
        for (u32 k = 0; k < n; k++) { m += c[k * SETS + ((o + k) & (SETS - 1))]; }
        out[o] = m;
    }
    free(c);
}
