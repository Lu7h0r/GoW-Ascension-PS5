/* The scheduler policy's sort (W2/57B0), the lifted code against the native through its hook.
 *   test_w2_sort <states at 0x57B0> states [repeats]
 *   test_w2_sort <states at 0x57B0> vary <trials> <seed> [how many to show]
 * The variations: 0 to 40 entries (one run in eight up to 200) at a free place of the local store, taken from all the
 * states, each as it is, with its group or number changed a little, or doubled; words of the tree's table changed in one
 * run of four; a made depth (0 to 12: at 0 the sort goes over to heaps). Compared: the registers that are not volatile,
 * the channel state, the whole local store but the dead stack. Left out: runs that do not end in 20 ms. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "rj_mfc.h"
#include "rj11_common.h"
#define E0 0x57B0u
#define AT 0x38000u
static int differ(const spu_context* a, const spu_context* b, uint32_t sp, long* p, int* r)
{
    *p = ls_differ(a, b, sp); *r = -1;
    for (int k = 0; k < 128; k++) if ((k < 2 || k >= 80) && memcmp(&a->gpr[k], &b->gpr[k], 16)) { *r = k; break; }
    return *p >= 0 || *r >= 0 || chan_differ(a, b);
}
int main(int argc, char** argv)
{
    rj_open(argv[1]); runs_init(); const int id = hook_id("W2/57B0"); spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); long p; int r, bad = 0; rj_int = rj_fail = 0;
    if (!strcmp(argv[2], "states")) {
        const int reps = argc > 3 ? atoi(argv[3]) : 200; double tl = 0, tn = 0;
        for (long i = 0; i < s_n; i++) {
            rj_load(z, i); const uint32_t sp = rj_sp = z->gpr[1]._u32[0]; rj_copy(a, z); rj_copy(b, z);
            const int ha = run(a, E0, -1, 0, 100000), hb = run(b, E0, id, 0, 100000), e = ha != hb || differ(a, b, sp, &p, &r); bad += e;
            double m[2] = { 1e18, 1e18 };
            for (int q = 0; q < reps; q++) for (int w = 0; w < 2; w++) { rj_copy(b, z); g_edge_mode = w; const double t0 = now_ns(); rj_run(b, E0); const double t = now_ns() - t0; g_edge_mode = 0; if (t < m[w]) m[w] = t; }
            tl += m[0]; tn += m[1]; printf("state %ld: %u entries, %s; lifted %.2f, native %.2f us\n", i, (z->gpr[4]._u32[0] - z->gpr[3]._u32[0]) / 16, e ? "DIFFERENT" : "same", m[0] / 1000, m[1] / 1000);
        }
        printf("%d of %ld states bad; lifted %.2f, native %.2f us\n", bad, s_n, tl / 1000, tn / 1000); return bad != 0;
    }
    const long trials = atol(argv[3]); const uint64_t seed = strtoull(argv[4], 0, 0); const int show = argc > 5 ? atoi(argv[5]) : 3; long nt = 0, n0 = 0, ne = 0, moved = 0;
    s_rng = seed * 0x9E3779B97F4A7C15ull + 0x1234567u; for (int i = 0; i < 8; i++) rnd();
    for (long t = 0; t < trials; t++) {
        const long i = rnd() % s_n; rj_load(z, i); const uint32_t sp = rj_sp = z->gpr[1]._u32[0]; const int n = rnd() % 8 ? rnd() % 41 : rnd() % 201;
        for (int k = 0; k < n; k++) {
            uint8_t* const d = z->ls + AT + 16 * k; const uint8_t* const s = s_st + (rnd() % s_n) * RJ_REC; const uint32_t* const g = (const uint32_t*)s;
            const uint32_t lo = g[12], hi = g[16]; memcpy(d, s + 2048 + lo + 16 * (rnd() % ((hi - lo) / 16)), 16);
            if (k && rnd() % 8 == 0) memcpy(d, d - 16, 16);
            if (rnd() % 4 == 0) { const uint32_t v = be(d); pb(d, rnd() & 1 ? v ^ (1u << (rnd() & 31)) : (v & 0xFC00FFFFu) | (rnd() % 24) << 16); }
            if (rnd() % 4 == 0) pb(d + 4, be(d + 4) + rnd() % 5 - 2);
            if (rnd() % 8 == 0) pb(d + 8, be(d + 8) + 16 * (rnd() % 5) - 32);
        }
        if (rnd() % 4 == 0) for (int k = 1 + rnd() % 4; k; k--) { const uint32_t q = be(z->ls + 0x2F1A0) + 4 * (rnd() % 256); if (q < 0x3F000) pb(z->ls + q, rnd() & 1 ? be(z->ls + q) ^ 1u << (rnd() & 31) : rnd() % 16 << 16 | rnd() % 16); }
        memset(&z->gpr[3], 0, 64); z->gpr[3]._u32[0] = AT; z->gpr[4]._u32[0] = AT + 16 * n; z->gpr[5]._u32[0] = rnd() % 13; z->gpr[6]._u32[0] = 0x4080;
        rj_copy(a, z); rj_copy(b, z); const int ha = run(a, E0, -1, 0, 20000); if (ha == 9) { nt++; continue; }
        const int hb = run(b, E0, id, 0, 400000); n0++; ne += n; moved += memcmp(a->ls + AT, z->ls + AT, 16 * n) != 0;
        if (ha != hb || differ(a, b, sp, &p, &r)) if (bad++ < show) printf("trial %ld state %ld, %d entries: end %d %d, local store %lX, r%d\n", t, i, n, ha, hb, p, r);
    }
    printf("sort seed %llu: compared %ld (%ld entries; %ld arrays changed by it); left out %ld no end; mismatches %d\n", (unsigned long long)seed, n0, ne, moved, nt, bad);
    return bad != 0;
}
