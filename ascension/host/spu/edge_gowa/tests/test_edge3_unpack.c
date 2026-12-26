/* edge3: DCC0's DE6C / DFF0 natives with GOWA_DCC0_UNPACK on (edge_gowa/edge3_unpack.h: 8 indices an AVX2 operation)
 * against off (otavix's byte loops), from the same states: the whole local store, every register and the result
 * must be the same. States as the natives take them: every width (DE6C 1-8, DFF0 9-15), 1-300 blocks, random packed
 * streams, output in place (the loops' case: the indices unpacked over their own stream), apart, or overlapping by a
 * random amount; plus the edge of the bounds (the stream ending 64 bytes before the end of the local store).
 * TIME=1: ns a block for both.
 *     bash run_edge3.sh unpack [trials] */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <xmmintrin.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
#include "edge_otavix/edge_comum.h"
#include "edge_otavix/fn_0000DCC0_de6c.h"
#include "edge_otavix/fn_0000DCC0_dff0.h"

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_ch_fast, g_spu_iojrn_ever, g_spu_drain_split;
uint32_t g_spu_depth_max;
int g_edge_mode = 1;
uint64_t g_edge_off[EDGE_HOOK_MAX / 64];
edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
void edge_hook_name(int id, const char* name) { (void)id; (void)name; }

