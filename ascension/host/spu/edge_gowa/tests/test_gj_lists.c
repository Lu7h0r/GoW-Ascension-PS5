/* GJ/D46C: GeneralJob's command lists, the lifted code against the native loop through its hook. A run goes from a captured
 * state (anywhere in the job's module) to the next command the native leaves to the lifted code: the same handler reached, the
 * same registers (all but 2 and 5 to 79, which are volatile), channel commands, channel state and local store (but the dead
 * stack). With "on" the run goes on to the job's end: the commands that talk to the job's manager are done here (at_branch) or
 * passed over, the bytes the job would send go into the log.
 *
 * Leftovers. The handlers' loops are pipelined: their first passes work on whatever the registers hold and throw the result
 * away. The lifted code gets the same value there as the native has built in (ONE); "junk" runs the lifted code against itself
 * with other leftovers and shows what of the output depends on them, and vary tells such differences from real ones.
 *
 * own: the lifted code as it runs, with whatever the registers and the dead stack really hold, against the native: every
 * captured list to its end; the bytes sent must be the same (the words of the local store that hang on leftovers are listed).
 *
 *   test_gj_lists <folder of the states> state|junk|own|vary|time [trials] [seed] [show]
 *     state: every captured state, up to the next command left and on to the end    vary: with words changed that the run reads
 *     time (built with -DRJ_TIME; -DRJ_OPS as well: cycles by command)
 *   Built with -DRGN_FORCE=1 every run of float operations is done again in the careful way (spu_region.h), whatever it holds. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint8_t *t_ls, *t_rd, *t_wr; static int t_on; static long t_ops[64];
#ifndef RJ_TIME
static inline void t_mark(const uint8_t* p, int n, int w)
{
    if (!t_on) return; const uint32_t at = (uint32_t)(p - t_ls);
    for (int i = 0; i < n; i++) if (at + i < 0x40000) { if (w) t_wr[at + i] = 1; else if (!t_wr[at + i]) t_rd[at + i] = 1; }
}
#define RGN_RD(p, n) t_mark(p, n, 0)
static uint8_t t_cov[0x1000000];      /* a block: its address, and the copy of a function put in place several times times 0x100000 */
#define RGN_COV(a) (t_cov[(a) & 0xFFFFFF] = 1)
static long s_again[4096];
#define RGN_AGAIN(n) (s_again[n]++)
#define RGN_WR(p, n) t_mark(p, n, 1)
#define GJ_NOTE(op) (t_ops[op]++, dead_stack(ctx), step(ctx, op, a), t_cmd(a, cnt, op))
static uint32_t* t_cw; static int t_ncw;      /* the commands' argument words, while the words read are recorded */
static inline void t_cmd(uint32_t a, uint32_t cnt, uint32_t op) { if (t_on) for (uint32_t p = (a + 2) & 0x3FFFC; p < a + 2 + 2 * cnt && t_ncw < 4096; p += 4) t_cw[t_ncw++] = p | op << 18; }
struct spu_context; static void dead_stack(struct spu_context* c); static void step(struct spu_context* c, int op, uint32_t at);
static unsigned long long t_allow = ~0ull;
#define GJ_ALLOW(op) (t_allow >> (op) & 1)
#endif
#define RP_RESUME 1
#define RP_CALL(ctx) at_call(ctx)      /* put before every direct call of the lifted copy (run_gj.sh) */
struct spu_context; static void at_call(struct spu_context* c);
#define RP_IB(ctx) at_branch(ctx)
struct spu_context; static void at_branch(struct spu_context* c);
#ifdef RJ_OPS   /* time by command */
static inline unsigned long long __attribute__((always_inline)) tsc(void) { return __builtin_ia32_rdtsc(); }
static unsigned long long o_t[2][64], o_last; static long o_n[2][64]; static int o_m, o_cur = 63;
#define O_NOTE(op) do { const unsigned long long n_ = tsc(); o_t[o_m][o_cur] += n_ - o_last; o_last = n_; o_cur = (op); o_n[o_m][o_cur]++; } while (0)
#define GJ_NOTE(op) O_NOTE(op)
#define GJ_ALLOW(op) 1
#endif
#ifdef RJ_STORES     /* STORES=1: every store of both runs, into stores_0.txt and stores_1.txt */
#include "spu_context.h"
#include "spu_helpers.h"
static FILE* st_f; static const uint8_t* st_p;
static void st_put(void) { if (st_f && st_p) { const uint32_t at = (uint32_t)(st_p - t_ls); if (at < 0x3F000 && at < 0x40000) { fprintf(st_f, "%05X ", at); for (int i = 0; i < 16; i++) fprintf(st_f, "%02X%s", st_p[i], (i & 3) == 3 ? " " : ""); fprintf(st_f, "\n"); } } st_p = 0; }
#define spu_xls_write(ctx, ls, a, v) (st_put(), st_p = (ls) + ((a) & 0x3FFF0), spu_xls_write(ctx, ls, a, v))
#endif
#include "rj_replay.h"
static const struct { int id; uint32_t pc; } s_ids[] = {
    { 35, 0x9C00 }, { 36, 0x4A60 }, { 37, 0x6140 }, { 38, 0xAF40 }, { 39, 0x5C80 }, { 40, 0xAE90 }, { 41, 0x60A8 }, { 42, 0x9AD8 }, { 43, 0xD46C },
    { 44, 0xD100 }, { 45, 0xD364 }, { 46, 0xD418 }, { 47, 0xD4F8 }, { 48, 0x9900 }, { 49, 0x6E98 }, { 50, 0x5640 }, { 51, 0x9838 }, { 52, 0xAD30 },
    { 53, 0xBF00 }, { 54, 0x7CC0 }, { 55, 0x6DC0 }, { 56, 0x6480 }, { 57, 0xBE20 }, { 58, 0xC948 }, { 59, 0x5550 }, { 60, 0x4180 }, { 61, 0xD294 },
    { 62, 0x5C08 }, { 63, 0x96B0 }, { 64, 0xCA40 }, { 65, 0x4050 }, { 66, 0x4980 }, { 67, 0x7000 }, { 68, 0xB970 }, { 69, 0xB240 }, { 70, 0xA9A0 },
    { 71, 0x9F80 }, { 72, 0xA044 }, { 73, 0xA4C0 }, { 74, 0xA588 } };
