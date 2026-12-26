/* edge3: the plugin natives with GOWA_PL752_VEC on (edge_gowa/edge3_pl752.h, edge3_pl74e.h: the batches in registers)
 * against off (the arrays, as the game ran them until now), from the same states.
 *   A. plugin 0x74EF90: test_pl74e.c's states (included: its generator, planted fields, selectors 12-15, special
 *      shufb controls, tables on an output stream), three runs each: otavix's pl_0074EF90_nativo (checked against the
 *      lift), pl74e_r_nativo off and on. The whole local store and the epilogue's registers must agree.
 *   B. plugin 0x752710, the whole plugin (pl_00752710_inteiro): random lists (the zeros where the three streams go),
 *      random stream places, n 1-1200 (odd ones too), the plugin's twelve patterns random with special control bytes
 *      planted; off against on, the whole local store and every register.
 * TIME=1: ns a vertex for both.
 *     bash run_edge3.sh pl752 [trials] */
#define main pl74e_test_main
#include "test_pl74e.c"
#undef main
#ifdef EDGE3_PL752_MAIN      /* test_vec3_once.c includes this file for its generators */
#define main EDGE3_PL752_MAIN
#endif

static double now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

static int same(const spu_context* x, const spu_context* y)
{
    return !memcmp(x->ls, y->ls, SPU_LS_SIZE) && !memcmp(x->gpr, y->gpr, sizeof x->gpr);
}

