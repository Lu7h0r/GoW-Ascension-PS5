/* edge5: the natives of plugins 0x74E6F0 (edge_gowa/edge5_pl74e6.h) and 0x7541C0 (edge5_pl7541.h) against the
 * lifted loops, and a look at plugin 0x751B20's native (otavix's pl_00751B20.h, hook 58).
 *
 * Each trial makes a state the way the game does: the plugin's image in the local store, a vertex-stream context (the
 * attribute list at r3 + 0x160 with the stream pointers beside it), a format descriptor at r6, n vertices at r4, the
 * stack at r1, everything else random; runs the plugin's lifted prologue (0x20000) on it, then from that state the
 * lifted loop function (ref_*: the module as lifted, no hooks) on one copy and the hooked one (hk_*: the module as the
 * game builds it, tools/edge_hooks.py's hooks in) on the other, and compares the whole local store, every register
 * and the pc. Kinds of state, in turn: plain; the output streams glued in attribute order (as the game allocates
 * them); in place (an output stream on the input); outputs overlapping each other; the input or a stream wrapping at
 * the end of the local store; a random descriptor (any widths); unaligned input; registers at the loop's entry
 * changed after the prologue (constants, counts, and the registers the loop carries in: the native must decline or
 * agree); n from 1 to 600 (odd and even), sometimes 1-8.
 * Plugin C is otavix's native, a look rather than a test: compared on the local store, the pc and the registers its
 * caller sees (it leaves the loop's temporaries different, as it always has); differences after "registers changed"
 * (constants it does not check, which the prologue always makes the same) are counted, not failures.
 *     test_edge5 <plugin images dir> [trials] [A|B|C]     TIME=1: ns per call, lifted vs hooked
 *     PERF=<n>: the hooked loop only, [trials] calls on one state of n vertices (for a profiler)
 * Exit status 1 on any difference (plugins A, B; C outside "registers changed"). */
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
void spu_register_function(uint32_t addr, void (*fn)(spu_context*)) { (void)addr; (void)fn; }
void spu_indirect_branch(spu_context* ctx) { (void)ctx; }
void spu_indirect_branch_mt(spu_context* ctx) { (void)ctx; }

void ref_pic_0071BA70_spu_func_00020000(spu_context*); void ref_pic_0071BA70_spu_func_000204C0(spu_context*);
void hk_pic_0071BA70_spu_func_000204C0(spu_context*);
void ref_pic_00721540_spu_func_00020000(spu_context*); void ref_pic_00721540_spu_func_00020338(spu_context*);
void hk_pic_00721540_spu_func_00020338(spu_context*);
void ref_pic_0071EEA0_spu_func_00020000(spu_context*); void ref_pic_0071EEA0_spu_func_00020358(spu_context*);
void hk_pic_0071EEA0_spu_func_00020358(spu_context*);

typedef struct {
    const char* name; const char* img; uint32_t img_size, vsize, nattr; int hook;
    void (*prep)(spu_context*); void (*ref)(spu_context*); void (*hk)(spu_context*);
} plug_t;
static const plug_t PL[3] = {
    { "0x74E6F0 (pic_0071BA70, loop 0x204C0)", "pl74E6F0.bin", 0x900, 16, 4, 102,
      ref_pic_0071BA70_spu_func_00020000, ref_pic_0071BA70_spu_func_000204C0, hk_pic_0071BA70_spu_func_000204C0 },
    { "0x7541C0 (pic_00721540, loop 0x20338)", "pl7541C0.bin", 0x600, 16, 2, 103,
      ref_pic_00721540_spu_func_00020000, ref_pic_00721540_spu_func_00020338, hk_pic_00721540_spu_func_00020338 },
    { "0x751B20 (pic_0071EEA0, loop 0x20358; otavix's native, hook 58)", "pl751B20.bin", 0xC00, 22, 4, 58,
      ref_pic_0071EEA0_spu_func_00020000, ref_pic_0071EEA0_spu_func_00020358, hk_pic_0071EEA0_spu_func_00020358 },
};
static uint8_t* s_img[3];

