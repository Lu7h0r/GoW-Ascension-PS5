/* v00.99: vec3_once.h (GOWA_PL752_ONCE), the unit vectors of plugins 0x752710 and 0x74EF90, against edge3's loops.
 *   run_vec3_once.sh [calls] [seed]      TIME=1: times
 *   1. all 1024 x 1024 pairs of fields through both plugins' loops, every pattern of the plugin's table and both places of
 *      a pair: c, a and b against pl752_contas's.
 *   2. made calls of the whole plugins (test_edge3_pl752.c's generators): the plugin's own twelve patterns, patterns
 *      made like them, any bytes; selectors 12-15 rare or common; streams over one another in calls of pl752_pares; the
 *      whole local store and all registers, mode 1 or 2 against mode 0. */
#define EDGE3_PL752_MAIN edge3_pl752_test_main
#include "test_edge3_pl752.c"
#undef main
#include "esw_flip.h"

/* the plugins' own twelve patterns: c in word s / 4 and a, b in the other two; an even s turns words 0 and 2 over (c takes
 * its sign from where it lands in the register: word 0 or 2); the fourth word is -1 or 1 (bit 1) */
static uint8_t vec3_patterns[192];
static void patterns(void)
{
    for (int s = 0; s < 12; s++) {
        uint8_t* p = vec3_patterns + 16 * s;
        for (int w = 0, ab = 0x10; w < 3; w++) {
            const int from = w == s / 4 ? 0 : ab;
            if (from) ab += 4;
            for (int j = 0; j < 4; j++) p[4 * w + j] = (uint8_t)(from + j);
            if (!(s & 1) && !(w & 1)) p[4 * w] |= 0x80;
        }
        p[12] = s & 2 ? 0x3F : 0xBF; p[13] = 0x80;
    }
}

static uint32_t pick(uint32_t n) { return (rnd() << 16 ^ rnd()) % n; }

/* a table: 0 the plugin's own, 1 made like it (any place of c, a and b, any sign, any fourth word), 2 any bytes */
static void table(uint8_t* t, int kind)
{
    if (!kind) { memcpy(t, vec3_patterns, 192); return; }
    for (int i = 0; i < 192; i++) t[i] = (uint8_t)rnd();
    if (kind == 1)
        for (int s = 0; s < 12; s++)
            for (int j = 0; j < 12; j++) {
                static const uint8_t w[4] = { 0x00, 0x10, 0x14, 0x80 };
                if (!(j & 3)) t[16 * s + j] = w[pick(8) ? pick(3) : 3];
                else t[16 * s + j] = (uint8_t)(t[16 * s + (j & ~3)] + (j & 3));
                if (pick(40) == 0) t[16 * s + j] = (uint8_t)(w[pick(3)] + pick(4));
            }
    if (kind == 1) for (int s = 0; s < 12; s++) for (int j = 0; j < 12; j += 4) if (rnd() & 1) t[16 * s + j] |= 0x80;
}
/* few selectors of 12-15 in n records of `step` bytes, the 48 bits at `at` */
static void tame(uint8_t* p, uint32_t n, uint32_t step, uint32_t at, uint32_t one_in)
{
    for (uint32_t v = 0; v < n; v++) for (int k = 2; k < 6; k += 3) {
        uint8_t* b = p + step * v + at + k;
        if ((*b & 15) >= 12 && pick(one_in)) *b = (uint8_t)((*b & 0xF0) | pick(12));
    }
}

