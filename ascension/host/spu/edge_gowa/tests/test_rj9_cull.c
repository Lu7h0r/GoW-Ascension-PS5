/* RenJob9's sphere test (../rj9_cull.h: R9/5CC8) in the lifted module itself, hooks on against hooks off.
 *   test_rj9_cull <states.bin> [trials] [seed]     states at 0x5BF8's entry, saved from the game's town
 * Whole calls of 0x5BF8: the local store, r0, r1, r80-r127 and the pc must be the same. */
#include "rj_host.h"
static void ls_w(spu_context* c, uint32_t a, uint32_t x) { x = __builtin_bswap32(x); memcpy(c->ls + (a & 0x3FFFC), &x, 4); }
static uint32_t ls_r(spu_context* c, uint32_t a) { uint32_t x; memcpy(&x, c->ls + (a & 0x3FFFC), 4); return __builtin_bswap32(x); }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float ff(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static uint32_t odd(void) { switch (rnd() % 6) { case 0: return 0; case 1: return 0x80000000u; case 2: return rnd() & 0x807FFFFFu; case 3: return 0x7F800000u | (rnd() & 0x807FFFFFu); case 4: return 0x7F7FFFFFu | (rnd() & 0x80000000u); default: return rnd(); } }
int main(int argc, char** argv)
{
    rj_open(argv[1]); const long trials = argc > 2 ? atol(argv[2]) : 20000; if (argc > 3) s_rng += (uint64_t)atoll(argv[3]) * 0xD1B54A32D192ED03ull;
    spu_context *a = rj_new(), *b = rj_new(), *s = rj_new(); long bad = 0, done[4] = { 0 }, kinds[4] = { 0 }, bits = 0, recs = 0; double ta = 0, tb = 0;
    for (long t = 0; t < trials; t++) {
        const int kind = t < s_n ? 0 : (int)(rnd() % 4); kinds[kind]++;
        rj_load(s, t < s_n ? t : (long)(rnd() % (uint32_t)s_n));
        const uint32_t sph = 3, n0 = s->gpr[4]._u32[0], ra = s->gpr[5]._u32[0], rb = s->gpr[6]._u32[0]; uint32_t n = n0;
        if (kind) {
            if (rnd() % 3 == 0) n = rnd() % 260; s->gpr[4]._u32[0] = n;
            if (rnd() % 2) s->gpr[8]._u32[0] = rnd() % 64;                                   /* the tests' flags */
            if (rnd() % 3 == 0) for (int w = 0; w < 2; w++) s->gpr[9]._u32[w] = rnd() % 4 ? ~0u : rnd();
            float c[4]; for (int w = 0; w < 4; w++) c[w] = ff(s->gpr[sph]._u32[w]);
            for (int k = (int)(rnd() % 200); k; k--) {
                const uint32_t r = ra + 32 * (rnd() % (n + 1)), q = rb + 32 * (rnd() % (n + 1));
                switch (rnd() % 6) {
                case 0: ls_w(s, r + 0x18, rnd() & 0x0100001Cu); break;
                case 1: ls_w(s, r + 0x10 + 4 * (rnd() % 2), rnd() % 3 ? 1u << (rnd() % 32) : 0); break;
                case 2: for (int w = 0; w < 3; w++) ls_w(s, q + 4 * w, rnd() % 2 ? 0 : fb((frnd() - 0.5f) * (rnd() % 2 ? 2e-5f : 1.f))); break;
                case 3: { const float d = c[3] * frnd() * 1.5f + 1; for (int w = 0; w < 3; w++) ls_w(s, r + 4 * w, fb(c[w] + (frnd() * 2 - 1) * d)); ls_w(s, r + 12, fb(frnd() * d)); break; }
                case 4: if (kind == 3) ls_w(s, r + 4 * (rnd() % 4), odd()); break;
                default: if (kind == 3) ls_w(s, q + 4 * (rnd() % 4), odd()); break;
                }
            }
            if (kind == 2) for (int w = 0; w < 4; w++) s->gpr[sph]._u32[w] = fb(c[w] * (frnd() * 2));
            if (kind == 3 && rnd() % 8 == 0) s->gpr[sph]._u32[rnd() % 4] = odd();
            if (kind == 3 && rnd() % 32 == 0) s->gpr[7]._u32[0] = ra + 16 * (rnd() % 300);     /* the mask over the records */
        }
        rj_copy(a, s); rj_copy(b, s);
        const double t0 = now_ns(); g_edge_mode = 0; rj_run(a, 0x5BF8); const double t1 = now_ns(); g_edge_mode = 1; rj_run(b, 0x5BF8); const double t2 = now_ns();
        if (!kind) { ta += t1 - t0; tb += t2 - t1; }
        { static uint64_t was; const uint64_t now = g_edge_stat[RJ_ID].done; done[kind] += now != was; was = now; }
        int d = a->pc != b->pc || a->host_depth != b->host_depth || memcmp(a->ls, b->ls, SPU_LS_SIZE);
        for (int g = 0; g < 128; g++) if ((g < 2 || g >= 80) && memcmp(&a->gpr[g], &b->gpr[g], 16)) d = 1;
        const uint32_t m = s->gpr[7]._u32[0]; recs += n; for (uint32_t i = 0; i < (n + 7) / 8; i++) bits += __builtin_popcount(a->ls[(m + i) & 0x3FFFF]);
        if (d && ++bad <= 4) { fprintf(stderr, "trial %ld kind %d n %u:", t, kind, n); for (uint32_t x = 0; x < SPU_LS_SIZE; x++) if (a->ls[x] != b->ls[x]) { fprintf(stderr, " LS %05X %02X/%02X", x, a->ls[x], b->ls[x]); break; } fprintf(stderr, "\n"); }
    }
    printf("%ld trials (%ld as saved, %ld, %ld, %ld odd), %ld wrong; %ld of %ld records in; served %ld %ld %ld %ld; as saved: lifted %.2f us, native %.2f us a call\n", trials, kinds[0], kinds[1], kinds[2], kinds[3], bad, bits, recs, done[0], done[1], done[2], done[3], ta / kinds[0] / 1000, tb / kinds[0] / 1000);
    return bad != 0;
}
