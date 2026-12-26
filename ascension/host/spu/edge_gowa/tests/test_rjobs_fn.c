/* Every function of RJ/C228's block (edge_gowa/rj_main_gen.h) on its own against the lifted one. The states are those met
 * while the lifted job runs from a captured start (the first to twelfth call of the function), or captured at the
 * function's own entry; then registers it reads and words they point to are changed.
 *   test_rjobs_fn <cap dir> <trials> <seed> [how many to show] [coverage file] [only this entry, hex]
 *   test_rjobs_fn <cap dir> time <reps>      each function that states were captured at, as before (rjobs_was) and native, on those
 *                                            as they are (build with -DRJ_TIME, from the module's source as it is)
 * Built from the module's source with RJ_SNAP(ctx, <address>) at every function's start (run_rjobs.sh).
 * Left out: runs in which the lifted code writes over the module's image or ends in the model, and runs in which the
 * native read stack bytes nobody wrote in the run (they are then whatever the frames before left), in which a lifted
 * function gave back a saved register changed (its saves were written over), or in which the pointer the callback at
 * 0x14F5C is called through was none: a changed register does all that. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
static uint8_t t_cov[0x10000], *t_ls; static uint32_t t_sp; static long t_un; static uint8_t t_sw[0x2010];
static inline void t_mark_rd(const uint8_t* p, int n)
{ const uint32_t o = (uint32_t)(p - t_ls) - (t_sp - 0x2000u); if (n < 16 && o < 0x2000u) for (int i = 0; i < n; i++) if (!t_sw[o + i]) { t_un++; break; } }
static inline void t_mark_wr(const uint8_t* p, int n)
{ const uint32_t o = (uint32_t)(p - t_ls) - (t_sp - 0x2000u); if (o < 0x2000u) memset(t_sw + o, 1, (size_t)n > 0x2000u - o ? 0x2000u - o : (size_t)n); }
#ifndef RJ_TIME
#define RGN_COV(pc) (t_cov[(pc) >> 2] = 1)
#define RGN_RD(p, n) t_mark_rd(p, n)
#define RGN_WR(p, n) t_mark_wr(p, n)
#define rj_stk_put(p, n) t_mark_wr(p, n)
#endif
#define RGN_TEST
#include "spu_context.h"
static uint32_t snap_e; static long snap_k; static void rj_snapped(spu_context* c);
#ifndef RJ_TIME
#define RJ_SHADOW
#include "rjobs_common.h"
#undef RJ_SHADOW
#else
static uint8_t t_isfn[0x10000]; static long t_clob, t_odd; static int t_shn, t_shon; static void rj_shadow_in(spu_context* c, uint32_t e) { (void)c; (void)e; }
#endif
#define RJ_SNAP(c, e) do { if (__builtin_expect(snap_e == (e), 0) && snap_k-- == 0) rj_snapped(c); rj_shadow_in(c, e); } while (0)
#include "rj_mfc.h"
#include "rjobs_common.h"
#include "rj11_common.h"
static spu_context* s_sn;
static void rj_snapped(spu_context* c) { snap_e = 0; rj_copy(s_sn, c); longjmp(s_halt_jb, 7); }
#define T rjm_tests
/* functions the captured data seldom or never comes to: they append RSX commands to the context in r3, as 0x16F80 does.
 * They run from a state at 0x16F80's start, with made arguments */
