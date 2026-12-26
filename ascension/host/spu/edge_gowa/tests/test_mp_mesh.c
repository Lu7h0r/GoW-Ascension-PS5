/* MP/4A18: MeshProc's work on one mesh (jobmod_c182d6c5c49d_e0030, 4A18), the lifted code against mp_mesh.h. The captured
 * states are inside that function; from each the lifted code runs on to the next meshes of its job, and those entries are the
 * test's states. Compared after the return: registers 0, 1 and 80 to 127, every channel command in order with its data, the
 * channel state, int_enable and the local store (but the dead stack). The dead stack holds the same random words for both: a
 * structure is built there and copied out whole, with the padding between its fields. "junk" runs the lifted code twice with
 * other leftovers in the volatile registers and there, and shows what of its output depends on them (that padding).
 *   test_mp_mesh <folder of the states> state|junk|vary|time [trials] [seed] [show] */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint8_t *t_ls, *t_rd, *t_wr; static int t_on;
static inline void t_mark(const uint8_t* p, int n, int w)
{
    if (!t_on) return; const uint32_t at = (uint32_t)(p - t_ls);
    for (int i = 0; i < n; i++) if (at + i < 0x40000) { if (w) t_wr[at + i] = 1; else if (!t_wr[at + i]) t_rd[at + i] = 1; }
}
#ifndef RJ_TIME
#define RGN_RD(p, n) t_mark(p, n, 0)
static uint8_t t_cov[0x1000000];      /* a block: its address, and the copy of a function put in place several times times 0x100000 */
#define RGN_COV(a) (t_cov[(a) & 0xFFFFFF] = 1)
#define RGN_WR(p, n) t_mark(p, n, 1)
#endif
struct spu_context;
#define RP_RESUME 1
#define RP_CALL(ctx, at) at_call(ctx, at)
#define RP_IB(ctx) caller(ctx)
static void at_call(struct spu_context* c, uint32_t at); static void caller(struct spu_context* c);
#include "rj_replay.h"
static const struct { int id; uint32_t pc; } s_ids[] = {
    { 95, 0x5760 }, { 96, 0x5FC4 }, { 97, 0x4CB0 }, { 98, 0x5E28 }, { 99, 0x5360 }, { 100, 0x5314 }, { 101, 0x5E68 }, { 102, 0x4E68 }, { 103, 0x4D80 },
    { 104, 0x4E18 }, { 105, 0x5138 }, { 106, 0x5038 }, { 107, 0x5F28 }, { 108, 0x5F90 }, { 109, 0x4F80 }, { 110, 0x6104 }, { 111, 0x6130 }, { 112, 0x4EE0 },
    { 113, 0x4D20 }, { 114, 0x69B8 }, { 115, 0x6730 }, { 116, 0x6820 } };
