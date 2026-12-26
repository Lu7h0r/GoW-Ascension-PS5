/* The wave loop's native (../waves_e2b4f0813802.h) against the lifted functions 0xA7D8 and 0xA7F8 (ref_waves.inc, cut out of the
 * lift by run_waves.sh): random vertices and waves, the whole local store and r1, r70, r75, r80 to r127 compared.
 *   test_waves [trials] [seed]     TIME=1: ns a vertex */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "../waves_e2b4f0813802.h"
__thread spu_hot_tls t_spu_hot;
#include "ref_waves.inc"
static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float fr(float m) { return ((float)(rnd() & 0xFFFFFF) / 8388608.0f - 1.0f) * m; }
static void w32(uint8_t* ls, uint32_t a, uint32_t v) { a &= 0x3FFFCu; v = __builtin_bswap32(v); memcpy(ls + a, &v, 4); }
static uint32_t odd(void)   /* any word but an ordinary one */
{ const uint32_t s = rnd() & 0x80000000u; switch (rnd() % 8) { case 0: return s; case 1: return s | (rnd() & 0x7FFFFFu); case 2: return s | 0x7F800000u | (rnd() & 0x7FFFFFu); case 3: return s | 0x7F7FFFFFu; case 4: return s | (1u + rnd() % 40u) << 23 | (rnd() & 0x7FFFFFu); case 5: return s | (150u + rnd() % 60u) << 23 | (rnd() & 0x7FFFFFu); default: return rnd(); } }
static spu_context* nc(void) { spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63); memset(c, 0, sizeof *c); c->ls = c->ls_store; c->hot = &t_spu_hot; return c; }
static void set4(spu_context* c, int r, uint32_t a, uint32_t b, uint32_t d, uint32_t e) { c->gpr[r]._u32[0] = a; c->gpr[r]._u32[1] = b; c->gpr[r]._u32[2] = d; c->gpr[r]._u32[3] = e; }
static void sp(spu_context* c, int r, uint32_t v) { set4(c, r, v, v, v, v); }
static void consts(spu_context* c)
{
    static const uint32_t k[][2] = { {78,0x3C23D70A},{62,0x3F22F983},{61,0x3FC90FD9},{59,0x33A22168},{60,0xBAB24992},{58,0x3D2AA035},{56,0xB94C8C6D},{57,0x3C088342},{55,0xBEFFFFDF},{54,0xBE2AAAA1},{79,0x0DA2425F},{53,0x3F000000},{49,0x80000000},{52,0x3F800000},{73,0x00010203},{81,0},{69,0x00010203},{67,0x04050607},{68,0x08090A0B} };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) sp(c, (int)k[i][0], k[i][1]);
    set4(c, 66, 0x00010203, 0x10111213, 0x00010203, 0x00010203); set4(c, 64, 0x08090A0B, 0x18191A1B, 0x08090A0B, 0x08090A0B); set4(c, 65, 0x00010203, 0x00010203, 0x10111213, 0x00010203); set4(c, 63, 0x08090A0B, 0x08090A0B, 0x18191A1B, 0x08090A0B);
    set4(c, 86, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213); set4(c, 88, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617); set4(c, 77, 0, ~0u, 0, 0); set4(c, 76, 0, 0, 0, ~0u); set4(c, 82, ~0u, ~0u, ~0u, 0);
}
static void run_ref(spu_context* c)
{ void (*f)(spu_context*) = REF_A7D8; while (f != REF_AE38) { g_spu_trampoline_fn = 0; f(c); f = g_spu_trampoline_fn; } }
static long s_all, s_part, s_none, s_v;
static void run_nat(spu_context* c)   /* as the hooks run it */
{
    for (;;) { const uint32_t was = c->gpr[75]._u32[0]; const int r = wv_a7d8(c); s_v += c->gpr[75]._u32[0] - was; if (r == 1) { s_all++; return; } if (r == 2) { s_part++; continue; }
        s_none++; void (*f)(spu_context*) = REF_A7D8; do { g_spu_trampoline_fn = 0; f(c); f = g_spu_trampoline_fn; } while (f != REF_AE38 && f != REF_A7D8); if (f == REF_AE38) return; }
}
int main(int argc, char** argv)
{
    const long N = argc > 1 ? atol(argv[1]) : 3000; if (argc > 2) s_rng ^= (uint64_t)atol(argv[2]) * 0xD1342543DE82EF95ull; if (!s_rng) s_rng = 1;
    t_spu_direct.depth = ~0u; _mm_setcsr((_mm_getcsr() & ~0x6000u) | 0x6000u | 0x8040u);   /* the SPU's float mode */
    spu_context *s = nc(), *a = nc(), *b = nc(); long bad = 0, verts = 0; double tr = 0, tn = 0; const int T = getenv("TIME") != 0;
    for (long q = 0; q < N && bad < 5; q++) {
        for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) { const uint32_t v = rnd(); memcpy(s->ls + i, &v, 4); }
        for (int r = 0; r < 128; r++) set4(s, r, rnd(), rnd(), rnd(), rnd());
        consts(s); const uint32_t n = T ? 600 : 1 + rnd() % (rnd() % 4 ? 40 : 300), i0 = rnd() % 3 ? 0 : rnd() % 50, kind = T ? 0 : rnd() % 8;
        uint32_t at[4], o = 0x2000 + 16 * (rnd() % 64); for (int k = 0; k < 4; k++) { at[k] = o; o += (k == 3 ? 0x400 : 16 * (n + i0)) + 16 * (rnd() % 8); }
        for (int k = 0; k < 3; k++) if (rnd() & 1) { const int j = (int)(rnd() % 3); const uint32_t x = at[k]; at[k] = at[j]; at[j] = x; }
        if (kind == 7 && rnd() % 2) at[rnd() % 3] = at[rnd() % 4] + 16 * (rnd() % 20);                 /* over each other */
        if (kind == 7 && rnd() % 4 == 0) at[rnd() % 4] = 0x40000 - 16 * (rnd() % 40);                  /* round the end */
        const float scale = kind == 1 ? 1e4f : kind == 2 ? 1e-3f : 50.0f, freq = kind == 3 ? 1e5f : kind == 4 ? 1e-4f : 3.0f;
        for (uint32_t i = 0; i < n + i0; i++) for (int k = 0; k < 3; k++) for (uint32_t j = 0; j < 4; j++) w32(s->ls, at[k] + 16 * i + 4 * j, fb(fr(k ? 1.0f : scale)));
        for (uint32_t i = 0; i < 64; i++) for (uint32_t j = 0; j < 4; j++) w32(s->ls, at[3] + 16 * i + 4 * j, fb(fr(i & 1 ? 1.0f : j == 0 ? freq : j == 1 ? 6.3f : j == 2 ? 0.5f : 9.0f)));
        if (kind == 5 || kind == 6) for (uint32_t k = 1 + rnd() % 12; k; k--) w32(s->ls, at[rnd() % (kind == 5 ? 3 : 4)] + 4 * (rnd() % (4 * n)), rnd() % 3 ? odd() : 0);
        if (kind == 6 && rnd() % 2) for (uint32_t i = 0; i < n; i++) if (rnd() % 4 == 0) for (uint32_t j = 0; j < 4; j++) w32(s->ls, at[1 + (i & 1)] + 16 * (i + i0) + 4 * j, rnd() & 0x80000000u);
        sp(s, 75, i0); sp(s, 70, 16 * i0); sp(s, 85, i0 + n); s->gpr[83]._u32[0] = at[0]; s->gpr[80]._u32[0] = at[1]; s->gpr[74]._u32[0] = at[2]; s->gpr[90]._u32[0] = at[3];
        if (kind == 7 && rnd() % 4 == 0) s->gpr[49 + rnd() % 21]._u32[rnd() & 3] ^= 1u << rnd() % 32;    /* another constant */
        memcpy(a, s, sizeof *a); memcpy(b, s, sizeof *b); a->ls = a->ls_store; b->ls = b->ls_store;
        const double t0 = now_ns(); run_ref(a); const double t1 = now_ns(); run_nat(b); const double t2 = now_ns(); tr += t1 - t0; tn += t2 - t1; verts += n;
        int d = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0; for (int r = 0; r < 128; r++) if (r == 1 || r == 70 || r == 74 || r == 75 || r >= 76) d |= memcmp(&a->gpr[r], &b->gpr[r], 16) != 0;
        if (d) { bad++; printf("trial %ld kind %u n %u i0 %u differs", q, kind, n, i0); for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) if (memcmp(a->ls + i, b->ls + i, 4)) { printf(" first at %05X (%05X %05X %05X %05X): %08X, native %08X", i, at[0], at[1], at[2], at[3], __builtin_bswap32(*(uint32_t*)(a->ls + i)), __builtin_bswap32(*(uint32_t*)(b->ls + i))); break; } printf("\n"); }
    }
    printf("%ld trials, %ld vertices (%ld by the native), %ld different; native: whole %ld, part %ld, none %ld\n", N, verts, s_v, bad, s_all, s_part, s_none);
    if (T) printf("%.1f ns a vertex lifted, %.1f native\n", tr / verts, tn / verts);
    return bad != 0;
}
