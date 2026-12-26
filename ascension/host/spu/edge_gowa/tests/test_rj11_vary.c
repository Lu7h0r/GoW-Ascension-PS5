/* R11/B660 on made variations of the captured states, the lifted code against the native through the hook: every channel
 * command with what it sends, every register that is not volatile, the channel state, the whole local store but the dead
 * stack. Changed are the words a state's run reads before it writes them: another state's value, a bit, a small count, a
 * float scaled, an index a little off; one run in eight mixes a quarter of another state in. The GETs bring nothing new
 * or another state's bytes; interrupts are on or off at the start; in half of the
 * runs some PUTLLCs fail.
 *   test_rj11_vary <states at 0xB708> <trials> <seed> [how many to show] [coverage file]
 * Left out, and counted: runs that do not end in 20 ms, or that write on the module's code or on their own saved
 * registers, or that read stack never written (a made index: no state of the game does that). */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint8_t *t_ls, *t_rd, *t_wr; static uint8_t t_cov[0x10000]; static int t_on; static uint32_t t_pc, t_sp;
static long t_sv, t_un; static uint8_t t_sw[0x2010];   /* writes on the saves; reads of stack not written in this run */
static inline void t_mark_rd(const uint8_t* p, int n)
{
    const uint32_t at = (uint32_t)(p - t_ls), o = at - (t_sp - 0x2000u);
    if (o < 0x2000u) {
        if (n < 16) { for (int i = 0; i < n; i++) if (!t_sw[o + i]) { t_un++; break; } }
        else if (t_pc == 0x7A88) { int k = 0; for (int i = 0; i < 16; i++) k += t_sw[o + i]; t_un += !k; }
    }
    if (t_on) for (int i = 0; i < n; i++) if (at + i < 0x40000 && !t_wr[at + i]) t_rd[at + i] = 1;
}
static inline void t_mark_wr(const uint8_t* p, int n)
{
    const uint32_t at = (uint32_t)(p - t_ls), o = at - (t_sp - 0x2000u), d = t_sp - at;
    if (o < 0x2000u) memset(t_sw + o, 1, (size_t)n > 0x2000u - o ? 0x2000u - o : (size_t)n);
    if (n > 16 && n + at > t_sp - 0x3A0u && at < t_sp) t_sv++;
    if (d - 1u < 0x280u || d - 0x391u < 0x20u) t_sv++;
    if (t_on) for (int i = 0; i < n; i++) if (at + i < 0x40000) t_wr[at + i] = 1;
}
#define RGN_RD(p, n) t_mark_rd(p, n)
#define RGN_WR(p, n) t_mark_wr(p, n)
#define RGN_COV(pc) (t_cov[(pc) >> 2] = 1, t_pc = (pc))
#define rj_stk_put(p, n) t_mark_wr(p, n)
#include "rj_mfc.h"
#include "rj11_common.h"
int main(int argc, char** argv)
{
    rj_open(argv[1]); const long trials = atol(argv[2]); const uint64_t seed = strtoull(argv[3], 0, 0); const int show = argc > 4 ? atoi(argv[4]) : 3;
    s_rng = seed * 0x9E3779B97F4A7C15ull + 0x1234567u; for (int i = 0; i < 8; i++) rnd();
    runs_init(); if (!freopen("/dev/null", "w", stderr)) return 2; const int id = hook_id("R11/B660"); const uint32_t E = 0xB660;
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); rj_log la = { 0 }, lb = { 0 };
    t_rd = calloc(1, 0x40000); t_wr = calloc(1, 0x40000);
    uint32_t** in = calloc(s_n, sizeof *in); int* nin = calloc(s_n, sizeof *nin);
    for (long i = 0; i < s_n; i++) {      /* the words each state's run reads before writing them */
        rj_load(b, i); to_b660(b); t_ls = b->ls; t_sp = rj_sp = b->gpr[1]._u32[0]; memset(t_rd, 0, 0x40000); memset(t_wr, 0, 0x40000);
        t_on = 1; run(b, E, id, 0, 0); t_on = 0; in[i] = malloc(0x40000);
        for (uint32_t p = 0x10D00; p < 0x3E000; p += 4) if (t_rd[p] | t_rd[p + 1] | t_rd[p + 2] | t_rd[p + 3]) in[i][nin[i]++] = p;
    }
    long n0 = 0, nh = 0, nd = 0, nt = 0, wild = 0, un = 0, bad = 0, ops = 0;
    for (long t = 0; t < trials; t++) {
        const long i = rnd() % s_n; if (!nin[i]) continue; rj_load(z, i); to_b660(z);
        const int m = rnd() % 4 ? 1 + rnd() % 12 : 0, all = rnd() % 8 == 0; const long j2 = rnd() % s_n;
        for (int k = 0; k < (all ? nin[i] : m); k++) {
            const uint32_t p = in[i][all ? k : rnd() % nin[i]]; uint32_t v = be(z->ls + p);
            const int how = all ? 0 : rnd() % 8; const long j = all ? j2 : rnd() % s_n;
            if (all && rnd() % 4) continue;
            if (how < 3) v = be(s_st + j * RJ_REC + 2048 + p);
            else if (how == 3) v ^= 1u << (rnd() & 31);
            else if (how == 4) { const int sh = 8 * (rnd() & 3); v = (v & ~(255u << sh)) | ((rnd() % 6) << sh); }
            else if (how == 5) { float f; memcpy(&f, &v, 4); f *= (float)(int)(rnd() % 2001 - 1000) / 250.f; if (f == f) memcpy(&v, &f, 4); }
            else if (how == 6) v += rnd() % 9 - 4;
            else { const int sh = 16 * (rnd() & 1); v ^= (1u << (rnd() & 15)) << sh; }
            pb(z->ls + p, v);
        }
        const uint32_t sp = z->gpr[1]._u32[0];
        rj_copy(a, z); rj_copy(b, z); la.n = lb.n = 0; rj_sp = t_sp = sp; rj_int = rnd() % 4 != 0; rj_fail = rnd() & 1 ? 6 : 0; rj_src = rnd() & 1 ? s_st + (rnd() % s_n) * RJ_REC + 2048 : 0;
        t_ls = a->ls; s_log = &la; const int ha = run(a, E, -1, 0, 20000); if (ha == 9) { s_log = 0; nt++; continue; }
        t_ls = b->ls; t_sv = t_un = 0; memset(t_sw, 0, sizeof t_sw); s_log = &lb; const int hb = run(b, E, id, 0, 400000); s_log = 0;
        if (memcmp(a->ls + 0x4000, z->ls + 0x4000, 0x10D00 - 0x4000) || t_sv) { wild++; continue; }
        if (t_un) { un++; continue; }
        const long k = ops_differ(&la, &lb), p = ls_differ(a, b, sp); const int r = ha ? -1 : regs_differ(a, b), c = ha ? 0 : chan_differ(a, b);
        if (ha == 1) nh++; else if (ha) nd++; else n0++;
        ops += la.n;
        if (ha != hb || k >= 0 || p >= 0 || r >= 0 || c) if (bad++ < show) printf("trial %ld state %ld: end %d %d, command %ld of %ld, local store %lX, r%d, channels %d%s%s\n", t, i, ha, hb, k, la.n, p, r, c, ha > 1 || hb > 1 ? ", " : "", ha > 1 || hb > 1 ? s_why : "");
    }
    printf("0B660 seed %llu: compared %ld (%ld ran to the end, %ld to the job's assertion, %ld to the model's), %ld commands; left out %ld no end, %ld wrote on code or saves, %ld read dead stack; mismatches %ld\n",
           (unsigned long long)seed, n0 + nh + nd, n0, nh, nd, ops, nt, wild, un, bad);
    put_cov(t_cov, sizeof t_cov, argc > 5 ? argv[5] : 0);
    return bad != 0;
}
