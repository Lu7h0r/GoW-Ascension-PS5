/* v00.99: 0xD640's native with d640_fast.h against the native without it, on made states: every register and the whole
 * local store after each call, and the decision alone. The reference is the native's header as it was before (OLD_H, a
 * file: run_d640_fast.sh gives it) or, without one, the same header with both switches at 0.
 *   test_d640_fast <calls> [seed]        TIME=1: times; MASKS=<part>/<parts>: every pattern about the hand-over (masks_test);
 *                                        FLIP=1: another thread changes the switches all the time
 * A call: the registers as the lifted code sets them before the loop, the module's tables, a triangle list with chosen
 * groups out, all of it in random places; one call in four has something no job has (a register or a table changed, the
 * list over the tables, the vertices or the stack, limits anywhere), where the fast path must leave the call to the old
 * one or give what that gives. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
#ifdef OLD_H
#define d640_splat old_d640_splat
#define d640_be16 old_d640_be16
#define d640_ld old_d640_ld
#define d640_inv4 old_d640_inv4
#define d640_decide old_d640_decide
#define d640_grade_da_escala old_d640_grade_da_escala
#define fn_0000D640_laco_nativo old_native
#include OLD_H
#undef d640_splat
#undef d640_be16
#undef d640_ld
#undef d640_inv4
#undef d640_decide
#undef d640_grade_da_escala
#undef fn_0000D640_laco_nativo
#undef GOWA_FN_0000D640_H
#undef D640_VETOR
#undef D640_L
#undef D640_RZ
#endif
#include "edge_otavix/fn_0000D640.h"
#include "esw_flip.h"
SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;

static uint64_t s_r;
static uint32_t rnd(void) { s_r ^= s_r << 13; s_r ^= s_r >> 7; s_r ^= s_r << 17; return (uint32_t)(s_r >> 16); }
static uint32_t below(uint32_t n) { return (uint32_t)(((uint64_t)rnd() * n) >> 32); }
static int one_in(uint32_t n) { return below(n) == 0; }
static double now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return 1e9 * (double)t.tv_sec + (double)t.tv_nsec; }
static u128 v4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { u128 r; r._u32[0] = a; r._u32[1] = b; r._u32[2] = c; r._u32[3] = d; return r; }
static u128 sp(uint32_t a) { return v4(a, a, a, a); }
static void be32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void be16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

static spu_context* mk(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    memset(c, 0, sizeof *c);
    c->ls = c->ls_store;
    return c;
}
static int run_old(spu_context* c)
{
#ifdef OLD_H
    return old_native(c);
#else
    const int a = g_edge_sw99[ESW_D640_PACK], b = g_edge_sw99[ESW_D640_CULL];
    g_edge_sw99[ESW_D640_PACK] = g_edge_sw99[ESW_D640_CULL] = 0;
    const int r = fn_0000D640_laco_nativo(c);
    g_edge_sw99[ESW_D640_PACK] = a;
    g_edge_sw99[ESW_D640_CULL] = b;
    return r;
#endif
}

typedef struct state { uint32_t ib, pb, c, nt, ng, tab, sp; int odd; } state;
#define NV 96u   /* vertices: a third stays always, a third is out always, a third is on the screen */

