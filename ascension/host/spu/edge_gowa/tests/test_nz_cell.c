/* The noise cell native (../nz_cell.h: NZ/63B4 and the calls it serves at NZ/4930) against the lifted pixel loop 0x63B4
 * copied out of the lift (ref_nz_cell.inc, gen_ref_nz_cell.py) with the lifted noise (ref_nz.inc). Every trial runs a
 * whole cell from one state both ways and compares every register and the whole local store, bit for bit.
 *   test_nz_cell <states.bin> [trials] [seed]     states: records of the 128 registers (host order) and the local
 *                                                 store at 0x63B4's entry, saved from the game (v00.96: 96 of the town)
 *   TIME=1 test_nz_cell <states.bin>              ns a cell on the saved states: the loop with NZ/4930 as v00.95 ran
 *                                                 it, and with the cell native
 * The made trials start from a saved state and change it: other matrices, rows, step constants, sums, output constants
 * (large, tiny, zero, denormal, Inf/NaN words), the module's tables, the arrays' places, the pass count and counter. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
void spu_indirect_branch(spu_context* ctx) { (void)ctx; }

#include "../nz_cell.h"
#include "ref_nz.inc"

static int s_mode;   /* a noise call: 0 lifted, 1 NZ/4930 as before, 2 with the cell's served results */
static long s_served;
static void ref_call_4930(spu_context* ctx)
{
    if (s_mode == 1 && nz_4930(ctx)) { SPU_RET(ctx); }   /* as tools/edge_hooks.py's "entrada" */
    if (s_mode == 2) {
        const uint32_t a = t_nzc.armed, l = ctx->gpr[0]._u32[0];
        if (nzc_4930(ctx)) { s_served += a && l != 0x68F8u; SPU_RET(ctx); }
    }
    ref_fn_00004930(ctx);
    ref_fn_00004AB0(ctx);
}
#include "ref_nz_cell.inc"

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static void ls_w(spu_context* c, uint32_t a, uint32_t x)
{
    a &= SPU_LS_MASK & ~3u;
    c->ls[a] = (uint8_t)(x >> 24); c->ls[a + 1] = (uint8_t)(x >> 16); c->ls[a + 2] = (uint8_t)(x >> 8); c->ls[a + 3] = (uint8_t)x;
}
static uint32_t ls_r(const spu_context* c, uint32_t a) { uint32_t w; memcpy(&w, c->ls + (a & SPU_LS_MASK & ~3u), 4); return __builtin_bswap32(w); }
static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    if (!c) exit(2);
    memset(c, 0, sizeof *c);
    c->ls = c->ls_store;
    return c;
}
#define REC (2048u + SPU_LS_SIZE)
static uint8_t* s_st; static long s_n;
static void load(spu_context* c, long i)
{
    memcpy(c->gpr, s_st + (size_t)i * REC, 2048);
    memcpy(c->ls, s_st + (size_t)i * REC + 2048, SPU_LS_SIZE);
    c->host_depth = 2; c->int_enable = 0; c->event_status = 0; c->event_mask = 0; c->pc = 0x63B4;
}
static uint32_t odd(void)   /* an awkward word */
{
    switch (rnd() % 8) {
    case 0: return 0; case 1: return 0x80000000u; case 2: return rnd() & 0x807FFFFFu;
    case 3: return 0x7F800000u | (rnd() & 0x807FFFFFu); case 4: return (rnd() & 0x80000000u) | 0x7F7FFFFFu;
    case 5: return (rnd() & 0x80000000u) | (uint32_t)(1 + rnd() % 40) << 23 | (rnd() & 0x7FFFFFu);
    case 6: return (rnd() & 0x80000000u) | (uint32_t)(140 + rnd() % 110) << 23 | (rnd() & 0x7FFFFFu);
    default: return rnd();
    }
}
static void splat(u128* r, uint32_t v) { for (int i = 0; i < 4; i++) r->_u32[i] = v; }
static float sgn(float a) { return (frnd() * 2 - 1) * a; }
/* 0: as saved; 1: other game-like numbers; 2: something the native may have to decline */
static void change(spu_context* c, int kind)
{
    static const uint8_t mat[8] = { 99, 107, 98, 108, 104, 103, 102, 101 }, rows[4] = { 88, 85, 83, 82 };
    const uint32_t r1 = c->gpr[1]._u32[0];
    if (!kind) return;
    const float place = (float)(1u << (rnd() % 12)), step = (float)(1u << (rnd() % 7));
    if (rnd() % 2) for (int i = 4; i < 8; i++) for (int w = 0; w < 4; w++) c->gpr[mat[i]]._u32[w] = fb(sgn(i == 7 ? place : 1.0f));
    if (rnd() % 4 == 0) for (int i = 0; i < 4; i++) for (int w = 0; w < 4; w++) c->gpr[mat[i]]._u32[w] = fb((i == w) + sgn(0.05f));
    if (rnd() % 2) for (int i = 0; i < 4; i++) for (int w = 0; w < 4; w++) c->gpr[rows[i]]._u32[w] = fb(rnd() % 8 ? sgn(1.0f) : (float)(rnd() % 3) - 1.0f);
    if (rnd() % 2) for (int r = 109; r <= 124; r++) {
        const int ab = r == 122 || r == 123 || r == 120 || r == 117 || r == 115 || r == 116 || r == 112 || r == 110;
        splat(&c->gpr[r], ab && rnd() % 4 ? 0 : fb(rnd() % 8 ? sgn(step) : (float)((int)(rnd() % 17) - 8)));
        if (rnd() % 16 == 0) for (int w = 0; w < 4; w++) c->gpr[r]._u32[w] = fb(sgn(step));
    }
    const uint32_t sum = c->gpr[125]._u32[0];
    if (rnd() % 2) for (uint32_t i = 0; i < 64; i++) ls_w(c, sum + 4 * i, fb(sgn(rnd() % 4 ? 4.0f : 1e4f)));
    if (rnd() % 8 == 0) for (uint32_t i = 0; i < 64; i++) ls_w(c, sum + 4 * i, 0);
    if (rnd() % 4 == 0) for (uint32_t w = 0; w < 4; w++) {
        ls_w(c, r1 + 0x8E0 + 4 * w, fb(sgn(1.0f))); ls_w(c, r1 + 0x8D0 + 4 * w, fb(sgn(2.0f)));
        ls_w(c, r1 + 0x8C0 + 4 * w, fb(sgn(2.0f))); ls_w(c, r1 + 0x9C0 + 4 * w, fb(sgn(100.0f)));
        c->gpr[105]._u32[w] = fb(sgn(1.0f)); c->gpr[106]._u32[w] = fb(sgn(1.5f));
    }
    if (rnd() % 4 == 0) { const uint32_t n = 2 + rnd() % 15; for (uint32_t w = 0; w < 4; w++) ls_w(c, r1 + 0x870 + 4 * w, n); }
    if (rnd() % 4 == 0) for (int w = 0; w < 4; w++) c->gpr[127]._u32[w] = rnd();
    if (rnd() % 8 == 0) for (int r = 0; r < 80; r++) if (r != 1) for (int w = 0; w < 4; w++) c->gpr[r]._u32[w] = rnd();
    if (rnd() % 8 == 0) { const uint32_t o = 0x9000 + 16 * (rnd() % 0x2800); splat(&c->gpr[100], o); }
    if (kind < 2) return;
    for (int k = 1 + rnd() % 2; k; k--) switch (rnd() % 12) {
    case 0: c->gpr[mat[rnd() % 8]]._u32[rnd() % 4] = odd(); break;
    case 1: c->gpr[rows[rnd() % 4]]._u32[rnd() % 4] = odd(); break;
    case 2: splat(&c->gpr[109 + rnd() % 16], odd()); break;
    case 3: ls_w(c, sum + 4 * (rnd() % 64), odd()); break;
    case 4: { static const uint32_t at[4] = { 0x8E0, 0x8D0, 0x8C0, 0x9C0 }; ls_w(c, r1 + at[rnd() % 4] + 4 * (rnd() % 4), odd()); break; }
    case 5: c->gpr[105 + rnd() % 2]._u32[0] = odd(); break;
    case 6: ls_w(c, 0x8680 + 4 * (rnd() % 512), rnd() % 1024); break;
    case 7: ls_w(c, 0x8580 + 4 * (rnd() % 64), rnd() % 2 ? odd() : fb(sgn(4.0f))); break;
    case 8: { const uint32_t a = 0x8430 + 4 * (rnd() % 52); if ((a & ~15u) != 0x8450 && (a & ~15u) != 0x8480) ls_w(c, a, fb(sgn(15.0f))); break; }
    case 9: splat(&c->gpr[100], sum + 16 * ((int)(rnd() % 80) - 40)); break;            /* the arrays over each other */
    case 10: splat(&c->gpr[rnd() % 2 ? 100 : 125], (r1 + 16 * (rnd() % 0xE0) - 0x200) & 0x3FFF0u); break;   /* over the frame */
    default: {   /* the coordinates' own origin and tiny offsets: around 0 */
        for (int w = 0; w < 4; w++) c->gpr[101]._u32[w] = rnd() % 2 ? 0 : fb(sgn(1e-3f));
        break; }
    }
}
static int ok_state(const spu_context* c)   /* the lifted loop ends, and its accesses do not reach its own frame's control */
{
    const uint32_t r1 = c->gpr[1]._u32[0], n = ls_r(c, r1 + 0x870), k = ls_r(c, r1 + 0x9B0);
    if (n <= k || n > 64) return 0;
    const uint32_t f0 = r1 - 0x140, f1 = r1 + 0xC00;
    for (int i = 0; i < 2; i++) {
        const uint32_t a = c->gpr[i ? 125 : 100]._u32[0], z = a + n * (i ? 16u : 32u);
        if (a < f1 && z > f0) return 0;
    }
    return 1;
}
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