static uint64_t s_rng = 0x2545F4914F6CDD1Dull;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static void wbe(uint8_t* ls, uint32_t a, uint32_t v)
{
    for (int i = 0; i < 4; i++) ls[(a + (uint32_t)i) & SPU_LS_MASK] = (uint8_t)(v >> (24 - 8 * i));
}

#define E5_TEST_LSQ 0x3FFF0u
enum { K_PLAIN, K_GLUED, K_INPLACE, K_OVERLAP, K_END, K_DESC, K_UNALIGNED, K_PERTURB, K_N };
static const char* KN[K_N] = { "plain", "streams glued (attribute order)", "in place", "outputs overlapping", "at the end of the local store",
                               "random descriptor", "unaligned input", "registers changed" };

typedef struct { uint32_t n, r4, s[4]; int kind; } st_t;

/* the state at the prologue's entry */
static void make_state(spu_context* c, int p, int kind, uint32_t n, st_t* st)
{
    const plug_t* P = &PL[p];
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) { const uint32_t w = rnd() << 16 ^ rnd(); memcpy(ls + a, &w, 4); }
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd() << 16 ^ rnd();
    c->host_depth = 1;
    const uint32_t pic = 16u * (rnd() % 0x800u);      /* the image at 0x20000 + pic: 0x20000..0x28000 */
    c->pic_delta = pic;
    memcpy(ls + 0x20000u + pic, s_img[p], P->img_size);
    /* below the image: the context, the descriptor, the stack; the streams and the input above 0x29000 */
    const uint32_t r3 = 0x1000u + 16u * (rnd() % 64u), r6 = 0x1800u + (rnd() % 256u), r1 = 0x8000u + 16u * (rnd() % 256u);
    const uint32_t ne = (n + 1u) & ~1u;                /* the loops work in pairs */
    const uint32_t in_len = P->vsize * ne + 128u, out_len = 16u * ne + 32u;
    uint32_t cur = 0x29000u + 16u * (rnd() % 64u);
    uint32_t r4 = cur + (kind == K_UNALIGNED ? 1u + rnd() % 15u : 0u);
    cur = (cur + in_len + 16u * (rnd() % 4u) + 31u) & ~15u;
    uint32_t s[4];
    for (uint32_t i = 0; i < 4; i++) { s[i] = cur; cur += out_len + 16u * (rnd() % 4u); }
    for (int i = 3; i > 0; i--) { const int j = (int)(rnd() % (uint32_t)(i + 1)); const uint32_t t = s[i]; s[i] = s[j]; s[j] = t; }
    if (kind == K_GLUED) for (uint32_t i = 1; i < 4; i++) s[i] = s[0] + 16u * ne * i;
    if (kind == K_INPLACE) s[rnd() % P->nattr] = r4 & ~15u;
    if (kind == K_OVERLAP) { const uint32_t a = rnd() % P->nattr, b = rnd() % P->nattr; s[a] = s[b] + 16u * (rnd() % 8u); }
    if (kind == K_END) {
        if (rnd() & 1) r4 = (SPU_LS_SIZE - P->vsize * ne - 16u * (rnd() % 4u)) & SPU_LS_MASK;
        else s[rnd() % P->nattr] = (SPU_LS_SIZE - 16u * ne + 16u * (rnd() % 8u)) & E5_TEST_LSQ;
    }
    /* the attribute list: a few ids in use, then free bytes; the stream pointers of the free slots */
    const uint32_t used = rnd() % 6u;
    for (uint32_t k = 0; k < 16; k++) ls[r3 + 0x160u + k] = k < used ? (uint8_t)(5u + rnd() % 14u) : 0;
    for (uint32_t k = 0; k < P->nattr; k++) wbe(ls, r3 + 16u + 4u * (used + k), s[k]);
    /* the descriptor: per component an integer and a fraction bit count (bytes 16..21), a bias word each (0..12) */
    if (kind != K_DESC) {
        for (int i = 0; i < 3; i++) {
            const uint32_t w = 1u + rnd() % 32u, f = rnd() % (w + 1u);
            ls[r6 + 16u + 2u * (uint32_t)i] = (uint8_t)(w - f);
            ls[r6 + 17u + 2u * (uint32_t)i] = (uint8_t)f;
        }
        if (rnd() & 1) for (int i = 0; i < 4; i++) wbe(ls, r6 + 4u * (uint32_t)i, (uint32_t)((int32_t)(rnd() % 2001u) - 1000));
    }
    c->gpr[1]._u32[0] = r1;
    c->gpr[3]._u32[0] = r3;
    c->gpr[4]._u32[0] = r4;
    c->gpr[5]._u32[0] = n;
    c->gpr[6]._u32[0] = r6;
    st->n = n; st->r4 = r4; memcpy(st->s, s, sizeof s); st->kind = kind;
}