/* the vertices into ls at pb (index base idx0), the module's tables, the list and the registers */
static void make(spu_context* x, state* s, uint32_t ng, int plain)
{
    uint8_t* const ls = x->ls;
    s->ng = ng;
    s->nt = ng ? 4u * ng - below(4) : 0;
    const uint32_t list = 24u * ng + 160u;
    s->tab = 0xFF90;
    s->ib = plain ? 0x20000u : (below(SPU_LS_SIZE - list + 1u) & ~15u);
    s->pb = plain ? 0x18000u : (below(SPU_LS_SIZE - 16u * NV) & ~15u);
    s->c = plain ? 0x14000u : (below(SPU_LS_SIZE - 0x1A0u) & ~15u);
    s->sp = plain ? 0x3F000u : (below(SPU_LS_SIZE - 0x100u) & ~15u);
    s->odd = !plain && one_in(4);
    if (!plain && !s->odd) {   /* apart from each other, as a job has them */
        const uint32_t lo[5] = { s->ib, s->pb, s->c, s->sp, s->tab }, n[5] = { list, 16u * NV, 0x1A0u, 0x100u, 0x300u };
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < i; j++)
                if (lo[i] < lo[j] + n[j] && lo[j] < lo[i] + n[i]) { make(x, s, ng, plain); return; }
    }
    if (s->odd && one_in(3)) s->ib = (s->tab - below(list + 0x300u) + 0x300u) & 0x3FFF0u;           /* the list about the tables */
    if (s->odd && one_in(6)) s->sp = (s->ib + 24u * ng - 0x80u + below(0x100u)) & 0x3FFF0u;         /* the stack about its end */
    if (s->ib + list > SPU_LS_SIZE) s->ib = (SPU_LS_SIZE - list) & ~15u;
    for (uint32_t i = 0; i < 768; i++) ls[s->tab + i] = d640f_tab[i];
    const uint32_t idx0 = one_in(3) ? below(65536u - NV) : 0;
    const uint32_t vb = (s->pb - 16u * idx0) & (one_in(2) ? 0xFFFFFFFFu : SPU_LS_MASK);
    for (uint32_t i = 0; i < NV; i++) {
        uint8_t* const p = ls + s->pb + 16u * i;
        float fx = (float)(int)below(1400u) - 60.0f + (float)below(256) / 256.0f, fy = (float)(int)below(800u) - 40.0f + (float)below(64) / 64.0f;
        if (one_in(8)) fx = (float)below(4);
        be32(p, fbits(fx));
        be32(p + 4, fbits(fy));
        be32(p + 8, i < NV / 3 ? 0u : i < 2 * NV / 3 ? 2u | (4u << below(6)) | 0x80u : one_in(12) ? below(256) : 2u);
        be32(p + 12, rnd());
    }
    /* the list: how much of it is out changes from call to call and along it */
    uint32_t pct = below(5), out = pct == 0 ? 0 : pct == 1 ? 100 : pct == 2 ? 55 : below(101);
    const uint32_t seen = one_in(3) ? 100u : below(60);
    for (uint32_t t = 0; t < 4u * ng + 26u; t++) {
        uint8_t* const p = ls + s->ib + 6u * t;
        if (p + 6 > ls + SPU_LS_SIZE) break;
        if (one_in(64)) out = one_in(4) ? 0 : one_in(3) ? 100 : below(101);
        const uint32_t k = below(100) < seen ? 2u : below(100) < out ? 1u : 0u;
        for (int v = 0; v < 3; v++) be16(p + 2 * v, idx0 + k * (NV / 3) + below(NV / 3));
    }
    if (s->odd && one_in(2)) memcpy(ls + s->tab, d640f_tab, 768);   /* whole again, where the list ran over them */
    be16(ls + s->c + 0x190, 3u * s->nt + below(3));
    /* the registers: anything, then what the code before the loop leaves (0xD6C0-0xD8C8) */
    u128* const g = x->gpr;
    for (int i = 0; i < 128; i++) g[i] = v4(rnd(), rnd(), rnd(), rnd());
    const u128 zero = sp(0);
    g[1] = sp(s->sp);
    g[81] = v4(s->c, rnd(), rnd(), rnd());
    g[29] = v4(vb, rnd(), rnd(), rnd());
    g[39] = sp(fbits(one_in(6) ? (float)(1 + below(16)) : one_in(3) ? 2.0f : 1.0f));
    g[38] = sp(0x3F000000u);
    g[63] = sp(0x80000000u);
    g[55] = sp(0xFFFFFFFFu);
    g[3] = g[5] = g[8] = g[9] = g[10] = g[12] = g[30] = g[41] = g[47] = g[64] = g[46] = zero;
    g[31] = v4(15, 15, 0, 0);
    g[32] = spu_ls_read128(x, s->ib + 16u);
    g[54] = spu_ls_read128(x, s->ib);
    g[33] = sp(s->ib);
    g[34] = sp(ng + 2u);
    g[35] = sp(0x00010203u);
    g[48] = g[69] = v4(0x00010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F);
    g[68] = v4(0x08080808, 0x08080808, 0x18181818, 0x18181818);
    g[71] = sp(0xFFFFFFFFu);
    g[58] = v4(s->ib, rnd(), rnd(), rnd());
    g[59] = v4(s->ib + 16u, rnd(), rnd(), rnd());
    g[62] = v4(s->tab, rnd(), rnd(), rnd());
    g[60] = v4(s->tab + 0x100u, rnd(), rnd(), rnd());
    g[61] = v4(s->tab + 0x200u, rnd(), rnd(), rnd());
    const uint32_t a = (6u * s->nt + 15u) & ~15u;
    g[65] = v4(s->ib + a - 0x11u, s->ib + a - 0x21u, s->ib + a, s->ib + a);
    g[66] = sp((s->nt & 3u) ? 15u >> (s->nt & 3u) : 0u);
    g[67] = sp(s->sp + 0x20u);
    if (!s->odd) return;
    static const uint8_t used[] = { 3, 5, 8, 9, 10, 12, 30, 31, 32, 33, 34, 35, 41, 46, 47, 48, 54, 58, 59, 60, 61, 62, 64, 65, 66, 67, 68, 69, 71, 81, 39 };
    for (uint32_t n = below(3); n; n--) {
        const uint32_t r = used[below(sizeof used)], w = below(4);
        switch (below(5)) {
        case 0: g[r]._u32[w] ^= 1u << below(32); break;
        case 1: g[r]._u32[w] += (below(9) - 4u) * (one_in(2) ? 16u : 1u); break;
        case 2: g[r] = zero; break;
        case 3: g[r] = sp(below(SPU_LS_SIZE)); break;
        default: g[r]._u32[w] = rnd();
        }
    }
    if (one_in(4)) ls[s->tab + below(768)] ^= (uint8_t)(1u << below(8));
    if (one_in(4)) { g[65] = v4(s->ib + below(list), s->ib + below(list), 0, 0); }
    if (one_in(12)) g[62] = v4(s->tab & ~0xFFu, 0, 0, 0);
    if (one_in(12)) { g[10] = v4(rnd(), rnd(), rnd(), rnd()); g[12] = v4(rnd(), rnd(), rnd(), rnd()); g[30] = v4(rnd(), rnd(), rnd(), rnd()); g[64] = v4(rnd(), rnd(), rnd(), rnd()); }
}

