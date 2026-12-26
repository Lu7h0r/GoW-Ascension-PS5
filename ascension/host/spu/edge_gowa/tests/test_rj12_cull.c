/* RenJob12's culling natives (edge_gowa/rj12_cull.h) against the lifted code, on states of the job captured in the game
 * (cap_49..64.bin: tests/rj_host.h's records) and on changed ones: every register the later code reads and the whole
 * local store, but for the frames below the stack pointer, and every transfer, tag wait and other channel command in its
 * order. Each native by itself from the captured states at its place, then the job's whole work on a view (0xA770) with
 * all of them.
 *   test_rj12_cull <states> [trials] [seed]    ONLY=9570 (A074, B128, 6A80, job): that part alone
 *   test_rj12_cull <states> time               lifted, with the job's earlier natives, with these: ns a call */
#include "rj_replay.h"
#include "rj12_pool.h"
static int hook_id(const char* n) { for (int i = 0; i < EDGE_HOOK_MAX; i++) if (s_hook_name[i] && !strcmp(s_hook_name[i], n)) return i; fprintf(stderr, "no hook %s\n", n); exit(2); }
static long s_bad; static int s_only = 1;
static int compare(const spu_context* a, const spu_context* b, uint32_t dead_lo, uint32_t dead_hi, const uint8_t* regs, int nregs, const char* what, long trial)
{
    int bad = 0; char m[1024]; int k = 0;
    if (a->pc != b->pc) { bad = 1; k += snprintf(m + k, sizeof m - k, " pc %05X/%05X", a->pc, b->pc); }
    for (int i = 0; i < nregs; i++) if (memcmp(&a->gpr[regs[i]], &b->gpr[regs[i]], 16)) {
        bad = 1; if (k < 700) k += snprintf(m + k, sizeof m - k, " r%d %08X %08X %08X %08X/%08X %08X %08X %08X", regs[i], a->gpr[regs[i]]._u32[0], a->gpr[regs[i]]._u32[1], a->gpr[regs[i]]._u32[2], a->gpr[regs[i]]._u32[3],
                                           b->gpr[regs[i]]._u32[0], b->gpr[regs[i]]._u32[1], b->gpr[regs[i]]._u32[2], b->gpr[regs[i]]._u32[3]);
    }
    if (memcmp(a->ls, b->ls, SPU_LS_SIZE)) for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) if ((i < dead_lo || i >= dead_hi) && memcmp(a->ls + i, b->ls + i, 4)) {
        bad = 1; if (k < 900) k += snprintf(m + k, sizeof m - k, " ls %05X %08X/%08X", i, ls_r(a, i), ls_r(b, i));
    }
    if (bad && s_bad++ < 8) printf("%s, trial %ld:%s\n", what, trial, m);
    return bad;
}
/* one word any bits, or a number out of the ordinary */
static uint32_t odd_word(void) { static const uint32_t t[] = { 0x7F800000, 0xFF800000, 0x7FFFFFFF, 0xFFFFFFFF, 0x00000001, 0x80000000, 0x007FFFFF, 0x7F7FFFFF, 0xFF7FFFFF, 0x71000000, 0x53800000, 0x00800000 }; return rnd() & 3 ? t[rnd() % (sizeof t / 4)] : rnd(); }
static void jitter(spu_context* c, uint32_t a, int words, float by) { for (int i = 0; i < words; i++) { const uint32_t x = ls_r(c, a + 4 * i); if ((x >> 23 & 255) && (x >> 23 & 255) != 255) ls_w(c, a + 4 * i, fb(ff(x) * (1.0f + (frnd() - 0.5f) * by))); } }
static void jitter_reg(spu_context* c, int r, int words, float by) { for (int i = 0; i < words; i++) { const uint32_t x = c->gpr[r]._u32[i]; if ((x >> 23 & 255) && (x >> 23 & 255) != 255) c->gpr[r]._u32[i] = fb(ff(x) * (1.0f + (frnd() - 0.5f) * by)); } }

static const uint8_t s_kept[] = { 0, 1, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112,
                                  113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127 };
static spu_context *s0, *s1, *s2;