#define NID (int)(sizeof s_ids / sizeof s_ids[0])
static int s_id; static uint8_t s_left[0x10000];     /* a handler left to the lifted code */
static int hook_id(const char* n) { for (int i = 0; i < EDGE_HOOK_MAX; i++) if (s_hook_name[i] && !strcmp(s_hook_name[i], n)) return i; printf("no hook %s\n", n); exit(2); }
static uint8_t s_isop[0x10000]; static long t_seen[64]; static double s_t; static int s_full; static long s_disp;
/* "on": the commands that talk to the job's manager or a plugin are not run. 3 and 4 reserve the next bytes of an output buffer
 * (base 2 of the arguments is then that place); a full buffer's bytes go into the log, as the job would send them, and the
 * other buffer is taken. The plugins' (5 to 7) are passed over. 0 at the outer level ends the run. */
static int s_scr; static long s_outs, s_outb;
static void skip(spu_context* c) { c->pc = 0xD46C; }
static uint32_t s_low;      /* the lowest stack pointer; at 3F000 (forty lists in each other, the game's go two deep) the stack runs into the output buffers: such a variation is left out */
static void dead_stack(struct spu_context* c)      /* below the stack pointer: nothing left between two commands */
{
    const uint32_t sp = c->gpr[1]._u32[0] & 0x3FFF0; if (sp < s_low) s_low = sp; if (sp > 0x3F000) memset(c->ls + sp - 0x1000, 0, 0x1000);
}
/* TRACE=1: where the two runs part */
static struct { int op; uint32_t at; uint64_t ls, rg; } s_st1[2][4096]; static int s_nst[2], s_side, s_trc; static uint8_t* s_snap[2][64];
static void step(struct spu_context* c, int op, uint32_t at)
{
    if (!s_trc || s_nst[s_side] >= 4096) return; const int n = s_nst[s_side]++; uint64_t h = 1; const uint32_t sp = c->gpr[1]._u32[0] & 0x3FFF0;
    for (uint32_t p = 0; p < 0x40000; p += 8) if (p < sp - 0x1000 || p >= sp) { uint64_t w; memcpy(&w, c->ls + p, 8); h = (h ^ w) * 0x100000001B3ull; h ^= h >> 31; }
    uint64_t g = 1; for (int r = 0; r < 128; r++) if (r == 1 || r > 84) for (int k = 0; k < 4; k++) g = (g ^ c->gpr[r]._u32[k]) * 0x100000001B3ull, g ^= g >> 31;
    s_st1[s_side][n].op = op; s_st1[s_side][n].at = at & 0x3FFFF; s_st1[s_side][n].ls = h; s_st1[s_side][n].rg = g;
    if (s_trc > 1 && n >= s_trc - 2 && n < s_trc) { uint8_t** q = &s_snap[s_side][n - s_trc + 2]; if (!*q) *q = malloc(0x40000 + 2048); memcpy(*q, c->ls, 0x40000); memcpy(*q + 0x40000, c->gpr, 2048); }
}
static spu_context *A;
static uint32_t rj_bew(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return __builtin_bswap32(w); }
static void parted(void)
{
    int i = 0; while (i < s_nst[0] && i < s_nst[1] && s_st1[0][i].op == s_st1[1][i].op && s_st1[0][i].ls == s_st1[1][i].ls && s_st1[0][i].rg == s_st1[1][i].rg) i++;
    printf("   parted at step %d of %d %d:", i, s_nst[0], s_nst[1]);
    for (int k = i > 2 ? i - 2 : 0; k <= i; k++) printf(" [%d %05X | %d %05X%s%s]", s_st1[0][k].op, s_st1[0][k].at, s_st1[1][k].op, s_st1[1][k].at, s_st1[0][k].ls != s_st1[1][k].ls ? " LS" : "", s_st1[0][k].rg != s_st1[1][k].rg ? " REGS" : "");
    if (i) { const uint32_t a = s_st1[0][i - 1].at; printf(" cmd"); for (int k = 0; k < 9; k++) printf(" %02X%02X", A->ls[a + 2 * k], A->ls[a + 2 * k + 1]); printf(" base"); for (int k = 0; k < 4; k++) printf(" %05X", rj_bew(A->ls + 0xE9D0 + 4 * k)); } printf("\n");
    if (s_trc == i + 1 && s_snap[0][1]) { int n = 0; for (uint32_t p = 0; p < 0x40000 && n < 24; p += 4) if (memcmp(s_snap[0][1] + p, s_snap[1][1] + p, 4)) { printf(" %05X:%08X/%08X", p, rj_bew(s_snap[0][1] + p), rj_bew(s_snap[1][1] + p)); n++; } printf("\n"); }
}
#define ONE 0x3F800000u     /* what the native takes for leftovers (spu_region.py --left) */
static uint32_t junk(void) { return fb((float)(int)(rnd() % 4001 - 2000) / 1000.f); }
static void at_call(spu_context* c)      /* a called function gets its arguments; what else it reads is leftovers */
{
    if (s_scr) for (int r = 2; r < 80; r += r == 2 ? 9 : 1) for (int k = 0; k < 4; k++) c->gpr[r]._u32[k] = s_scr == 2 ? junk() : ONE;
}
static void send(spu_context* c)
{ const uint32_t b = ls_r(c, 0xE9F4) & 0x3FFFF, n = ls_r(c, 0xEA00); if ((b == 0x36000 || b == 0x3A000) && n <= 0x3F80) { if (s_check) rp_mixn(c->ls + b + 128, n); s_outs++; s_outb += n; } }
static void at_branch(spu_context* c)
{
    const uint32_t pc = (uint32_t)c->pc & SPU_LS_MASK;
#ifdef RJ_OPS
    if (s_isop[pc >> 2]) O_NOTE(s_isop[pc >> 2] - 1); else if (pc == 0xD55C) O_NOTE(0);
#endif
    if (pc == 0xD55C && s_scr == 1) step(c, 0, c->gpr[83]._u32[0] - 2);
    if (!s_left[pc >> 2] && !s_scr) return;
    if (s_left[pc >> 2] && !s_full) rp_out("a command left");
    if (s_isop[pc >> 2]) {
        t_seen[s_isop[pc >> 2] - 1]++;
        if (s_scr == 1) step(c, s_isop[pc >> 2] - 1, c->gpr[83]._u32[0] - 2);
        if (s_scr == 1) dead_stack(c); if (s_scr == 1) for (int r = 2; r < 80; r += r == 2 ? 3 : 1) for (int k = 0; k < 4; k++) c->gpr[r]._u32[k] = ONE;
        if (s_scr == 2) {
            for (int r = 5; r < 80; r++) for (int k = 0; k < 4; k++) c->gpr[r]._u32[k] = junk();
            const uint32_t sp = c->gpr[1]._u32[0] & 0x3FFF0; for (uint32_t q = sp - 0x1000; q < sp && sp > 0x3F000; q += 4) ls_w(c, q, junk());
        }
    }
    switch (pc) {
    case 0xD5A0: case 0xD800: {
        const uint32_t n = c->gpr[3]._u32[0] >> 16; uint32_t b = ls_r(c, 0xE9F4) & 0x3FFFF, at = ls_r(c, 0xEA00);
        if (b != 0x36000 && b != 0x3A000) { b = 0x36000; at = 0; }
        if (at + n > 0x3F80) { send(c); b ^= 0xC000; at = 0; }
        ls_w(c, 0xE9F4, 0x1D000000 | b); ls_w(c, 0xE9D8, 0x1D000000 | (b + 128 + at)); ls_w(c, 0xEA00, at + n); skip(c); break; }
    case 0xD254: case 0xDCC0: case 0xDD08: case 0xDD60: skip(c); break;
    case 0xDA90: send(c); rp_out("the end");
    }
}
static uint32_t rj_be4(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return __builtin_bswap32(w); }
static const char* go(spu_context* c, uint32_t pc, int native)
{
#ifdef RJ_STORES
    if (getenv("STORES")) { char n[32]; st_put(); if (st_f) fclose(st_f); snprintf(n, sizeof n, "stores_%d.txt", native); st_f = fopen(n, "w"); }
#endif
    c->host_depth = 1; c->int_enable = 0; c->event_status = c->event_mask = 0; c->pc = pc; c->steps = 0; c->mfc_tag_status = 0; c->atomic_stat = 0;
    c->mfc_lsa = c->mfc_eah = c->mfc_eal = c->mfc_size = c->mfc_tag = c->mfc_tag_mask = 0; c->hot = &t_spu_hot;
    s_cmds = s_puts = s_gets = s_getb = 0; s_log = 1; s_why = "returned"; g_spu_trampoline_fn = rj_find(pc); t_spu_direct.depth = ~0u; g_edge_mode = native;
    _mm_setcsr(0x1F80 | SPU_MXCSR_SPU_BITS); s_disp = 0; s_outs = s_outb = 0; if (s_guard) rp_timer(s_guard); const double t0 = now_ns();
    if (!setjmp(s_out)) {
        while (g_spu_trampoline_fn) {
            void (*f)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; f(c); s_disp++;
            if (!g_spu_trampoline_fn && ((uint32_t)c->pc & SPU_LS_MASK) != 0) g_spu_trampoline_fn = spu_indirect_branch;
        }
    }
    s_t = now_ns() - t0; g_edge_mode = 0; if (s_guard) rp_timer(0); return s_why;
}
static int regs_differ(const spu_context* a, const spu_context* b)
{ for (int r = 0; r < 128; r++) if ((r < 2 || r == 3 || r == 4 || r >= 80) && memcmp(&a->gpr[r], &b->gpr[r], 16)) return r; return -1; }
static int chan_differ(const spu_context* a, const spu_context* b)
{ return a->mfc_tag != b->mfc_tag || a->mfc_lsa != b->mfc_lsa || a->mfc_eal != b->mfc_eal || a->mfc_eah != b->mfc_eah || a->mfc_size != b->mfc_size || a->mfc_tag_mask != b->mfc_tag_mask || a->pc != b->pc; }
static long ls_differ(const spu_context* a, const spu_context* b)
{ const uint32_t sp = a->gpr[1]._u32[0], lo = (s_low < sp ? s_low : sp) - 0x1000; for (uint32_t p = 0; p < SPU_LS_SIZE; p += 4) if ((p < lo || p >= sp) && memcmp(a->ls + p, b->ls + p, 4)) return p; return -1; }
static rj_file s_f[NID]; static uint32_t ls_op(int i) { return i > 1 ? rj_be4(rj_ls(&s_f[8], 0) + 0xE850 + 4 * i) : 0xD3B8; } static spu_context *A, *B, *Z;
static const char* s_wa; static int s_verb = 1, s_two;      /* 1: the lifted code against itself with other leftovers in the volatile registers and the dead stack */
/* a difference that comes from leftovers only: the lifted code itself, with other values left in the volatile registers and the
 * dead stack, ends differently or writes something else to every one of the places that differ */