static uint64_t s_bad;
static int differ(const spu_context* a, const spu_context* b, const state* s, int ra, int rb, uint64_t n, const char* what)
{
    int bad = ra != rb;
    if (memcmp(a->gpr, b->gpr, sizeof a->gpr) || memcmp(a->ls_store, b->ls_store, SPU_LS_SIZE)) bad = 1;
    if (!bad) return 0;
    if (s_bad++ < 8) {
        printf("%s: call %llu differs: list %05X groups %u triangles %u tables %05X stack %05X odd %d; returned %d / %d", what, (unsigned long long)n,
               s->ib, s->ng, s->nt, s->tab, s->sp, s->odd, ra, rb);
        for (int r = 0; r < 128; r++) if (memcmp(&a->gpr[r], &b->gpr[r], 16)) printf(" r%d", r);
        for (uint32_t i = 0, k = 0; i < SPU_LS_SIZE && k < 6; i++) if (a->ls_store[i] != b->ls_store[i]) { printf(" [%05X] %02X/%02X", i, a->ls_store[i], b->ls_store[i]); k++; }
        printf("\n");
    }
    return 1;
}

/* the decision alone, on numbers no scene has: NaN, Inf, huge ones, zeros of both signs, denormals, limits of the grid */
static uint32_t odd_float(void)
{
    static const uint32_t k[] = { 0, 0x80000000u, 0x00000001u, 0x807FFFFFu, 0x3F000000u, 0xBF000000u, 0x3EFFFFFFu, 0x3F7FFFFFu, 0x4E7FFFFFu, 0x4E800000u,
                                  0xCE800000u, 0xCE7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x7F7FFFFFu, 0x3F800000u, 0x4A800000u, 0x4B000000u, 0x4AFFFFFFu };
    switch (below(4)) {
    case 0: return k[below(sizeof k / 4)];
    case 1: return fbits((float)(int)below(64) - 32.0f + (float)below(8) / 8.0f);
    case 2: return (below(2) << 31) | ((100u + below(60)) << 23) | (rnd() & 0x7FFFFFu);
    default: return fbits((float)(int)below(3000) / 2.0f - 200.0f);
    }
}
static uint64_t decide_test(uint64_t n, uint64_t* no)
{
    uint8_t* const ls = (uint8_t*)aligned_alloc(64, SPU_LS_SIZE);
    uint64_t bad = 0;
    for (uint32_t i = 0; i < SPU_LS_SIZE; i++) ls[i] = (uint8_t)rnd();
    for (uint64_t k = 0; k < n; k++) {
        const uint32_t ng = 1 + (one_in(8) ? below(120) : below(12)), nt = 4u * ng - below(4), ib = below(0x8000) & ~15u;
        const uint32_t nv = 8 + below(56), pb = 0x20000u + 16u * below(64), rare = below(4) ? 40u + below(400) : 1u + below(4);
        for (uint32_t i = 0; i < nv; i++) {
            uint8_t* const p = ls + (pb & ~15u) + 16u * i;
            for (int w = 0; w < 2; w++) be32(p + 4 * w, one_in(rare) ? odd_float() : one_in(3) ? fbits((float)below(5) * 0.5f) : fbits((float)below(1300) + (float)below(16) / 16.0f));
            be32(p + 8, one_in(6) ? rnd() : one_in(3) ? below(8) : 2u);
        }
        const int same = one_in(4);
        for (uint32_t t = 0; t < 12u * ng + 72u; t++) be16(ls + ib + 2u * t, one_in(same ? 2 : 20) && t ? d640_be16(ls + ib + 2u * t - 2u) : below(nv));
        uint8_t a[128], b[128];
        memset(a, 0xEE, sizeof a);
        memset(b, 0xEE, sizeof b);
        const float esc = one_in(3) ? (float)(1 + below(16)) : one_in(2) ? 2.0f : 1.0f;
#ifdef OLD_H
        const int ra = old_d640_decide(ls, ib, pb, nt, ng, a, esc);
#else
        const int ra = d640_decide(ls, ib, pb, nt, ng, a, esc);
#endif
        const int rb = d640f_decide(ls, ib, pb, nt, ng, b, esc);
        *no += !ra;
        if (ra != rb || (ra && memcmp(a, b, sizeof a))) { if (bad++ < 4) printf("decision %llu differs: groups %u triangles %u, returned %d / %d\n", (unsigned long long)k, ng, nt, ra, rb); }
    }
    free(ls);
    return bad;
}

