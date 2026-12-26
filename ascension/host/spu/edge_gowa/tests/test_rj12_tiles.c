/* RenJob12's screen tiles (../rj12_tiles.h: R12/6F88) in the lifted module itself, hooks on against hooks off.
 *   test_rj12_tiles <states.bin> [trials] [seed]     states at 0x6A80's entry, saved from the game's town
 * Whole calls of 0x6A80: r0, r1, r3 (the count), r80-r127, the pc and the local store must be the same, but for its
 * dead frame below r1. */
#include "rj_host.h"
static void ls_w(spu_context* c, uint32_t a, uint32_t x) { x = __builtin_bswap32(x); memcpy(c->ls + (a & 0x3FFFC), &x, 4); }
static uint32_t ls_r(spu_context* c, uint32_t a) { uint32_t x; memcpy(&x, c->ls + (a & 0x3FFFC), 4); return __builtin_bswap32(x); }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float ff(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static uint32_t odd(void) { switch (rnd() % 6) { case 0: return 0; case 1: return 0x80000000u; case 2: return rnd() & 0x807FFFFFu; case 3: return 0x7F800000u | (rnd() & 0x807FFFFFu); case 4: return 0x7F7FFFFFu | (rnd() & 0x80000000u); default: return rnd(); } }
static float lsf(spu_context* c, uint32_t a) { return ff(ls_r(c, a)); }
static void splat(u128* r, uint32_t v) { for (int i = 0; i < 4; i++) r->_u32[i] = v; }
int main(int argc, char** argv)
{
    rj_open(argv[1]); const long trials = argc > 2 ? atol(argv[2]) : 4000; if (argc > 3) s_rng += (uint64_t)atoll(argv[3]) * 0xD1B54A32D192ED03ull;
    spu_context *a = rj_new(), *b = rj_new(), *s = rj_new(); long bad = 0, kinds[4] = { 0 }, tiles = 0, slow = 0, done[4] = { 0 }; double ta = 0, tb = 0;
    for (long t = 0; t < trials; t++) {
        const int kind = t < s_n ? 0 : (int)(rnd() % 4); kinds[kind]++;
        rj_load(s, t < s_n ? t : (long)(rnd() % (uint32_t)s_n));
        const uint32_t bx = s->gpr[3]._u32[0], vw = s->gpr[6]._u32[0], ob = s->gpr[7]._u32[0], r1 = s->gpr[1]._u32[0];
        if (kind) {
            float org[3], ext[3]; for (int w = 0; w < 3; w++) { org[w] = ff(s->gpr[8]._u32[w]); ext[w] = ff(s->gpr[9]._u32[w]) - org[w]; }
            if (rnd() % 2) for (int w = 0; w < 8; w++) if (rnd() % 2) ls_w(s, ob + 4 * w, rnd() % 4 ? rnd() & rnd() : rnd() % 2 ? ~0u : 0);
            if (rnd() % 2) for (int w = 0; w < 3; w++) {      /* the grid somewhere else, its cells with it */
                org[w] += (frnd() - 0.5f) * ext[w]; ext[w] *= 0.25f + 1.5f * frnd();
                s->gpr[8]._u32[w] = fb(org[w]); s->gpr[9]._u32[w] = fb(org[w] + ext[w]); s->gpr[10]._u32[w] = fb((w == 2 ? 4.0f : 8.0f) / ext[w] * (rnd() % 8 ? 1.0f : 1.9f * frnd())); }
            if (rnd() % 4) for (int k = (int)(rnd() % 256); k; k--) {
                const uint32_t i = rnd() % 256; const int c[3] = { (int)(i % 8), (int)(i / 8 % 8), (int)(i / 64) };
                for (int w = 0; w < 3; w++) { const float cell = ext[w] / (w == 2 ? 4 : 8), lo = org[w] + cell * ((float)c[w] + frnd()); ls_w(s, bx + 32 * i + 4 * w, fb(lo)); ls_w(s, bx + 32 * i + 16 + 4 * w, fb(lo + cell * frnd())); }
            }
            if (rnd() % 4 == 0) for (int k = 0; k < 4; k++) for (int w = 0; w < 3; w++) { const uint32_t at = vw + 16 * (rnd() % 10) + 4 * w; ls_w(s, at, fb(lsf(s, at) * (0.8f + 0.4f * frnd()))); }
            if (rnd() % 4 == 0) { s->gpr[4]._u32[0] = 1 + rnd() % 1920; s->gpr[5]._u32[0] = 1 + rnd() % 1080; }
            if (rnd() % 4 == 0) splat(&s->gpr[12], fb(-frnd() * 200));
            if (rnd() % 8 == 0) splat(&s->gpr[11], fb(-frnd() * 100));
            if (kind == 3) for (int k = 1 + (int)(rnd() % 3); k; k--) switch (rnd() % 6) {
                case 0: ls_w(s, bx + 4 * (rnd() % 2048), odd()); break;
                case 1: ls_w(s, vw + 4 * (rnd() % 40), odd()); break;
                case 2: s->gpr[8 + rnd() % 3]._u32[rnd() % 4] = odd(); break;
                case 3: splat(&s->gpr[11 + rnd() % 4], odd()); break;
                case 4: s->gpr[4 + rnd() % 2]._u32[0] = rnd() >> (rnd() % 32); break;
                default: for (int j = 0; j < 40; j++) ls_w(s, bx + 32 * (rnd() % 256) + 4 * (rnd() % 8), rnd() % 2 ? 0 : 0x80000000u); break;
            }
        }
        rj_copy(a, s); rj_copy(b, s);
        const double t0 = now_ns(); g_edge_mode = 0; rj_run(a, 0x6A80); const double t1 = now_ns(); g_edge_mode = 1; rj_run(b, 0x6A80); const double t2 = now_ns();
        if (kind == 0) { ta += t1 - t0; tb += t2 - t1; }
        { static uint64_t was; const uint64_t now = g_edge_stat[RJ_ID].done; done[kind] += now != was; was = now; }
        int d = a->pc != b->pc || a->host_depth != b->host_depth || a->gpr[3]._u32[0] != b->gpr[3]._u32[0];
        for (int g = 0; g < 128; g++) if ((g < 2 || g >= 80) && memcmp(&a->gpr[g], &b->gpr[g], 16)) d |= 2;
        uint32_t first = 0;
        for (uint32_t x = 0; x < SPU_LS_SIZE; x += 16) if (!(x >= r1 - 0x600 && x < r1) && memcmp(a->ls + x, b->ls + x, 16)) { if (!(d & 4)) first = x; d |= 4; }
        tiles += a->gpr[3]._u32[0];
        if (d && ++bad <= 4) { fprintf(stderr, "trial %ld kind %d: what %d, count %u/%u, LS %05X (tiles at %05X)", t, kind, d, a->gpr[3]._u32[0], b->gpr[3]._u32[0], first, s->gpr[15]._u32[0] + 4896);
            for (int i = 0; i < 4; i++) fprintf(stderr, " %08X/%08X", ls_r(a, first + 4 * i), ls_r(b, first + 4 * i)); fprintf(stderr, "\n"); }
    }
    printf("%ld trials (%ld as saved, %ld, %ld, %ld odd), %ld wrong; %.1f tiles a call; served %ld %ld %ld %ld; as saved: lifted %.1f us, native %.1f us a call\n", trials, kinds[0], kinds[1], kinds[2], kinds[3], bad,
           (double)tiles / trials, done[0], done[1], done[2], done[3], ta / kinds[0] / 1000, tb / kinds[0] / 1000);
    return bad != 0;
}