static spu_context* Q;
static int leftovers(uint32_t pc, const char* wa)
{
    static uint8_t dep[0x10000]; memset(dep, 0, sizeof dep);
    for (int k = 0; k < 4; k++) {
        rj_copy(Q, Z); t_ls = Q->ls; s_side = 1; s_scr = 2; const char* wq = go(Q, pc, 0); s_scr = 0;
        if (strcmp(wa, wq) || A->pc != Q->pc || A->gpr[1]._u32[0] != Q->gpr[1]._u32[0]) return 2;
        for (uint32_t p = 0; p < SPU_LS_SIZE; p += 4) if (memcmp(A->ls + p, Q->ls + p, 4)) dep[p >> 2] = 1;
    }
    const uint32_t sp = A->gpr[1]._u32[0], lo = (s_low < sp ? s_low : sp) - 0x1000; if (sp != B->gpr[1]._u32[0]) return 0;
    for (uint32_t p = 0; p < SPU_LS_SIZE; p += 4) if ((p < lo || p >= sp) && !dep[p >> 2] && memcmp(A->ls + p, B->ls + p, 4)) return 0;
    return 1;
}
static int compare(uint32_t pc, int full, const char* name, int show)
{
    s_low = ~0u; s_full = full; rj_copy(A, Z); rj_copy(B, Z); s_scr = !s_two; s_nst[0] = s_nst[1] = s_side = 0; s_trc = getenv("TRACE") ? atoi(getenv("TRACE")) : 0;
    t_ls = A->ls; const char* wa = go(A, pc, 0); s_wa = wa; const uint64_t la = s_log; const long ca = s_cmds, outs = s_outs, outb = s_outb; s_scr = 0;
    if (!strcmp(wa, "endless")) { if (show) printf("%s %05X%s: endless at %05X r81 %05X\n", name, pc, full ? " on" : "", (unsigned)A->pc, A->gpr[81]._u32[0]); return 2; }
    t_ls = B->ls; const uint64_t d = g_edge_stat[s_id].done; s_scr = 1 + s_two; s_side = 1; const char* wb = go(B, pc, !s_two); s_scr = 0; const uint64_t lb = s_log; const long cb = s_cmds, dn = g_edge_stat[s_id].done - d;
    if (!strcmp(wb, "endless")) return 2; const long p = ls_differ(A, B); const int same = !strcmp(wa, wb), r = same && strcmp(wa, "stop") && strcmp(wa, "halt") && !full && !s_two ? regs_differ(A, B) : -1, e = !same || la != lb || (p >= 0 && !s_two) || r >= 0 || (!full && chan_differ(A, B));
    if ((e && s_verb) || show) printf("%s %05X%s: %s at %05X, %ld commands, %ld outputs (%ld bytes), %ld native runs, %s", name, pc, full ? " on" : "", wa, (unsigned)A->pc, ca, outs, outb, dn, e ? "DIFFERENT" : "same");
    if ((e && s_verb) || (show && p >= 0)) printf(" (%s at %05X, %ld commands, log %d, local store %lX: %08X %08X, r%d, channels %d)", wb, (unsigned)B->pc, cb, la == lb, p, p >= 0 ? ls_r(A, p) : 0, p >= 0 ? ls_r(B, p) : 0, r, chan_differ(A, B));
    if ((e && s_verb) || show) printf("\n"); if (e && s_verb && s_trc) parted();
    if (e && p >= 0 && getenv("DIFFS")) { printf("   sp %05X %05X;", A->gpr[1]._u32[0], B->gpr[1]._u32[0]); int n = 0; for (uint32_t q = 0; q < SPU_LS_SIZE && n < 40; q += 4) if (memcmp(A->ls + q, B->ls + q, 4)) { printf(" %05X:%08X/%08X", q, ls_r(A, q), ls_r(B, q)); n++; } printf("\n"); }
    return e;
}
#ifndef RJ_TIME
/* a wild address inside a handler's own frame: the lifted code has saved registers there, the native has not. 1 if the native
 * reads a word below the lowest stack pointer that it has not written itself */