#define NID (int)(sizeof s_ids / sizeof s_ids[0])
#define ROOT 0x4A18u
static int s_zero, s_junk; static uint8_t* s_got; static long s_ngot, s_room; static int s_want, s_seen; static uint32_t s_from[4096];
static uint32_t junk(void) { return fb((float)(int)(rnd() % 4001 - 2000) / 1000.f); }
static void left(spu_context* c, int from)
{ for (int r = 2; r < 80; r += r == 2 ? from - 2 : 1) for (int k = 0; k < 4; k++) c->gpr[r]._u32[k] = s_junk ? junk() : 0; }
static void at_call(spu_context* c, uint32_t at)
{
    if (s_want && at == ROOT) {
        if (s_ngot == s_room) { s_room += 256; s_got = realloc(s_got, (size_t)s_room * RJ_REC); }
        memcpy(s_got + s_ngot * RJ_REC, c->gpr, 2048); memcpy(s_got + s_ngot * RJ_REC + 2048, c->ls, SPU_LS_SIZE); s_ngot++; if (++s_seen >= s_want) rp_out("enough");
    }
    if (s_zero) left(c, 8);
}
static spu_context *A, *B, *Z;
/* the loop that calls it (63E8 to 6450), for states whose caller is not on the host's stack: the next mesh of the batch */
static void caller(spu_context* c)
{
    if (((uint32_t)c->pc & SPU_LS_MASK) != 0x6448) return;
    if (!s_want) rp_out("returned"); u128* g = c->gpr;
    if (g[84]._u32[0] == g[82]._u32[0]) rp_out("the batch is done");
    if (g[88]._u32[0] == g[82]._u32[0] && !c->ls[g[83]._u32[0] & SPU_LS_MASK]) rp_out("a transfer first");
    for (int k = 0; k < 4; k++) { g[80]._u32[k] += 112; g[82]._u32[k] += 1; }
    g[3] = g[85]; g[4] = g[81]; g[5] = g[80]; g[6] = g[87]; g[7] = g[86]; for (int k = 0; k < 4; k++) { g[81]._u32[k] += 96; g[0]._u32[k] = k ? 0 : 0x6448; }
    c->pc = ROOT; at_call(c, ROOT);
}
static int regs_differ(const spu_context* a, const spu_context* b) { for (int r = 0; r < 128; r++) if ((r < 2 || r >= 80) && memcmp(&a->gpr[r], &b->gpr[r], 16)) return r; return -1; }
static int chan_differ(const spu_context* a, const spu_context* b)
{ return a->mfc_tag != b->mfc_tag || a->mfc_lsa != b->mfc_lsa || a->mfc_eal != b->mfc_eal || a->mfc_eah != b->mfc_eah || a->mfc_size != b->mfc_size || a->mfc_tag_mask != b->mfc_tag_mask || a->int_enable != b->int_enable; }
static long ls_differ(const spu_context* a, const spu_context* b, uint32_t sp)
{ for (uint32_t p = 0; p < SPU_LS_SIZE; p += 4) if ((p < sp - 0x1000 || p >= sp) && memcmp(a->ls + p, b->ls + p, 4)) return p; return -1; }
static const char* lifted(spu_context* c) { return rp_run(c, ROOT, 0); }
static int hook_id(const char* n) { for (int i = 0; i < EDGE_HOOK_MAX; i++) if (s_hook_name[i] && !strcmp(s_hook_name[i], n)) return i; printf("no hook %s\n", n); exit(2); }
static int s_id;
static const char* native(spu_context* c)      /* through its hook, as the game */
{
    const edge_hook_stat was = g_edge_stat[s_id]; g_edge_mode = 1; const char* w = rp_run(c, ROOT, 0); g_edge_mode = 0;
    return g_edge_stat[s_id].calls != was.calls && g_edge_stat[s_id].done == was.done ? "declined" : w;
}
static int s_verb = 1; static long s_put, s_cm;
static int compare(const char* name, int show)
{
    const uint32_t sp = Z->gpr[1]._u32[0] & 0x3FFF0; rj_copy(A, Z); left(A, 8); if (sp > 0x20000) for (uint32_t q = sp - 0x1000; q < sp; q += 4) ls_w(A, q, junk()); rj_copy(B, A);
    s_zero = 1; const char* wa = lifted(A); s_zero = 0; const uint64_t la = s_log; const long ca = s_cmds; s_put += s_puts; s_cm += ca;
    if (!strcmp(wa, "endless") || !strcmp(wa, "commands")) return 2;
    t_ls = B->ls; const char* wb = native(B); if (!strcmp(wb, "declined")) return 3; if (!strcmp(wb, "endless")) return 2;
    const long p = ls_differ(A, B, sp); const int same = !strcmp(wa, wb), done = !strcmp(wa, "returned"), r = done ? regs_differ(A, B) : -1, e = !same || la != s_log || ca != s_cmds || p >= 0 || r >= 0 || (done && chan_differ(A, B));
    if ((e && s_verb) || show) printf("%s: %s, %ld commands, %s (%s, %ld commands, log %d, local store %lX: %08X %08X, r%d, channels %d)\n", name, wa, ca, e ? "DIFFERENT" : "same", wb, s_cmds, la == s_log, p, p >= 0 ? ls_r(A, p) : 0, p >= 0 ? ls_r(B, p) : 0, r, chan_differ(A, B));
    return e;
}
static void state(spu_context* c, long i) { memcpy(c->gpr, s_got + i * RJ_REC, 2048); memcpy(c->ls, s_got + i * RJ_REC + 2048, SPU_LS_SIZE); }
#ifndef RJ_TIME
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
    s_id = hook_id("MP/4A18"); A = rj_new(); B = rj_new(); Z = rj_new(); t_rd = calloc(1, 0x40000); t_wr = calloc(1, 0x40000);
    for (int k = 0; k < NID; k++) {
        char p[512]; snprintf(p, sizeof p, "%s/cap_%d.bin", argv[1], s_ids[k].id); FILE* f = fopen(p, "rb"); if (!f) continue; fclose(f); rj_file q = rj_open(argv[1], s_ids[k].id);
        for (long i = 0; i < q.n; i++) {
            rj_load(A, &q, i); s_want = 3; s_seen = 0; const long was = s_ngot; s_guard = 1; const char* w = rp_run(A, s_ids[k].pc, 0xFFFFC); s_want = 0; for (long j = was; j < s_ngot; j++) s_from[j] = s_ids[k].id * 100 + i;
            if (getenv("CAPS")) printf("%d.%ld %05X: %s at %05X, %ld meshes, %ld commands\n", s_ids[k].id, i, s_ids[k].pc, w, (unsigned)A->pc & 0x3FFFF, s_ngot - was, s_cmds);
        }
        free(q.p);
    }
    printf("%ld meshes from the captured states\n", s_ngot);
    if (!strcmp(what, "state") || !strcmp(what, "junk")) {
        for (s_int = 0; s_int < 2; s_int++) for (long i = 0; i < s_ngot; i++) {
            state(Z, i); snprintf(nm, sizeof nm, "%u #%ld int %d", s_from[i], i, s_int);
            s_rng = 0x9E3779B97F4A7C15ull + i; if (!strcmp(what, "state")) { const int e = compare(nm, trials > 0); if (e == 3) printf("%s: declined\n", nm); bad += e != 0; }
            else {   /* the lifted code against itself with other leftovers */
                rj_copy(A, Z); rj_copy(B, Z); left(A, 8); s_junk = 1; left(B, 8); const uint32_t sp = Z->gpr[1]._u32[0]; for (uint32_t q = sp - 0x1000; q < sp; q += 4) { ls_w(A, q, 0); ls_w(B, q, junk()); }
                s_junk = 0; s_zero = 1; const char* wa = lifted(A); const uint64_t la = s_log; s_junk = 1; const char* wb = lifted(B); s_junk = s_zero = 0;
                const long p = ls_differ(A, B, sp); if (strcmp(wa, wb) || la != s_log || p >= 0 || regs_differ(A, B) >= 0) { bad++; printf("%s: %s %s, log %d, local store %lX", nm, wa, wb, la == s_log, p);
                    if (trials) for (uint32_t q = 0; q < SPU_LS_SIZE; q += 4) if ((q < sp - 0x1000 || q >= sp) && memcmp(A->ls + q, B->ls + q, 4)) printf(" %05X:%08X/%08X", q, ls_r(A, q), ls_r(B, q)); printf(" r3 %X r4 %X r5 %X sp %X\n", Z->gpr[3]._u32[0], Z->gpr[4]._u32[0], Z->gpr[5]._u32[0], sp); }
            }
        }
        printf("%ld runs, %d bad; %ld commands\n", 2 * s_ngot, bad, s_cm);
    }
