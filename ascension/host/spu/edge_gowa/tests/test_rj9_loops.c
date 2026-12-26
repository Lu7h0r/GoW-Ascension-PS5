/* RenJob9's joints, matrix compare and light records (../rj9_loops.h: R9/A924, R9/AADC, R9/5E68, R9/6FE8) in the lifted
 * module itself, hooks on against hooks off.
 *   test_rj9_loops <a924|aadc|5e68|6fe8> <states.bin> [trials] [seed]
 * States at the function's entry, saved from the game's fight. The whole loop (or call) both ways: every one of the 128
 * registers, the pc and the whole local store must be the same. */
#include "rj_host.h"
static void ls_w(spu_context* c, uint32_t a, uint32_t x) { x = __builtin_bswap32(x); memcpy(c->ls + (a & 0x3FFFC), &x, 4); }
static uint32_t ls_r(spu_context* c, uint32_t a) { uint32_t x; memcpy(&x, c->ls + (a & 0x3FFFC), 4); return __builtin_bswap32(x); }
static void ls_h(spu_context* c, uint32_t a, uint32_t x) { c->ls[a & 0x3FFFF] = (uint8_t)(x >> 8); c->ls[(a + 1) & 0x3FFFF] = (uint8_t)x; }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float ff(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static uint32_t odd(void)
{
    switch (rnd() % 8) {
    case 0: return 0; case 1: return 0x80000000u; case 2: return rnd() & 0x807FFFFFu; case 3: return 0x7F800000u | (rnd() & 0x807FFFFFu);
    case 4: return 0x7F7FFFFFu | (rnd() & 0x80000000u); case 5: return 0x5D000000u + (rnd() % 0x02000000u) | (rnd() & 0x80000000u);
    case 6: return (rnd() % 0x20000000u) | (rnd() & 0x80000000u); default: return rnd();
    }
}
static uint32_t num(void) { return fb((frnd() * 2 - 1) * (rnd() % 2 ? 2.f : 900.f)); }
/* from `entry` until the code is about to go to `stop` */
static void run_to(spu_context* c, uint32_t entry, uint32_t stop)
{
    c->host_depth = 1; c->int_enable = 0; c->event_status = 0; c->event_mask = 0; c->pc = entry; g_spu_trampoline_fn = 0;
    void (*f)(spu_context*) = rj_find(entry); long steps = 0; if (!f) rj_die("no entry", c);
    for (;;) {
        f(c); f = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; if (((uint32_t)c->pc & SPU_LS_MASK) == stop) return;
        if (!f || ++steps > 200000) rj_die("lost", c);
    }
}
static void gset(spu_context* c, int r, uint32_t v) { for (int w = 0; w < 4; w++) c->gpr[r]._u32[w] = v; }
#define G(r) (s->gpr[r]._u32[0])
static void vary_a924(spu_context* s, int kind)
{
    const uint32_t base = G(89), rec0 = G(81) - 8 * G(88), i0 = 1; uint32_t n = G(94);
    if (rnd() % 2) n = 2 + rnd() % 90;
    /* from the first joint, or from some other */
    const uint32_t at = rnd() % 3 ? i0 : i0 + rnd() % (n - 1), step = at - G(88);
    gset(s, 94, n); gset(s, 88, G(88) + step); for (int w = 0; w < 4; w++) { s->gpr[91]._u32[w] += 64 * step; s->gpr[85]._u32[w] += 64 * step; s->gpr[87]._u32[w] += step;
        s->gpr[90]._u32[w] += step; s->gpr[83]._u32[w] += 64 * step; s->gpr[81]._u32[w] += 8 * step; }
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t r = rec0 + 8 * i;
        if (rnd() % 3 == 0) ls_h(s, r + 6, rnd() % 12 == 0 ? 0xFFFF : i ? rnd() % i : 0);
        if (kind >= 2 && rnd() % 16 == 0) ls_h(s, r + 6, rnd() % n);
        if (kind == 3 && rnd() % 64 == 0) ls_h(s, r + 6, rnd());
        if (rnd() % 8 == 0) ls_h(s, r, rnd() % (kind == 1 ? 0x2000 : 0x8000));
        if (rnd() % 8 == 0) s->ls[G(87) - G(88) + i] = (uint8_t)rnd();
        if (rnd() % 4 == 0) for (int w = 0; w < 16; w++) if (rnd() % 4 == 0) ls_w(s, base + 64 * i + 4 * w, num());
        if (kind == 3 && rnd() % 24 == 0) ls_w(s, base + 64 * i + 4 * (rnd() % 16), odd());
    }
    if (kind == 3 && rnd() % 16 == 0) switch (rnd() % 7) {
        case 0: gset(s, 81, G(81) + 8 * (rnd() % 64)); break;             /* the records over the matrices */
        case 1: gset(s, 87, rnd() & 0x3FFFF); break;
        case 2: gset(s, 92, rnd() & 0x3FFFF); break;
        case 3: gset(s, 90, rnd() % 5000); break;
        case 4: { const uint32_t d = 16 * (rnd() % 8); gset(s, 83, G(83) + d); gset(s, 95, G(95) + d); break; }   /* the local matrices beside the world ones */
        case 5: gset(s, 1, (G(83) + 16 * (rnd() % 256)) & 0x3FFF0); break;    /* the stack in the middle of it */
        default: { const uint32_t d = 0u - 16 * (rnd() % 0x3000); gset(s, 89, G(89) + d); gset(s, 85, G(85) + d); break; }
    }
}
static void vary_aadc(spu_context* s, int kind)
{
    const uint32_t k = G(24), n = k + rnd() % (rnd() % 2 ? 12 : 100); gset(s, 94, n);
    if (kind == 3 && rnd() % 8 == 0) { const uint32_t d = 16 * (rnd() % 64); gset(s, 23, (G(22) + d) & 0x3FFF0); }   /* the two lists over each other */
    const uint32_t d = G(22), l = G(23);
    for (uint32_t i = 0; i <= n - k; i++) {
        if (rnd() % 2) for (int w = 0; w < 16; w++) if (rnd() % 4 == 0) ls_w(s, (rnd() % 2 ? d : l) + 64 * i + 4 * w, num());
        if (kind == 3 && rnd() % 24 == 0) ls_w(s, (rnd() % 2 ? d : l) + 64 * i + 4 * (rnd() % 16), odd());
    }
    for (int w = 0; w < 4; w++) { s->gpr[45]._u32[w] = ls_r(s, l + 4 * w); s->gpr[42]._u32[w] = ls_r(s, l + 16 + 4 * w); }   /* loaded before the entry */
    for (int w = 0; w < 4; w++) s->gpr[107]._u32[w] = s->gpr[94]._u32[w] == s->gpr[24]._u32[w] ? ~0u : 0;
}
static void vary_5e68(spu_context* s, int kind)
{
    uint32_t n = G(6); const uint32_t x = G(3), y = G(4); if (rnd() % 2) n = rnd() % 180; G(6) = n;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = x + 64 * i, q = y + 64 * i;
        if (rnd() % 4) for (int w = 0; w < 16; w++) ls_w(s, q + 4 * w, ls_r(s, p + 4 * w));                     /* the same, or nearly */
        if (rnd() % 3 == 0) for (int e = rnd() % 4; e; e--) { const uint32_t w = 4 * (rnd() % 16); ls_w(s, q + w, fb(ff(ls_r(s, p + w)) + (frnd() * 2 - 1) * 0.02f)); }
        if (kind == 3 && rnd() % 24 == 0) ls_w(s, (rnd() % 2 ? p : q) + 4 * (rnd() % 16), odd());
    }
    if (kind == 3 && rnd() % 16 == 0) G(5) = (rnd() % 2 ? x : y) + rnd() % 2048;                                  /* the mask over the matrices */
    if (kind == 3 && rnd() % 32 == 0) G(4) = x + 16 * (rnd() % 32);
}
static void vary_6fe8(spu_context* s, int kind)
{
    uint32_t n = G(3); const uint32_t ra = G(9), rb = G(10); if (rnd() % 3 == 0) n = rnd() % 252; G(3) = n;
    if (rnd() % 3 == 0) for (int w = 0; w < 2; w++) s->gpr[4]._u32[w] = rnd() % 4 ? 1u << (rnd() % 32) : rnd();
    float c[3]; for (int w = 0; w < 3; w++) c[w] = ff(s->gpr[5]._u32[w]);
    for (int k = (int)(rnd() % (kind == 1 ? 12 : 200)); k && n; k--) {
        const uint32_t r = ra + 32 * (rnd() % n), q = rb + 32 * (rnd() % n);
        switch (rnd() % 5) {
        case 0: ls_w(s, r + 0x18, rnd() & 0x0100001Eu); break;
        case 1: ls_w(s, r + 0x10 + 4 * (rnd() % 2), rnd() % 3 ? s->gpr[4]._u32[rnd() % 2] | 1u << (rnd() % 32) : 0); break;
        case 2: for (int w = 0; w < 3; w++) ls_w(s, q + 4 * w, fb(frnd() * 4)); ls_w(s, q + 12, fb(frnd() * 6)); break;
        case 3: { const float d = 1 + 400 * frnd(); for (int w = 0; w < 3; w++) ls_w(s, r + 4 * w, fb(c[w] + (frnd() * 2 - 1) * d)); ls_w(s, r + 12, fb(d * 2 * frnd())); break; }
        default: if (kind == 3) ls_w(s, (rnd() % 2 ? r : q) + 4 * (rnd() % 4), odd()); break;
        }
    }
    if (rnd() % 4 == 0) G(13) = rnd() % 9;
}
int main(int argc, char** argv)
{
    static const struct { const char* name; const char* hook; uint32_t entry, stop; void (*vary)(spu_context*, int); } T[] = {
        { "a924", "R9/A924", 0xA924, 0xAAA8, vary_a924 }, { "aadc", "R9/AADC", 0xAADC, 0xABC8, vary_aadc },
        { "5e68", "R9/5E68", 0x5E68, 0, vary_5e68 }, { "6fe8", "R9/6FE8", 0x6FE8, 0, vary_6fe8 } };
    int w = 0; while (w < 4 && strcmp(argv[1], T[w].name)) w++; if (w == 4) return 2;
    int id = -1; for (int i = 0; i < EDGE_HOOK_MAX; i++) if (s_hook_name[i] && !strcmp(s_hook_name[i], T[w].hook)) id = i; if (id < 0) return 2;
    for (int i = 0; i < EDGE_HOOK_MAX; i++) if (i != id) g_edge_off[i >> 6] |= 1ull << (i & 63);
    rj_open(argv[2]); const long trials = argc > 3 ? atol(argv[3]) : 20000; if (argc > 4) s_rng += (uint64_t)atoll(argv[4]) * 0xD1B54A32D192ED03ull;
    spu_context *a = rj_new(), *b = rj_new(), *s = rj_new(); long bad = 0, done[4] = { 0 }, kinds[4] = { 0 }; double ta = 0, tb = 0;
    if (argc > 5) {   /* time: the saved states only, the best of many runs of each */
        double sa = 0, sb = 0;
        for (long t = 0; t < s_n; t++) {
            double best[2] = { 1e30, 1e30 };
            for (int r = 0; r < 4000; r++) for (int m = 0; m < 2; m++) {
                rj_load(a, t); g_edge_mode = m; const double t0 = now_ns(); if (T[w].stop) run_to(a, T[w].entry, T[w].stop); else rj_run(a, T[w].entry);
                const double d = now_ns() - t0; if (d < best[m]) best[m] = d;
            }
            sa += best[0]; sb += best[1]; printf("%s state %ld: lifted %.0f ns, native %.0f ns\n", T[w].name, t, best[0], best[1]);
        }
        printf("%s: %.2f us -> %.2f us over %ld states (%.1fx)\n", T[w].name, sa / 1000, sb / 1000, s_n, sa / sb); return 0;
    }
    for (long t = 0; t < trials; t++) {
        const int kind = t < s_n ? 0 : 1 + (int)(rnd() % 3); kinds[kind]++;
        rj_load(s, t < s_n ? t : (long)(rnd() % (uint32_t)s_n)); if (kind) T[w].vary(s, kind);
        rj_copy(a, s); rj_copy(b, s);
        const uint64_t was = g_edge_stat[id].done; const double t0 = now_ns();
        g_edge_mode = 0; if (T[w].stop) run_to(a, T[w].entry, T[w].stop); else rj_run(a, T[w].entry);
        const double t1 = now_ns();
        g_edge_mode = 1; if (T[w].stop) run_to(b, T[w].entry, T[w].stop); else rj_run(b, T[w].entry);
        const double t2 = now_ns(); ta += t1 - t0; tb += t2 - t1; done[kind] += g_edge_stat[id].done != was;
        int d = a->pc != b->pc || a->host_depth != b->host_depth || memcmp(a->ls, b->ls, SPU_LS_SIZE), reg = -1;
        for (int g = 0; g < 128; g++) if (memcmp(&a->gpr[g], &b->gpr[g], 16)) { d = 1; if (reg < 0) reg = g; }
        if (d && ++bad <= 4) {
            fprintf(stderr, "trial %ld kind %d: pc %05X/%05X", t, kind, (unsigned)a->pc, (unsigned)b->pc);
            if (reg >= 0) fprintf(stderr, " r%d %08X %08X %08X %08X/%08X %08X %08X %08X", reg, a->gpr[reg]._u32[0], a->gpr[reg]._u32[1], a->gpr[reg]._u32[2], a->gpr[reg]._u32[3], b->gpr[reg]._u32[0], b->gpr[reg]._u32[1], b->gpr[reg]._u32[2], b->gpr[reg]._u32[3]);
            for (uint32_t x = 0; x < SPU_LS_SIZE; x++) if (a->ls[x] != b->ls[x]) { fprintf(stderr, " LS %05X %02X/%02X", x, a->ls[x], b->ls[x]); break; }
            fprintf(stderr, "\n");
        }
    }
    printf("%s: %ld trials (%ld as saved, %ld, %ld, %ld odd), %ld wrong; served %ld %ld %ld %ld; lifted %.2f us, native %.2f us a call\n", T[w].name, trials,
           kinds[0], kinds[1], kinds[2], kinds[3], bad, done[0], done[1], done[2], done[3], ta / trials / 1000, tb / trials / 1000);
    return bad != 0;
}
