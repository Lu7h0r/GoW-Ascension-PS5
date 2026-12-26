/* RJ/C228 (edge_gowa/rj_main.h) against the lifted code. The runs start where the job starts (captured states at
 * 0x14DEC); their GETs bring the bytes other captured states of the job have at the same places. The lifted code goes
 * to 0xC228's entry, then 0xC228 runs from there twice, lifted and native.
 *   test_rjobs <cap dir> states                    the states as they are
 *   test_rjobs <cap dir> time <reps>               0xC228's time on them, with the hook off (rjobs_was) and on
 *   test_rjobs <cap dir> clear <trials> <seed>     RJ/14DEC, the clearing loop, on its own
 *   test_rjobs <cap dir> vary <trials> <seed>      states taken at random, words of what the GETs bring changed
 * -DCOV with a last argument <file>: the native's blocks reached are added to it (tests/rj_cov.py).
 * Compared: every command (kind, places, size, tag, bytes), how the run ends, registers 0, 1, 3 and 80 to 127, the pc,
 * the channels' state, and the local store but the dead stack. Runs in which the lifted code writes over the module's
 * own image are counted and left out: made input only; of runs without an end the commands given in 20 ms are compared. So are, of the changed ones, runs that
 * differ and in which the native read stack bytes nobody wrote, or a lifted function gave back a saved register changed:
 * a count or a pointer went wild there, in the frames' saves, which the native does not have. Built from the module's
 * source with RJ_SNAP(ctx, <address>) at every function's start (run_rjobs.sh); -DRJ_TIME: from the source as it is and
 * without these marks, for "time". */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#ifdef COV
