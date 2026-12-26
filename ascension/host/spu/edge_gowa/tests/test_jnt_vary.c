/* The functions of the joints job (its step 0x8DC0 with all below it, 0x7770, ..) one by one on made variations of the
 * captured states, the lifted code against the native: the registers the function leaves, the whole local store but the
 * dead stack. Changed are the words a state's run reads before it writes them: another state's value, a bit, a small count,
 * a float scaled, an index a little off, a number that is none (NaN, Inf and the largest ones, zeros of either sign,
 * denormals); one run in eight mixes a quarter of another state in.
 *   test_jnt_vary <states at the function> <its address> <trials> <seed> [how many to show] [coverage file]
 * They run by the table of jnt_step_gen.h (RGN_TEST); the whole job through its hook: test_job.c.
 * Left out, and counted: runs that do not end in 20 ms, or that write on the module's code or on their own saved
 * registers, or that read stack never written (a made index). */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifndef DATA_LO
#define DATA_LO 0xC3E0u     /* the module's first word that is no code and no constant */
#endif
static uint8_t *t_ls, *t_rd, *t_wr; static uint8_t t_cov[0x10000]; static int t_on, t_native = 1; static uint32_t t_sp;
static long t_sv, t_un, t_left[64]; static uint8_t t_sw[0x2010];
static inline void t_mark_rd(const uint8_t* p, int n)
{
    const uint32_t at = (uint32_t)(p - t_ls), o = at - (t_sp - 0x2000u);
    if (o < 0x2000u) for (int i = 0; i < n; i++) if (!t_sw[o + i]) { t_un++; break; }
    if (t_on) for (int i = 0; i < n; i++) if (at + i < 0x40000 && !t_wr[at + i]) t_rd[at + i] = 1;
}
static inline void t_mark_wr(const uint8_t* p, int n)
{
    const uint32_t at = (uint32_t)(p - t_ls), o = at - (t_sp - 0x2000u);
    if (o < 0x2000u) { memset(t_sw + o, 1, (size_t)n > 0x2000u - o ? 0x2000u - o : (size_t)n); }
    if (t_on) for (int i = 0; i < n; i++) if (at + i < 0x40000) t_wr[at + i] = 1;
}
#define RGN_RD(p, n) t_mark_rd(p, n)
#define RGN_WR(p, n) t_mark_wr(p, n)
#define RGN_COV(pc) (t_cov[(pc) >> 2] = 1)
#define RGN_TEST
#define JL_NOTE(k) (t_left[k]++)
#define JL_ON t_native
#include "rj_mfc.h"
#include "rj11_common.h"
int main(int argc, char** argv)
{
    rj_open(argv[1]); const uint32_t E = strtoul(argv[2], 0, 16); const long trials = atol(argv[3]); const uint64_t seed = strtoull(argv[4], 0, 0); const int show = argc > 5 ? atoi(argv[5]) : 3;
    s_rng = seed * 0x9E3779B97F4A7C15ull + 0x1234567u; for (int i = 0; i < 8; i++) rnd();
    int T = -1; for (unsigned i = 0; i < sizeof jnt_tests / sizeof *jnt_tests; i++) if (jnt_tests[i].entry == E) T = (int)i;
    if (T < 0) { printf("%X is not in the table\n", E); return 2; }
    runs_init(); if (!freopen("/dev/null", "w", stderr)) return 2;
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); rj_int = 0; rj_fail = 0;
    t_rd = calloc(1, 0x40000); t_wr = calloc(1, 0x40000);
    uint32_t** in = calloc(s_n, sizeof *in); int* nin = calloc(s_n, sizeof *nin);
    for (long i = 0; i < s_n; i++) {      /* the words each state's run reads before writing them, by the translated code */
        rj_load(b, i); t_ls = b->ls; t_sp = rj_sp = b->gpr[1]._u32[0]; memset(t_rd, 0, 0x40000); memset(t_wr, 0, 0x40000);
        t_on = 1; t_native = 0; run(b, E, -1, jnt_tests[T].fn, 0); t_on = 0; t_native = 1; in[i] = malloc(0x40000);
        for (uint32_t p = DATA_LO; p < 0x3F000; p += 4) if (t_rd[p] | t_rd[p + 1] | t_rd[p + 2] | t_rd[p + 3]) in[i][nin[i]++] = p;
    }
    memset(t_left, 0, sizeof t_left);
    static const uint32_t odd[] = { 0x7F800000, 0x7FC00000, 0x7F7FFFFF, 0xFF800000, 0x7FFFFFFF, 0xFFFFFFFF, 0x80000000, 0, 1, 0x007FFFFF, 0x00800000, 0x7E000000, 0xFE000000, 0x20000000, 0x5F000000, 0xDF000000 };
    long n0 = 0, nt = 0, wild = 0, un = 0, bad = 0, nh = 0; static uint8_t reg_in[128]; int nreg = 0;
    for (int k = 0; k < 24 && jnt_tests[T].in[k].bytes; k++) if (jnt_tests[T].in[k].r > 1) reg_in[nreg++] = jnt_tests[T].in[k].r;
    for (long t = 0; t < trials; t++) {
        const long i = rnd() % s_n; if (!nin[i]) continue; rj_load(z, i);
        const int m = rnd() % 4 ? 1 + rnd() % 12 : 0, all = rnd() % 8 == 0; const long j2 = rnd() % s_n;
        for (int k = 0; k < (all ? nin[i] : m); k++) {
            const uint32_t p = in[i][all ? k : rnd() % nin[i]]; uint32_t v = be(z->ls + p);
            const int how = all ? 0 : rnd() % 9; const long j = all ? j2 : rnd() % s_n;
            if (all && rnd() % 4) continue;
            if (how < 3) v = be(s_st + j * RJ_REC + 2048 + p);
            else if (how == 3) v ^= 1u << (rnd() & 31);
            else if (how == 4) { const int sh = 8 * (rnd() & 3); v = (v & ~(255u << sh)) | ((rnd() % 6) << sh); }
            else if (how == 5) { float f; memcpy(&f, &v, 4); f *= (float)(int)(rnd() % 2001 - 1000) / 250.f; if (f == f) memcpy(&v, &f, 4); }
            else if (how == 6) v += rnd() % 9 - 4;
            else if (how == 7) { const int sh = 16 * (rnd() & 1); v ^= (1u << (rnd() & 15)) << sh; }
            else v = odd[rnd() % (sizeof odd / sizeof *odd)];
            pb(z->ls + p, v);
        }
        if (nreg && rnd() % 8 == 0) { const int r = reg_in[rnd() % nreg]; const long j = rnd() % s_n; if (rnd() & 1) memcpy(&z->gpr[r], s_st + j * RJ_REC + 16 * r, 16); else if (jnt_tests[T].in[0].r != r) z->gpr[r]._u32[rnd() & 3] = odd[rnd() % (sizeof odd / sizeof *odd)]; }
        const uint32_t sp = z->gpr[1]._u32[0];
        rj_copy(a, z); rj_copy(b, z); rj_sp = t_sp = sp;
        t_ls = a->ls; const int ha = run(a, E, -1, 0, 20000); if (ha == 9) { nt++; continue; }
        if (ha == 2 && !strncmp(s_why, "return elsewhere", 16)) { wild++; continue; }   /* it wrote on its own link (16(sp)) */
        t_ls = b->ls; t_un = 0; memset(t_sw, 0, sizeof t_sw); const int hb = run(b, E, -1, jnt_tests[T].fn, 400000);
        /* the lifted code's writes on its frames show as the stack's end or a register of the caller changed */
        if (memcmp(a->ls + 0x4000, z->ls + 0x4000, DATA_LO - 0x4000)) { wild++; continue; }
        if (t_un) { un++; continue; }
        memcpy(b->ls + sp + 16, a->ls + sp + 16, 16);   /* where a function saves its link: within the region nobody reads it */
        const long p = ls_differ(a, b, sp); int r = -1;
        if (!ha) {
            for (int k = 0; k < 4 && jnt_tests[T].out[k].bytes; k++) for (int y = 0; y < 16; y++) if (jnt_tests[T].out[k].bytes >> y & 1)
                if (((uint8_t*)&a->gpr[jnt_tests[T].out[k].r])[y] != ((uint8_t*)&b->gpr[jnt_tests[T].out[k].r])[y]) r = jnt_tests[T].out[k].r;
        }
        if (ha) nh++; else n0++;
        if (ha != hb || p >= 0 || r >= 0) if (bad++ < show) printf("trial %ld state %ld: end %d %d, local store %lX (%08X %08X), r%d %s\n", t, i, ha, hb, p, p >= 0 ? be(a->ls + p) : 0, p >= 0 ? be(b->ls + p) : 0, r, ha > 1 || hb > 1 ? s_why : "");
    }
    printf("%05X seed %llu: compared %ld (%ld to the job's assertion); left out %ld no end, %ld wrote on code or their link, %ld read dead stack; mismatches %ld; loops left to the translated code:", E, (unsigned long long)seed, n0 + nh, nh, nt, wild, un, bad);
    for (int k = 0; k < 64; k++) if (t_left[k]) printf(" %d:%ld", k, t_left[k]);
    puts(""); put_cov(t_cov, sizeof t_cov, argc > 6 ? argv[6] : 0);
    return bad != 0;
}
