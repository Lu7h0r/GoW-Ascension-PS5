/* The colour table's reuse (../cg_lut.h: CG/42F8, CG/61C0) in the lifted module itself, hooks on against hooks off.
 *   test_cg_lut <states.bin> [trials] [seed]    states: 128 registers (host order) and the local store at 0x42F8's
 *                                               entry, saved from the game's town
 * A trial takes a saved call, with other settings or arguments now and then, and gives everything the call should not
 * depend on (the rest of the local store, the frame, the other registers) new random contents. The hooked call must
 * leave what the lifted one leaves: r0, r1, r80-r127, the whole local store but its dead frame below r1, the pc.
 * Repeated settings come back at random, so kept results are used, thrown out and made again. */
#include "rj_host.h"
static long s_kinds[8];
static void ls_w(spu_context* c, uint32_t a, uint32_t x) { x = __builtin_bswap32(x); memcpy(c->ls + a, &x, 4); }
static uint32_t ls_r(spu_context* c, uint32_t a) { uint32_t x; memcpy(&x, c->ls + a, 4); return __builtin_bswap32(x); }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
typedef struct var { long st; uint32_t set[64]; uint32_t arg[6]; uint32_t sc[3]; int flag; } var;
#define NVAR 60
static var s_var[NVAR];
static void make_var(spu_context* s, var* v)
{
    v->st = (long)(rnd() % (uint32_t)s_n); rj_load(s, v->st);
    const uint32_t r3 = s->gpr[3]._u32[0];
    for (int i = 0; i < 64; i++) v->set[i] = ls_r(s, r3 + 4 * (uint32_t)i);
    for (int i = 0; i < 3; i++) v->sc[i] = s->gpr[8]._u32[i];
    v->arg[0] = r3; v->arg[1] = s->gpr[4]._u32[0]; v->arg[2] = s->gpr[5]._u32[0]; v->arg[3] = s->gpr[6]._u32[0]; v->arg[4] = s->gpr[7]._u32[0]; v->arg[5] = s->gpr[1]._u32[0];
    v->flag = rnd() % 4 == 0;
    const int k = (int)(rnd() % 8); s_kinds[k]++;
    if (k == 1 || k == 2) for (int n = 1 + (int)(rnd() % 6); n; n--) { const int i = 1 + (int)(rnd() % 55); float f; memcpy(&f, &v->set[i], 4); v->set[i] = fb(f * (0.5f + frnd()) + (rnd() % 3 ? 0 : frnd() * 0.2f)); }
    if (k == 3) for (int i = 1; i < 56; i++) if (rnd() % 2) v->set[i] = fb(frnd() * 2 - 0.5f);
    if (k == 4) v->sc[rnd() % 3] = fb(frnd() * 2);
    if (k == 5) v->set[rnd() % 64] ^= 1u << (rnd() % 32);     /* one bit: another table, or the same one */
    if (k == 6) v->set[0] = 1;                                /* the other branch at the start */
    if (k == 7 && rnd() % 2) { v->arg[5] -= 0x40; v->arg[1] += 0x100 * (rnd() % 8); }
    if (k == 7 && rnd() % 4 == 0) v->arg[3] = 4 * (rnd() % 8);
}
int main(int argc, char** argv)
{
    rj_open(argv[1]); const long trials = argc > 2 ? atol(argv[2]) : 2000; if (argc > 3) s_rng += (uint64_t)atoll(argv[3]) * 0xD1B54A32D192ED03ull;
    spu_context *a = rj_new(), *b = rj_new(), *s = rj_new(); long bad = 0, slack = 0; double ta = 0, tb = 0, thit = 0; long nhit = 0;
    for (int i = 0; i < NVAR; i++) make_var(s, &s_var[i]);
    for (long t = 0; t < trials; t++) {
        if (rnd() % 24 == 0) make_var(s, &s_var[rnd() % NVAR]);
        const var* v = &s_var[rnd() % (rnd() % 3 ? 12 : NVAR)];
        rj_load(s, v->st);
        /* what it should not depend on */
        for (uint32_t x = 0; x < SPU_LS_SIZE; x += 4) if ((x < 0x4000 || x >= 0x7D00) && !(x >= 0x38AA0 && x < 0x38B20)) ls_w(s, x, rnd());
        for (int g = 0; g < 128; g++) for (int w = 0; w < 4; w++) s->gpr[g]._u32[w] = rnd();
        for (int i = 0; i < 64; i++) ls_w(s, v->arg[0] + 4 * (uint32_t)i, v->set[i]);
        static const uint8_t ar[6] = { 3, 4, 5, 6, 7, 1 };
        for (int i = 0; i < 6; i++) s->gpr[ar[i]]._u32[0] = v->arg[i];
        for (int i = 0; i < 3; i++) s->gpr[8]._u32[i] = v->sc[i];
        s->gpr[8]._u32[3] = 0x3F800000;
        s->gpr[0]._u32[0] = 0x668C;
        if (v->flag) {   /* the module's tables already made, as after a first call in the same local store */
            rj_copy(b, s); g_edge_mode = 0; rj_run(b, 0x42F8); memcpy(s->ls + 0x38AA0, b->ls + 0x38AA0, 0x80); }
        rj_copy(a, s); rj_copy(b, s);
        double t0 = now_ns(); g_edge_mode = 0; rj_run(a, 0x42F8); double t1 = now_ns(); const uint64_t h0 = s_cg_hit;
        g_edge_mode = 1; rj_run(b, 0x42F8); double t2 = now_ns(); ta += t1 - t0; tb += t2 - t1; if (s_cg_hit != h0) { thit += t2 - t1; nhit++; }
        int d = a->pc != b->pc || a->host_depth != b->host_depth;
        for (int g = 0; g < 128; g++) if (memcmp(&a->gpr[g], &b->gpr[g], 16)) { if (g < 2 || g >= 80) d = 1; else slack |= 1; }
        const uint32_t r1 = s->gpr[1]._u32[0];
        for (uint32_t x = 0; x < SPU_LS_SIZE; x += 16) if (memcmp(a->ls + x, b->ls + x, 16)) { if (d < 2 || bad < 3) fprintf(stderr, "  trial %ld LS %05X (r1 %05X)\n", t, x, r1); d = 2; }
        if (d) bad++;
        if (bad > 5) break;
    }
    printf("%ld trials, %ld wrong; %llu used a kept result, %llu ran and were kept, %llu compared by the hook itself, %s; lifted %.0f us, a used one %.1f us\n", trials, bad,
           (unsigned long long)s_cg_hit, (unsigned long long)s_cg_miss, (unsigned long long)s_cg_ok, s_cg_bad ? "WRONG" : "all equal", ta / trials / 1000, thit / (nhit ? nhit : 1) / 1000);
    printf("  variants: as saved %ld, few settings %ld+%ld, many %ld, scale %ld, one bit %ld, word 0 set %ld, places %ld\n", s_kinds[0], s_kinds[1], s_kinds[2], s_kinds[3], s_kinds[4], s_kinds[5], s_kinds[6], s_kinds[7]);
    return bad != 0 || s_cg_bad;
}
