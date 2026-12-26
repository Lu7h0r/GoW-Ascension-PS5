/* Every function of R11/B660's block on its own, and R11/8908 through its hook, against the lifted ones: the states are
 * those met while the lifted code runs a captured state (at the first to twelfth call of the function), then registers it
 * reads and words they point to are changed.
 *   test_rj11_fn <states at 0xB708> <trials> <seed> [how many to show] [coverage file]
 *   test_rj11_fn <states at 0xB708> time        8908's time, lifted and native (build with -DRJ_TIME)
 * Built from the module's source with RJ_SNAP(ctx, <address>) at every function's start (run_rj11.sh). */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint8_t t_cov[0x10000], *t_ls; static uint32_t t_sp; static long t_un, t_sv; static uint8_t t_sw[0x2010];
static inline void t_mark_rd(const uint8_t* p, int n)
{ const uint32_t o = (uint32_t)(p - t_ls) - (t_sp - 0x2000u); if (n < 16 && o < 0x2000u) for (int i = 0; i < n; i++) if (!t_sw[o + i]) { t_un++; break; } }
static inline void t_mark_wr(const uint8_t* p, int n)
{ const uint32_t o = (uint32_t)(p - t_ls) - (t_sp - 0x2000u); if (o < 0x2000u) { memset(t_sw + o, 1, (size_t)n > 0x2000u - o ? 0x2000u - o : (size_t)n); if (n > 16 || o >= 0x1F00u) t_sv++; } }
#ifndef RJ_TIME
#define RGN_COV(pc) (t_cov[(pc) >> 2] = 1)
#define RGN_RD(p, n) t_mark_rd(p, n)
#define RGN_WR(p, n) t_mark_wr(p, n)
#endif
#define rj_stk_put(p, n) t_mark_wr(p, n)
#define RGN_TEST
#include "spu_context.h"
static uint32_t snap_e; static long snap_k; static void rj_snapped(spu_context* c);
#define RJ_SNAP(c, e) do { if (__builtin_expect(snap_e == (e), 0) && snap_k-- == 0) rj_snapped(c); } while (0)
#include "rj_mfc.h"
#include "rj11_common.h"
static spu_context* s_sn;
static void rj_snapped(spu_context* c) { snap_e = 0; rj_copy(s_sn, c); longjmp(s_halt_jb, 7); }
#define T rj11b_tests
enum { NF = sizeof(T) / sizeof(T[0]) - 1 };   /* the last is 0xB660 itself: test_rj11_vary */
int main(int argc, char** argv)
{
    rj_open(argv[1]); runs_init(); const int id = hook_id("R11/8908");
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); s_sn = rj_new(); rj_log la = { 0 }, lb = { 0 };
    if (!strcmp(argv[2], "time")) {
        double ta = 0, tb = 0; int n = 0;
        for (long i = 0; i < s_n; i++) for (int k = 0; k < 60; k++) {
            rj_load(z, i); to_b660(z); rj_sp = z->gpr[1]._u32[0]; snap_e = 0x8908; snap_k = k; const int h = run(z, 0xB660, -1, 0, 0); snap_e = 0; if (h != 7) break;
            double ba = 1e18, bb = 1e18; s_sn->gpr[0] = spu_link(0x10900); rj_sp = t_sp = s_sn->gpr[1]._u32[0];
            rj_copy(a, s_sn); t_ls = a->ls; if (run(a, 0x8908, -1, 0, 0)) continue;
            for (int q = 0; q < 60; q++) for (int w = 0; w < 2; w++) {
                spu_context* const x = w ? b : a; t_ls = x->ls; rj_copy(x, s_sn); g_edge_mode = w; const double t0 = now_ns(); rj_run(x, 0x8908); const double t = now_ns() - t0; g_edge_mode = 0;
                double* const m = w ? &bb : &ba; if (t < *m) *m = t;
            }
            ta += ba; tb += bb; n++;
        }
        printf("8908: %d calls, %.3f -> %.3f us a call, %.1f%% off (each with the clock's ~0.02 us)\n", n, ta / n / 1000, tb / n / 1000, 100 * (1 - tb / ta)); return 0;
    }
    const long trials = atol(argv[2]); const uint64_t seed = strtoull(argv[3], 0, 0); const int show = argc > 4 ? atoi(argv[4]) : 3;
    s_rng = seed * 0x9E3779B97F4A7C15ull + 0x7654321u; for (int i = 0; i < 8; i++) rnd();
    if (!freopen("/dev/null", "w", stderr)) return 2;
    long n0[NF] = { 0 }, nl[NF] = { 0 }, nx[NF] = { 0 }, nb[NF] = { 0 }, bad = 0, tot = 0, whole = 0, give = 0;
    for (long t = 0; t < trials; t++) {
        const int f = rnd() % NF; const long i = rnd() % s_n; rj_fail = rnd() & 1 ? 6 : 0; rj_load(z, i); to_b660(z); rj_sp = z->gpr[1]._u32[0]; rj_int = rnd() & 1;
        const uint32_t en = T[f].entry;
        s_log = 0; rj_src = rnd() & 1 ? s_st + (rnd() % s_n) * RJ_REC + 2048 : 0;
        snap_e = en; snap_k = rnd() % 4 ? 0 : rnd() % 12; const int h = run(z, 0xB660, -1, 0, 20000); snap_e = 0;
        if (h != 7) { t--; if (++give > 40 * trials) break; continue; }
        spu_context* const s = s_sn; const uint32_t sp = s->gpr[1]._u32[0]; t_sp = rj_sp = sp;
        int n = 0; while (n < 24 && (T[f].in[n].r || (n == 0 && T[f].in[1].r))) n++;
        for (int m = n ? rnd() % 4 : 0; m > 0; m--) {      /* registers */
            const int q = rnd() % n, r = T[f].in[q].r; if (r < 2) continue; const int w = T[f].in[q].bytes & 0xFFF0 ? rnd() & 3 : 0;
            uint32_t v = s->gpr[r]._u32[w]; const int how = rnd() % 6;
            if (how < 3) v += (rnd() % 33) - 16; else if (how == 3) v += 4 * (rnd() % 9 - 4); else if (how == 4) v ^= 1u << (rnd() % 12); else v = rnd() % 300;
            s->gpr[r]._u32[w] = v;
        }
        for (int m = n ? rnd() % 3 : 0; m > 0; m--) {      /* what they point to */
            const int r = T[f].in[rnd() % n].r; uint32_t p = s->gpr[r]._u32[0]; if (r < 2 || p < 0x10D00 || p > 0x3D000) continue;
            p = (p + 4 * (rnd() % 64)) & 0x3FFFC; uint32_t v = be(s->ls + p); const int how = rnd() % 4;
            if (how == 0) v ^= 1u << (rnd() & 31); else if (how == 1) v += rnd() % 9 - 4; else if (how == 2) v = rnd() % 64;
            else { float g; memcpy(&g, &v, 4); g *= (float)(int)(rnd() % 2001 - 1000) / 250.f; if (g == g) memcpy(&v, &g, 4); }
            pb(s->ls + p, v);
        }
        s->gpr[0] = spu_link(0x10900); const int hook = en == 0x8908 && rnd() % 3 ? id : -1;
        rj_copy(a, s); rj_copy(b, s); la.n = lb.n = 0; memset(t_sw, 0, sizeof t_sw); t_ls = a->ls;
        s_log = &la; const int ha = run(a, en, -1, 0, 20000); if (ha > 1) { s_log = 0; nx[f]++; continue; }
        t_un = t_sv = 0; memset(t_sw, 0, sizeof t_sw); t_ls = b->ls; s_log = &lb; const int hb = run(b, en, hook, hook < 0 ? T[f].fn : 0, 400000); s_log = 0;
        if (memcmp(a->ls + 0x4000, s->ls + 0x4000, 0x10D00 - 0x4000) || t_un || (t_sv && en != 0xA040)) { nx[f]++; continue; }
        const long k = ops_differ(&la, &lb); long p = -1; int r = -1, c = 0;
        if (!ha) {
            if (hook >= 0) { r = regs_differ(a, b); c = chan_differ(a, b); }
            else for (int q = 0; q < 4 && T[f].out[q].r; q++) for (int y = 0; y < 16; y++) { const int o = T[f].out[q].r; if (T[f].out[q].bytes >> y & 1 && ((uint8_t*)&a->gpr[o])[y ^ 3] != ((uint8_t*)&b->gpr[o])[y ^ 3]) r = o; }
            c |= a->int_enable != b->int_enable;
        }
        for (uint32_t q = 0; q < SPU_LS_SIZE && p < 0; q += 4)   /* the link's place in the caller's frame: the root's hook writes it, a function of the block does not */
            if ((q < sp - 0x2000 || q >= sp) && !(hook < 0 && q >= sp + 16 && q < sp + 32) && memcmp(a->ls + q, b->ls + q, 4)) p = q;
        if (ha) nl[f]++; else n0[f]++;
        whole += hook >= 0;
        if (ha != hb || k >= 0 || p >= 0 || r >= 0 || c) { nb[f]++; if (bad++ < show) printf("trial %ld function %05X: end %d %d, command %ld of %ld, local store %lX (sp %05X), r%d, channels %d\n", t, en, ha, hb, k, la.n, p, sp, r, c); }
    }
    printf("functions, seed %llu:", (unsigned long long)seed);
    for (int f = 0; f < NF; f++) { printf(" %05X %ld+%ld (%ld left out)%s", T[f].entry, n0[f], nl[f], nx[f], nb[f] ? " BAD" : ""); tot += n0[f] + nl[f]; }
    printf("; compared %ld (%ld of 8908 through its hook); mismatches %ld\n", tot, whole, bad);
    put_cov(t_cov, sizeof t_cov, argc > 5 ? argv[5] : 0);
    return bad != 0;
}
