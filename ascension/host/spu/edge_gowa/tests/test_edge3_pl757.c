/* edge3 (v00.89): plugin 0x757930's loop, pl757_escreve with GOWA_PL757_VEC on (edge_gowa/edge3_pl757.h: the batches
 * in registers, the selection prepared and kept) against off (the arrays and pl752_sel, as the game ran it until now),
 * from the same states: the whole local store must be the same. Random local store, P pairs 1-300 (now and then up
 * to 2000), any input address (15-byte vertices), random output places, a random 256-byte selection table with
 * special shufb control bytes planted (0x80, 0xC0, 0xE0 forms, the high half), planted fields 0, 1023, 512, 511 and
 * selectors 12-15; now and then the same table as the call before (the kept selection) and a table touching an
 * output stream (ours must decline: the old path then runs). TIME=1: ns a pair for both.
 *     bash run_edge3.sh pl757 [trials] */
#define main pl74e_test_main
#include "test_pl74e.c"
#undef main
#include "edge_otavix/pl_00757930.h"

static double now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

int main(int argc, char** argv)
{
    const long trials = argc > 1 ? atol(argv[1]) : 3000;
    const int timing = getenv("TIME") != NULL;
    spu_context* a = (spu_context*)calloc(1, sizeof(spu_context));
    spu_context* b = (spu_context*)calloc(1, sizeof(spu_context));
    if (!a || !b) return 2;
    a->ls = a->ls_store; b->ls = b->ls_store;
    const unsigned int csr = _mm_getcsr();
    _mm_setcsr(csr | SPU_MXCSR_SPU_BITS);
    long bad = 0, declined = 0, pairs = 0;
    double t_old = 0, t_new = 0;
    uint32_t tab = 0x30000u;
    for (long t = 0; t < trials; t++) {
        uint8_t* ls = a->ls;
        for (uint32_t x = 0; x < SPU_LS_SIZE; x += 4) { const uint32_t w = rnd() << 16 ^ rnd(); memcpy(ls + x, &w, 4); }
        const uint32_t P = getenv("PMAX") ? 1u + rnd() % (uint32_t)atoi(getenv("PMAX")) : 1u + (rnd() % 8u == 0 ? rnd() % 2000u : rnd() % 300u);
        const uint32_t inp = 0x1000u + rnd() % 0x400u;                     /* any address */
        const uint32_t ni = 30u * (P + 2u) + 64u, no = 32u * P + 32u;
        uint32_t at = (inp + ni + 0x100u + 16u * (rnd() % 16u)) & ~15u;
        const uint32_t po = at; at += no + 16u * (rnd() % 4u);
        const uint32_t vo = at; at += no + 16u * (rnd() % 4u);
        const int same_tab = t > 0 && (getenv("SAME") || rnd() % 4u == 0);
        if (!same_tab) tab = (at + 0x40u + 16u * (rnd() % 64u)) & ~15u;
        if (!getenv("SAME") && rnd() % 16u == 0) tab = (vo + 16u * (rnd() % (no / 16u))) & ~15u;   /* the table on an output: decline */
        if (tab + 256u > SPU_LS_SIZE || at + 0x500u > SPU_LS_SIZE) { t--; continue; }
        static uint8_t prev[256];
        if (same_tab) memcpy(ls + tab, prev, 256);   /* the call before's table: the kept selection is used */
        else
            for (int k = 0; k < 12; k++) {   /* special control bytes in the table */
                static const uint8_t sp[8] = { 0x80, 0xC0, 0xE0, 0x9F, 0xDF, 0xFF, 0x10, 0x1F };
                ls[tab + rnd() % 256u] = sp[rnd() % 8u];
            }
        memcpy(prev, ls + tab, 256);
        for (uint32_t v = 0; v < 2u * P + 4u; v++) {   /* planted fields and selectors */
            uint8_t* r = &ls[inp + 15u * v];
            if (rnd() % 8u == 0) {
                static const uint32_t fv[4] = { 0u, 1023u, 512u, 511u };
                uint32_t bits = (uint32_t)r[12] << 16 | (uint32_t)r[13] << 8 | r[14];
                bits = (bits & ~(0x3FFu << 14)) | fv[rnd() % 4u] << 14;
                bits = (bits & ~(0x3FFu << 4)) | fv[rnd() % 4u] << 4;
                if (rnd() % 2u) bits = (bits & ~0xFu) | (12u + rnd() % 4u);
                r[12] = (uint8_t)(bits >> 16); r[13] = (uint8_t)(bits >> 8); r[14] = (uint8_t)bits;
            }
        }
        memcpy(b->ls, a->ls, SPU_LS_SIZE);
        g_edge3_pl757 = 0;
        double t0 = now_ns();
        { const int hot = getenv("HOT") ? atoi(getenv("HOT")) : 0; for (int h = 0; h < hot; h++) pl757_escreve(a, inp, po, vo, P, tab); t0 = now_ns(); }
        pl757_escreve(a, inp, po, vo, P, tab);
        t_old += now_ns() - t0;
        g_edge3_pl757 = 1;
        uint8_t probe[16];
        memcpy(probe, b->ls + ((vo + 32u * P + 32u) & SPU_LS_MASK), 16);
        t0 = now_ns();
        { const int hot = getenv("HOT") ? atoi(getenv("HOT")) : 0; for (int h = 0; h < hot; h++) pl757_escreve(b, inp, po, vo, P, tab); t0 = now_ns(); }
        pl757_escreve(b, inp, po, vo, P, tab);
        t_new += now_ns() - t0;
        (void)probe;
        {   /* would ours have declined? (the same test as pl757v_pares) */
            const uint32_t tb = tab & ~15u;
            const int enc = (po < tb + 256u && tb < po + no) || (vo < tb + 256u && tb < vo + no);
            declined += enc;
        }
        pairs += P;
        if (memcmp(a->ls, b->ls, SPU_LS_SIZE)) {
            if (bad++ < 5) {
                uint32_t x = 0;
                while (a->ls[x] == b->ls[x]) x++;
                fprintf(stderr, "trial %ld: P=%u inp=0x%X po=0x%X vo=0x%X tab=0x%X: first difference at 0x%X (old %02X new %02X)\n",
                        t, P, inp, po, vo, tab, x, a->ls[x], b->ls[x]);
            }
        }
    }
    _mm_setcsr(csr);
    printf("pl757: %ld trials, %ld pairs, %ld with the table on an output (declined), %ld DIFFERENT\n", trials, pairs, declined, bad);
    if (timing) printf("pl757: old %.2f ns a pair, new %.2f ns a pair (%.2fx)\n", t_old / pairs, t_new / pairs, t_old / t_new);
    return bad ? 1 : 0;
}
