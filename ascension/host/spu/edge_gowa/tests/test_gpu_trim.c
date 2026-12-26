/* edge-gpu3: GOWA_EDGE_GPU_TRIM (edge_gowa/gpu_trim.h): otavix's 54-byte packer pl_0074C580_nativo told to trim (the job
 * was taken by the GPU lighting) against the same packer told not to (what runs today), from the same states: the whole
 * local store and every register must be the same except bytes 36-53 of the vertexes past the first two, which the
 * trimmed packer leaves as the output buffer had them, and the 12 bytes of the 16-byte block after the output that copy
 * the last vertex's bytes 42-53. States as the packer accepts them: the context's attribute list (ids 1 3 4 27 28 29 30
 * in a random order among other ids), its array table, 8-512 vertexes (a multiple of 8), random words in every array
 * (any float class) and in the output buffer, the stack at the top. TIME=1: ns a call for both (n = 256).
 *     bash run_gpu_trim.sh [trials] */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <xmmintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"

SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_ch_fast, g_spu_iojrn_ever, g_spu_drain_split;
uint32_t g_spu_depth_max;
int g_edge_mode = 1;
uint64_t g_edge_off[EDGE_HOOK_MAX / 64];
edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
void edge_hook_name(int id, const char* name) { (void)id; (void)name; }

/* the title's answer (host/spu/edge_gpu_light.c in the game): here the test's */
static int s_trim;
static uint32_t s_asked[3];
int edge_gpu_trim_pl74(spu_context* ctx, uint32_t a28, uint32_t a29, uint32_t a30)
{
    (void)ctx;
    s_asked[0] = a28; s_asked[1] = a29; s_asked[2] = a30;
    return s_trim;
}
#include "edge_otavix/pl_0074C580.h"