static uint64_t s_rng = 0x5DEECE66Dull * 977u;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static void splat(u128* r, uint32_t v) { for (int i = 0; i < 4; i++) r->_u32[i] = v; }
static void set4(u128* r, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { r->_u32[0] = a; r->_u32[1] = b; r->_u32[2] = c; r->_u32[3] = d; }

/* the stream's end (the last block's start + 4w... as the loops count: base = r41 + r10 or r46 + r23) and out */
static void place(uint32_t n, uint32_t w, int where, int edge, uint32_t* base, uint32_t* out)
{
    const uint32_t span = 4u * w * n + 64u;
    uint32_t b = edge ? SPU_LS_SIZE - 64u : 0x8000u + 4u * w * n + (rnd() % 0x100u);
    if (b < 4u * w * n + 0x100u) b = 4u * w * n + 0x100u;
    uint32_t o;
    switch (where) {
    case 0: o = (b - 4u * w * (n - 1u) - 2u * w) & ~15u; break;              /* in place: over the stream */
    case 1: o = 0x1000u; break;                                                /* apart (stream above) */
    default: o = ((b - span) & ~15u) - 16u * (rnd() % 16u); break;            /* overlapping, shifted */
    }
    if (o + 64u * n > SPU_LS_SIZE) o = (SPU_LS_SIZE - 64u * n) & ~15u;
    *base = b; *out = o;
    (void)span;
}
static void fill(spu_context* c)
{
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 2) { const uint16_t x = (uint16_t)rnd(); memcpy(c->ls + a, &x, 2); }
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd() << 16 ^ rnd();
}
static void state_de6c(spu_context* c, uint32_t n, uint32_t w, int where, int edge)
{
    fill(c);
    uint32_t base, out;
    place(n, w, where, edge, &base, &out);
    const uint32_t mask = (1u << w) - 1u;
    splat(&c->gpr[27], mask | mask << 16);
    splat(&c->gpr[17], 0u - 4u * w);
    set4(&c->gpr[14], 0, 0, 0xFFFFFFC0u, 0xFFFFFFC0u);
    static const int z[] = { 6, 16, 18, 24, 15, 26, 30 };
    for (unsigned k = 0; k < sizeof z / sizeof z[0]; k++) splat(&c->gpr[z[k]], 0);
    const uint32_t r10 = 4u * w * (n + 1u) + rnd() % (4u * w);   /* voltas = r10 / 4w + 1 = n + 2 */
    const uint32_t r41 = base - r10;
    c->gpr[31]._u32[0] = r41; c->gpr[23]._u32[0] = r41 + 16u; c->gpr[21]._u32[0] = r41 + 32u;
    c->gpr[32]._u32[0] = out; c->gpr[35]._u32[0] = out + 16u; c->gpr[34]._u32[0] = out + 32u; c->gpr[33]._u32[0] = out + 48u;
    splat(&c->gpr[10], r10);
    c->gpr[36]._u32[0] = 64u * (n - 1u);
}
static void state_dff0(spu_context* c, uint32_t n, uint32_t w, int where, int edge)
{
    fill(c);
    uint32_t base, out;
    place(n, w, where, edge, &base, &out);
    const uint32_t mask = (1u << w) - 1u;
    c->gpr[29]._u32[0] = 0x10000u * (1u + rnd() % 255u);
    splat(&c->gpr[27], mask | mask << 16);
    splat(&c->gpr[34], 0u - 2u * w);
    set4(&c->gpr[33], 0, 0, 0xFFFFFFC0u, 0xFFFFFFC0u);
    static const int z[] = { 14, 26, 22, 21, 43, 40, 42, 39, 50, 51, 49, 52 };
    for (unsigned k = 0; k < sizeof z / sizeof z[0]; k++) splat(&c->gpr[z[k]], 0);
    const uint32_t r23 = 4u * w * (n + 1u) + rnd() % (4u * w);
    const uint32_t r46 = base - r23;
    c->gpr[46]._u32[0] = r46; c->gpr[38]._u32[0] = r46 + 16u; c->gpr[37]._u32[0] = r46 + 32u;
    c->gpr[54]._u32[0] = out; c->gpr[55]._u32[0] = out + 16u; c->gpr[57]._u32[0] = out + 32u; c->gpr[56]._u32[0] = out + 48u;
    splat(&c->gpr[23], r23);
    c->gpr[36]._u32[0] = 64u * (n - 1u);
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
    long bad = 0, blocks[2] = { 0, 0 }, took[2] = { 0, 0 }, declined[2] = { 0, 0 };
    for (int t = 0; t < trials; t++) {
        for (int which = 0; which < 2; which++) {
            const uint32_t n = 1u + (t % 8 == 0 ? rnd() % 300u : rnd() % 24u);
            const uint32_t w = which ? 9u + rnd() % 7u : 1u + rnd() % 8u;
            if (which) state_dff0(s0, n, w, t % 3, t % 17 == 0); else state_de6c(s0, n, w, t % 3, t % 17 == 0);
            memcpy(a, s0, sizeof *a); a->ls = a->ls_store;
            memcpy(b, s0, sizeof *b); b->ls = b->ls_store;
            g_edge3_unpack = 0;
            const int ra = which ? fn_0000DCC0_dff0_nativo(a) : fn_0000DCC0_de6c_nativo(a);
            g_edge3_unpack = 1;
            const int rb = which ? fn_0000DCC0_dff0_nativo(b) : fn_0000DCC0_de6c_nativo(b);
            if (ra) { took[which]++; blocks[which] += n; } else declined[which]++;
            if (ra != rb || memcmp(a->ls_store, b->ls_store, SPU_LS_SIZE) || memcmp(a->gpr, b->gpr, sizeof a->gpr)) {
                if (bad < 10) {
                    uint32_t o = 0;
                    while (o < SPU_LS_SIZE && a->ls_store[o] == b->ls_store[o]) o++;
                    fprintf(stderr, "DIFF trial %d %s: n %u w %u where %d, r %d/%d, first LS byte 0x%X\n", t,
                            which ? "DFF0" : "DE6C", n, w, t % 3, ra, rb, o);
                }
                bad++;
            }
        }
    }
    printf("unpack: %d states each; DE6C %ld calls (%ld blocks), declined %ld; DFF0 %ld calls (%ld blocks), declined %ld: "
           "%ld differ\n", trials, took[0], blocks[0], declined[0], took[1], blocks[1], declined[1], bad);
    if (getenv("TIME")) {
        for (int which = 0; which < 2; which++) {
            const uint32_t w = which ? 10u : 6u, n = 32u;
            if (which) state_dff0(s0, n, w, 0, 0); else state_de6c(s0, n, w, 0, 0);
            double best[2] = { 1e30, 1e30 };
            for (int rep = 0; rep < 30; rep++)
                for (int m = 0; m < 2; m++) {
                    g_edge3_unpack = m;
                    memcpy(a, s0, sizeof *a); a->ls = a->ls_store;
                    const double t0 = now_ns();
                    for (int i = 0; i < 300; i++) {
                        memcpy(a->gpr, s0->gpr, sizeof s0->gpr);
                        (void)(which ? fn_0000DCC0_dff0_nativo(a) : fn_0000DCC0_de6c_nativo(a));
                    }
                    const double dt = (now_ns() - t0) / (300.0 * n);
                    if (dt < best[m]) best[m] = dt;
                }
            printf("%s time a block (32 indices, w %u): byte loop %.2f ns, AVX2 %.2f ns (%.2fx)\n", which ? "DFF0" : "DE6C", w,
                   best[0], best[1], best[0] / best[1]);
        }
    }
    _mm_setcsr(csr);
    return bad != 0;
}
