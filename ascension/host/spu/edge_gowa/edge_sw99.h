/* v00.99: switches and counts of the faster paths inside the EDGE natives (d640_fast.h and those beside it).
 *
 * Each path has a number below, an environment variable (env.txt) and one int that may be changed while the game runs:
 *   0  the path as it was, all of it
 *   1  the fast path (the default)
 *   2  check: both on the same state, compared; the old one's result is what stays. Differences are counted and the
 *      first few printed.
 * A native reads its int once a call and does the whole call one way, so a change at any moment is safe.
 * One line every 5 s ("[edge-sw]") with the calls the fast path did, those it left to the old one by reason, and the
 * comparisons: in mode 2, with <NAME>_STATS=1, or when a reason came up that should not.
 *
 * The ints are read by every SPU thread at every call and written by nobody: they have a cache line of their own.
 * The counts have theirs, and in mode 1 without _STATS nothing is counted but calls left to the old path. */
#ifndef GOWA_EDGE_SW99_H
#define GOWA_EDGE_SW99_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_MSC_VER)
#define ESW_ONE __declspec(selectany)
#define ESW_FN static __declspec(noinline)
#else
#define ESW_ONE __attribute__((weak))
#define ESW_FN __attribute__((weak, noinline, cold))
#endif

enum {
    ESW_D640_PACK,      /* GOWA_D640_PACK: 0xD640, the kept triangles put together (d640_fast.h) */
    ESW_D640_CULL,      /* GOWA_D640_CULL: 0xD640, the decision's reads (d640_fast.h) */
    ESW_PL74C_TRIM,     /* GOWA_PL74C_TRIM: plugin 0x74C580, the vertexes of a job the GPU lights (pl74c_trim.h) */
    ESW_PL752_ONCE,     /* GOWA_PL752_ONCE: plugins 0x752710 and 0x74EF90, the unit vectors (vec3_once.h) */
    ESW_N
};
#define ESW_WHY 8       /* reasons a path: [0] is the ordinary one (too little to do), the rest should not come up */

/* [n]: path n's mode, -1 until its first call; [8 + n]: its _STATS */
ESW_ONE __attribute__((aligned(64))) volatile int g_edge_sw99[16] = { -1, -1, -1, -1, -1, -1, -1, -1 };

typedef struct esw_count {
    __attribute__((aligned(64))) uint64_t done, why[ESW_WHY], checked, wrong, odd;
    int64_t said;
} esw_count;
ESW_ONE esw_count g_edge_sw99_n[8];

#define ESW_ADD(p, v) __atomic_add_fetch((p), (v), __ATOMIC_RELAXED)

ESW_FN const char* esw_name(int n)
{
    static const char* const k[] = { "GOWA_D640_PACK", "GOWA_D640_CULL", "GOWA_PL74C_TRIM", "GOWA_PL752_ONCE" };
    return n >= 0 && n < (int)(sizeof k / sizeof k[0]) ? k[n] : "?";
}

/* the first call: the environment; a value the lab put there meanwhile stays */
ESW_FN int esw_first(int n)
{
    char stats[64];
    const char* e = getenv(esw_name(n));
    int v = e && *e ? atoi(e) : 1, none = -1;
    if (v < 0 || v > 2) v = 1;
    snprintf(stats, sizeof stats, "%s_STATS", esw_name(n));
    e = getenv(stats);
    g_edge_sw99[8 + n] = e && *e && *e != '0';
    if (__atomic_compare_exchange_n((int*)&g_edge_sw99[n], &none, v, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
        printf("[edge-sw] %s=%d\n", esw_name(n), v);
        fflush(stdout);
        return v;
    }
    return none;
}

static inline __attribute__((always_inline)) int esw_mode(int n)
{
    const int v = g_edge_sw99[n];
    return __builtin_expect(v < 0, 0) ? esw_first(n) : v;
}

ESW_FN void esw_line(int n)
{
    esw_count* const c = &g_edge_sw99_n[n];
    const int64_t now = (int64_t)time(NULL);
    int64_t was = __atomic_load_n(&c->said, __ATOMIC_RELAXED);
    if (now - was < 5 || !__atomic_compare_exchange_n(&c->said, &was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    if (!(g_edge_sw99[8 + n] || g_edge_sw99[n] == 2 || c->odd || c->wrong)) return;
    char line[256], done[32] = "not counted";
    if (g_edge_sw99[8 + n]) snprintf(done, sizeof done, "%llu", (unsigned long long)c->done);
    int o = snprintf(line, sizeof line, "[edge-sw] %s=%d: done %s, left to the old path", esw_name(n), g_edge_sw99[n], done);
    for (int i = 0; i < ESW_WHY && o < (int)sizeof line; i++)
        o += snprintf(line + o, sizeof line - (size_t)o, "%c%llu", i ? '/' : ' ', (unsigned long long)c->why[i]);
    printf("%s; checked %llu, WRONG %llu\n", line, (unsigned long long)c->checked, (unsigned long long)c->wrong);
    fflush(stdout);
}

/* a call the fast path did: counted with _STATS only */
static inline __attribute__((always_inline)) void esw_done(int n)
{
    if (__builtin_expect(g_edge_sw99[8 + n] != 0, 0) && !(ESW_ADD(&g_edge_sw99_n[n].done, 1) & 63)) esw_line(n);
}

/* a call left to the old path, for reason `why` */
ESW_FN void esw_left(int n, int why)
{
    esw_count* const c = &g_edge_sw99_n[n];
    const uint64_t k = ESW_ADD(&c->why[why], 1);
    if (why) ESW_ADD(&c->odd, 1);
    if (k == 1 || !(k & 63)) esw_line(n);
}

/* a comparison; `what` and two numbers for the log when it differed */
ESW_FN void esw_checked(int n, int same, const char* what, uint32_t a, uint32_t b)
{
    esw_count* const c = &g_edge_sw99_n[n];
    const uint64_t k = ESW_ADD(&c->checked, 1);
    if (!same && ESW_ADD(&c->wrong, 1) <= 6) {
        printf("[edge-sw] %s: DIFFERENT: %s (%u, %u)\n", esw_name(n), what, a, b);
        fflush(stdout);
    }
    if (k == 1 || !(k & 63)) esw_line(n);
}
#endif