static int frames(uint32_t pc)
{
    memset(t_rd, 0, 0x40000); memset(t_wr, 0, 0x40000); s_low = ~0u; rj_copy(Q, Z); t_ls = Q->ls; s_scr = t_on = 1; go(Q, pc, 1); s_scr = t_on = 0;
    for (uint32_t p = s_low - 0x1000; p < s_low && p < 0x40000; p++) if (t_rd[p]) return 1;
    return 0;
}
static void cov(void)      /* COV=<a generated header>: its blocks that no run has reached */
{
    FILE* f = getenv("COV") ? fopen(getenv("COV"), "r") : 0; static char l[1 << 16]; int n = 0, u = 0; if (!f) return; printf("not reached:");
    while (fgets(l, sizeof l, f)) { const char* p = strstr(l, "RGN_COV(0x"); if (p) { const uint32_t a = strtoul(p + 8, 0, 16) & 0xFFFFFF; n++; if (!t_cov[a]) { t_cov[a] = 2; u++; printf(" %05X", a); } } }
    printf("\n%d of %d blocks reached\n", n - u, n); fclose(f);
}
#endif
int main(int argc, char** argv)
{
    char nm[80]; const char* what = argc > 2 ? argv[2] : "state"; const long trials = argc > 3 ? atol(argv[3]) : 0; int bad = 0;
    for (int k = 0; k < NID; k++) { char p[512]; snprintf(p, sizeof p, "%s/cap_%d.bin", argv[1], s_ids[k].id); FILE* f = fopen(p, "rb"); if (f) { fclose(f); s_f[k] = rj_open(argv[1], s_ids[k].id); } }
    A = rj_new(); B = rj_new(); Z = rj_new(); Q = rj_new(); t_rd = calloc(1, 0x40000); t_wr = calloc(1, 0x40000); s_id = hook_id("GJ/D46C");
    { static const uint16_t l[] = { 0xDA90, 0xD254, 0xD5A0, 0xD800, 0xDCC0, 0xDD08, 0xDD60, 0xD3B8, 0xDB58, 0xCF30, 0x6C60, 0xA4C0, 0x5908, 0x8768, 0x8648, 0x8F80, 0x91D8, 0x93A0, 0x9000,
        0x8B60, 0x8E40, 0x7E00, 0xC7D8, 0xC330, 0xA340, 0x80B8, 0x8248, 0x8468, 0xB100, 0x6840, 0xDB70 }; for (unsigned i = 0; i < sizeof l / 2; i++) s_left[l[i] >> 2] = 1; }
    for (int i = 0; i < 62; i++) s_isop[(ls_op(i) & SPU_LS_MASK) >> 2] = i + 1;
    s_guard = 200; s_two = !strcmp(what, "junk");
#ifndef RJ_TIME
    if (getenv("OPS")) { t_allow = 0; for (const char* q = getenv("OPS"); q && *q; q = strchr(q, ','), q = q ? q + 1 : q) t_allow |= 1ull << atoi(q); }
#endif
    if (!strcmp(what, "state") || s_two) {
        int n = 0; long none = 0;
        for (int k = 0; k < NID; k++) for (long i = 0; i < s_f[k].n; i++) for (int full = 0; full < 2; full++) {
            rj_load(Z, &s_f[k], i); snprintf(nm, sizeof nm, "%d.%ld", s_ids[k].id, i); const int e = compare(s_ids[k].pc, full, nm, trials > 0); none += e == 2; bad += e == 1; n++;
        }
        printf("%d runs, %d bad, %ld endless\n", n, bad, none);
#ifndef RJ_TIME
        printf("done again:"); for (int i = 0; i < 4096; i++) if (s_again[i]) printf(" %d:%ld", i, s_again[i]); printf("\n");
#endif
        printf("native:"); for (int i = 0; i < 62; i++) if (t_ops[i]) printf(" %d:%ld", i, t_ops[i]);
        printf("\nlifted only:"); for (int i = 0; i < 62; i++) if (!t_ops[i] && t_seen[i]) printf(" %d:%ld", i, t_seen[i]); printf("\n");
    }
    if (!strcmp(what, "own")) {
        static int cnt[0x10000]; int n = 0, ended = 0, sent = 0, none = 0; long bytes = 0; s_full = 1;
        for (int k = 0; k < NID; k++) for (long i = 0; i < s_f[k].n; i++) {
            rj_load(Z, &s_f[k], i); rj_copy(A, Z); rj_copy(B, Z); s_low = ~0u; s_side = 0; s_scr = 0;
            t_ls = A->ls; const char* const wa = go(A, s_ids[k].pc, 0); const uint64_t la = s_log; const long ob = s_outb; if (!strcmp(wa, "endless")) { none++; continue; }
            t_ls = B->ls; s_scr = 1; const char* const wb = go(B, s_ids[k].pc, 1); s_scr = 0; n++; ended += !strcmp(wa, "the end"); sent += ob > 0; bytes += ob;
            if (strcmp(wa, wb) || A->pc != B->pc || la != s_log) { bad++; printf("%d.%ld: %s at %05X, %s at %05X, bytes sent %s\n", s_ids[k].id, i, wa, (unsigned)A->pc, wb, (unsigned)B->pc, la == s_log ? "the same" : "DIFFERENT"); }
            for (uint32_t p = 0; p < 0x3E000; p += 4) cnt[p >> 2] += memcmp(A->ls + p, B->ls + p, 4) != 0;
        }
        printf("own leftovers: %d lists, %d to the end, %d sent %ld bytes, %d bad, %d endless\nwords that hang on leftovers:", n, ended, sent, bytes, bad, none);
        for (uint32_t p = 0; p < 0x3E000; p += 4) if (cnt[p >> 2]) { uint32_t e = p; int m = 0; for (; e < 0x3E000 && cnt[e >> 2]; e += 4) if (cnt[e >> 2] > m) m = cnt[e >> 2]; printf(" %05X-%05X:%d", p, e, m); p = e; } printf("\n");
    }
#ifndef RJ_TIME
    if (!strcmp(what, "vary")) {      /* the states with some of the words the run reads changed: another state's value, a bit, a float scaled, a little off */
        const int show = argc > 5 ? atoi(argv[5]) : 3;
        static uint32_t* in[NID][16]; static int nin[NID][16]; static uint32_t* cw[NID][16]; static int ncw[NID][16]; long n = 0, wild = 0, deep = 0, fr = 0, none = 0, ends = 0, cut = 0, left[2] = { 0 }; int ks[NID], nk = 0;
        for (int k = 0; k < NID; k++) if (s_f[k].n) { ks[nk++] = k; for (long i = 0; i < s_f[k].n && i < 16; i++) {
            rj_load(B, &s_f[k], i); memset(t_rd, 0, 0x40000); memset(t_wr, 0, 0x40000); t_ls = B->ls; s_full = t_on = 1; t_cw = cw[k][i] = malloc(4 * 4096); t_ncw = 0; go(B, s_ids[k].pc, 1); t_on = 0; ncw[k][i] = t_ncw; in[k][i] = malloc(0x40000);
            for (uint32_t p = 0xEA80; p < 0x40000; p += 4) if (t_rd[p] | t_rd[p + 1] | t_rd[p + 2] | t_rd[p + 3]) in[k][i][nin[k][i]++] = p; } }
        memset(t_ops, 0, sizeof t_ops); memset(t_seen, 0, sizeof t_seen); s_guard = 40;
        const uint64_t seed = strtoull(argc > 4 ? argv[4] : "1", 0, 0); const long one = getenv("TRIAL") ? atol(getenv("TRIAL")) : -1;
        for (long t = one < 0 ? 0 : one; t < (one < 0 ? trials : one + 1); t++) {
            s_rng = (seed * 1000003 + t) * 0x9E3779B97F4A7C15ull + 0x1234567u; for (int q = 0; q < 6; q++) rnd();
            const int k = ks[rnd() % nk]; const long i = rnd() % s_f[k].n; if (!nin[k][i]) continue; rj_load(Z, &s_f[k], i);
            const int m = rnd() % 16 ? 1 + rnd() % 24 : 0;
            for (int q = 0; q < m; q++) {
                const uint32_t p = in[k][i][rnd() % nin[k][i]]; uint32_t v = ls_r(Z, p); const int how = rnd() % 10;
                if (how < 3) { const int k2 = ks[rnd() % nk]; v = rj_be4(rj_ls(&s_f[k2], rnd() % s_f[k2].n) + p); }
                else if (how == 3) v ^= 1u << (rnd() & 31);
                else if (how == 4) { const float f = ff(v) * (float)(int)(rnd() % 2001 - 1000) / 250.f; if (f == f) v = fb(f); }
                else if (how == 5) v = fb((float)(int)(rnd() % 4001 - 2000) / 1000.f);
                else if (how == 6) v += (rnd() % 5 - 2) << (rnd() & 1 ? 16 : 0);
                else if (how == 7) { static const uint32_t odd[] = { 0, 0x80000000u, 0x7F7FFFFFu, 0x7F800000u, 0x7FC00000u, 0xFF800001u, 1u, 0x00800000u, 0x3F800000u, 0xBF800000u, 0x7F000000u, 0x34000000u }; v = odd[rnd() % 12]; }
                else if (how == 8) v ^= rnd() & 0x000F000Fu;
                else { const uint32_t p2 = in[k][i][rnd() % nin[k][i]]; v = ls_r(Z, p2); }
                ls_w(Z, p, v);
            }
            if (ncw[k][i] && !(rnd() % 3)) for (int q = 1 + rnd() % 6; q; q--) {      /* the commands' own arguments: modes, bases, counts */
                const int c = ncw[k][i]; int j = rnd() % c; for (int f = 0; f < 40; f++) { const uint32_t o = rnd() % 62; int w = 0; for (; w < c && cw[k][i][(j + w) % c] >> 18 != o; w++) {} if (w < c) { j = (j + w) % c; break; } }
                const uint32_t p = cw[k][i][j] & 0x3FFFF, h = rnd(); ls_w(Z, p, ls_r(Z, p) ^ (h & 1 ? 1u << (rnd() & 31) : h & 2 ? (rnd() & 15) << 4 * (rnd() & 7) : (rnd() & 255) << 8 * (rnd() & 3))); }
            snprintf(nm, sizeof nm, "trial %ld: %d.%ld", t, s_ids[k].id, i); const int full = rnd() & 3; s_verb = 0; const int e = compare(s_ids[k].pc, full, nm, 0); s_verb = 1;
            if (e == 2) { none++; continue; } if (s_low <= 0x3F000) { deep++; continue; }
            const char* const wa = s_wa; const int lo = e ? leftovers(s_ids[k].pc, wa) : 0;
            if (memcmp(A->ls + 0x4000, Z->ls + 0x4000, 0xDF00 - 0x4000) || gj_consts(A->ls) != gj_consts(Z->ls)) { wild++; continue; }
            n++; if (!strcmp(s_why, "the end") || !strcmp(s_why, "a command left")) ends++; else cut++;
            if (e && lo) { left[lo - 1]++; continue; } if (e && frames(s_ids[k].pc)) { fr++; continue; }
            if (e && one >= 0) { for (int q = 0; q < 2; q++) { spu_context* const c = q ? B : A; for (uint32_t p = 0x4000; p < 0xEA80; p += 4) if (memcmp(c->ls + p, Z->ls + p, 4)) printf("   %c module %05X: %08X, was %08X\n", 'A' + q, p, ls_r(c, p), ls_r(Z, p)); }      /* which of the changed words it takes */
                static uint32_t o[0x10000]; rj_load(Q, &s_f[k], i); memcpy(o, Q->ls, 0x40000);
                for (uint32_t p = 0; p < 0x40000; p += 4) if (memcmp(Z->ls + p, (uint8_t*)o + p, 4)) {
                    const uint32_t v = ls_r(Z, p); memcpy(Z->ls + p, (uint8_t*)o + p, 4); s_verb = 0; const int f = compare(s_ids[k].pc, full, nm, 0) == 1; s_verb = 1;
                    if (!f) { printf("   takes %05X: %08X, was %08X\n", p, v, ls_r(Z, p)); ls_w(Z, p, v); } }
            }
            if (e && bad++ < show) compare(s_ids[k].pc, full, nm, 0);
        }
        printf("seed %s: %ld compared (%ld to the end of the list or a command left, %ld cut short by a wild address), %d mismatches; %ld differ in leftovers only, %ld runs steered by leftovers, %ld read a handler's frame; left out %ld endless, %ld that wrote on the module, %ld whose stack ran into the buffers\nnative:", argc > 4 ? argv[4] : "1", n, ends, cut, bad, left[0], left[1], fr, none, wild, deep);
        for (int i = 0; i < 62; i++) if (t_ops[i]) printf(" %d:%ld", i, t_ops[i]);
        int na = 0; for (int i = 0; i < 4096; i++) na += s_again[i] != 0; printf("\n%d runs of float operations done again, at one time or another\n", na);
    }
#endif
#ifdef RJ_OPS
#define GO(c, m) (o_m = (m), o_cur = 63, o_last = tsc(), go(c, s_ids[k].pc, m))
#else
#define GO(c, m) go(c, s_ids[k].pc, m)
#endif
    if (!strcmp(what, "time")) {      /* from every state, on to the end of its list; the least of `trials` runs */
        double ta = 0, tb = 0; int n = 0; s_check = 0;
        for (int k = 0; k < NID; k++) { double sa = 0, sb = 0; int m = 0; for (long i = 0; i < s_f[k].n; i++) {
            double ba = 1e18, bb = 1e18; const char* w = ""; rj_load(Z, &s_f[k], i); s_full = 1;
            for (long q = 0; q < trials; q++) { rj_copy(A, Z); w = GO(A, 0); if (strcmp(w, "the end")) break; if (s_t < ba) ba = s_t; rj_copy(B, Z); GO(B, 1); if (s_t < bb) bb = s_t; }
            if (strcmp(w, "the end")) continue; sa += ba; sb += bb; m++; }
            if (m) printf("%d %05X: %d runs, %.2f -> %.2f us\n", s_ids[k].id, s_ids[k].pc, m, sa / m / 1000, sb / m / 1000); ta += sa; tb += sb; n += m; }
#ifdef RJ_OPS
        double sc = 0, sd = 0; for (int i = 0; i < 64; i++) sc += o_t[0][i], sd += o_t[1][i]; printf("all %.0f -> %.0f, of it before the first command %.0f %.0f\n", sc, sd, (double)o_t[0][63], (double)o_t[1][63]);
        for (int i = 0; i < 64; i++) if (o_n[0][i] || o_n[1][i]) printf("op %2d: %5.1f%% %5.1f%%  %7ld %7ld  %8.0f -> %8.0f cycles\n", i, 100 * o_t[0][i] / sc, 100 * o_t[1][i] / sc, o_n[0][i], o_n[1][i], (double)o_t[0][i] / (o_n[0][i] + !o_n[0][i]), (double)o_t[1][i] / (o_n[1][i] + !o_n[1][i]));
#endif
        printf("%d runs to the end of their list: %.2f -> %.2f us, %.1f%% off\n", n, ta / n / 1000, tb / n / 1000, 100 * (1 - tb / ta));
    }
#ifndef RJ_TIME
    cov();
#endif
    return bad != 0;
}
