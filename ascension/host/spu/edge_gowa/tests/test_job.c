/* A whole job in one native (JOB 9: RenJob9's R9/8448; JOB 6: the joints job's G6/AE90), the lifted code
 * against the native through the hook: every channel command with what it sends, every register that is not volatile, the
 * channel state, the whole local store but the dead stack.
 *   test_job <states> states [repeats]                                    as captured, with the times
 *   test_job <states> vary <trials> <seed> [how many to show] [coverage]  made variations
 * The states: at the native's entry, or anywhere later in the job: its arguments are always the same, and with GETs that
 * bring nothing the job done again finds in the buffers what it had loaded there.
 * The variations change words of the job's descriptor and words a state's run reads before it writes them (another state's value, a bit, a small count, a
 * float scaled, an index a little off; one run in eight mixes a quarter of another state in); the GETs bring nothing new or
 * another state's bytes; interrupts are on or off; in half of the runs some PUTLLCs fail; in one run of three up to four
 * words the job reads change on the way, after a command (another state's value, 0, 1, a bit); in one of three there
 * is a next job now and then (0x17E0). Left out, and counted: runs that
 * do not end in 20 ms, or write on the module's code or on their own saved registers, or send their own stack out or
 * load over it with a made size. The native keeps no registers on the stack, so a made index that points a read at a dead frame finds other
 * bytes there: if such a run differs it is done again with the lifted code's frames in place, and left out if it still
 * does. (The states at a job's entry have such reads too: their lists are not loaded, and here the GETs bring nothing.) */
#define _GNU_SOURCE
#ifndef JOB
#define JOB 9
#endif
#if JOB == 9
#define J_HOOK "R9/8448"
#define J_E 0x8448u           /* the native's entry; the stack pointer, r3, r4 and the link there */
#define J_SP0 0x3F870u
#define J_A3 0x3F890u
#define J_A4 0xC180u
#define J_LR 0xB7A8u
#define J_SAVES 0x200u        /* the saves of registers below the stack pointer, and the frame */
#define J_FRAME 0x530u
#define J_DATA_LO 0xC120u     /* the module's first word that is no code and no constant; its pointer to the job's header */
#define J_HEAD 0x3CB80u
#elif JOB == 6
#define J_HOOK "G6/AE90"
#define J_E 0xAE90u
#define J_SP0 0x3F8A0u
#define J_A3 0x3F8D0u
#define J_A4 0x3F8C0u
#define J_LR 0xBEA8u
#define J_SAVES 0x190u
#define J_FRAME 0x220u
#define J_DATA_LO 0xC3E4u
#define J_HEAD 0xC3E0u
#endif
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#ifdef RJ_MARK
static uint8_t *t_ls, *t_rd, *t_wr, *t_ra; static uint8_t t_cov[0x10000]; static int t_on; static uint32_t t_pc, t_sp, t_unpc, t_unat;
static long t_sv, t_un; static uint8_t t_sw[0x2010], t_lw[0x2010];
static inline void t_mark_rd(const uint8_t* p, int n)
{
    const uint32_t at = (uint32_t)(p - t_ls), o = at - (t_sp - 0x2000u);
    if (o < 0x2000u) {   /* bytes below the stack pointer that the native has not written and the lifted code's frames have changed */
        int w = 0, l = 0; for (int i = 0; i < n; i++) if (t_sw[o + i]) w++; else l += t_lw[o + i];
        int dead = l && (n < 16 || !w);
#if JOB == 6
        /* 0x7770 has no frame: below the frame of 0xAE90, which calls it, are the dead ones of the functions before it */
        dead |= t_pc >= 0x7770u && t_pc < 0x7CD0u && at < t_sp - J_FRAME;
#endif
        if (dead && !t_un++) { t_unpc = t_pc; t_unat = at; }
    }
    if (t_on) for (int i = 0; i < n; i++) if (at + i < 0x40000) { t_ra[at + i] = 1; if (!t_wr[at + i]) t_rd[at + i] = 1; }
}
static inline void t_mark_wr(const uint8_t* p, int n)
{
    const uint32_t at = (uint32_t)(p - t_ls), o = at - (t_sp - 0x2000u), d = t_sp - at;
    if (o < 0x2000u) memset(t_sw + o, 1, (size_t)n > 0x2000u - o ? 0x2000u - o : (size_t)n);
    if (n > 16 && n + at > t_sp - J_FRAME && at < t_sp) t_sv++;
    if (d - 1u < J_SAVES || d - (J_FRAME - 0x1Fu) < 0x20u) t_sv++;
    if (t_on) for (int i = 0; i < n; i++) if (at + i < 0x40000) t_wr[at + i] = 1;
}
static void lifted_frames(const uint8_t* after, const uint8_t* before) { for (int i = 0; i < 0x2000; i++) t_lw[i] = after[t_sp - 0x2000u + i] != before[t_sp - 0x2000u + i]; }
#define RGN_RD(p, n) t_mark_rd(p, n)
#define RGN_WR(p, n) t_mark_wr(p, n)
#define RGN_COV(pc) (t_cov[(pc) >> 2] = 1, t_pc = (pc))
#define rj_stk_put(p, n) t_mark_wr(p, n)
/* words changed in the middle of the run, right after its n-th command, as another SPU's PUT or a GET could */
static struct { long at; uint32_t p, v; } t_poke[4]; static int t_np;
static void t_note(long n) { for (int k = 0; k < t_np; k++) if (t_poke[k].at == n) { const uint32_t v = __builtin_bswap32(t_poke[k].v); memcpy(t_ls + t_poke[k].p, &v, 4); } }
#define RJ_AT_NOTE(n) t_note(n)
#endif
#include "rj_mfc.h"
#include "rj11_common.h"
/* the three functions of the policy module the job calls (a transfer tag taken and given back, the queue's next job): a
 * model that does to the tags' word what they do, brings that function's result from it, and leaves made volatile registers */
