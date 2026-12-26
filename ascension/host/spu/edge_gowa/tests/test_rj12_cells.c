/* RenJob12's grid cells (../rj12_tiles.h: R12/5980) in the lifted module itself, hooks on against hooks off.
 *   test_rj12_cells <states.bin> [trials] [seed]     states at 0x5980's entry, saved from the game's town
 * Whole calls of 0x5980: r0, r1, r3 (the boxes that touched a cell), r80-r127, the pc and the local store must be the same, but for its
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
    spu_context *a = rj_new(), *b = rj_new(), *s = rj_new(); long bad = 0, kinds[4] = { 0 }, touched = 0, boxes = 0, done[4] = { 0 }; double ta = 0, tb = 0;
    for (long t = 0; t < trials; t++) {
        const int kind = t < s_n ? 0 : (int)(rnd() % 4); kinds[kind]++;
        rj_load(s, t < s_n ? t : (long)(rnd() % (uint32_t)s_n));
        const uint32_t bx = s->gpr[5]._u32[0], full = s->gpr[17]._u32[0], r1 = s->gpr[1]._u32[0]; uint32_t pts = s->gpr[4]._u32[0], n = s->gpr[3]._u32[0];
        if (kind) {
            float org[3], ext[3]; for (int w = 0; w < 3; w++) { org[w] = ff(s->gpr[8]._u32[w]); ext[w] = ff(s->gpr[9]._u32[w]) - org[w]; }
            if (rnd() % 2) { n = rnd() % 101; pts = 0x2F000; s->gpr[3]._u32[0] = n; s->gpr[4]._u32[0] = pts; }
            const int sph = rnd() % 3 == 0; if (sph) s->gpr[18]._u32[0] = rnd() % 2 ? 1 : rnd();
            if (sph && !(s->gpr[18]._u32[0] & 0xFF)) s->gpr[18]._u32[0] |= 1;
            if (sph) for (uint32_t i = 0; i < n; i++) { for (int w = 0; w < 3; w++) ls_w(s, pts + 16 * i + 4 * w, fb(org[w] + ext[w] * (frnd() * 1.3f - 0.15f))); ls_w(s, pts + 16 * i + 12, fb(ext[rnd() % 3] * 0.3f * frnd() * frnd())); }
            else if (pts == 0x2F000 || rnd() % 2) {
                for (int w = 0; w < 3; w++) { s->gpr[6]._u32[w] = fb(ext[w] * (0.5f + frnd() * 0.5f)); s->gpr[7]._u32[w] = fb(org[w] + ext[w] * 0.1f * (frnd() - 0.5f)); }
                for (uint32_t i = 0; i < n; i++) for (int w = 0; w < 4; w++) { const uint32_t l = rnd() & 0xFFFF, h = l + (rnd() % 0x2000) * (rnd() % 4); ls_w(s, pts + 16 * i + 4 * w, (h > 0xFFFF ? 0xFFFF : h) << 16 | l); }
            }
            if (rnd() % 2) for (int w = 0; w < 4; w++) { s->gpr[15]._u32[w] = rnd() % 3 ? ~0u : rnd(); s->gpr[16]._u32[w] = rnd() % 3 ? ~0u : rnd(); }
            if (rnd() % 2) for (int w = 0; w < 8; w++) ls_w(s, full + 4 * w, rnd() & rnd());
            if (rnd() % 2) for (int k = 0; k < 100; k++) { const uint32_t i = rnd() % 256; for (int w = 0; w < 3; w++) { const float c = org[w] + ext[w] * frnd(); ls_w(s, bx + 32 * i + 4 * w, fb(c)); ls_w(s, bx + 32 * i + 16 + 4 * w, fb(c + ext[w] * 0.1f * frnd())); } }
            if (kind == 3) for (int k = 1 + (int)(rnd() % 3); k; k--) switch (rnd() % 5) {
                case 0: ls_w(s, bx + 4 * (rnd() % 2048), odd()); break;
                case 1: if (n) ls_w(s, pts + 4 * (rnd() % (4 * n)), odd()); break;
                case 2: s->gpr[6 + rnd() % 6]._u32[rnd() % 4] = odd(); break;
                case 3: s->gpr[8 + rnd() % 2]._u32[rnd() % 3] ^= 1u << (rnd() % 24); break;
                default: for (int j = 0; j < 40; j++) ls_w(s, bx + 32 * (rnd() % 256) + 4 * (rnd() % 8), rnd() % 2 ? 0 : 0x80000000u); break;
            }
        }
        rj_copy(a, s); rj_copy(b, s);
        const double t0 = now_ns(); g_edge_mode = 0; rj_run(a, 0x5980); const double t1 = now_ns(); g_edge_mode = 1; rj_run(b, 0x5980); const double t2 = now_ns();
        if (kind == 0) { ta += t1 - t0; tb += t2 - t1; }
        { static uint64_t was; const uint64_t now = g_edge_stat[RJ_ID].done; done[kind] += now != was; was = now; }
        int d = a->pc != b->pc || a->host_depth != b->host_depth || memcmp(&a->gpr[3], &b->gpr[3], 16);
        for (int g = 0; g < 128; g++) if ((g < 2 || g >= 80) && memcmp(&a->gpr[g], &b->gpr[g], 16)) d |= 2;
        uint32_t first = 0;
        for (uint32_t x = 0; x < SPU_LS_SIZE; x += 16) if (!(x >= r1 - 0x300 && x < r1) && memcmp(a->ls + x, b->ls + x, 16)) { if (!(d & 4)) first = x; d |= 4; }
        touched += a->gpr[3]._u32[0]; boxes += n;
        if (d && ++bad <= 4) { fprintf(stderr, "trial %ld kind %d r18 %x: what %d, r3 %u/%u, LS %05X (cells at %05X)", t, kind, s->gpr[18]._u32[0], d, a->gpr[3]._u32[0], b->gpr[3]._u32[0], first, bx);
            for (int i = 0; i < 4; i++) fprintf(stderr, " %08X/%08X", ls_r(a, first + 4 * i), ls_r(b, first + 4 * i)); fprintf(stderr, "\n"); }
    }
    printf("%ld trials (%ld as saved, %ld, %ld, %ld odd), %ld wrong; %ld of %ld boxes touched a cell; served %ld %ld %ld %ld; as saved: lifted %.1f us, native %.2f us a call\n", trials, kinds[0], kinds[1], kinds[2], kinds[3], bad,
           touched, boxes, done[0], done[1], done[2], done[3], ta / kinds[0] / 1000, tb / kinds[0] / 1000);
    return bad != 0;
}