#ifndef RJ_TIME
    if (!strcmp(what, "vary")) {
        const int show = argc > 5 ? atoi(argv[5]) : 3; const uint64_t seed = strtoull(argc > 4 ? argv[4] : "1", 0, 0); const long one = getenv("TRIAL") ? atol(getenv("TRIAL")) : -1;
        static uint32_t* in[4096]; static int nin[4096]; long n = 0, wild = 0, none = 0, dec = 0, ended = 0;
        for (long i = 0; i < s_ngot; i++) {
            state(B, i); memset(t_rd, 0, 0x40000); memset(t_wr, 0, 0x40000); t_ls = B->ls; t_on = 1; s_int = 0; native(B); t_on = 0; in[i] = malloc(0x40000);
            for (uint32_t p = 0x4000; p < 0x40000; p += 4) if ((p < 0x4000 || p >= 0x7D90) && (t_rd[p] | t_rd[p + 1] | t_rd[p + 2] | t_rd[p + 3])) in[i][nin[i]++] = p;
        }
        for (long t = one < 0 ? 0 : one; t < (one < 0 ? trials : one + 1); t++) {
            s_rng = (seed * 1000003 + t) * 0x9E3779B97F4A7C15ull + 0x1234567u; for (int q = 0; q < 6; q++) rnd();
            const long i = rnd() % s_ngot; if (!nin[i]) continue; state(Z, i); s_int = rnd() & 1; const int m = rnd() % 16 ? 1 + rnd() % 12 : 0;
            for (int q = 0; q < m; q++) {
                const uint32_t p = in[i][rnd() % nin[i]]; uint32_t v = ls_r(Z, p); const int how = rnd() % 10;
                if (how < 3) { const uint8_t* o = s_got + (rnd() % s_ngot) * RJ_REC + 2048 + p; memcpy(&v, o, 4); v = __builtin_bswap32(v); }
                else if (how < 6) v ^= 1u << (rnd() & 31);
                else if (how == 6) v += (rnd() % 5 - 2) << (rnd() & 1 ? 16 : 0);
                else if (how == 7) { static const uint32_t odd[] = { 0, 1, 0xFFFFFFFFu, 0x80000000u, 0x00FF00FFu, 0x01010101u, 0xFFFF0000u, 0x0000FFFFu }; v = odd[rnd() % 8]; }
                else if (how == 8) v ^= rnd() & 0x000F000Fu;
                else v = ls_r(Z, in[i][rnd() % nin[i]]);
                ls_w(Z, p, v);
            }
            if (!(rnd() % 8)) { const int r = 3 + rnd() % 5; Z->gpr[r]._u32[0] += r == 6 || r == 7 ? rnd() % 3 : (rnd() % 3) * 16; }
            snprintf(nm, sizeof nm, "trial %ld: %u #%ld", t, s_from[i], i); s_verb = 0; const int e = compare(nm, 0); s_verb = 1;
            if (e == 2) { none++; continue; } if (e == 3) { dec++; continue; }
            if (memcmp(A->ls + 0x4000, Z->ls + 0x4000, 0x3580)) { wild++; continue; }
            n++; ended += !strcmp(s_why, "returned"); if (e && bad++ < show) compare(nm, 0);
        }
        printf("seed %s: %ld compared (%ld to the return), %d mismatches; left out %ld endless, %ld declined, %ld that wrote on the module\n", argc > 4 ? argv[4] : "1", n, ended, bad, none, dec, wild);
    }
#endif
    if (!strcmp(what, "time")) {
        double ta = 0, tb = 0; s_guard = 0; s_check = 0; for (long i = 0; i < s_ngot; i++) { double ba = 1e18, bb = 1e18; state(Z, i);
            for (long q = 0; q < trials; q++) { rj_copy(A, Z); double t0 = now_ns(); lifted(A); t0 = now_ns() - t0; if (t0 < ba) ba = t0; rj_copy(B, Z); t0 = now_ns(); native(B); t0 = now_ns() - t0; if (t0 < bb) bb = t0; }
            ta += ba; tb += bb; }
        printf("a mesh: %.0f -> %.0f ns (%.1f times)\n", ta / s_ngot, tb / s_ngot, ta / tb);
    }
#ifndef RJ_TIME
    cov();
#endif
    return bad != 0;
}