/* Every one of the 65,536 patterns of the last four groups' masks (the hand-over to the loop is among them), with a last
 * group of 1, 2, 3 and 4 triangles, after 0 to 3 groups that leave the end of the list at each of its eight places in a
 * quadword. `part` of `parts` of them. */
static uint64_t masks_test(spu_context* A, spu_context* B, uint32_t part, uint32_t parts)
{
    enum { VERTS = 4096 };
    const uint32_t pb = 0x24000u;   /* clear of the list, the tables, the job and the stack */
    uint64_t n = 0;
    uint32_t block = 0;
    for (uint32_t lead = 0; lead < 4u; lead++)
        for (uint32_t stay = 0; stay < 8u && stay <= 4u * lead; stay++)
            for (uint32_t last = 1; last <= 4u; last++, block++) {
                if (block % parts != part) continue;
                state s;
                const uint32_t ng = lead + 4u;
                u128 g0[128];
                uint8_t two[2][6 * 32], tail[256];
                make(A, &s, ng, 1);
                s.nt = 4u * ng - 4u + last;
                for (uint32_t i = 0; i < VERTS; i++) {   /* an even one stays (no flag), an odd one is out (0x80) */
                    uint8_t* const p = A->ls + pb + 16u * i;
                    be32(p, fbits((float)below(1280))); be32(p + 4, fbits((float)below(720))); be32(p + 8, i & 1u ? 0x82u : 0u); be32(p + 12, rnd());
                }
                for (uint32_t t = 0; t < 32u; t++)
                    for (int v = 0; v < 3; v++) { const uint32_t i = below(VERTS / 2) * 2u; be16(two[0] + 6 * t + 2 * v, i); be16(two[1] + 6 * t + 2 * v, i + 1u); }
                for (uint32_t i = 0; i < sizeof tail; i++) tail[i] = (uint8_t)rnd();
                be16(A->ls + s.c + 0x190, 3u * s.nt);
                memcpy(g0, A->gpr, sizeof g0);
                g0[29]._u32[0] = pb;
                g0[39] = sp(fbits(1.0f));
                const uint32_t a = (6u * s.nt + 15u) & ~15u;
                g0[65] = v4(s.ib + a - 0x11u, s.ib + a - 0x21u, s.ib + a, s.ib + a);
                g0[66] = sp((s.nt & 3u) ? 15u >> (s.nt & 3u) : 0u);
                memcpy(B->ls, A->ls, SPU_LS_SIZE);
                for (uint32_t k = 0; k < 65536u; k++, n++) {
                    uint8_t* const l = A->ls + s.ib;
                    for (uint32_t t = 0; t < 4u * ng; t++) {
                        const uint32_t out = t < 4u * lead ? t >= stay : k >> (t - 4u * lead) & 1u;
                        memcpy(l + 6u * t, two[out] + 6u * t, 6);
                    }
                    memcpy(l + 24u * ng, tail, 160);
                    memcpy(B->ls + s.ib, l, 24u * ng + 160u);
                    memcpy(A->gpr, g0, sizeof g0);
                    A->gpr[54] = spu_ls_read128(A, s.ib);
                    A->gpr[32] = spu_ls_read128(A, s.ib + 16u);
                    memcpy(B->gpr, A->gpr, sizeof g0);
                    const int ra = run_old(A), rb = fn_0000D640_laco_nativo(B);
                    if (!ra) { if (s_bad++ < 8) printf("masks: the old native refused a call\n"); }
                    if (differ(A, B, &s, ra, rb, n, "masks")) memcpy(B->ls, A->ls, SPU_LS_SIZE);
                }
            }
    return n;
}