int main(int argc, char** argv)
{
    const long calls = argc > 1 ? atol(argv[1]) : 5000;
    const uint64_t seed = argc > 2 ? strtoull(argv[2], 0, 10) : 0;
    for (uint64_t i = 0; i < seed * 977; i++) rnd();
    static spu_context* a, * b, * s0;
    a = (spu_context*)calloc(1, sizeof *a); b = (spu_context*)calloc(1, sizeof *b); s0 = (spu_context*)calloc(1, sizeof *s0);
    a->ls = a->ls_store; b->ls = b->ls_store; s0->ls = s0->ls_store;
    patterns();
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
    esw_mode(ESW_PL752_ONCE);
    g_edge3_pl752 = 1;
    volatile int* const mode = &g_edge_sw99[ESW_PL752_ONCE];
    esw_count* const n = &g_edge_sw99_n[ESW_PL752_ONCE];
    g_edge_sw99[8 + ESW_PL752_ONCE] = 1; n->said = (int64_t)1 << 60;
    long bad = 0;
#define COPY(x) do { memcpy((x)->ls, s0->ls, SPU_LS_SIZE); memcpy((x)->gpr, s0->gpr, sizeof s0->gpr); (x)->pic_delta = s0->pic_delta; } while (0)

    /* 1: 1024 vertexes a call, field a and b of vector 1 = i, of vector 2 = a permutation of it */
    {
        long wrong = 0; uint64_t vecs = 0;
        const uint32_t in = 0x2000, o0 = 0x10000, o1 = 0x18000, o2 = 0x20000, tb = 0x30000;
        for (int turn = 0; turn < 24; turn++) for (uint32_t i = 0; i < 1u << 20; ) {
            for (uint32_t v = 0; v < 1024u; v++, i++) {
                const uint32_t x = i ^ (uint32_t)(turn & 1), y = (x * 0x2BCD1u + 77u) & 0xFFFFFu, s = (v / 2 + (uint32_t)turn) % 12u, r = (v / 2 + 5u * (uint32_t)turn) % 12u;
                const uint64_t w = (uint64_t)x << 28 | (uint64_t)s << 24 | (uint64_t)y << 4 | r;
                uint8_t* p = s0->ls + in + 18u * v;
                for (int k = 0; k < 6; k++) p[12 + k] = (uint8_t)(w >> (40 - 8 * k));
            }
            memcpy(s0->ls + tb, vec3_patterns, 192);
            memcpy(a->ls + in, s0->ls + in, 18u * 1024u); memcpy(b->ls + in, s0->ls + in, 18u * 1024u);
            memcpy(a->ls + tb, s0->ls + tb, 256); memcpy(b->ls + tb, s0->ls + tb, 256);
            *mode = 0; if (!pl752v_pares(a, in, o0, o1, o2, 512, tb)) return 2;
            *mode = 1; if (!pl752v_pares(b, in, o0, o1, o2, 512, tb)) return 2;
            wrong += memcmp(a->ls + o0, b->ls + o0, 0x4000) || memcmp(a->ls + o1, b->ls + o1, 0x4000) || memcmp(a->ls + o2, b->ls + o2, 0x4000);
            vecs += 2048;
        }
        printf("all fields: %llu vectors (every pair of fields as each vector, in both places of a pair, with every pattern): %ld blocks differ\n", (unsigned long long)vecs, wrong);
        bad += wrong;
    }
    /* 2: whole calls */
    const int flips = esw_flip_start();
    long d74 = 0, d752 = 0, dp = 0, no74 = 0, no752 = 0; uint64_t verts = 0;
    memset(n, 0, sizeof *n); n->said = (int64_t)1 << 60;
    for (long t = 0; t < calls; t++) {
        const int kind = pick(8) < 5 ? 0 : pick(4) ? 1 : 2, m = pick(12) ? 1 : 2;
        const uint32_t rare = pick(4) ? 1000 : pick(2) ? 20 : 2;
        /* 0x74EF90 */
        {
            const uint32_t np = 1u + pick(pick(3) ? 40 : 300), ent = 0x08000u + 16u * pick(64), pb = 0x18000u + 16u * pick(64), tab = 0x38000u + 16u * pick(64);
            make_state(s0, np, ent, pb, tab, (int)(rnd() & 1));
            if (pick(4) || t < 64) table(s0->ls + tab, kind);
            tame(s0->ls + ent, 2 * np, 12, 6, rare);
            COPY(a); COPY(b);
            *mode = 0; const int ra = pl74e_r_nativo(a);
            *mode = m; const int rb = pl74e_r_nativo(b);
            if (ra != rb || !same(a, b)) { if (d74++ < 4) printf("0x74EF90 call %ld (%u pairs, table %d) differs\n", t, np, kind); }
            no74 += !ra; verts += ra ? 2 * np : 0;
        }
        /* 0x752710 */
        {
            const uint32_t nv = make_752n(s0, 0, 0);
            if (pick(4) || t < 64) table(s0->ls + 0x304B0u, kind);
            tame(s0->ls + s0->gpr[4]._u32[0], nv + 1, 18, 12, rare);
            COPY(a); COPY(b);
            *mode = 0; const int ra = pl_00752710_inteiro(a);
            *mode = m; const int rb = pl_00752710_inteiro(b);
            if (ra != rb || !same(a, b)) { if (d752++ < 4) printf("0x752710 call %ld (%u vertexes, table %d) differs\n", t, nv, kind); }
            no752 += !ra; verts += ra ? nv : 0;
        }
        /* its loop alone, streams anywhere (the table and the 256 bytes from it apart, as pl752_pares asks) */
        {
            const uint32_t P = 1u + pick(60), tb = 0x3E000u, in = 0x4000u + pick(0x2000);
            uint32_t o[3];
            for (int i = 0; i < 3; i++) o[i] = pick(3) ? 0x8000u + 0x2000u * (uint32_t)i + 16u * pick(64) : 0x3000u + 16u * pick(0x400) + (pick(8) ? 0 : pick(16));
            for (uint32_t x = 0x2000; x < 0x10000; x += 2) { s0->ls[x] = (uint8_t)rnd(); }
            table(s0->ls + tb, kind);
            tame(s0->ls + in, 2 * P + 2, 18, 12, rare);
            COPY(a); COPY(b);
            *mode = 0; pl752_pares(a, in, o[0], o[1], o[2], P, tb);
            *mode = m; pl752_pares(b, in, o[0], o[1], o[2], P, tb);
            if (!same(a, b)) { if (dp++ < 4) printf("loop of 0x752710, call %ld (%u pairs, table %d) differs\n", t, P, kind); }
            verts += 2 * P;
        }
    }
    printf("calls: %ld of 0x74EF90 (%ld refused by both), %ld of 0x752710 (%ld refused by both), %ld of its loop: %llu vertexes; %ld, %ld, %ld differ\n",
           calls, no74, calls, no752, calls, (unsigned long long)verts, d74, d752, dp);
    printf("the new loop: %llu calls, left whole to edge3's: %llu short, %llu tables, %llu streams; check mode: %llu compared, %llu wrong\n",
           (unsigned long long)n->done, (unsigned long long)n->why[0], (unsigned long long)n->why[1], (unsigned long long)n->why[2],
           (unsigned long long)n->checked, (unsigned long long)n->wrong);
    bad += d74 + d752 + dp + (long)n->wrong;
    esw_flip_said(flips);
    if (getenv("TIME")) {
        static const uint32_t N[] = { 8, 16, 32, 64, 128, 256, 512 };
        g_edge_sw99[8 + ESW_PL752_ONCE] = 0;
        for (int which = 0; which < 2; which++) for (int k = 0; k < 7; k++) {
            const uint32_t nv = N[k];
            if (which) { make_state(s0, nv / 2, 0x08000u, 0x18000u, 0x38000u, 0); table(s0->ls + 0x38000u, 0); tame(s0->ls + 0x08000u, nv, 12, 6, 1u << 30); }
            else for (;;) { make_752n(s0, 0, nv); table(s0->ls + 0x304B0u, 0); tame(s0->ls + s0->gpr[4]._u32[0], nv + 1, 18, 12, 1u << 30); COPY(a); if (pl_00752710_inteiro(a)) break; }
            COPY(a);
            double best[2] = { 1e30, 1e30 };
            for (int rep = 0; rep < 60; rep++) for (int m = 0; m < 2; m++) {
                *mode = m;
                const double t0 = now_ns();
                for (int i = 0; i < 100; i++) {
                    memcpy(a->gpr, s0->gpr, sizeof s0->gpr);
                    if (which) pl74e_r_nativo(a); else { memcpy(a->ls + 0x1160u, s0->ls + 0x1160u, 16); pl_00752710_inteiro(a); }
                }
                const double d = (now_ns() - t0) / 100; if (d < best[m]) best[m] = d;
            }
            printf("%s %4u vertexes: %.0f -> %.0f ns a call (%.2f -> %.2f a vertex)\n", which ? "0x74EF90" : "0x752710", nv, best[0], best[1], best[0] / nv, best[1] / nv);
        }
    }
    _mm_setcsr(csr);
    return bad != 0;
}