/* 0xA074: a chunk's instances */
static void vary_items(spu_context* c, long t)
{
    const uint32_t r1 = c->gpr[1]._u32[0], items = c->gpr[82]._u32[0], view = c->gpr[94]._u32[0];
    const int kind = (int)(t % 8);
    if (kind == 0) return;                                          /* as captured */
    s_seed = rnd(); s_spheres = 0; s_vary = kind == 7 ? 2 : 0;
    if (kind >= 5) { s_spheres = 1; ls_w(c, view + 0x12C, 0x00FF00C0); }
    const uint32_t n = kind == 1 ? c->gpr[85]._u32[0] - c->gpr[81]._u32[0] : 1 + rnd() % (rnd() % 8 ? 32 : 64);
    c->gpr[85]._u32[0] = c->gpr[81]._u32[0] + n;
    if (items + 16 * n > 0x38580) { for (int w = 0; w < 4; w++) c->gpr[82]._u32[w] = 0x38180; }
    if (kind > 1) for (uint32_t i = 0; i < n; i++) pool_bring(c, c->gpr[82]._u32[0] + 16 * i, 16, rnd());
    if (kind != 1) { c->gpr[86]._u32[0] = rnd() % 16 ? 1 + rnd() % 3 : rnd() & 7; for (uint32_t i = 0; i < n; i++) if (rnd() & 1) { const uint32_t a = c->gpr[82]._u32[0] + 16 * i + 12; ls_w(c, a, ls_r(c, a) | 3); } }
    /* the lists somewhere else in their places */
    if (kind > 2) {
        const uint32_t ws = c->gpr[92]._u32[0], a = rnd() % 500, b = rnd() % 1000, d = rnd() % 500;
        c->gpr[105]._u32[0] = ws + 0x22150 - 16 * a; c->gpr[88]._u32[0] = ws + 0x2A43E - 2 * a; c->gpr[107]._u32[0] = ws + 0x2160 + 16 * b; c->gpr[90]._u32[0] = ws + 0x26440 + 2 * b;
        c->gpr[97]._u32[0] = ws + 0x12160 + 16 * d; c->gpr[89]._u32[0] = ws + 0x28440 + 2 * d;
        jitter_reg(c, 87, 3, 0.05f); jitter_reg(c, 95, 3, 0.05f);
        if (rnd() & 1) { jitter_reg(c, 99, 3, 0.02f); jitter_reg(c, 103, 3, 0.5f); }
        if (rnd() & 1) { jitter(c, c->gpr[100]._u32[0], 24, 0.02f); jitter(c, c->gpr[101]._u32[0], 24, 0.1f); }
    }
    if (kind == 7 || rnd() % 32 == 0) {   /* a number or a place not as in the game */
        const int k = (int)(rnd() % 12); const uint32_t w = 4 * (rnd() & 3);
        if (k == 0) ls_w(c, c->gpr[100]._u32[0] + 4 * (rnd() % 24), odd_word()); else if (k == 1) ls_w(c, c->gpr[101]._u32[0] + 4 * (rnd() % 24), odd_word());
        else if (k == 2) ls_w(c, r1 + 0xE0 + 4 * (rnd() % 16), odd_word()); else if (k == 3) ls_w(c, r1 + 0x60 + 4 * (rnd() % 16), odd_word());
        else if (k == 4) { static const uint8_t r[] = { 87, 95, 99, 103, 109, 110, 116, 96, 84 }; c->gpr[r[rnd() % sizeof r]]._u32[w / 4] = odd_word(); }
        else if (k == 5) ls_w(c, 0xD470 + w, odd_word()); else if (k == 6) ls_w(c, 0xD690 + w, odd_word());
        else if (k == 7) c->gpr[(const uint8_t[]){ 105, 107, 97, 88, 89, 90 }[rnd() % 6]]._u32[0] = c->gpr[82]._u32[0] + 16 * (rnd() % 8);
        else if (k == 8) c->gpr[(const uint8_t[]){ 105, 107, 97, 88, 89, 90 }[rnd() % 6]]._u32[0] = r1 + 16 * (rnd() % 0x14);
        else if (k == 9) c->gpr[(const uint8_t[]){ 105, 107, 97, 88, 89, 90 }[rnd() % 6]]._u32[0] = c->gpr[100]._u32[0] + 16 * (rnd() % 12);
    }
}
/* 0x6A80: a region's tiles */
static void vary_tiles(spu_context* c, long t)
{
    const int kind = (int)(t % 8); const uint32_t views = c->gpr[6]._u32[0], objs = c->gpr[7]._u32[0];
    if (!kind) return;
    if (kind > 1) { jitter(c, views, 40, kind > 4 ? 0.2f : 0.01f); for (int r = 11; r <= 14; r++) jitter_reg(c, r, 4, 0.05f); }
    if (kind > 3) for (int w = 0; w < 8; w++) if (rnd() & 1) ls_w(c, objs + 4 * w, ls_r(c, objs + 4 * w) & rnd());
    if (kind == 5) { jitter_reg(c, 8, 3, 0.05f); jitter_reg(c, 9, 3, 0.05f); }
    if (kind == 7) {
        const int k = (int)(rnd() % 8);
        if (k < 3) ls_w(c, views + 4 * (rnd() % 40), odd_word()); else if (k == 3) c->gpr[8 + rnd() % 7]._u32[rnd() & 3] = odd_word();
        else if (k == 4) ls_w(c, c->gpr[3]._u32[0] + 4 * (rnd() % 2048), odd_word()); else if (k == 5) ls_w(c, 0xD580 + 4 * (rnd() % 0x64), odd_word());
        else if (k == 6) for (int i = 0; i < 4; i++) { const uint32_t v = ls_r(c, views + 4 * i); ls_w(c, views + 0x40 + 4 * i, v); }   /* a frustum without a width */
        else ls_w(c, views + 4 * (rnd() % 32), 0);
    }
}
/* 0xB128: a region of the view, from a state inside one (it starts over: what it keeps is as it was) */
static void vary_region(spu_context* c, long t)
{
    const int kind = (int)(t % 8); const uint32_t r1 = c->gpr[1]._u32[0], ws = c->gpr[100]._u32[0], view = c->gpr[101]._u32[0];
    if (!kind) return;
    if (kind > 1) { jitter_reg(c, 125, 4, 0.02f); jitter_reg(c, 124, 1, 0.02f); jitter_reg(c, 123, 1, 0.02f); if (rnd() & 1) { const uint32_t d = rnd() % 25; for (int w = 0; w < 4; w++) c->gpr[119]._u32[w] += d - 12; } }
    if (kind == 3) { jitter(c, ws + 0x22160, 24, 0.02f); jitter(c, ws + 0x221E0, 24, 0.2f); }
    if (kind == 4 || kind == 6) for (int k = 0; k < 2; k++) {   /* longer or shorter lists */
        const uint32_t a = k ? 0x12160 : 0x2160, n = rnd() % (rnd() & 1 ? 20 : 300), have = 24;
        for (uint32_t i = 0; i < n; i++) for (int w = 0; w < 4; w++) ls_w(c, ws + a + 16 * i + 4 * w, ls_r(c, ws + a + 16 * (rnd() % have) + 4 * w) + (rnd() % 0x200 << 16) + rnd() % 0x200);
        if (!k) ls_w(c, ws + 0x2A880, ws + a + 16 * n); else { ls_w(c, ws + 0x2A888 + 8 - (0x2A888 & 15), ws + a); ls_w(c, ws + 0x2A884 + 4 - (0x2A884 & 15), ws + a + 16 * n); }
    }
    if (kind == 5) {   /* spheres */
        const uint32_t lo = ws + 0x2A870, sc = ws + 0x2A860; ls_w(c, view + 0x12C, 0x00FF00C0);
        for (int k = 0; k < 3; k++) {
            const uint32_t a = k == 0 ? 0x2160 : k == 1 ? 0x12160 : 0x22000, n = k == 2 ? 22 : rnd() % 100;
            for (uint32_t i = 0; i < n; i++) { for (int w = 0; w < 3; w++) ls_w(c, ws + a + 16 * i + 4 * w, fb(ff(ls_r(c, lo + 4 * w)) + frnd() * 2.0f * ff(ls_r(c, sc + 4 * w)))); ls_w(c, ws + a + 16 * i + 12, fb(frnd() * 3.0f)); }
            if (k == 0) ls_w(c, ws + 0x2A880, ws + a + 16 * n); else if (k == 1) { ls_w(c, ws + 0x2A888 + 8 - (0x2A888 & 15), ws + a); ls_w(c, ws + 0x2A884 + 4 - (0x2A884 & 15), ws + a + 16 * n); }
        }
        ls_w(c, ws + 0x2A88C + 12 - (0x2A88C & 15), ws + 0x22150 - 16 * (rnd() % 20));
    }
    if (kind == 7 || rnd() % 32 == 0) {
        const int k = (int)(rnd() % 12); const uint32_t w = rnd() & 3;
        if (k == 0) ls_w(c, ws + 0x22160 + 4 * (rnd() % 24), odd_word()); else if (k == 1) ls_w(c, ws + 0x221E0 + 4 * (rnd() % 24), odd_word());
        else if (k == 2) c->gpr[119 + rnd() % 9]._u32[w] = odd_word(); else if (k == 3) ls_w(c, ws + (rnd() & 1 ? 0x2A860 : 0x2A870) + 4 * w, odd_word());
        else if (k == 4) ls_w(c, 0xD510 + 4 * (rnd() % 12), odd_word()); else if (k == 5) ls_w(c, ws + 0x2A880 + 4 * w, ls_r(c, ws + 0x2A880 + 4 * w) + 16 * (rnd() % 64));
        else if (k == 6) ls_w(c, ls_r(c, r1 + (rnd() & 1 ? 0x650 : 0x660)) + 8, odd_word()); else if (k == 7) ls_w(c, ws + 0x2A440 + 4 * (rnd() % 40), odd_word());
        else if (k == 8) for (int i = 0; i < 8; i++) ls_w(c, c->gpr[109]._u32[0] + 4 * i, rnd() % 34); else if (k == 9) c->gpr[127]._u32[2] = c->gpr[93]._u32[2];
        else if (k == 10) ls_w(c, r1 + 0x6A0, r1 + 80 + 16 * (rnd() % 3)); else c->gpr[112]._u32[0] = rnd() % 40;
    }
}
/* 0x9570: the scene's objects, from one of them on */
static void vary_objects(spu_context* c, long t)
{
    const int kind = (int)(t % 8); const uint32_t r1 = c->gpr[1]._u32[0], ws = c->gpr[92]._u32[0], view = c->gpr[94]._u32[0], bits = c->gpr[95]._u32[0];
    s_seed = rnd(); s_vary = kind == 7 ? 2 : kind > 3; s_aim = (int)(rnd() % 5) * 20; s_spheres = 0; s_int = (int)(rnd() & 1);
    if (!kind) { s_aim = 0; return; }
    pool_bring(c, c->gpr[93]._u32[0] + 48 * (c->gpr[86]._u32[0] ^ 1), 48, rnd());        /* the object at hand */
    if (kind == 2 || kind > 4) {    /* other objects, more or fewer */
        const uint32_t n = 1 + rnd() % (rnd() & 1 ? 40 : 500); ls_w(c, view + 0x34, n); ls_w(c, r1 + 0x20, rnd() % n);
        const int thin = (int)(rnd() % 3); for (uint32_t i = 0; i < n / 4 + 1; i++) c->ls[bits + i] = (uint8_t)(thin == 0 ? rnd() : thin == 1 ? rnd() & rnd() & rnd() : rnd() % 16 ? 0 : rnd());
        c->gpr[83]._u32[0] = 1 + rnd() % 3;
    }
    if (kind > 2) { jitter(c, r1 + 0xE0, 16, 0.05f); jitter(c, ws + 0x2E9A0, 16, 0.05f); jitter_reg(c, 103, 3, 0.2f); jitter_reg(c, 105, 3, 0.05f); jitter_reg(c, 106, 3, 0.05f); }
    if (kind == 3) { jitter(c, c->gpr[100]._u32[0], 24, 0.02f); jitter(c, c->gpr[101]._u32[0], 24, 0.1f); }
    if (kind == 5) { const uint32_t n = rnd() % 8 ? rnd() % 1500 : 1500 + rnd() % 40; for (int w = 0; w < 4; w++) { c->gpr[99]._u32[w] = n; c->gpr[85]._u32[w] += 8 * n; } }
    if (kind == 6 && rnd() % 4 == 0) for (int w = 0; w < 4; w++) c->gpr[102]._u32[w] = 0;
    if (kind == 7 || rnd() % 32 == 0) {
        const int k = (int)(rnd() % 10); const uint32_t w = rnd() & 3;
        if (k == 0) ls_w(c, c->gpr[100]._u32[0] + 4 * (rnd() % 24), odd_word()); else if (k == 1) ls_w(c, c->gpr[101]._u32[0] + 4 * (rnd() % 24), odd_word());
        else if (k == 2) ls_w(c, r1 + 0xE0 + 4 * (rnd() % 16), odd_word()); else if (k == 3) ls_w(c, ws + 0x2E9A0 + 4 * (rnd() % 16), odd_word());
        else if (k == 4) { static const uint8_t r[] = { 103, 105, 106, 107, 90, 98, 109, 113, 114, 116, 117 }; c->gpr[r[rnd() % sizeof r]]._u32[w] = odd_word(); }
        else if (k == 5) ls_w(c, r1 + 0x60 + 4 * (rnd() % 16), odd_word()); else if (k == 6) ls_w(c, view + 0x14, odd_word());
        else if (k == 7) ls_w(c, 0xD470 + 4 * w, odd_word()); else if (k == 8) { static const uint32_t b[] = { 0xD420, 0xD430 }; ls_w(c, b[rnd() & 1], 0x00010203); }
        else for (int i = 0; i < 12; i++) if (rnd() & 1) ls_w(c, c->gpr[93]._u32[0] + 48 * (c->gpr[86]._u32[0] ^ 1) + 4 * i, odd_word());
    }
}
typedef struct part { const char* hook; int cap; uint32_t entry, stop, below; void (*vary)(spu_context*, long); uint8_t dead[40]; uint32_t stops[4]; } part;   /* dead: registers nothing reads after the piece */
static const part PARTS[] = {
    { "R12/6A80", 55, 0x6A80, 0, 0x700, vary_tiles },
    { "R12/B128e", 54, 0xB128, 1, 0xA00, vary_region, { 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 94, 95, 96, 104, 105, 106, 110, 113, 114, 115 }, { 0xB710, 0xB7D0, 1, 1 } },
    { "R12/B128e", 55, 0xB128, 1, 0xA00, vary_region, { 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 94, 95, 96, 104, 105, 106, 110, 113, 114, 115 }, { 0xB710, 0xB7D0, 1, 1 } },
    { "R12/B128e", 60, 0xB128, 1, 0xA00, vary_region, { 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 94, 95, 96, 104, 105, 106, 110, 113, 114, 115 }, { 0xB710, 0xB7D0, 1, 1 } },
    { "R12/9570", 53, 0x9570, 0x99D8, 0x600, vary_objects, { 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 95, 96, 97, 98, 103, 104, 107, 109, 110, 111, 112, 113, 114, 117, 118, 119, 126 }, { 0 } },
    { "R12/A074", 52, 0xA074, 0xA19C, 0x400, vary_items, { 114, 117, 118, 119 } },
};
static void run_part(const char* dir, const part* p, long trials)
{
    rj_file f = rj_open(dir, p->cap); const int id = hook_id(p->hook); const long bad0 = s_bad; long full = 0, late = 0, ends[3] = { 0, 0, 0 };
    uint8_t regs[sizeof s_kept]; int nregs = 0; for (unsigned i = 0; i < sizeof s_kept; i++) if (!memchr(p->dead, s_kept[i], sizeof p->dead) || !s_kept[i]) regs[nregs++] = s_kept[i];
    for (int i = 0; i < EDGE_HOOK_MAX; i++) if (i != id && s_hook_name[i] && s_only) g_edge_off[i >> 6] |= 1ull << (i & 63); else g_edge_off[i >> 6] &= ~(1ull << (i & 63));
    const uint64_t done0 = g_edge_stat[id].done, dec0 = g_edge_stat[id].declined;
    for (long t = 0; t < trials; t++) {
        rj_load(s0, &f, (t / 8) % f.n); s_donor = rj_ls(&f, (long)(rnd() % f.n)); p->vary(s0, t); s_guard = 1;
        rj_copy(s1, s0); rj_copy(s2, s0); s_stop = p->stop; memcpy(s_stops, p->stops, sizeof s_stops);
        g_edge_mode = 0; const char* w1 = rp_run(s1, p->entry, p->stop ? 0 : s1->gpr[0]._u32[0]); const uint64_t l1 = s_log;
        g_edge_mode = 1; const char* w2 = rp_run(s2, p->entry, p->stop ? 0 : s2->gpr[0]._u32[0]); const uint64_t l2 = s_log;
        if (!strcmp(w1, "endless")) { late++; continue; }
        if (strcmp(w1, w2) || l1 != l2) { if (s_bad++ < 8) printf("%s, trial %ld: %s / %s, transfers %s\n", p->hook, t, w1, w2, l1 == l2 ? "equal" : "differ"); continue; }
        if (!strcmp(w1, "returned")) full++;
        if (s1->pc == 0xB7D0 && s2->pc == 0xB7D0) for (int r = 81; r < 83; r++) if (memcmp(&s1->gpr[r], &s2->gpr[r], 16)) { if (s_bad++ < 8) printf("%s, trial %ld: r%d\n", p->hook, t, r); }
        if (p->stops[0]) for (int k = 0; k < 3; k++) ends[k] += (s1->pc & SPU_LS_MASK) == p->stops[k];
        const uint32_t r1 = s0->gpr[1]._u32[0]; compare(s1, s2, r1 - p->below, r1, regs, nregs, p->hook, t);
    }
    printf("%s: %ld trials (%ld to the end, %ld endless), native did %llu, declined %llu, %ld differ\n", p->hook, trials, full, late, (unsigned long long)(g_edge_stat[id].done - done0), (unsigned long long)(g_edge_stat[id].calls - (g_edge_stat[id].done) ), s_bad - bad0);
    if (p->stops[0]) printf("    ended at %05X %ld, %05X %ld, %05X %ld\n", p->stops[0], ends[0], p->stops[1], ends[1], p->stops[2], ends[2]);
    s_stop = 0; s_stops[0] = 0; free(f.p); (void)dec0;
}
/* the whole of the job's work on a view, 0xA770, with every native, from the state at its start: what it loads comes from
 * the captured states (rj12_pool.h) and from another state's local store */