static void times(spu_context* A, spu_context* B)
{
    static const uint32_t NG[] = { 1, 2, 3, 4, 5, 6, 8, 16, 40, 80, 160, 320 };
    u128 g0[128];
    static uint8_t list[24 * 320 + 256];
    for (unsigned i = 0; i < sizeof NG / sizeof NG[0]; i++) {
        double best[4] = { 1e9, 1e9, 1e9, 1e9 };
        for (int k = 0; k < 400; k++) {
            state s;
            make(A, &s, NG[i], 1);
            memcpy(B->ls, A->ls, SPU_LS_SIZE);
            memcpy(g0, A->gpr, sizeof g0);
            const uint32_t n = 24u * NG[i] + 160u;
            memcpy(list, A->ls + s.ib, n);
            for (int w = 0; w < 4; w++) {   /* 0: old, 1: both, 2: only the triangles put together, 3: only the decision */
                spu_context* const c = w ? B : A;
                g_edge_sw99[ESW_D640_PACK] = w == 1 || w == 2;
                g_edge_sw99[ESW_D640_CULL] = w == 1 || w == 3;
                double t = 0;
                for (int r = 0; r < 24; r++) {
                    memcpy(c->ls + s.ib, list, n);
                    memcpy(c->gpr, g0, sizeof g0);
                    _mm_lfence();
                    const double t0 = now_ns();
                    if (w) fn_0000D640_laco_nativo(c); else run_old(c);
                    _mm_lfence();
                    if (r >= 4) t += now_ns() - t0;
                }
                if (t / 20 < best[w]) best[w] = t / 20;
            }
        }
        printf("%3u groups: before %.0f ns (%.1f a group), now %.0f (%.1f); only GOWA_D640_PACK %.0f, only GOWA_D640_CULL %.0f\n", NG[i], best[0], best[0] / NG[i],
               best[1], best[1] / NG[i], best[2], best[3]);
    }
}

