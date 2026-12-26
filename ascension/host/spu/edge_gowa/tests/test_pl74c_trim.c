/* v00.99: pl74c_trim.h, the 54-byte packer's loop for a job the GPU lights, against the packer without it. Built twice:
 * with -DREF this file is the packer without it (PACKER_H: this tree's header with the switch at 0, or another file).
 *     run_pl74c_trim.sh [calls] [seed]     ALL=1: also every one of the 2^32 inputs of each kind; TIME=1: times
 * Made calls: 8-1024 vertexes, the arrays and the output at random places (one call in four over one another), random
 * and near-limit words in the arrays, trimmed or not, mode 1 or 2; the whole local store and all registers compared. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
#include <time.h>
#include <xmmintrin.h>
#ifdef REF
static int s_trim;
int edge_gpu_trim_pl74_ref(spu_context* c, uint32_t a, uint32_t b, uint32_t d) { (void)c; (void)a; (void)b; (void)d; return s_trim; }
#define edge_gpu_trim_pl74 edge_gpu_trim_pl74_ref
#include "edge_gowa/edge_sw99.h"
#define esw_mode(n) 0          /* the packer's own loop alone */
#include PACKER_H
int ref_pack(spu_context* c, int trim) { s_trim = trim; return pl_0074C580_nativo(c); }
#else
int ref_pack(spu_context* c, int trim);
static int s_trim;
int edge_gpu_trim_pl74(spu_context* c, uint32_t a, uint32_t b, uint32_t d) { (void)c; (void)a; (void)b; (void)d; return s_trim; }
#include "edge_otavix/pl_0074C580.h"
#include "esw_flip.h"

static uint64_t s_rng = 0x2545F4914F6CDD1Dull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static uint32_t below(uint32_t n) { return (uint32_t)(((uint64_t)rnd() * n) >> 32); }
static void be32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e9 + (double)t.tv_nsec; }
static uint32_t word(int kind)
{
    static const uint32_t near[] = { 0x3F800000, 0x3F800100, 0x3F802004, 0x3F804010, 0x47800000, 0x7F800000, 0, 0x00800000, 0x37800040, 0x3A000000 };
    if (kind == 0) return rnd() ^ rnd() << 7;
    if (kind == 1) return (near[below(10)] + below(9) - 4) ^ rnd() << 31;
    return (0x3F800000 - below(0x04000000)) ^ rnd() << 31;     /* what a job has: -1..1 */
}
#define CTX 0x107A0u
static const uint8_t ids[7] = { 1, 3, 4, 27, 28, 29, 30 };
static void state(spu_context* c, uint32_t n, uint32_t out, const uint32_t* at)
{
    uint8_t list[16];
    for (int k = 0; k < 16; k++) list[k] = (uint8_t)(31 + below(200));
    for (int i = 0; i < 7; i++) {
        int k; do k = (int)below(16); while (list[k] <= 30);
        list[k] = ids[i];
        be32(c->ls + CTX + 0x10 + 4 * k, at[i]);
    }
    memcpy(c->ls + CTX + 0x160, list, 16);
    c->gpr[1]._u32[0] = 0x3FE00; c->gpr[3]._u32[0] = CTX; c->gpr[4]._u32[0] = n; c->gpr[5]._u32[0] = out;
}
/* the packer copies attribute 27 with a 12-byte memcpy: a copy onto itself has no one result */
static int onto_itself(uint32_t out, uint32_t a27, uint32_t n)
{
    for (uint32_t v = 2; v < n; v++) { const int32_t d = (int32_t)(out + 54 * v + 24) - (int32_t)(a27 + 16 * v); if (d > -12 && d < 12) return 1; }
    return 0;
}
static uint32_t inv(uint32_t i, uint32_t k) { return i * k; }