static void run_job(const char* dir, long trials)
{
    static const int from[] = { 61, 52, 53, 55, 50, 56 };
    rj_file f = rj_open(dir, 51), d[6]; for (int i = 0; i < 6; i++) d[i] = rj_open(dir, from[i]);
    const long bad0 = s_bad; long full = 0, late = 0, cmds = 0, puts = 0; uint64_t was[8]; static const char* const names[] = { "R12/A074", "R12/B128", "R12/B128e", "R12/6A80", "R12/5980", "R12/6F88", "R12/9570", 0 };
    memset(g_edge_off, 0, sizeof g_edge_off); s_stop = 0; s_stops[0] = 0; s_guard = 1;
    for (int i = 0; names[i]; i++) { int id = -1; for (int k = 0; k < EDGE_HOOK_MAX; k++) if (s_hook_name[k] && !strcmp(s_hook_name[k], names[i])) id = k; was[i] = id < 0 ? 0 : g_edge_stat[id].done; }
    for (long t = 0; t < trials; t++) {
        const rj_file* o = &d[rnd() % 6]; rj_load(s0, &f, t % f.n); s_donor = rj_ls(o, (long)(rnd() % o->n));
        s_seed = rnd(); s_vary = t % 8 == 7 ? 2 : t % 8 > 3; s_aim = (int)(rnd() % 4) * 25; s_spheres = t % 8 == 5; s_int = (int)(rnd() & 1);
        const uint32_t view = s0->gpr[3]._u32[0]; if (s_spheres) ls_w(s0, view + 0x12C, 0x00FF00C0); if (t % 8 == 6) { jitter(s0, view + 0x80, 32, 0.02f); }
        rj_copy(s1, s0); rj_copy(s2, s0); const uint32_t ret = s0->gpr[0]._u32[0];
        for (int i = 2; i < 80; i++) if (i > 10) for (int w = 0; w < 4; w++) s2->gpr[i]._u32[w] = rnd();     /* nothing may read what is not an argument */
        g_edge_mode = 0; const char* w1 = rp_run(s1, 0xA770, ret); const uint64_t l1 = s_log; const long c1 = s_cmds; puts += s_puts;
        g_edge_mode = 1; const char* w2 = rp_run(s2, 0xA770, ret); const uint64_t l2 = s_log;
        if (!strcmp(w1, "endless")) { late++; continue; }
        cmds += c1;
        if (strcmp(w1, w2) || l1 != l2 || c1 != s_cmds) { if (s_bad++ < 8) printf("job, trial %ld: %s / %s at %05X / %05X, %ld / %ld transfers, %s\n", t, w1, w2, s1->pc, s2->pc, c1, s_cmds, l1 == l2 ? "equal" : "different"); continue; }
        if (strcmp(w1, "returned")) continue;
        full++;
        uint8_t regs[52]; int n = 0; regs[n++] = 0; regs[n++] = 1; regs[n++] = 3; for (int r = 80; r < 128; r++) regs[n++] = (uint8_t)r;
        const uint32_t r1 = s0->gpr[1]._u32[0]; compare(s1, s2, r1 - 0x2000u, r1, regs, n, "job", t);
    }
    printf("job (0xA770): %ld trials (%ld to the end, %ld endless), %.0f transfers a run, %.1f PUTs, %ld differ; natives:", trials, full, late, (double)cmds / (double)trials, (double)puts / (double)trials, s_bad - bad0);
    for (int i = 0; names[i]; i++) { int id = -1; for (int k = 0; k < EDGE_HOOK_MAX; k++) if (s_hook_name[k] && !strcmp(s_hook_name[k], names[i])) id = k; if (id >= 0) printf(" %s %llu (%llu declined)", names[i], (unsigned long long)(g_edge_stat[id].done - was[i]), (unsigned long long)(g_edge_stat[id].calls - g_edge_stat[id].done)); }
    printf("\n");
}
/* what the first run of a state brings in, played back to the timed ones: making it up costs more than a transfer */
static uint8_t s_tape[4 << 20]; static uint32_t s_tape_at; static int s_tape_rec;
static int tape_bring(spu_context* c, uint32_t lsa, uint32_t n, uint32_t ea)
{
    if (s_tape_at + n + 1 > sizeof s_tape) return 0;
    uint8_t* const t = s_tape + s_tape_at; s_tape_at += n + 1;
    if (s_tape_rec) { t[n] = (uint8_t)pool_bring(c, lsa, n, ea); if (t[n]) memcpy(t, c->ls + lsa, n); return t[n]; }
    if (t[n]) memcpy(c->ls + lsa, t, n); return t[n];
}
/* the best of 21 runs of s0 from `entry`, ns: how 0 all lifted, 1 with the natives there were before this file's (R12/5980,
 * R12/6F88), 2 with all of them */