/* after the prologue: registers at the loop's entry changed (constants the natives check, counts they take as they
 * are, the counter) */
static char s_pert[64];
static void perturb(spu_context* c, int p)
{
    static const int regsA[] = { 35, 37, 38, 59, 62, 63, 65, 66, 69, 72, 74, 79, 85, 89, 90, 91, 50, 51, 52, 75, 77, 81, 41, 40, 39, 76, 49,
                                 7, 18, 70, 67, 36, 11, 45, 46, 47, 48, 60, 61, 42, 44, 53, 54, 55, 56, 57, 58, 33, 34, 6 };
    static const int regsB[] = { 19, 20, 22, 25, 26, 27, 30, 32, 33, 34, 35, 37, 38, 39, 41, 42, 43, 2, 3, 36, 29, 28, 24, 18 };
    /* (plugin C: not r56 / r57, the colour scale and bias, which otavix's native takes as they are and uses for pair 0
     * too, where the lifted loop stores the colours the prologue made with them: a change between the two is no state
     * the game makes) */
    static const int regsC[] = { 30, 31, 32, 44, 45, 46, 58, 60, 61, 62, 67, 68, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80 };
    const int* rs = p == 0 ? regsA : p == 1 ? regsB : regsC;
    const int nr = p == 0 ? (int)(sizeof regsA / sizeof regsA[0]) : p == 1 ? (int)(sizeof regsB / sizeof regsB[0])
                                                                    : (int)(sizeof regsC / sizeof regsC[0]);
    const int r = rs[rnd() % (uint32_t)nr];
    const int lane = (int)(rnd() % 4u);
    snprintf(s_pert + strlen(s_pert), sizeof s_pert - strlen(s_pert), " r%d.%d", r, lane);
    switch (rnd() % 4u) {
    case 0: c->gpr[r]._u32[lane] ^= 1u << (rnd() % 32u); break;
    case 1: c->gpr[r]._u32[lane] = rnd() << 16 ^ rnd(); break;
    case 2: c->gpr[r]._u32[lane] += 1u; break;
    default: c->gpr[r]._u32[lane] = rnd() % 64u; break;
    }
}

static spu_context* new_ctx(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    if (!c) exit(2);
    memset(c, 0, sizeof *c);
    c->ls = c->ls_store;
    return c;
}
static void copy_ctx(spu_context* d, const spu_context* s)
{
    memcpy(d->ls_store, s->ls_store, SPU_LS_SIZE);
    memcpy(d->gpr, s->gpr, sizeof s->gpr);
    d->pc = s->pc; d->pic_delta = s->pic_delta; d->host_depth = s->host_depth;
}
/* abi: only the registers a plugin's caller sees (r0 r1 r3 r80-r127; the SPU ABI's volatile ones are the loop's
 * temporaries) */
