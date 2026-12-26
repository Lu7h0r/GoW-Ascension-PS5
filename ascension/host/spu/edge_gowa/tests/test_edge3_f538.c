/* edge3: fn_0000F538_nativo with GOWA_F538_REG on (edge_gowa/edge3_f538.h: the groups in registers) against off
 * (otavix's path through the 128-byte buffer, the one the game ran until now), from the same states: the whole local
 * store, every register and the result must be the same. States as the native accepts them (the loop's output
 * registers, r32 = r39 = 0), the rest random: 1-200 groups, output apart from, equal to or below the input, matrices
 * and inputs from mixed classes (ordinary, tiny/denormal, zero, huge so the products overflow, exponent 255,
 * 0xFFFFFFFF garbage) so the exact fallback runs too. TIME=1: ns a call for both on ordinary data.
 *     bash run_edge3.sh f538 [trials] */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <xmmintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
#include "edge_otavix/fn_0000F538.h"

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_ch_fast, g_spu_iojrn_ever, g_spu_drain_split;
uint32_t g_spu_depth_max;
int g_edge_mode = 1;
uint64_t g_edge_off[EDGE_HOOK_MAX / 64];
edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
void edge_hook_name(int id, const char* name) { (void)id; (void)name; }

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static uint32_t rw(void) { return rnd() << 16 ^ rnd(); }
/* a float word of a random class; ordinary = 0 for ordinary data only */
static uint32_t fword(int mix)
{
    const uint32_t s = rnd() & 1u ? 0x80000000u : 0;
    const uint32_t k = mix ? rnd() % 16u : 0;
    switch (k) {
    case 1: return s | (rw() & 0x7FFFFFu);                               /* denormal */
    case 2: return s;                                                    /* zero */
    case 3: return s | (uint32_t)(220 + rnd() % 35u) << 23 | (rw() & 0x7FFFFFu);   /* huge */
    case 4: return s | 0x7F800000u | (rw() & 0x7FFFFFu);                 /* exponent 255 */
    case 5: return 0xFFFFFFFFu;
    case 6: return rw();
    case 7: return s | (uint32_t)(1 + rnd() % 30u) << 23 | (rw() & 0x7FFFFFu);     /* tiny */
    default: return s | (uint32_t)(110 + rnd() % 30u) << 23 | (rw() & 0x7FFFFFu); /* ordinary: 2^-17 .. 2^12 */
    }
}
static void wr32be(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

static void make_state(spu_context* c, uint32_t g, int mix, uint32_t* pin, uint32_t* pout)
{
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) { const uint32_t w = rw(); memcpy(ls + a, &w, 4); }
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rw();
    const uint32_t tam = 128u * g;
    const uint32_t in = 0x1000u + 16u * (rnd() % ((SPU_LS_SIZE - 0x2000u - 2u * tam) / 16u));
    uint32_t out;
    switch (rnd() % 4u) {
    case 0: out = in; break;                                              /* in place */
    case 1: out = in + tam + 16u * (rnd() % 64u); break;                  /* above */
    case 2: out = in >= 16u * 64u ? in - 16u * (1u + rnd() % 64u) : in; break;   /* a little below: overlapping */
    default: out = in >= tam ? in - tam : in; break;
    }
    for (uint32_t a = 0; a < tam; a += 4) wr32be(ls + in + a, fword(mix && rnd() % 8u == 0));
    if (mix && rnd() % 2u) {   /* the last group's tail as garbage, as at the end of a list */
        const uint32_t k = 16u * (rnd() % 8u);
        for (uint32_t a = tam - 128u + k; a < tam; a += 4) wr32be(ls + in + a, rnd() % 2u ? 0xFFFFFFFFu : rw());
    }
    for (int r = 33; r <= 36; r++)
        for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = fword(mix && rnd() % 6u == 0);
    for (int i = 0; i < 4; i++) { c->gpr[37]._u32[i] = g + 1u; c->gpr[39]._u32[i] = 0; c->gpr[32]._u32[i] = 0; }
    c->gpr[38]._u32[0] = in;
    static const int reg[8] = { 58, 54, 47, 46, 45, 44, 42, 40 };
    for (int k = 0; k < 8; k++) c->gpr[reg[k]]._u32[0] = out + 16u * (uint32_t)k;
    *pin = in; *pout = out;
}