int main(int argc, char** argv)
{
    const uint64_t n = argc > 1 ? strtoull(argv[1], NULL, 10) : 200000;
    s_r = 0x9E3779B97F4A7C15ull * (argc > 2 ? strtoull(argv[2], NULL, 10) + 1u : 1u);
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    g_edge_sw99[ESW_D640_PACK] = g_edge_sw99[ESW_D640_CULL] = 1;
    g_edge_sw99[8 + ESW_D640_PACK] = g_edge_sw99[8 + ESW_D640_CULL] = 1;   /* the counts, for the report below */
    g_edge_sw99_n[0].said = g_edge_sw99_n[1].said = (int64_t)1 << 60;
    static spu_context *A, *B;
    A = mk();
    B = mk();
    if (getenv("TIME")) { g_edge_sw99[8 + ESW_D640_PACK] = g_edge_sw99[8 + ESW_D640_CULL] = 0; times(A, B); return 0; }
    for (uint32_t i = 0; i < SPU_LS_SIZE; i++) A->ls[i] = (uint8_t)rnd();
    if (getenv("MASKS")) {
        unsigned part = 0, parts = 1;
        sscanf(getenv("MASKS"), "%u/%u", &part, &parts);
        const uint64_t k = masks_test(A, B, part, parts);
        const esw_count* const c = &g_edge_sw99_n[ESW_D640_PACK];
        printf("every pattern of the last four groups: %llu calls, the fast path did %llu, left %llu; %llu differ\n", (unsigned long long)k,
               (unsigned long long)c->done, (unsigned long long)(k - c->done), (unsigned long long)s_bad);
        return s_bad || c->done != k;
    }
    memcpy(B->ls, A->ls, SPU_LS_SIZE);
    const int flips = esw_flip_start();
    uint64_t did = 0, groups = 0, seen[16] = { 0 };
    for (uint64_t k = 0; k < n; k++) {
        state s;
        const uint32_t ng = one_in(400) ? 500u + below(1549) : one_in(3) ? below(14) : one_in(2) ? below(60) : below(240);
        /* made in A, then the same bytes in B: cheaper than a whole copy, and A and B were equal after the last call */
        make(A, &s, ng, 0);
        memcpy(B->gpr, A->gpr, sizeof B->gpr);
        const uint32_t part[5][2] = { { s.ib, 24u * ng + 160u }, { s.pb, 16u * NV }, { s.c, 0x1A0u }, { s.tab, 768u }, { 0, 0 } };
        for (int i = 0; i < 5; i++) memcpy(B->ls + part[i][0], A->ls + part[i][0], part[i][1]);
        if (n > 20000 ? one_in(64) : 1) if (memcmp(A->ls_store, B->ls_store, SPU_LS_SIZE)) { printf("the test itself: the two states differ before call %llu\n", (unsigned long long)k); return 2; }
        const int chk = one_in(16);   /* mode 2 as well: its result is the old one's too */
        g_edge_sw99[ESW_D640_PACK] = g_edge_sw99[ESW_D640_CULL] = 1 + chk;
        const int ra = run_old(A), rb = fn_0000D640_laco_nativo(B);
        did += (uint64_t)(ra != 0);
        groups += ng;
        if (differ(A, B, &s, ra, rb, k, chk ? "check mode" : "call")) memcpy(B->ls, A->ls, SPU_LS_SIZE);
        if (ra) seen[(ng > 0) + (ng > 7) + (ng > 100)]++;
    }
    uint64_t no = 0;
    const uint64_t bad2 = decide_test(n, &no);
    const esw_count* const p = &g_edge_sw99_n[ESW_D640_PACK];
    printf("%llu calls, %llu groups (%llu with no group, %llu of 1-7, %llu of 8-100, %llu longer; %llu refused by both), %llu differ\n", (unsigned long long)n,
           (unsigned long long)groups, (unsigned long long)seen[0], (unsigned long long)seen[1], (unsigned long long)seen[2], (unsigned long long)seen[3],
           (unsigned long long)(n - did), (unsigned long long)s_bad);
    printf("the fast path did %llu; left to the old one: %llu short, %llu registers, %llu pointers, %llu tables, %llu list over the tables, %llu limits; check mode: %llu compared, %llu wrong\n",
           (unsigned long long)p->done, (unsigned long long)p->why[0], (unsigned long long)p->why[1], (unsigned long long)p->why[2], (unsigned long long)p->why[3],
           (unsigned long long)p->why[4], (unsigned long long)p->why[5], (unsigned long long)p->checked, (unsigned long long)p->wrong);
    printf("the decision alone: %llu lists, %llu refused by both, %llu differ; check mode: %llu compared, %llu wrong\n", (unsigned long long)n, (unsigned long long)no,
           (unsigned long long)bad2, (unsigned long long)g_edge_sw99_n[ESW_D640_CULL].checked, (unsigned long long)g_edge_sw99_n[ESW_D640_CULL].wrong);
    esw_flip_said(flips);
    return s_bad || bad2 || p->wrong || g_edge_sw99_n[ESW_D640_CULL].wrong;
}