static int compare(const spu_context* a, const spu_context* b, char* why, size_t wn, int abi)
{
    for (uint32_t x = 0; x < SPU_LS_SIZE; x += 16)
        if (memcmp(a->ls + x, b->ls + x, 16)) { snprintf(why, wn, "local store at %05X", x); return 1; }
    for (int r = 0; r < 128; r++)
        if ((!abi || r <= 1 || r == 3 || r >= 80) && memcmp(&a->gpr[r], &b->gpr[r], 16)) {
            snprintf(why, wn, "r%d (%08X %08X %08X %08X vs %08X %08X %08X %08X)", r, a->gpr[r]._u32[0], a->gpr[r]._u32[1],
                     a->gpr[r]._u32[2], a->gpr[r]._u32[3], b->gpr[r]._u32[0], b->gpr[r]._u32[1], b->gpr[r]._u32[2], b->gpr[r]._u32[3]);
            return 1;
        }
    if (a->pc != b->pc) { snprintf(why, wn, "pc %X vs %X", a->pc, b->pc); return 1; }
    return 0;
}
static double now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

static int load_images(const char* dir)
{
    for (int p = 0; p < 3; p++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, PL[p].img);
        FILE* f = fopen(path, "rb");
        if (!f) { fprintf(stderr, "no %s\n", path); return 0; }
        s_img[p] = (uint8_t*)calloc(1, PL[p].img_size);
        const size_t got = fread(s_img[p], 1, PL[p].img_size, f);
        fclose(f);
        if (got != PL[p].img_size) { fprintf(stderr, "%s: short\n", path); return 0; }
    }
    return 1;
}

/* ns a call of the loop function, lifted and hooked, on one plain state of n vertices (the registers put back before
 * each call; the cost of that alone taken off) */
static void timing(int p, uint32_t n, spu_context* x, spu_context* y)
{
    st_t st;
    make_state(x, p, K_PLAIN, n, &st);
    PL[p].prep(x);
    static u128 g0[128];
    memcpy(g0, x->gpr, sizeof g0);
    const uint32_t pc0 = x->pc;
    double best[3] = { 1e30, 1e30, 1e30 };
    const int reps = 400;
    for (int round = 0; round < 15; round++)
        for (int which = 0; which < 3; which++) {
            double t0 = now_ns();
            for (int r = 0; r < reps; r++) {
                memcpy(x->gpr, g0, sizeof g0); x->pc = pc0;
                if (which == 0) PL[p].ref(x);
                else if (which == 1) PL[p].hk(x);
                else __asm__ volatile("" ::: "memory");
            }
            const double ns = (now_ns() - t0) / reps;
            if (ns < best[which]) best[which] = ns;
        }
    const double l = best[0] - best[2], h = best[1] - best[2];
    printf("  n %4u (%u pairs): lifted %8.1f ns, hooked %8.1f ns: %.2fx (%.2f vs %.2f ns a pair)\n", n, (n + 1) / 2, l, h,
           l / (h > 0 ? h : 1), l / ((n + 1) / 2), h / ((n + 1) / 2));
}