/* B: a state pl_00752710_inteiro takes (most of the time) */
static uint32_t make_752n(spu_context* c, int plant, uint32_t nfix)
{
    uint8_t* ls = c->ls;
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) { const uint32_t w = rnd() << 16 ^ rnd(); memcpy(ls + a, &w, 4); }
    for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) c->gpr[r]._u32[i] = rnd() << 16 ^ rnd();
    c->pic_delta = 0x10000u;   /* the plugin's patterns at 0x304B0.. + reloc - 0x10000: 0x204B0.. */
    const uint32_t n = nfix ? nfix : 1u + (rnd() % 5u == 0 ? rnd() % 1200u : rnd() % 64u), P = (n + 1u) / 2u;
    const uint32_t r3 = 0x1000u, r1 = 0x3F000u;
    for (int k = 0; k < 16; k++) ls[r3 + 0x160u + (uint32_t)k] = (uint8_t)(1u + rnd() % 255u);
    for (int z = 0; z < 3 + (int)(rnd() % 4u); z++) ls[r3 + 0x160u + rnd() % 16u] = 0;
    const uint32_t r4 = 0x2000u + 2u * (rnd() % 256u);   /* 18-byte vertices: any even address */
    const uint32_t ni = 36u * (P + 2u) + 64u, no = 32u * P + 32u;
    uint32_t at = (r4 + ni + 0x200u + 16u * (rnd() % 32u)) & ~15u;
    uint32_t b[3];
    for (int i = 0; i < 3; i++) { b[i] = at; at += no + (rnd() % 2u ? 0 : 16u * (rnd() % 8u)); }
    /* the three pointers go to the list's zeros in order: write them at r3 + 16 + 4k for every k */
    int j = 0;
    for (int i = 0; i < 3; i++) {
        while (j < 16 && ls[r3 + 0x160u + (uint32_t)j]) j++;
        if (j >= 16) break;
        const uint32_t a = r3 + 16u + 4u * (uint32_t)j;
        ls[a] = (uint8_t)(b[i] >> 24); ls[a + 1] = (uint8_t)(b[i] >> 16); ls[a + 2] = (uint8_t)(b[i] >> 8); ls[a + 3] = (uint8_t)b[i];
        j++;
    }
    if (plant) {   /* special control bytes in the plugin's patterns */
        static const uint8_t sp[6] = { 0x80, 0xC0, 0xE0, 0x9F, 0xDF, 0xFF };
        for (int k = 0; k < 16; k++) ls[0x204B0u + rnd() % 0xC0u] = sp[rnd() % 6];
    }
    /* every other state keeps the previous state's twelve patterns: the cache's case (the frame past them differs) */
    static uint8_t keep[0xC0]; static int have;
    if (have && (rnd() & 1u)) memcpy(ls + 0x204B0u, keep, sizeof keep);
    memcpy(keep, ls + 0x204B0u, sizeof keep); have = 1;
    c->gpr[1]._u32[0] = r1; c->gpr[3]._u32[0] = r3; c->gpr[4]._u32[0] = r4; c->gpr[5]._u32[0] = n;
    return n;
}
static uint32_t make_752(spu_context* c, int plant) { return make_752n(c, plant, 0); }

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 3000;
    const int timing = getenv("TIME") != NULL;
    spu_context* a = (spu_context*)calloc(1, sizeof(spu_context));
    spu_context* b = (spu_context*)calloc(1, sizeof(spu_context));
    spu_context* c = (spu_context*)calloc(1, sizeof(spu_context));
    spu_context* s0 = (spu_context*)calloc(1, sizeof(spu_context));
    if (!a || !b || !c || !s0) return 2;
    a->ls = a->ls_store; b->ls = b->ls_store; c->ls = c->ls_store; s0->ls = s0->ls_store;
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
#define COPY(x) do { memcpy((x)->ls, s0->ls, SPU_LS_SIZE); memcpy((x)->gpr, s0->gpr, sizeof s0->gpr); (x)->pic_delta = s0->pic_delta; } while (0)
    /* A: plugin 0x74EF90 */
    long badA = 0, calls = 0, vecs = 0, both_declined = 0;
    for (long t = 0; t < trials; t++) {
        const uint32_t n = 1u + rnd() % 300u;
        const uint32_t ent = 0x08000u + 16u * (rnd() % 64u);
        const uint32_t pb = 0x18000u + 16u * (rnd() % 64u);
        const int touch = t % 50 == 49;
        const uint32_t tab = touch ? pb + 32u * n + 16u * (rnd() % (4u * n)) : 0x38000u + 16u * (rnd() % 64u);
        make_state(s0, n, ent, pb, tab & ~15u, (t & 1) != 0);
        COPY(a); COPY(b); COPY(c);
        const int ra = pl_0074EF90_nativo(a);
        g_edge3_pl752 = 0;
        const int rb = pl74e_r_nativo(b);
        g_edge3_pl752 = 1;
        const int rc = pl74e_r_nativo(c);
        if (rb != rc) { printf("A trial %ld: off %d, on %d\n", t, rb, rc); badA++; continue; }
        if (!rb) { both_declined++; continue; }
        if (!same(b, c)) { printf("A trial %ld (n %u): on differs from off\n", t, n); badA++; continue; }
        if (ra) {   /* theirs (the lift's): the local store and the epilogue's registers */
            int regs = memcmp(&a->gpr[1], &c->gpr[1], 16) || memcmp(&a->gpr[3], &c->gpr[3], 16) ||
                       memcmp(&a->gpr[80], &c->gpr[80], 9 * 16) || memcmp(&a->gpr[126], &c->gpr[126], 16);
            if (memcmp(a->ls, c->ls, SPU_LS_SIZE) || regs) { printf("A trial %ld (n %u): on differs from otavix's\n", t, n); badA++; continue; }
        }
        calls++;
        vecs += 4 * n;
    }
    printf("A (0x74EF90): %ld states, %ld calls compared (%ld vectors), %ld declined by both: %ld differ\n",
           trials, calls, vecs, both_declined, badA);
    /* B: plugin 0x752710 */
    long badB = 0, callsB = 0, vecsB = 0, declB = 0;
    for (long t = 0; t < trials; t++) {
        make_752(s0, (t & 1) != 0);
        COPY(b); COPY(c);
        g_edge3_pl752 = 0;
        const int rb = pl_00752710_inteiro(b);
        g_edge3_pl752 = 1;
        const int rc = pl_00752710_inteiro(c);
        if (rb != rc) { printf("B trial %ld: off %d, on %d\n", t, rb, rc); badB++; continue; }
        if (!rb) { declB++; continue; }
        if (!same(b, c)) {
            uint32_t o = 0;
            while (o < SPU_LS_SIZE && b->ls[o] == c->ls[o]) o++;
            printf("B trial %ld (n %u): on differs from off (LS 0x%X)\n", t, s0->gpr[5]._u32[0], o); badB++; continue;
        }
        callsB++;
        vecsB += 2 * s0->gpr[5]._u32[0];
    }
    printf("B (0x752710 whole): %ld states, %ld calls compared (%ld vectors), %ld declined by both: %ld differ\n",
           trials, callsB, vecsB, declB, badB);
    if (timing) {
        /* A: the game's case (the twelve patterns the same bytes call after call), n = 64 pairs */
        make_state(s0, 64, 0x08000u, 0x18000u, 0x38000u, 0);
        for (uint32_t k = 0; k < 192u; k++) s0->ls[0x38000u + k] = (uint8_t)(k * 37u + 11u);
        double best[2] = { 1e30, 1e30 };
        COPY(a);
        for (int rep = 0; rep < 60; rep++)   /* the two modes in turns, the best of each */
            for (int m = 0; m < 2; m++) {
                g_edge3_pl752 = m;
                const double t0 = now_ns();
                for (int i = 0; i < 100; i++) { memcpy(a->gpr, s0->gpr, sizeof s0->gpr); pl74e_r_nativo(a); }
                const double dt = (now_ns() - t0) / (100.0 * 128.0);
                if (dt < best[m]) best[m] = dt;
            }
        printf("A time a vertex (n 64 pairs): off %.2f ns, on %.2f ns (%.2fx)\n", best[0], best[1], best[0] / best[1]);
        /* B: n = 128 vertices */
        int ok = 0;
        for (int tries = 0; tries < 200 && !ok; tries++) { make_752n(s0, 0, 128u); COPY(a); ok = pl_00752710_inteiro(a); }
        if (!ok) { printf("B time: no state taken\n"); return 1; }
        best[0] = best[1] = 1e30;
        for (int rep = 0; rep < 60; rep++)
            for (int m = 0; m < 2; m++) {
                g_edge3_pl752 = m;
                const double t0 = now_ns();
                for (int i = 0; i < 100; i++) { memcpy(a->gpr, s0->gpr, sizeof s0->gpr); memcpy(a->ls + 0x1160u, s0->ls + 0x1160u, 16); pl_00752710_inteiro(a); }
                const double dt = (now_ns() - t0) / (100.0 * 128.0);
                if (dt < best[m]) best[m] = dt;
            }
        printf("B time a vertex (n 128): off %.2f ns, on %.2f ns (%.2fx)\n", best[0], best[1], best[0] / best[1]);
    }
    _mm_setcsr(csr);
    return badA || badB;
}