static uint64_t s_rng = 0x2545F4914F6CDD1Dull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static uint32_t rw(void) { return rnd() << 16 ^ rnd(); }
static void wr32be(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

#define CTX 0x107A0u
typedef struct { uint32_t n, dst, arr[7]; } st_t;
static void make_state(spu_context* c, st_t* s, uint32_t nfix)
{
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) { const uint32_t w = rw(); memcpy(ls + a, &w, 4); }
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rw();
    s->n = nfix ? nfix : 8u * (1u + rnd() % 64u);
    /* the attribute list: the seven ids at random places among 16, the others other ids */
    static const uint8_t ids[7] = { 1, 3, 4, 27, 28, 29, 30 };
    uint8_t list[16];
    for (int k = 0; k < 16; k++) list[k] = (uint8_t)(31 + rnd() % 200u);
    int place[16];
    for (int k = 0; k < 16; k++) place[k] = k;
    for (int k = 15; k > 0; k--) { const int x = (int)(rnd() % (uint32_t)(k + 1)); const int t = place[k]; place[k] = place[x]; place[x] = t; }
    for (int i = 0; i < 7; i++) list[place[i]] = ids[i];
    memcpy(ls + CTX + 0x160, list, 16);
    /* the arrays: 16 bytes a vertex, apart; the output above them */
    uint32_t at = 0x12000u;
    for (int k = 0; k < 16; k++) {
        wr32be(ls + CTX + 0x10 + 4u * (uint32_t)k, at);
        for (int i = 0; i < 7; i++) if (place[i] == k) s->arr[i] = at;
        at += 16u * s->n + 16u * (rnd() % 4u);
    }
    s->dst = (at + 15u) & ~15u;
    for (int r = 0; r < 4; r++) c->gpr[1]._u32[r] = r ? rw() : 0x3FE00u;
    for (int r = 0; r < 4; r++) { c->gpr[3]._u32[r] = r ? rw() : CTX; c->gpr[4]._u32[r] = r ? rw() : s->n; c->gpr[5]._u32[r] = r ? rw() : s->dst; }
    c->pc = 0x20000; c->host_depth = 0;
}
static int call(spu_context* c)
{
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
    const int r = pl_0074C580_nativo(c);
    _mm_setcsr(csr);
    return r;
}

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 3000;
    spu_context* a = (spu_context*)calloc(1, sizeof(spu_context));
    spu_context* b = (spu_context*)calloc(1, sizeof(spu_context));
    static uint8_t ls0[SPU_LS_SIZE];
    static u128 g0[128];
    if (!a || !b) return 2;
    a->ls = a->ls_store;
    b->ls = b->ls_store;
    long bad = 0, verts = 0, left = 0;
    for (long t = 0; t < trials && bad < 8; t++) {
        st_t s;
        make_state(a, &s, 0);
        memcpy(ls0, a->ls, SPU_LS_SIZE);
        memcpy(g0, a->gpr, sizeof g0);
        memcpy(b->ls, ls0, SPU_LS_SIZE);
        memcpy(b->gpr, g0, sizeof g0);
        b->pc = a->pc; b->host_depth = 0;
        s_trim = 0;
        const int ra = call(a);
        s_trim = 1;
        s_asked[0] = s_asked[1] = s_asked[2] = 0;
        const int rb = call(b);
        if (ra != 1 || rb != 1) { printf("trial %ld: the packer declined (%d %d)\n", t, ra, rb); bad++; continue; }
        if (s_asked[0] != s.arr[4] || s_asked[1] != s.arr[5] || s_asked[2] != s.arr[6]) {
            printf("trial %ld: the packer asked with arrays %05X %05X %05X, ids 28-30 are at %05X %05X %05X\n", t, s_asked[0],
                   s_asked[1], s_asked[2], s.arr[4], s.arr[5], s.arr[6]); bad++;
        }
        if (memcmp(a->gpr, b->gpr, sizeof g0)) { printf("trial %ld: a register differs\n", t); bad++; }
        /* the bytes that may differ: 36-53 of vertexes 2..n-1 (b: as the buffer had them), the tail's 4..15 */
        const uint32_t end = s.dst + 54u * s.n;
        for (uint32_t x = 0; x < SPU_LS_SIZE; x++) {
            const int vtx = x >= s.dst && x < end;
            const uint32_t v = vtx ? (x - s.dst) / 54u : 0, o = vtx ? (x - s.dst) % 54u : 0;
            if (vtx && v >= 2 && o >= 36) {
                if (b->ls[x] != ls0[x]) { printf("trial %ld: vertex %u byte %u written by the trimmed packer\n", t, v, o); bad++; break; }
                continue;
            }
            if (x >= end + 4 && x < end + 16) {
                if (b->ls[x] != b->ls[end - 12 + (x - end - 4)]) { printf("trial %ld: the tail is not the last 12 bytes\n", t); bad++; break; }
                continue;
            }
            if (a->ls[x] != b->ls[x]) { printf("trial %ld: byte %05X differs (vertex %u byte %u)\n", t, x, v, o); bad++; break; }
        }
        verts += s.n;
        left += s.n > 2 ? (long)(s.n - 2) : 0;
    }
    printf("%ld trials, %ld vertexes packed: the trimmed packer equals the packer but for bytes 36-53 of %ld vertexes "
           "(left as the buffer had them) and the tail's copy of them; failures: %ld\n", trials, verts, left, bad);
    if (getenv("TIME")) {
        st_t s;
        make_state(a, &s, 256);
        memcpy(ls0, a->ls, SPU_LS_SIZE);
        memcpy(g0, a->gpr, sizeof g0);
        for (int mode = 0; mode < 2; mode++) {
            double best = 1e30;
            for (int rep = 0; rep < 40; rep++) {
                s_trim = mode;
                struct timespec t0, t1;
                clock_gettime(CLOCK_MONOTONIC, &t0);
                for (int i = 0; i < 2000; i++) { memcpy(a->gpr, g0, sizeof g0); (void)call(a); }
                clock_gettime(CLOCK_MONOTONIC, &t1);
                const double ns = ((double)(t1.tv_sec - t0.tv_sec) * 1e9 + (double)(t1.tv_nsec - t0.tv_nsec)) / 2000.0;
                if (ns < best) best = ns;
            }
            printf("%s: %.0f ns a call (256 vertexes)\n", mode ? "trimmed" : "the packer as today", best);
        }
    }
    return bad ? 1 : 0;
}