int main(int argc, char** argv)
{
    if (argc < 2 || !load_images(argv[1])) { fprintf(stderr, "usage: test_edge5 <images dir> [trials] [A|B|C]\n"); return 2; }
    const long trials = argc > 2 ? atol(argv[2]) : 3000;
    const char* which = argc > 3 ? argv[3] : "ABC";
    spu_context *s0 = new_ctx(), *a = new_ctx(), *b = new_ctx();
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr((csr & ~0x6000u) | SPU_MXCSR_SPU_BITS);   /* the SPU threads' float mode */
    int bad = 0;
    if (getenv("DUMPC")) {   /* plugin C's loop constants after its prologue, two states */
        for (int s = 0; s < 2; s++) {
            st_t st;
            make_state(a, 2, s ? K_UNALIGNED : K_PLAIN, 37u + 100u * (uint32_t)s, &st);
            PL[2].prep(a);
            static const int rr[] = { 44, 45, 46, 68, 71, 72, 73, 74, 75, 76, 77, 78, 79 };
            for (unsigned i = 0; i < sizeof rr / sizeof rr[0]; i++)
                printf("r%d %08X %08X %08X %08X\n", rr[i], a->gpr[rr[i]]._u32[0], a->gpr[rr[i]]._u32[1], a->gpr[rr[i]]._u32[2], a->gpr[rr[i]]._u32[3]);
        }
        return 0;
    }
    if (getenv("PERF")) {   /* PERF=<n>: the hooked loop function only, on one state, for a profiler */
        const int p = which[0] == 'B' ? 1 : which[0] == 'C' ? 2 : 0;
        st_t st;
        make_state(a, p, K_PLAIN, (uint32_t)atoi(getenv("PERF")), &st);
        PL[p].prep(a);
        static u128 g0[128];
        memcpy(g0, a->gpr, sizeof g0);
        const uint32_t pc0 = a->pc;
        for (long r = 0; r < trials; r++) { memcpy(a->gpr, g0, sizeof g0); a->pc = pc0; PL[p].hk(a); }
        _mm_setcsr(csr);
        return 0;
    }
    for (int p = 0; p < 3; p++) {
        if (!strchr(which, "ABC"[p])) continue;
        long cmp = 0, diff = 0, temps = 0, cdiff = 0, by_kind[K_N] = { 0 }, nat_kind[K_N] = { 0 }, pairs = 0;
        const uint64_t calls0 = g_edge_stat[PL[p].hook].calls, done0 = g_edge_stat[PL[p].hook].done;
        for (long t = 0; t < trials && diff < 10; t++) {
            int quiet = 0;
            const int kind = (int)(t % K_N);
            const uint32_t n = (t % 13) == 0 ? 1u + rnd() % 8u : 1u + rnd() % 600u;
            st_t st;
            make_state(s0, p, kind == K_PERTURB ? K_PLAIN : kind, n, &st);
            PL[p].prep(s0);
            s_pert[0] = 0;
            if (kind == K_PERTURB) { const int k = 1 + (int)(rnd() % 3u); for (int i = 0; i < k; i++) perturb(s0, p); }
            copy_ctx(a, s0);
            copy_ctx(b, s0);
            const uint64_t d0 = g_edge_stat[PL[p].hook].done;
            PL[p].ref(a);
            PL[p].hk(b);
            const int ran = g_edge_stat[PL[p].hook].done != d0;
            cmp++; by_kind[kind]++; nat_kind[kind] += ran;
            if (ran) pairs += (n + 1) / 2;
            char why[200];
            if (p == 2 && ran) { char w2[200]; temps += compare(a, b, w2, sizeof w2, 0); }
            if (compare(a, b, why, sizeof why, p == 2)) {
                if (p == 2 && kind == K_PERTURB) { cdiff++; quiet = 1; }
                else diff++;
            }
            if (quiet) continue;
            if (compare(a, b, why, sizeof why, p == 2)) {
                printf("  trial %ld (%s%s, n %u, native %s): differs: %s\n", t, KN[kind], s_pert, n, ran ? "ran" : "declined", why);
            }
        }
        printf("plugin %s: %ld states, %ld differ; native ran %llu of %llu calls (%ld pairs)\n", PL[p].name, cmp, diff,
               (unsigned long long)(g_edge_stat[PL[p].hook].done - done0), (unsigned long long)(g_edge_stat[PL[p].hook].calls - calls0), pairs);
        if (p == 2) printf("    (compared: the local store, the pc, r0 r1 r3 r80-r127; the temporaries r2-r79 differed after %ld of "
                            "the native's runs; after registers changed, %ld local stores differed: constants it takes for granted)\n",
                           temps, cdiff);
        for (int k = 0; k < K_N; k++) printf("    %-32s %6ld states, native ran in %6ld\n", KN[k], by_kind[k], nat_kind[k]);
        bad |= diff != 0;
        if (getenv("TIME")) {
            const uint32_t ns[] = { 8, 24, 64, 128, 256, 512 };
            for (unsigned i = 0; i < sizeof ns / sizeof ns[0]; i++) timing(p, ns[i], a, b);
        }
    }
    _mm_setcsr(csr);
    return bad;
}