static void pm_end(spu_context* c, uint32_t kind, uint32_t v)
{
    rj_note(0x3000 + kind, c->gpr[3]._u32[0], c->gpr[1]._u32[0], (uint32_t)c->gpr[0]._u32[0], c->int_enable, 0, 0);
    for (int r = 2; r < 80; r++) for (int k = 0; k < 4; k++) c->gpr[r]._u32[k] = (r * 4 + k + 1) * 0x9E3779B1u;
    memset(&c->gpr[3], 0, 16); c->gpr[3]._u32[0] = v; c->pc = c->gpr[0]._u32[0] & SPU_LS_MASK; g_spu_trampoline_fn = spu_indirect_branch;
}
static void pm_17b8(spu_context* c) { const uint32_t t = be(c->ls + 0x1290), k = ~t ? 31 - __builtin_clz(~t) : 0; pb(c->ls + 0x1290, t | 1u << k); pm_end(c, 1, k); }
static void pm_17c0(spu_context* c) { pb(c->ls + 0x1290, be(c->ls + 0x1290) & ~(1u << (c->gpr[3]._u32[0] & 31))); pm_end(c, 2, 0); }
/* 0x17E0 looks for the next job of the queue: 1, and at 0x1400 its size and address; none in the captured states as they are,
 * in the variations at some of the calls, by their place in the log */
