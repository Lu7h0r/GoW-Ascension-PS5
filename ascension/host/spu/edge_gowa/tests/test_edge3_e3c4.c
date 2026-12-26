/* edge3: fn_0000DCC0_e3c4_nativo with GOWA_E3C4_REG on (edge_gowa/edge3_e3c4.h: each 48-byte block merged in
 * registers) against off (otavix's SIMD loop through its 64-byte buffer), from the same states: the whole local store,
 * every register and the result must be the same. States as the native takes them: random control words, a random
 * index stream, the job's two tables (T23: 16 shufb patterns of bytes < 0x20, random; T26: rows d, d+1, ..., d+15
 * with advances 0-16), output in place (= the stream), just after it, before it overlapping, or apart; 1-400 blocks.
 * TIME=1: ns a block for both.
 *     bash run_edge3.sh e3c4 [trials] */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <xmmintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
#include "edge_otavix/fn_0000DCC0_e3c4.h"

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_ch_fast, g_spu_iojrn_ever, g_spu_drain_split;
uint32_t g_spu_depth_max;
int g_edge_mode = 1;
uint64_t g_edge_off[EDGE_HOOK_MAX / 64];
edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
void edge_hook_name(int id, const char* name) { (void)id; (void)name; }

static uint64_t s_rng = 0x2545F4914F6CDD1Dull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }

static void make_state(spu_context* c, uint32_t n, int where)
{
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 2) { const uint16_t w = (uint16_t)rnd(); memcpy(ls + a, &w, 2); }
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd() << 16 ^ rnd();
    const uint32_t t23 = 0x1000u, t26 = 0x1200u, ctl = 0x1400u + 2u * (rnd() % 8u);
    for (int k = 0; k < 256; k++) ls[t23 + (uint32_t)k] = (uint8_t)(rnd() % 0x20u);
    for (int k = 0; k < 16; k++) {
        const uint32_t d = rnd() % 17u;
        for (int b = 0; b < 16; b++) ls[t26 + 16u * (uint32_t)k + (uint32_t)b] = (uint8_t)(d + (uint32_t)b);
    }
    const uint32_t fluxo = 0x4000u + (rnd() % 0x400u) * 2u;
    uint32_t out;
    switch (where) {
    case 0: out = fluxo; break;                                    /* in place */
    case 1: out = fluxo + 48u * n + 80u + 16u * (rnd() % 4u); break;   /* apart, after */
    case 2: out = fluxo - 16u * (1u + rnd() % 16u); break;            /* a little before: overlapping */
    default: out = fluxo + 2u * (rnd() % 64u); break;                 /* inside the stream */
    }
    for (int i = 0; i < 4; i++) {
        c->gpr[21]._u32[i] = n; c->gpr[27]._u32[i] = 0xFFFFFFFEu; c->gpr[29]._u32[i] = ctl + 2u;
        c->gpr[20]._u32[i] = fluxo; c->gpr[17]._u32[i] = out; c->gpr[23]._u32[i] = t23; c->gpr[26]._u32[i] = t26;
    }
}
static double now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

int main(int argc, char** argv)
{
    const int trials = argc > 1 ? atoi(argv[1]) : 3000;
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
    spu_context* a = aligned_alloc(64, sizeof(spu_context));
    spu_context* b = aligned_alloc(64, sizeof(spu_context));
    spu_context* s0 = aligned_alloc(64, sizeof(spu_context));
    memset(s0, 0, sizeof *s0);
    s0->ls = s0->ls_store;
    long bad = 0, blocks = 0, declined = 0;
    for (int t = 0; t < trials; t++) {
        const uint32_t n = 1u + (t % 9 == 0 ? rnd() % 400u : rnd() % 40u);
        make_state(s0, n, t % 4);
        memcpy(a, s0, sizeof *a); a->ls = a->ls_store;
        memcpy(b, s0, sizeof *b); b->ls = b->ls_store;
        g_edge3_e3c4 = 0;
        const int ra = fn_0000DCC0_e3c4_nativo(a);
        g_edge3_e3c4 = 1;
        const int rb = fn_0000DCC0_e3c4_nativo(b);
        if (!ra) declined++; else blocks += n - 1;
        if (ra != rb || memcmp(a->ls_store, b->ls_store, SPU_LS_SIZE) || memcmp(a->gpr, b->gpr, sizeof a->gpr)) {
            if (bad < 10) {
                uint32_t o = 0;
                while (o < SPU_LS_SIZE && a->ls_store[o] == b->ls_store[o]) o++;
                fprintf(stderr, "DIFF trial %d: n %u where %d, r %d/%d, first LS byte 0x%X\n", t, n, t % 4, ra, rb, o);
            }
            bad++;
        }
    }
    printf("e3c4: %d states, %ld blocks written, declined %ld: %ld differ\n", trials, blocks, declined, bad);
    if (getenv("TIME")) {
        make_state(s0, 200, 1);
        double best[2] = { 1e30, 1e30 };
        for (int rep = 0; rep < 30; rep++)
            for (int m = 0; m < 2; m++) {
                g_edge3_e3c4 = m;
                memcpy(a->gpr, s0->gpr, sizeof s0->gpr);
                memcpy(a->ls_store, s0->ls_store, SPU_LS_SIZE); a->ls = a->ls_store;
                const double t0 = now_ns();
                for (int i = 0; i < 200; i++) { memcpy(&a->gpr[17], &s0->gpr[17], 16); fn_0000DCC0_e3c4_nativo(a); }
                const double dt = (now_ns() - t0) / (200.0 * 199.0);
                if (dt < best[m]) best[m] = dt;
            }
        printf("e3c4 time a block (8 triangles): buffer %.2f ns, registers %.2f ns (%.2fx)\n", best[0], best[1], best[0] / best[1]);
    }
    _mm_setcsr(csr);
    return bad != 0;
}