int main(int argc, char** argv)
{
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    FILE* f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!f) { fprintf(stderr, "test_nz_cell <states.bin>\n"); return 2; }
    fseek(f, 0, SEEK_END); s_n = ftell(f) / (long)REC; fseek(f, 0, SEEK_SET);
    s_st = (uint8_t*)malloc((size_t)s_n * REC);
    if (fread(s_st, REC, (size_t)s_n, f) != (size_t)s_n) return 2;
    fclose(f);
    t_spu_direct.depth = ~0u;
    spu_context *a = new_ctx(), *b = new_ctx(), *s = new_ctx();
    if (getenv("TIME")) {
        const int m = 16, reps = 300;
        spu_context* c[16];
        for (int i = 0; i < m; i++) { c[i] = new_ctx(); load(c[i], i * (s_n / m)); }
        double best[4] = { 1e30, 1e30, 1e30, 1e30 };
        for (int round = 0; round < 9; round++)
            for (int mode = 0; mode < 4; mode++) {   /* 0: the saved registers put back only; 1: before; 2: the cell native; 3: it alone, without the lifted last pass */
                const double t0 = now_ns();
                for (int r = 0; r < reps; r++)
                    for (int i = 0; i < m; i++) {
                        memcpy(c[i]->gpr, s_st + (size_t)(i * (s_n / m)) * REC, 2048);
                        for (int w = 0; w < 4; w++) ls_w(c[i], c[i]->gpr[1]._u32[0] + 0x9B0 + 4 * w, 0);
                        /* the rows stay the same along the rays, as in the game: TIME=2 makes them again for each cell */
                        s_mode = mode;
                        if (mode >= 2) { if (getenv("TIME")[0] != '2') { static nzc_tls keep[16]; if (r) t_nzc = keep[i]; if (!nz_cell_63b4(c[i])) printf("declined\n"); if (!r) keep[i] = t_nzc; } else nz_cell_63b4(c[i]); }
                        if (mode == 1 || mode == 2) ref_fn_000063B4(c[i]);
                        __asm__ volatile("" ::: "memory");
                    }
                const double t = (now_ns() - t0) / (reps * m);
                if (t < best[mode]) best[mode] = t;
            }
        printf("a cell: before %.0f ns, native %.0f ns (%.0f without the lifted last pass): %.2fx (the state's copy, %.0f ns, taken out)\n", best[1] - best[0],
               best[2] - best[0], best[3] - best[0], (best[1] - best[0]) / (best[2] - best[0]), best[0]);
        return 0;
    }
    const long trials = argc > 2 ? atol(argv[2]) : 20000;
    if (argc > 3) s_rng += (uint64_t)atoll(argv[3]) * 0xD1B54A32D192ED03ull;
    long done[3] = { 0 }, dec[3] = { 0 }, bad[3] = { 0 }, dirty = 0, fast = 0, skip = 0, served0 = 0;
    for (long t = 0; t < trials; t++) {
        const int kind = t < s_n ? 0 : rnd() % 3;
        if (t < s_n || rnd() % 8 == 0 || kind == 0) load(s, t < s_n ? t : (long)(rnd() % (uint32_t)s_n));
        else load(s, (long)(rnd() % (uint32_t)s_n));
        change(s, kind);
        if (!ok_state(s)) { skip++; continue; }
        const uint32_t used = offsetof(spu_context, ls_store);
        memcpy(a, s, used); a->ls = a->ls_store; memcpy(a->ls, s->ls, SPU_LS_SIZE);
        memcpy(b, s, used); b->ls = b->ls_store; memcpy(b->ls, s->ls, SPU_LS_SIZE);
        s_mode = 0;
        ref_fn_000063B4(a);
        const int r = nz_cell_63b4(b);
        if (r) done[kind]++; else dec[kind]++;
        if (!r && (memcmp(b->gpr, s->gpr, 2048) || memcmp(b->ls, s->ls, SPU_LS_SIZE))) dirty++;
        const long sv = s_served;
        u128 b_rows[4] = { b->gpr[88], b->gpr[85], b->gpr[83], b->gpr[82] };
        s_mode = 2;
        ref_fn_000063B4(b);
        if (r) { served0 += s_served - sv != 3; nzc_cell q; memset(&q, 0, sizeof q);
            static const uint8_t cr[4][4] = { { 122, 123, 124, 121 }, { 120, 117, 118, 119 }, { 115, 116, 113, 114 }, { 112, 110, 111, 109 } };
            for (int o = 0; o < 4; o++) for (int k = 0; k < 4; k++) for (int w = 0; w < 3; w++) memcpy(&q.c[o][k][w], &s->gpr[cr[o][k]]._u32[w], 4);
            for (uint32_t m = 0; m < NZC_KEEP; m++) if (!memcmp(t_nzc.set[m].last, b_rows, sizeof b_rows)) { fast += nzc_is_fast(&q, &t_nzc.set[m]); break; } }
        if (memcmp(a->gpr, b->gpr, 2048) || memcmp(a->ls, b->ls, SPU_LS_SIZE) || a->pc != b->pc || a->host_depth != b->host_depth) {
            if (bad[0] + bad[1] + bad[2] < 6) {
                fprintf(stderr, "trial %ld kind %d (native %s):", t, kind, r ? "done" : "declined");
                for (int g = 0; g < 128; g++) if (memcmp(&a->gpr[g], &b->gpr[g], 16)) fprintf(stderr, " r%d %08X/%08X", g, a->gpr[g]._u32[0], b->gpr[g]._u32[0]);
                int k = 0;
                for (uint32_t x = 0; x < SPU_LS_SIZE; x += 4) if (memcmp(a->ls + x, b->ls + x, 4) && k++ < 6) fprintf(stderr, " [%05X] %08X/%08X", x, ls_r(a, x), ls_r(b, x));
                fprintf(stderr, " (%d words; r1 %05X sum %05X out %05X)\n", k, s->gpr[1]._u32[0], s->gpr[125]._u32[0], s->gpr[100]._u32[0]);
            }
            bad[kind]++;
        }
    }
    printf("cells: saved %ld done %ld declined %ld wrong; game-like %ld done %ld declined %ld wrong; awkward %ld done %ld declined %ld wrong\n",
           done[0], dec[0], bad[0], done[1], dec[1], bad[1], done[2], dec[2], bad[2]);
    printf("  %ld by the fast path; %ld declined with something written; %ld native cells whose three calls were not all served; %ld states not usable\n",
           fast, dirty, served0, skip);
    return bad[0] || bad[1] || bad[2] || dirty;
}