static double now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

int main(int argc, char** argv)
{
    const int trials = argc > 1 ? atoi(argv[1]) : 3000;
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);   /* the SPU threads' float mode */
    spu_context* a = aligned_alloc(64, sizeof(spu_context));
    spu_context* b = aligned_alloc(64, sizeof(spu_context));
    spu_context* s0 = aligned_alloc(64, sizeof(spu_context));
    memset(s0, 0, sizeof *s0);
    s0->ls = s0->ls_store;
    long bad = 0, groups = 0, refeitos = 0, declined = 0;
    for (int t = 0; t < trials; t++) {
        const uint32_t g = 1u + (t % 7 == 0 ? rnd() % 200u : rnd() % 24u);
        uint32_t in, out;
        make_state(s0, g, t % 3 != 0, &in, &out);
        memcpy(a, s0, sizeof *a); a->ls = a->ls_store;
        memcpy(b, s0, sizeof *b); b->ls = b->ls_store;
        g_edge3_f538 = 0;
        const int ra = fn_0000F538_nativo(a);
        g_edge3_f538 = 1;
        const int rb = fn_0000F538_nativo(b);
        groups += g;
        if (!ra) declined++;
        /* groups the register path left to otavix's (some block out of range) */
        for (uint32_t j = 0; j < g && ra; j++) {
            uint8_t tmp[128];
            memcpy(tmp, s0->ls + in + 128u * j, 128);
            const __m256 A = f538_k8(s0->gpr[35]), B = f538_k8(s0->gpr[36]), C = f538_k8(s0->gpr[33]), D = f538_k8(s0->gpr[34]);
            if (!f538r_grupo(tmp, 0, 0, A, B, C, D)) refeitos++;
        }
        if (ra != rb || memcmp(a->ls_store, b->ls_store, SPU_LS_SIZE) || memcmp(a->gpr, b->gpr, sizeof a->gpr)) {
            if (bad < 10) {
                uint32_t o = 0;
                while (o < SPU_LS_SIZE && a->ls_store[o] == b->ls_store[o]) o++;
                fprintf(stderr, "DIFF trial %d: g %u in 0x%X out 0x%X, r %d/%d, first LS byte 0x%X\n", t, g, in, out, ra, rb, o);
            }
            bad++;
        }
    }
    printf("f538: %d states, %ld groups (%ld with a block out of range), declined %ld: %ld differ\n",
           trials, groups, refeitos, declined, bad);
    if (getenv("TIME")) {
        for (int gsz = 4; gsz <= 64; gsz *= 4) {
            uint32_t in, out;
            make_state(s0, (uint32_t)gsz, 0, &in, &out);
            if (in + 256u * (uint32_t)gsz + 256u > SPU_LS_SIZE) in = 0x1000u;
            s0->gpr[38]._u32[0] = in;
            out = in + 128u * (uint32_t)gsz + 256u;   /* apart: the input stays ordinary call after call */
            { static const int reg[8] = { 58, 54, 47, 46, 45, 44, 42, 40 };
              for (int k = 0; k < 8; k++) s0->gpr[reg[k]]._u32[0] = out + 16u * (uint32_t)k; }
            double best[2] = { 1e30, 1e30 };
            for (int mode = 0; mode < 2; mode++) {
                g_edge3_f538 = mode;
                for (int rep = 0; rep < 9; rep++) {
                    memcpy(a, s0, sizeof *a); a->ls = a->ls_store;
                    const int N = 2000;
                    const double t0 = now_ns();
                    for (int i = 0; i < N; i++) fn_0000F538_nativo(a);
                    const double dt = (now_ns() - t0) / N;
                    if (dt < best[mode]) best[mode] = dt;
                }
            }
            printf("f538 time, %2d groups: buffer %.1f ns, registers %.1f ns (%.2fx)\n", gsz, best[0], best[1], best[0] / best[1]);
        }
    }
    _mm_setcsr(csr);
    return bad != 0;
}