static double time_one(uint32_t entry, uint32_t end, int how, int reps)
{
    static const char* const ours[] = { "R12/A074", "R12/6A80", "R12/B128", "R12/B128e", "R12/9570" };
    double best = 1e18; g_edge_mode = how != 0; memset(g_edge_off, 0, sizeof g_edge_off);
    if (how == 1) for (int k = 0; k < EDGE_HOOK_MAX; k++) for (int i = 0; i < 5; i++) if (s_hook_name[k] && !strcmp(s_hook_name[k], ours[i])) g_edge_off[k >> 6] |= 1ull << (k & 63);
    s_bring = tape_bring; s_tape_rec = 1; s_tape_at = 0; rj_copy(s1, s0); rp_run(s1, entry, end); s_tape_rec = 0;
    for (int i = 0; i < reps; i++) { rj_copy(s1, s0); s_tape_at = 0; const double a = now_ns(); s_why = rp_run(s1, entry, end); const double b = now_ns() - a; if (b < best) best = b; }
    s_bring = pool_bring; return best;
}
static void time_all(const char* dir)
{
    const char* only = getenv("ONLY"); const char* rs = getenv("REPS"); const int reps = rs ? atoi(rs) : 0;
    s_check = 0; s_guard = 0; s_vary = 0; s_spheres = 0; s_int = 0;
    for (unsigned i = 0; i < sizeof PARTS / sizeof PARTS[0]; i++) {
        const part* const p = &PARTS[i]; if (only && !strstr(p->hook, only)) continue; rj_file f = rj_open(dir, p->cap); double sum[3] = { 0, 0, 0 };
        s_stop = p->stop; memcpy(s_stops, p->stops, sizeof s_stops);
        for (long n = 0; n < f.n; n++) { rj_load(s0, &f, n); s_donor = rj_ls(&f, n); for (int h = 0; h < 3; h++) sum[h] += time_one(p->entry, p->stop ? 0 : s0->gpr[0]._u32[0], h, reps ? h == 2 ? reps : 1 : 21) / f.n; }
        printf("%-10s from cap_%d: lifted %8.0f ns, before %8.0f ns, now %8.0f ns a call: %.2fx\n", p->hook, p->cap, sum[0], sum[1], sum[2], sum[1] / sum[2]); free(f.p);
    }
    s_stop = 0; s_stops[0] = 0;
    static const struct { int cap; uint32_t entry, end; const char* what; } whole[] = { { 51, 0xA770, 0, "0xA770" }, { 53, 0x9570, 0xAC40, "0x9570" } };
    for (int k = 0; k < 2 && (!only || strstr("job", only)); k++) for (int aim = 0; aim <= 60; aim += 30) {
        static const int from[] = { 61, 52, 53, 55, 50, 56 }; rj_file f = rj_open(dir, whole[k].cap); double sum[3] = { 0, 0, 0 }; long runs = 0, odd = 0;
        for (int d = 0; d < 6; d++) {
            rj_file o = rj_open(dir, from[d]);
            for (long n = 0; n < f.n; n++) {
                rj_load(s0, &f, n); s_donor = rj_ls(&o, (n * 5 + d) % o.n); s_seed = 77 + (uint32_t)n * 13 + (uint32_t)d; s_aim = aim; double v[3];
                s_guard = 1; rj_copy(s1, s0); g_edge_mode = 0; s_why = rp_run(s1, whole[k].entry, whole[k].end ? whole[k].end : s0->gpr[0]._u32[0]); s_guard = 0;
                if (strcmp(s_why, "returned")) { odd++; continue; }
                for (int h = 0; h < 3; h++) v[h] = time_one(whole[k].entry, whole[k].end ? whole[k].end : s0->gpr[0]._u32[0], h, reps ? h == 2 ? reps : 1 : 5);
                runs++; for (int h = 0; h < 3; h++) sum[h] += v[h];
            }
            free(o.p);
        }
        printf("%s, %2d%% of the objects in the view: lifted %8.0f ns, before %8.0f ns, now %8.0f ns a run: %.2fx (%ld runs, %ld left out)\n", whole[k].what, aim, sum[0] / runs, sum[1] / runs, sum[2] / runs, sum[1] / sum[2], runs, odd);
        free(f.p);
    }
}
int main(int argc, char** argv)
{
    const char* dir = argc > 1 ? argv[1] : "../cap"; const long trials = argc > 2 ? atol(argv[2]) : 20000; if (argc > 3) s_rng ^= strtoull(argv[3], 0, 0) * 0x2545F4914F6CDD1Dull;
    s0 = rj_new(); s1 = rj_new(); s2 = rj_new(); pool_open(dir); s_bring = pool_bring;
    if (argc > 2 && !strcmp(argv[2], "time")) { time_all(dir); return 0; }
    const char* only = getenv("ONLY");
    for (unsigned i = 0; i < sizeof PARTS / sizeof PARTS[0]; i++) if (!only || strstr(PARTS[i].hook, only)) run_part(dir, &PARTS[i], trials);
    if (!only || strstr("job", only)) run_job(dir, trials);
    printf(s_bad ? "FAILED: %ld\n" : "all equal\n", s_bad); return s_bad != 0;
}