static uint32_t pm_turn;
static void pm_17e0(spu_context* c)
{
    const uint32_t h = s_log ? (uint32_t)s_log->n * 0x9E3779B1u ^ pm_turn : 0, on = pm_turn && h >> 31;
    if (on) { pb(c->ls + 0x1400, 0x00D00001); pb(c->ls + 0x1404, 0x1260D060u + 0xD0u * (h & 15)); }
    pm_end(c, 3, be(c->ls + 0x12A0) | on);
}
static void to_start(spu_context* c)
{
    if (be(c->ls + J_SP0 + 0x10) != J_LR && (c->gpr[0]._u32[0] != J_LR || c->gpr[1]._u32[0] != J_SP0)) { printf("not a state of the job\n"); exit(2); }
    static const uint32_t w[] = { J_LR, J_SP0, 0, J_A3, J_A4 };
    for (int r = 0; r < 5; r++) if (r != 2) { memset(&c->gpr[r], 0, 16); c->gpr[r]._u32[0] = w[r]; }
    c->gpr[1]._u32[1] = 0x2000;
}
static int states(int reps)
{
    const int id = hook_id(J_HOOK); spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); rj_log la = { 0 }, lb = { 0 }; int bad = 0, nt = 0; double ta = 0, tb = 0, tc = 0;
    for (long i = 0; i < s_n; i++) {
        rj_load(z, i); to_start(z); rj_copy(a, z); rj_copy(b, z); la.n = lb.n = 0; rj_sp = z->gpr[1]._u32[0];
#ifdef RJ_MARK
        t_ls = b->ls; t_sp = rj_sp; t_sv = t_un = 0; memset(t_sw, 0, sizeof t_sw); memset(t_lw, 0, sizeof t_lw);
#endif
        s_log = &la; const int ha = run(a, J_E, -1, 0, 300000); if (ha == 9) { s_log = 0; printf("state %ld: no end in 0.3 s\n", i); continue; } s_log = &lb;
#ifdef RJ_MARK
        lifted_frames(a->ls, z->ls);
#endif
        const int hb = run(b, J_E, id, 0, 900000); s_log = 0;
#ifdef RJ_MARK
        if (t_un) printf("[block %X reads dead stack: %X] ", t_unpc, t_unat);
        if (t_sv) { printf("state %ld: done again it writes on its own saved registers: left out\n", i); continue; }
#endif
        const long k = ops_differ(&la, &lb), p = ls_differ(a, b, rj_sp); const int r = ha ? -1 : regs_differ(a, b), c = ha ? 0 : chan_differ(a, b);
        const int e = ha != hb || k >= 0 || p >= 0 || r >= 0 || c; bad += e;
        printf("state %ld (end %d%s%s): %ld commands, %s", i, ha, ha > 1 ? " " : "", ha > 1 ? s_why : "", la.n, e ? "DIFFERENT" : "same");
        if (e) printf(" (end %d %d, command %ld, local store %lX, r%d, channels %d)", ha, hb, k, p, r, c);
        if (!e && !ha && reps) {
            double m[3] = { 1e18, 1e18, 1e18 };
            for (int q = 0; q < reps; q++) for (int w = 0; w < 3; w++) {
                spu_context* const x = w ? b : a; rj_copy(x, z); g_edge_mode = w > 0; memset(g_edge_off, 0, sizeof g_edge_off); if (w == 1) g_edge_off[id >> 6] |= 1ull << (id & 63);
                const double t0 = now_ns(); rj_run(x, J_E); const double t = now_ns() - t0; g_edge_mode = 0; if (t < m[w]) m[w] = t;
            }
            memset(g_edge_off, 0, sizeof g_edge_off);
            printf(", lifted %.2f, with the loop hooks %.2f, new %.2f us", m[0] / 1000, m[1] / 1000, m[2] / 1000); ta += m[0]; tb += m[1]; tc += m[2]; nt++;
        }
        printf("\n");
    }
    printf("%d of %ld states bad; %d timed: lifted %.2f, with the loop hooks %.2f, new %.2f us\n", bad, s_n, nt, ta / 1000, tb / 1000, tc / 1000);
    return bad != 0;
}
#ifdef RJ_MARK
static int vary(long trials, uint64_t seed, int show, const char* cov)
{
    s_rng = seed * 0x9E3779B97F4A7C15ull + 0x1234567u; for (int i = 0; i < 8; i++) rnd();
    if (!freopen("/dev/null", "w", stderr)) return 2; const int id = hook_id(J_HOOK);
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(); rj_log la = { 0 }, lb = { 0 };
    t_rd = calloc(1, 0x40000); t_wr = calloc(1, 0x40000); t_ra = calloc(1, 0x40000); uint32_t* any = malloc(0x40000); long nany = 0; uint32_t** in = calloc(s_n, sizeof *in); int* nin = calloc(s_n, sizeof *nin);
    for (long i = 0; i < s_n; i++) {
        rj_load(b, i); to_start(b); t_ls = b->ls; t_sp = rj_sp = b->gpr[1]._u32[0]; memset(t_rd, 0, 0x40000); memset(t_wr, 0, 0x40000);
        t_on = 1; t_sv = 0; const int h = run(b, J_E, id, 0, 900000); t_on = 0; in[i] = malloc(0x40000); if (h == 9 || t_sv) continue;
        for (uint32_t p = J_DATA_LO & ~15u; p < 0x3F800; p += 4) if (p != J_HEAD && (t_rd[p] | t_rd[p + 1] | t_rd[p + 2] | t_rd[p + 3])) in[i][nin[i]++] = p;
    }
    for (uint32_t p = J_DATA_LO & ~15u; p < J_SP0 - 0x2000u; p += 4) if (t_ra[p] | t_ra[p + 1] | t_ra[p + 2] | t_ra[p + 3]) any[nany++] = p;
    long n0 = 0, nh = 0, nd = 0, nt = 0, wild = 0, un = 0, second = 0, bad = 0, ops = 0;
    for (long t = 0; t < trials; t++) {
        const long i = rnd() % s_n; if (!nin[i]) continue; rj_load(z, i); to_start(z);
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
            else if (how == 7) v = rnd() & 1 ? rnd() % 9 : (v & 0xFFFF0000u) | rnd() % 9;
            else { const int sh = 16 * (rnd() & 1); v ^= (1u << (rnd() & 15)) << sh; }
            pb(z->ls + p, v);
        }
        if (rnd() % 4 == 0) for (int k = 1 + rnd() % 2; k; k--) { const uint32_t p = J_A3 + 4 * (rnd() % 32); pb(z->ls + p, rnd() % 4 ? be(z->ls + p) ^ 1u << (rnd() & 31) : rnd() % 9); }   /* the job's descriptor */
        pm_turn = rnd() % 3 ? 0 : (uint32_t)rnd() | 1u; t_np = rnd() % 3 ? 0 : 1 + rnd() % 4;
        for (int k = 0; k < t_np; k++) {
            uint32_t p = any[rnd() % nany]; if (rnd() % 2) p = (J_HEAD & ~0xFFu) + 4 * (rnd() % 64); const int how = rnd() % 8;
            t_poke[k].at = 1 + rnd() % (rnd() & 1 ? 12 : 100); t_poke[k].p = p; t_poke[k].v = how < 5 ? be(s_st + (rnd() % s_n) * RJ_REC + 2048 + p) : how == 5 ? 0 : how == 6 ? 1 + rnd() % 8 : be(z->ls + p) ^ 1u << (rnd() & 31);
        }
        const uint32_t sp = z->gpr[1]._u32[0];
        rj_copy(a, z); rj_copy(b, z); la.n = lb.n = 0; rj_sp = t_sp = sp; rj_int = rnd() % 4 != 0; rj_fail = rnd() & 1 ? 6 : 0; rj_src = rnd() & 1 ? s_st + (rnd() % s_n) * RJ_REC + 2048 : 0;
        t_ls = a->ls; s_log = &la; const int ha = run(a, J_E, -1, 0, 20000); if (ha == 9) { s_log = 0; nt++; continue; }
        t_ls = b->ls; t_sv = t_un = 0; memset(t_sw, 0, sizeof t_sw); lifted_frames(a->ls, z->ls); s_log = &lb; int hb = run(b, J_E, id, 0, 400000); s_log = 0;
        if (memcmp(a->ls + 0x4000, z->ls + 0x4000, J_DATA_LO - 0x4000) || t_sv) { wild++; continue; }
        int put = 0; for (long q = 0; q < la.n; q++) if (la.op[q].kind < 0x100 && (la.op[q].kind & 0x24) == 0x20 && !(la.op[q].kind & 0x40) && la.op[q].d >= 0x400 && la.op[q].a < sp && la.op[q].a + la.op[q].d > sp - 0x2000u) put = 1;
            /* and a GET that begins below the stack and runs on into it, over the links of the functions that are on */
            else if (la.op[q].kind < 0x80 && la.op[q].kind & 0x40 && !(la.op[q].kind & 4) && la.op[q].a < sp - 0x2000u && la.op[q].a + la.op[q].d > sp - 0x2000u) put = 1;
        if (put) { un++; continue; }
        long k = ops_differ(&la, &lb), p = ls_differ(a, b, sp); int r = ha ? -1 : regs_differ(a, b), c = ha ? 0 : chan_differ(a, b);
        if (t_un && (ha != hb || k >= 0 || p >= 0 || r >= 0 || c)) {   /* once more, with what the lifted code's frames left there */
            rj_copy(b, z); memcpy(b->ls + sp - 0x2000u, a->ls + sp - 0x2000u, 0x2000); lb.n = 0; s_log = &lb; hb = run(b, J_E, id, 0, 400000); s_log = 0;
            k = ops_differ(&la, &lb); p = ls_differ(a, b, sp); r = ha ? -1 : regs_differ(a, b); c = ha ? 0 : chan_differ(a, b);
            if (ha != hb || k >= 0 || p >= 0 || r >= 0 || c) { un++; continue; }
            second++;
        }
        if (ha == 1) nh++; else if (ha) nd++; else n0++;
        ops += la.n;
        if (ha != hb || k >= 0 || p >= 0 || r >= 0 || c) if (bad++ < show) printf("trial %ld state %ld: end %d %d, command %ld of %ld, local store %lX, r%d, channels %d%s%s\n", t, i, ha, hb, k, la.n, p, r, c, ha > 1 || hb > 1 ? ", " : "", ha > 1 || hb > 1 ? s_why : "");
    }
    printf("%05X seed %llu: compared %ld (%ld ran to the end, %ld to the job's assertion, %ld to the model's), %ld commands; %ld of them equal once the dead stack held the lifted frames; left out %ld no end, %ld wrote on code or saves, %ld read, sent or loaded over the stack; mismatches %ld\n",
           J_E, (unsigned long long)seed, n0 + nh + nd, n0, nh, nd, ops, second, nt, wild, un, bad);
    put_cov(t_cov, sizeof t_cov, cov);
    return bad != 0;
}
#endif
int main(int argc, char** argv)
{
    rj_open(argv[1]); runs_init(); rj_find(0); s_tab[0x17B8 >> 2] = pm_17b8; s_tab[0x17C0 >> 2] = pm_17c0; s_tab[0x17E0 >> 2] = pm_17e0;
#ifdef RJ_MARK
    if (!strcmp(argv[2], "vary")) return vary(atol(argv[3]), strtoull(argv[4], 0, 0), argc > 5 ? atoi(argv[5]) : 3, argc > 6 ? argv[6] : 0);
#endif
    return states(argc > 3 ? atoi(argv[3]) : 100);
}