static uint8_t t_cov[0x10000];
#define RGN_COV(pc) (t_cov[(pc) >> 2] = 1)
#endif
#ifndef RJ_TIME      /* the native's reads of stack bytes nobody wrote in the run: t_un, and the place of the first */
static uint8_t *t_ls, t_sw[0x2010]; static uint32_t t_sp, t_at; static long t_un;
static inline void t_mark_rd(const uint8_t* p, int n)
{ const uint32_t o = (uint32_t)(p - t_ls) - (t_sp - 0x2000u); if (n < 16 && o < 0x2000u) for (int i = 0; i < n; i++) if (!t_sw[o + i]) { if (!t_un++) t_at = (uint32_t)(p - t_ls); break; } }
static inline void t_mark_wr(const uint8_t* p, int n)
{ const uint32_t o = (uint32_t)(p - t_ls) - (t_sp - 0x2000u); if (o < 0x2000u) memset(t_sw + o, 1, (size_t)n > 0x2000u - o ? 0x2000u - o : (size_t)n); }
#define RGN_RD(p, n) t_mark_rd(p, n)
#define RGN_WR(p, n) t_mark_wr(p, n)
#define rj_stk_put(p, n) t_mark_wr(p, n)
#endif
#define RJ_HOOK_SLOW
#ifndef RJ_TIME
#include "spu_context.h"
#define RGN_TEST
#define RJ_SHADOW
#include "rjobs_common.h"
#undef RJ_SHADOW
static uint32_t t_stop; static void t_stopped(spu_context* c);      /* a run stops at this function's start */
#define RJ_SNAP(c, e) do { if (__builtin_expect(t_stop == (e), 0)) t_stopped(c); rj_shadow_in(c, e); } while (0)
#endif
#include "rj_mfc.h"
#include "rjobs_common.h"
#include "rj11_common.h"
static spu_context* s_sn; static int s_id;
#ifndef RJ_TIME
static void t_stopped(spu_context* c) { rj_copy(s_sn, c); s_sn->pc = c->pc; longjmp(s_halt_jb, 7); }
/* RJ/14DEC: from 0x14DEC to 0x14D44, every register and the whole local store */
static int clear_loop(long trials, uint64_t seed)
{
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); s_sn = rj_new(); const int id = hook_id("RJ/14DEC"); long bad = 0, did = 0;
    for (long t = 0; t < trials; t++) {
        rjobs_load(z, t % s_nstart); u128* const g = z->gpr; for (uint32_t p = 0x351A0; p < 0x37380 + 64; p += 4) pb(z->ls + p, rnd());
        const int how = t < 2 * s_nstart ? 0 : rnd() % 8;
        if (how == 1) g[3]._u32[0] += 16 * (rnd() % 600); else if (how == 2) g[4]._u32[0] -= 16 * (rnd() % 600); else if (how == 3) g[3]._u32[0] = 0x35000 + rnd() % 0x2000, g[4]._u32[0] = g[3]._u32[0] + rnd() % 200;
        else if (how == 4) g[5]._u32[rnd() & 3] = rnd(); else if (how == 5) g[126]._u32[0] = rnd() % 0x5000; else if (how == 6) g[3]._u32[1 + rnd() % 3] = rnd(); else if (how == 7) g[4]._u32[0] = 0x3C000 + rnd() % 0x4000;
        int h[2]; for (int w = 0; w < 2; w++) { spu_context* const x = w ? b : a; rj_copy(x, z); const uint64_t d = g_edge_stat[id].done; t_stop = 0x14D44; h[w] = setjmp(s_halt_jb); if (!h[w]) { s_halt_on = 1; g_edge_mode = w; rj_run(x, 0x14DEC); } s_halt_on = 0; g_edge_mode = 0; g_spu_trampoline_fn = 0; t_stop = 0; if (h[w] == 7) rj_copy(x, s_sn); if (w) did += g_edge_stat[id].done != d; }
        if (h[0] != h[1] || (h[0] == 7 && (memcmp(a->gpr, b->gpr, 2048) || memcmp(a->ls, b->ls, SPU_LS_SIZE)))) if (bad++ < 5) printf("trial %ld (kind %d): end %d %d\n", t, how, h[0], h[1]);
    }
    printf("clear %llu: %ld runs, the native did %ld, mismatches %ld\n", (unsigned long long)seed, trials, did, bad); return bad != 0;
}
#endif
int edge_hook_slow(int id, edge_native_fn fn, spu_context* c)
{ (void)fn; if (g_edge_mode == 2 && id == s_id) { memcpy(s_sn->gpr, c->gpr, 2048); memcpy(s_sn->ls, c->ls, SPU_LS_SIZE); longjmp(s_halt_jb, 7); } return 0; }
static int to_c228(spu_context* z, long i)      /* z: the state at 0xC228's entry; 0 = got there */
{
    rjobs_load(z, i); rj_sp = 0x3F930; rjobs_reset(); s_halt_on = 1; tmr(20000); const int h = setjmp(s_halt_jb);
    if (!h) { g_edge_mode = 2; rj_run(z, 0x14DEC); }
    tmr(0); s_halt_on = 0; g_edge_mode = 0; g_spu_trampoline_fn = 0; sigset_t m; sigemptyset(&m); sigaddset(&m, SIGALRM); sigprocmask(SIG_UNBLOCK, &m, 0); _mm_setcsr(s_csr);
    if (h != 7) return 1; rj_copy(z, s_sn); rj_sp = z->gpr[1]._u32[0]; return 0;
}
int main(int argc, char** argv)
{
    rjobs_open(argv[1]); runs_init(); s_id = hook_id("RJ/C228"); rj_dec_step = 1000; rj_rsx = 1; rj_stk_src = 1;
    const int vary = !strcmp(argv[2], "vary"), reps = !strcmp(argv[2], "time") ? atoi(argv[3]) : 0; const long trials = vary ? atol(argv[3]) : s_nstart * s_ndon; const uint64_t seed = vary ? strtoull(argv[4], 0, 0) : 0;
#ifndef RJ_TIME
    for (unsigned f = 0; f < sizeof rjm_tests / sizeof rjm_tests[0]; f++) t_isfn[rjm_tests[f].entry >> 2] = 1;
#endif
    s_rng = seed * 0x9E3779B97F4A7C15ull + 0x7654321u; for (int i = 0; i < 8; i++) rnd();
#ifndef RJ_TIME
    if (!strcmp(argv[2], "clear")) { const uint64_t cs = strtoull(argv[4], 0, 0); s_rng = cs * 0x9E3779B97F4A7C15ull + 0x1234567u; for (int i = 0; i < 8; i++) rnd(); return clear_loop(atol(argv[3]), cs); }
#endif
    if (vary && !freopen("/dev/null", "w", stderr)) return 2;
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); s_sn = rj_new(); rj_log la = { 0 }, lb = { 0 };
    long same = 0, asrt = 0, bad = 0, none = 0, endless = 0, model = 0, over = 0, cmds = 0, unw = 0, unsame = 0, clsame = 0, cmdse = 0; double ta = 0, tb = 0; int nt = 0;
    for (long t = 0; t < trials; t++) {
        const long i = vary ? rnd() % s_nstart : t % s_nstart, d = vary ? rnd() % s_ndon : t / s_nstart; rj_src = s_don[d]; rj_mut = vary && rnd() % 8 ? (uint64_t)rnd() << 20 | 1 : 0; rj_int = vary ? rnd() & 1 : 1; rj_fail = vary && rnd() & 1 ? 6 : 0;
        s_log = 0; if (to_c228(z, i)) { none++; continue; }
        rj_copy(a, z); rj_copy(b, z); la.n = lb.n = 0;
#ifndef RJ_TIME
        t_shon = 1; t_shn = 0; t_clob = 0;
#endif
#ifndef RJ_TIME
        t_ls = b->ls; t_sp = rj_sp; t_un = 0; memset(t_sw, 0, sizeof t_sw);
#endif
        rjobs_reset(); _mm_setcsr(s_csr); s_log = &la; const int ha = run(a, 0xC228, -1, 0, 60000); s_log = 0;
#ifndef RJ_TIME
        t_shon = 0;
#endif
        if (ha == 9) {      /* waits for something the model never does: the commands both give in some time, and that the native has no end either */
            rjobs_reset(); _mm_setcsr(s_csr); s_log = &lb; const int hb = run(b, 0xC228, s_id, 0, 20000); s_log = 0; const long n = la.n < lb.n ? la.n - 1 : lb.n - 1; la.n = lb.n = n;   /* the last one may be half written: the time limit's jump */
            const long k = ops_differ(&la, &lb); if (k < 0 && hb == 9) { endless++; cmdse += n; continue; }
#ifndef RJ_TIME
            if (vary && (t_un || t_clob)) { unw++; continue; }
#endif
            if (bad++ < 5) printf("trial %ld (state %ld, donor %ld): endless, the native's end %d, command %ld of %ld differs\n", t, i, d, hb, k, n);
            continue;
        }
        if (memcmp(a->ls + 0x4000, z->ls + 0x4000, 0x13560)) { over++; continue; }
        if (ha == 2) { model++; continue; }
        rjobs_reset(); _mm_setcsr(s_csr); s_log = &lb; const int hb = run(b, 0xC228, s_id, 0, 400000); s_log = 0;
        const long k = ops_differ(&la, &lb), p = ha ? -1 : ls_differ(a, b, rj_sp); const int r = ha ? -1 : regs_differ(a, b), c = ha ? 0 : chan_differ(a, b);
        if (ha != hb || k >= 0 || p >= 0 || r >= 0 || c) {
#ifndef RJ_TIME
            if (vary && (t_un || t_clob)) { unw++; continue; }
#endif
            if (bad++ < 5) { printf("trial %ld (state %ld, donor %ld): end %d %d, command %ld of %ld / %ld, local store %lX, r%d, channels %d\n", t, i, d, ha, hb, k, la.n, lb.n, p, r, c);
                if (k >= 0) for (long q = k > 2 ? k - 2 : 0; q < k + 2; q++) for (int w = 0; w < 2; w++) { const rj_op* const o = (w ? lb.op : la.op) + q; if (q < (w ? lb.n : la.n)) printf("   %s %04X %05X %08X n %X tag %X %016llX\n", w ? "native" : "lifted", o->kind, o->a, o->c, o->d, o->e, (unsigned long long)o->sum); } }
            continue;
        }
#ifndef RJ_TIME
        unsame += t_un != 0; clsame += t_clob != 0;
#endif
        cmds += la.n; if (ha) asrt++; else same++;
        if (reps && !ha) {
            double ba = 1e18, bb = 1e18;
            for (int q = 0; q < reps; q++) for (int w = 0; w < 2; w++) { spu_context* const x = w ? b : a; rj_copy(x, z); rjobs_reset(); rjobs_was(!w); g_edge_mode = 1; const double t0 = now_ns(); rj_run(x, 0xC228); const double e = now_ns() - t0; g_edge_mode = 0; rjobs_was(0); double* const m = w ? &bb : &ba; if (e < *m) *m = e; }
            ta += ba; tb += bb; nt++;
        }
    }
    printf("%s %llu: %ld returned and %ld assertions the same (%ld commands), mismatches %ld; left out: %ld did not reach 0xC228, %ld endless (their %ld commands the same), %ld stopped by the model, %ld wrote over the module, %ld different after a read of a stack byte nobody wrote or a write over a frame's saves (such in %ld and %ld of the same)\n", argv[2], (unsigned long long)seed, same, asrt, cmds, bad, none, endless, cmdse, model, over, unw, unsame, clsame);
    if (nt) { const int h[3] = { hook_id("RJ/6D90"), hook_id("RJ/6CF0"), s_id }; for (int i = 0; i < 3; i++) printf("%s: %llu calls, did %llu\n", s_hook_name[h[i]], (unsigned long long)g_edge_stat[h[i]].calls, (unsigned long long)g_edge_stat[h[i]].done); }
    if (nt) printf("time: %d states, %.2f -> %.2f us, %.1f%% off\n", nt, ta / nt / 1000, tb / nt / 1000, 100 * (1 - tb / ta));
#ifdef COV
    put_cov(t_cov, sizeof t_cov, argv[argc - 1]);
#endif
    return bad != 0;
}