static int t_made(uint32_t e) { static const uint32_t m[] = { 0x15230, 0x152F0, 0x15FE8, 0x160A8, 0x16180, 0x162F8, 0x163A0, 0x16500, 0x16660 }; for (unsigned i = 0; i < sizeof m / 4; i++) if (m[i] == e) return 1; return 0; }
enum { NF = sizeof(T) / sizeof(T[0]) - 1 };   /* the last is 0xC228 itself: test_rjobs vary */
int main(int argc, char** argv)
{
    rjobs_open(argv[1]); runs_init(); rj_dec_step = 1000; rj_rsx = 1;
    if (!strcmp(argv[2], "time")) {
        spu_context *a = rj_new(), *b = rj_new(), *s = rj_new(); const int reps = atoi(argv[3]); if (!freopen("/dev/null", "w", stderr)) return 2; rj_stk_src = 1;
        for (int f = 0; f < NF; f++) {
            double ta = 0, tb = 0; int n = 0;
            for (long d = 0; d < s_ndon; d++) if (s_done[d] == T[f].entry) {
                memcpy(s->gpr, s_don[d] - 2048, 2048); memcpy(s->ls, s_don[d], SPU_LS_SIZE); s->gpr[0] = spu_link(0x3000); rj_sp = s->gpr[1]._u32[0]; rj_src = s_don[d]; double ba = 1e18, bb = 1e18;
                rj_copy(a, s); rjobs_reset(); if (run(a, T[f].entry, -1, 0, 20000)) continue;
                for (int q = 0; q < reps; q++) for (int w = 0; w < 2; w++) {
                    spu_context* const x = w ? b : a; rj_copy(x, s); rjobs_reset(); x->host_depth = 1; x->int_enable = 1; x->event_status = x->event_mask = 0; rjobs_was(1); g_edge_mode = 1; const double t0 = now_ns(); if (w) T[f].fn(x); else rj_run(x, T[f].entry); const double e = now_ns() - t0; g_edge_mode = 0; rjobs_was(0); double* const m = w ? &bb : &ba; if (e < *m) *m = e;
                }
                ta += ba; tb += bb; n++;
            }
            if (n) printf("%05X: %d states, %.3f -> %.3f us, %.1f%% off\n", T[f].entry, n, ta / n / 1000, tb / n / 1000, 100 * (1 - tb / ta));
        }
        return 0;
    }
    const long trials = atol(argv[2]); const uint64_t seed = strtoull(argv[3], 0, 0); const int show = argc > 4 ? atoi(argv[4]) : 3; const uint32_t only = argc > 6 ? strtoul(argv[6], 0, 16) : 0;
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); s_sn = rj_new(); rj_log la = { 0 }, lb = { 0 };
    s_rng = seed * 0x9E3779B97F4A7C15ull + 0x7654321u; for (int i = 0; i < 8; i++) rnd();
    if (!freopen("/dev/null", "w", stderr)) return 2;
    for (int f = 0; f <= NF; f++) t_isfn[T[f].entry >> 2] = 1;
    long n0[NF] = { 0 }, nl[NF] = { 0 }, nx[NF] = { 0 }, nb[NF] = { 0 }, bad = 0, tot = 0, own = 0, give = 0;
    for (long t = 0; t < trials; t++) {
        int f = rnd() % NF; if (only) for (int q = 0; q < NF; q++) if (T[q].entry == only) f = q;
        const uint32_t en = T[f].entry; long cd[64]; int nc = 0;
        for (long d = 0; d < s_ndon && nc < 64; d++) if (s_done[d] == en) cd[nc++] = d;
        rj_fail = rnd() & 1 ? 6 : 0; rj_int = rnd() & 1; rj_mut = 0; s_log = 0; rjobs_reset();
        if (nc && rnd() & 1) {      /* captured at its entry */
            const uint8_t* const p = s_don[cd[rnd() % nc]]; memcpy(s_sn->gpr, p - 2048, 2048); memcpy(s_sn->ls, p, SPU_LS_SIZE); own++;
        } else {
            rjobs_load(z, rnd() % s_nstart); rj_sp = 0x3F930; rj_stk_src = 1; rj_src = s_don[rnd() % s_ndon]; rj_mut = rnd() & 1 ? (uint64_t)rnd() << 20 | 1 : 0;
            snap_e = t_made(en) ? 0x16F80 : en; snap_k = rnd() % 4 ? 0 : rnd() % 12; _mm_setcsr(s_csr); const int h = run(z, 0x14DEC, -1, 0, 20000); snap_e = 0;
            if (h != 7) { t--; if (++give > 40 * trials) break; continue; }
        }
        rj_src = rnd() & 1 ? s_don[rnd() % s_ndon] : 0; rj_mut = 0; rj_stk_src = 0;
        if (t_made(en)) for (int r = 4; r < 13; r++) for (int w = 0; w < 4; w++) {
            const int how = rnd() % 5; float g = (float)(int)(rnd() % 4001 - 2000) / 16.f; uint32_t v = rnd();
            if (how == 0) v %= 16; else if (how == 1) v &= 0xFFFF; else if (how == 2) memcpy(&v, &g, 4); else if (how == 3) v = 0x3B000 + (v & 0x3F0);   /* 3: the job's data */
            s_sn->gpr[r]._u32[w] = v;
        }
        spu_context* const s = s_sn; const uint32_t sp = s->gpr[1]._u32[0]; t_sp = rj_sp = sp;
        int n = 0; while (n < 24 && (T[f].in[n].r || (n == 0 && T[f].in[1].r))) n++;
        for (int m = n ? rnd() % 4 : 0; m > 0; m--) {      /* registers */
            const int q = rnd() % n, r = T[f].in[q].r; if (r < 2 || r == 126) continue; const uint32_t was = s->gpr[r]._u32[0]; const int w = T[f].in[q].bytes & 0xFFF0 ? rnd() & 3 : 0;
            uint32_t v = s->gpr[r]._u32[w]; const int how = rnd() % 6;
            if (how < 3) v += (rnd() % 33) - 16; else if (how == 3) v += 4 * (rnd() % 9 - 4); else if (how == 4) v ^= 1u << (rnd() % 12); else v = rnd() % 300;
            s->gpr[r]._u32[w] = v; if (s->gpr[r]._u32[0] - (sp - 0x2000) < 0x2020u) s->gpr[r]._u32[0] = was;   /* no pointer below the stack pointer, nor to the link's place: only the root's hook writes it */
        }
        for (int m = n ? rnd() % 3 : 0; m > 0; m--) {      /* what they point to */
            const int r = T[f].in[rnd() % n].r; uint32_t p = s->gpr[r]._u32[0]; if (r < 2 || p < 0x17560 || p > 0x3D000) continue;
            p = (p + 4 * (rnd() % 64)) & 0x3FFFC; uint32_t v = be(s->ls + p); const int how = rnd() % 4;
            if (how == 0) v ^= 1u << (rnd() & 31); else if (how == 1) v += rnd() % 9 - 4; else if (how == 2) v = rnd() % 64;
            else { float g; memcpy(&g, &v, 4); g *= (float)(int)(rnd() % 2001 - 1000) / 250.f; if (g == g) memcpy(&v, &g, 4); }
            pb(s->ls + p, v);
        }
        s->gpr[0] = spu_link(0x3000);
        rj_copy(a, s); rj_copy(b, s); la.n = lb.n = 0; memset(t_sw, 0, sizeof t_sw); t_ls = a->ls;
        t_shon = 1; t_shn = 0; t_clob = t_odd = 0;
        rjobs_reset(); s_log = &la; const int ha = run(a, en, -1, 0, 20000); t_shon = 0; if (ha > 1 || memcmp(a->ls + 0x4000, s->ls + 0x4000, 0x13560)) { s_log = 0; nx[f]++; continue; }
        t_un = 0; memset(t_sw, 0, sizeof t_sw); t_ls = b->ls; rjobs_reset(); s_log = &lb; const int hb = run(b, en, -1, T[f].fn, 400000); s_log = 0;
        if (t_un || t_clob || t_odd) { nx[f]++; continue; }
        const long k = ops_differ(&la, &lb); long p = -1; int r = -1, c = 0;
        if (!ha) {
            for (int q = 0; q < 4 && T[f].out[q].r; q++) for (int y = 0; y < 16; y++) { const int o = T[f].out[q].r; if (T[f].out[q].bytes >> y & 1 && ((uint8_t*)&a->gpr[o])[y ^ 3] != ((uint8_t*)&b->gpr[o])[y ^ 3]) r = o; }
            c = a->int_enable != b->int_enable;
        }
        for (uint32_t q = 0; q < SPU_LS_SIZE && p < 0; q += 4)   /* the link's place in the caller's frame: only the root's hook writes it */
            if ((q < sp - 0x2000 || q >= sp) && !(q >= sp + 16 && q < sp + 32) && memcmp(a->ls + q, b->ls + q, 4)) p = q;
        if (ha) nl[f]++; else n0[f]++;
        if (ha != hb || k >= 0 || p >= 0 || r >= 0 || c) { nb[f]++; if (bad++ < show) printf("trial %ld function %05X: end %d %d, command %ld of %ld, local store %lX (sp %05X) %08X -> %08X / %08X, r%d, channels %d\n", t, en, ha, hb, k, la.n, p, sp, p < 0 ? 0 : be(s->ls + p), p < 0 ? 0 : be(a->ls + p), p < 0 ? 0 : be(b->ls + p), r, c); }
    }
    printf("functions, seed %llu:", (unsigned long long)seed);
    for (int f = 0; f < NF; f++) { printf(" %05X %ld+%ld (%ld)%s", T[f].entry, n0[f], nl[f], nx[f], nb[f] ? " BAD" : ""); tot += n0[f] + nl[f]; }
    printf("; compared %ld (%ld states captured at the entry); mismatches %ld\n", tot, own, bad);
    put_cov(t_cov, sizeof t_cov, argc > 5 && argv[5][0] != '-' ? argv[5] : 0);
    return bad != 0;
}