int main(int argc, char** argv)
{
    const long calls = argc > 1 ? atol(argv[1]) : 20000;
    if (argc > 2) s_rng += 0x9E3779B97F4A7C15ull * strtoull(argv[2], 0, 10);
    static spu_context* a, * b;
    a = (spu_context*)calloc(1, sizeof *a); b = (spu_context*)calloc(1, sizeof *b);
    a->ls = a->ls_store; b->ls = b->ls_store;
    _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS);
    long bad = 0, over = 0, trimmed = 0, refused = 0; uint64_t verts = 0;
    esw_mode(ESW_PL74C_TRIM);
    g_edge_sw99[8 + ESW_PL74C_TRIM] = 1; g_edge_sw99_n[ESW_PL74C_TRIM].said = (int64_t)1 << 60;
    for (uint32_t x = 0; x < SPU_LS_SIZE; x += 4) { const uint32_t w = rnd(); memcpy(a->ls + x, &w, 4); }
    const int flips = esw_flip_start();
    for (long t = 0; t < calls; t++) {
        const uint32_t n = 8 * (1 + (below(4) ? below(24) : below(128)));
        uint32_t at[7], p = 0x12000 + 16 * below(8), out;
        const int odd = !below(4);
        if (odd) do { for (int i = 0; i < 7; i++) at[i] = 16 * below((SPU_LS_SIZE - 16 * n) / 16 + 1); out = 16 * below((SPU_LS_SIZE - 54 * n - 16) / 16 + 1); if (below(2)) out = (at[below(4)] + 16 * below(2 * n) - 16 * below(3 * n)) & 0x3FFF0; } while (onto_itself(out, at[3], n));
        else {
            const uint32_t first = below(8);
            out = 0;
            for (uint32_t i = 0; i < 8; i++) { if (i == first) { out = p; p += 54 * n + 16; p = (p + 15) & ~15u; } else at[i - (i > first)] = p, p += 16 * n; p += 16 * below(3); }
        }
        for (int k = 0; k < 24; k++) { const uint32_t x = 4 * below(SPU_LS_SIZE / 4), w = rnd(); memcpy(a->ls + x, &w, 4); }
        for (int i = 1; i < 3; i++) for (uint32_t x = 0, kind = below(3); x < 16 * n && at[i] + x + 4 <= SPU_LS_SIZE; x += 4) be32(a->ls + at[i] + x, word((int)(below(8) ? kind : below(3))));
        for (int r = 0; r < 128; r++) for (int w = 0; w < 4; w++) a->gpr[r]._u32[w] = rnd();
        state(a, n, out, at);
        memcpy(b->ls, a->ls, SPU_LS_SIZE); memcpy(b->gpr, a->gpr, sizeof a->gpr);
        const int trim = below(8) != 0;
        g_edge_sw99[ESW_PL74C_TRIM] = below(16) ? 1 : 2;
        s_trim = trim;
        const int ra = ref_pack(a, trim), rb = pl_0074C580_nativo(b);
        if (ra != rb || memcmp(a->ls, b->ls, SPU_LS_SIZE) || memcmp(a->gpr, b->gpr, sizeof a->gpr)) {
            uint32_t x = 0; while (x < SPU_LS_SIZE && a->ls[x] == b->ls[x]) x++;
            if (bad++ < 5) printf("call %ld: %u vertexes, %d %d, byte %05X (vertex %u byte %u)\n", t, n, ra, rb, x, (x - out) / 54, (x - out) % 54);
        }
        verts += ra ? n : 0; trimmed += ra && trim; refused += !ra; over += odd;
    }
    const esw_count* const c = &g_edge_sw99_n[ESW_PL74C_TRIM];
    printf("%ld calls, %llu vertexes (%ld trimmed, %ld refused by both; %ld at any places), %ld differ; the new loop did %llu, left %llu (arrays under the output); "
           "check mode: %llu compared, %llu wrong\n", calls, (unsigned long long)verts, trimmed, refused, over, bad, (unsigned long long)c->done,
           (unsigned long long)c->why[1], (unsigned long long)c->checked, (unsigned long long)c->wrong);
    bad += c->wrong != 0;
    esw_flip_said(flips);
    if (getenv("ALL")) {
        /* vertex i: attribute 4 = (i, i*k1, i*k2, i*k3), attribute 3 = four other odd multiples: every word in each place */
        const uint32_t n = 1024, m = n - 4, at[7] = { 0x12000, 0x16000, 0x1A000, 0x1E000, 0x22000, 0x22000, 0x22000 }, out = 0x28000;
        uint64_t i = 0, wrong = 0;
        g_edge_sw99[ESW_PL74C_TRIM] = 1; s_trim = 1;
        state(a, n, out, at);
        memcpy(b->ls, a->ls, SPU_LS_SIZE); memcpy(b->gpr, a->gpr, sizeof a->gpr);
        while (i >> 32 == 0) {
            for (uint32_t v = 0; v < m; v++, i++) {
                const uint32_t x = (uint32_t)i;
                const uint32_t w4[4] = { x, inv(x, 0x9E3779B1), inv(x, 0x85EBCA77), inv(x, 0xC2B2AE3D) }, w3[4] = { inv(x, 5), inv(x, 0x27D4EB2F), inv(x, 0x165667B1), ~x };
                memcpy(a->ls + at[1] + 16 * (v + 2), w3, 16); memcpy(a->ls + at[2] + 16 * (v + 2), w4, 16);
            }
            memcpy(b->ls + at[1], a->ls + at[1], 0x8000);
            ref_pack(a, 1); pl_0074C580_nativo(b);
            if (memcmp(a->ls + out, b->ls + out, 54 * n + 16)) wrong++;
        }
        printf("all inputs: %llu vertexes, every word in each place of attributes 3 and 4: %llu blocks of %u differ\n", (unsigned long long)i, (unsigned long long)wrong, m);
        bad += wrong != 0;
    }
    if (getenv("TIME")) {
        static const uint32_t N[] = { 8, 16, 32, 64, 128, 256, 512 };
        for (int k = 0; k < 7; k++) {
            const uint32_t n = N[k], at[7] = { 0x12000, 0x16000, 0x1A000, 0x1E000, 0x22000, 0x22000, 0x22000 };
            double t[2];
            state(a, n, 0x28000, at); memcpy(b->ls, a->ls, SPU_LS_SIZE);
            g_edge_sw99[8 + ESW_PL74C_TRIM] = 0; g_edge_sw99[ESW_PL74C_TRIM] = 1; s_trim = 1;
            for (int way = 0; way < 2; way++) {
                double best = 1e30;
                for (int rep = 0; rep < 60; rep++) {
                    const double t0 = now();
                    for (int q = 0; q < 400; q++) { a->gpr[3]._u32[0] = CTX; if (way) pl_0074C580_nativo(a); else ref_pack(a, 1); }
                    const double d = (now() - t0) / 400; if (d < best) best = d;
                }
                t[way] = best;
            }
            printf("%4u vertexes: %.0f -> %.0f ns a call (%.2f -> %.2f a vertex)\n", n, t[0], t[1], t[0] / n, t[1] / n);
        }
    }
    return bad != 0;
}
#endif
