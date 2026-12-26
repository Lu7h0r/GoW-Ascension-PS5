/* RenJob10's natives (../rj10_vis.h) against the lifted code, on states of the game and on changed ones (half of those
 * with GETs that bring another state's data, rj10_host.h):
 *   test_rj10_vis <folder of states> <calls> <seed>
 * The states: cap_17 (at 0x89E0), cap_18 (0x8820), cap_24 (0x6160), cap_21 (0x9FD8, run to 0xA928: the whole object).
 * Compared: the MFC commands with their parameters, interrupt enable and the bytes a list or a PUT reads, the tag waits
 * (a wait straight after the same wait counts once: see r10_tag_wait), r0, r1, r3 where it is a result, r80-r127, the pc
 * and the local store but for the stack below the caller's frame. In the whole-object runs the natives also spoil the
 * registers and the stack they leave as dead, so a reader of either shows. */
#include <stdint.h>
#include "spu_context.h"
static void rj10_spoil(spu_context* c, uint32_t sp, int has_r3);
#define R10_DONE(c, sp, has_r3) rj10_spoil(c, sp, has_r3)
#define WAYS(X) X(done) X(get_lifted) X(load0) X(load1) X(load2) X(load3) X(load_lifted) X(parts0) X(parts1) X(parts_lifted) X(next_lifted) X(depth) \
    X(boxes) X(spheres) X(many_joints) X(bounds_lifted) X(view_in) X(view_out) X(view_slow) X(seen) X(hidden) X(seen5_lifted) X(sphere_lifted)
#define X(n) W_##n,
enum { WAYS(X) W_END };
#undef X
static long s_way[W_END];
#define R10_COUNT(k) (s_way[W_##k]++)
#include "rj10_host.h"
#define DEEP 0x3000u
static int s_spoil;
static void rj10_spoil(spu_context* c, uint32_t sp, int has_r3)
{
    s_way[W_done]++;
    if (!s_spoil) return;
    static uint64_t x = 88172645463325252ull;
#define NEXT (x ^= x << 13, x ^= x >> 7, x ^= x << 17)
    for (int r = 2; r < 80; r++) if (r != 3 || !has_r3) for (int k = 0; k < 2; k++) c->gpr[r]._u64[k] = NEXT;
    for (uint32_t a = sp - DEEP + 0x800u; a < sp; a += 8) { const uint64_t v = NEXT; memcpy(c->ls + a, &v, 8); }
}
/* A draw record's description (the 144 bytes 0x89E0 builds on its stack) has places nobody writes: they are what the
 * stack held, in the lifted code as in the game's own (the saved states show old part numbers, pointers and digits in
 * them, other ones from record to record): 2 bytes at 0x18, the part list past its count, 2 at 0x42, the low four bits at
 * 0x86, the byte at 0x87 and 6 at 0x8A. */
static void hide(uint8_t* p, uint32_t n)
{
    static const uint8_t one[4] = {0x3F, 0x80, 0, 0};
    for (uint32_t a = 0; a + 0x90 <= n; a += 8) {
        uint8_t* const d = p + a;
        if (d[0x85] != 0x7F || d[0x88] != 0xFF || d[0x89] != 0xFF || memcmp(d + 0x7C, one, 4)) continue;
        const uint32_t k = (uint32_t)d[0x1A] << 8 | d[0x1B]; if (k > 16) continue;
        memset(d + 0x18, 0, 2); memset(d + 0x1E + 2 * k, 0, 32 - 2 * k); memset(d + 0x42, 0, 2); d[0x86] &= 0xF0; d[0x87] = 0; memset(d + 0x8A, 0, 6);
    }
}
static rj_log La, Lb;
static void tidy(rj_log* l)   /* repeated waits */
{
    uint32_t n = 0;
    for (uint32_t k = 0; k < l->n; k++) { if (n && (l->e[k].what >> 16) == MFC_WrTagUpdate && !memcmp(&l->e[k], &l->e[n - 1], sizeof(rj_note))) continue; l->e[n++] = l->e[k]; }
    l->n = n;
}
static int s_said;
#define SAY(...) do { if (s_said++ < 40) printf(__VA_ARGS__); } while (0)
static int same(const char* w, long i, spu_context* a, spu_context* b, uint32_t sp, int r3)
{
    int bad = 0;
    hide(a->ls, SPU_LS_SIZE); hide(b->ls, SPU_LS_SIZE);
    for (int r = 0; r < 128; r++) {
        if (r == 2 || (r > 3 && r < 80) || (r == 3 && !r3)) continue;
        if (memcmp(&a->gpr[r], &b->gpr[r], 16)) { bad++; SAY("  %s %ld r%d %08X %08X / %08X %08X\n", w, i, r, a->gpr[r]._u32[0], a->gpr[r]._u32[1], b->gpr[r]._u32[0], b->gpr[r]._u32[1]); }
    }
    if (((a->pc ^ b->pc) & SPU_LS_MASK) || a->int_enable != b->int_enable) { bad++; SAY("  %s %ld pc %X %X\n", w, i, (unsigned)a->pc, (unsigned)b->pc); }
    for (uint32_t x = 0; x < SPU_LS_SIZE; x += 64) if (!(x < sp && x >= sp - DEEP) && memcmp(a->ls + x, b->ls + x, 64)) {
        if (sp - x < 64) { if (!memcmp(a->ls + sp, b->ls + sp, x + 64 - sp)) continue; }
        bad++; for (uint32_t k = x; k < x + 64; k += 4) if (memcmp(a->ls + k, b->ls + k, 4)) { SAY("  %s %ld ls %05X %02X%02X%02X%02X / %02X%02X%02X%02X\n", w, i, k, a->ls[k], a->ls[k+1], a->ls[k+2], a->ls[k+3], b->ls[k], b->ls[k+1], b->ls[k+2], b->ls[k+3]); }
    }
    tidy(&La); tidy(&Lb);
    if (La.n != Lb.n) { bad++; SAY("  %s %ld notes %u %u\n", w, i, La.n, Lb.n); }
    for (uint32_t k = 0; k < La.n && k < Lb.n; k++) if (memcmp(&La.e[k], &Lb.e[k], sizeof(rj_note))) {
        const rj_note *p = &La.e[k], *q = &Lb.e[k]; bad++;
        SAY("  %s %ld note %u: %X %X %X %X t%X ie%X h%llX / %X %X %X %X t%X ie%X h%llX\n", w, i, k, p->what, p->lsa, p->eal, p->size, p->tag, p->ie, (long long)p->hash, q->what, q->lsa, q->eal, q->size, q->tag, q->ie, (long long)q->hash); break; }
    return bad;
}
/* ---- changes ---- */
static uint8_t* L;
static uint32_t rw(uint32_t a) { uint32_t v; memcpy(&v, L + a, 4); return __builtin_bswap32(v); }
static uint32_t rh(uint32_t a) { return (uint32_t)L[a] << 8 | L[a + 1]; }
static void sw(uint32_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(L + a, &v, 4); }
static void sh(uint32_t a, uint32_t v) { L[a] = (uint8_t)(v >> 8); L[a + 1] = (uint8_t)v; }
static int one_in(uint32_t n) { return rnd() % n == 0; }
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static int s_odd;   /* one state in s_odd gets odd numbers */
static uint32_t oddf(void)
{
    static const uint32_t t[] = {0, 0x80000000u, 1, 0x80000001u, 0x007FFFFFu, 0x00800000u, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7FFFFFFFu, 0xFFFFFFFFu,
        0x53800000u, 0x53000000u, 0xD3800000u, 0x5D800000u, 0x5D000000u, 0x5DFFFFFFu, 0x7E000000u, 0x7F000000u, 0x20000000u, 0x1F000000u, 0x01000000u, 0x3F800000u, 0xBF800000u, 0x47000000u, 0x46FFFFFFu};
    return one_in(4) ? rnd() : t[rnd() % (sizeof t / 4)];
}
static void nudge(uint32_t a, uint32_t words, float by, int odd)   /* the numbers near a, changed by up to by of themselves */
{
    for (uint32_t k = 0; k < words; k++) {
        uint32_t u = rw(a + 4 * k); float f; memcpy(&f, &u, 4);
        if (odd && one_in(6)) { sw(a + 4 * k, oddf()); continue; }
        if ((u & 0x7F800000u) == 0x7F800000u || one_in(3)) continue;
        f *= 1.0f + by * ((float)(rnd() & 0xFFFF) / 32768.0f - 1.0f);
        sw(a + 4 * k, fbits(f));
    }
}
static void bitset(uint32_t a, uint32_t bytes, int dense) { for (uint32_t k = 0; k < bytes; k++) L[a + k] = (uint8_t)(dense == 0 ? 0 : dense == 1 ? rnd() & rnd() & rnd() : dense == 2 ? rnd() : dense == 3 ? rnd() | rnd() | rnd() : 0xFF); }
static int s_flat;   /* whole objects: only aligned addresses (the words of others come through the stack, which nothing fills here) */
static uint32_t ea(void) { return 0x30000000u + (rnd() & 0xFFFFF0u) + (!s_flat && one_in(60) ? 4u * (rnd() & 3u) : 0); }
/* an object's record and what hangs on it, for the loaders */
static void instance(uint32_t J, uint32_t I, int odd)
{
    if (one_in(2)) for (uint32_t k = 0x10; k < 0x34; k += 4) if (k != 0x2C || one_in(3)) sw(I + k, ea() & ~15u);
    if (one_in(2)) { sw(I + 0x2C, ea()); sw(I + 0x44, ea() & ~15u); sw(I + 0x48, ea() & ~15u); sw(I + 0x4C, one_in(2) ? 0 : ea() & ~15u); sw(I + 0x50, ea() & ~15u); sw(I + 0x54, ea() & ~15u); }
    if (one_in(2)) { sh(I + 0x40, rnd() % 40); sh(I + 0x42, 1 + rnd() % 4); }
    if (one_in(2)) { sh(I + 0xB4, rnd() % (one_in(8) ? 9000 : 600)); sh(I + 0xB6, rnd() % 40); }
    if (one_in(2)) sh(I + 0xBE, one_in(20) ? 17 + rnd() % 4 : rnd() % 17);
    if (one_in(2)) for (int k = 0; k < 4; k++) L[I + 105 + k] = (uint8_t)(rnd() % 5);
    for (int k = 0; k < 5; k++) if (one_in(2)) sw(I + 216 + 4 * k, ea() & ~15u);
    if (one_in(2)) { sw(I + 0xD0, ea() & ~15u); sw(I + 0xD4, ea() & ~15u); }
    if (one_in(4)) nudge(I + 0x70, 16, 0.5f, odd);
    if (one_in(4)) nudge(I + 0x110, 4, 0.5f, odd);
    if (one_in(3)) bitset(I + 30416, 80, (int)(rnd() % 5));
    if (one_in(3)) for (int k = 0; k < 4; k++) bitset(I + 32464 + 1024 * k, 96, (int)(rnd() % 5));
    if (one_in(3)) bitset(I + 31440, 96, (int)(rnd() % 5));
    (void)J;
}
static void change(uint32_t J, int whole)
{
    const int odd = one_in((uint32_t)s_odd);
    if (one_in(4)) { L[J + 21436] ^= 1; } if (one_in(4)) L[J + 21437] ^= 1;
    const uint32_t cur = J + 21680 + (L[J + 21436] ? 0 : 1) * 36560, oth = J + 21680 + (L[J + 21436] ? 1 : 0) * 36560;
    const uint32_t M = J + 0x17250 + (L[J + 21437] ? 0 : 1) * 10480, N = J + 0x17250 + (L[J + 21437] ? 1 : 0) * 10480;
    /* the current object may be the record the game had not filled: then a copy of the other */
    if (rw(cur + 0x10) == 0 || one_in(16)) memcpy(L + cur, L + oth, 36560);
    if (rh(M) == 0 || rh(M) > 16 || one_in(16)) memcpy(L + M, L + N, 10480);
    instance(J, oth, odd); if (one_in(3)) instance(J, cur, odd);
    sw(J + 21428, one_in(3) ? rnd() % 5 : 0xFFFFFFFFu); sw(J + 21432, one_in(3) ? rnd() % 3 : 0xFFFFFFFFu);
    if (one_in(3)) L[J + 21438] = (uint8_t)(rnd() & 1);
    if (one_in(4)) L[J + 20259] = (uint8_t)(!whole && one_in(20) ? 5 : rnd() % 5);
    if (one_in(4)) L[J + 20258] = (uint8_t)(rnd() % 5);
    if (one_in(4)) L[J + 20261] = (uint8_t)(one_in(3) ? 0xFF : rnd() % 4);
    if (one_in(4)) for (int k = 0; k < 5; k++) { L[J + 18637 + 8 * k] = (uint8_t)(rnd() % 4); L[J + 18639 + 8 * k] = (uint8_t)(rnd() % 6); }
    if (one_in(8)) sw(J + 0x1E680, one_in(2) ? 0 : ea() & ~15u);
    /* the batch */
    if (one_in(2)) sh(M, one_in(60) ? 17 : rnd() % 17);
    if (one_in(2)) sh(N, one_in(4) ? 0 : rnd() % 17);
    uint32_t p = rnd() % 300;
    if (one_in(2)) for (uint32_t k = 0; k < 17; k++) { sh(M + 2 + 2 * k, p); p += one_in(3) ? 1 + rnd() % 9 : 1; }
    p = rnd() % 300;
    if (one_in(2)) for (uint32_t k = 0; k < 17; k++) { sh(N + 2 + 2 * k, p); p += one_in(3) ? 1 + rnd() % 9 : 1; }
    if (one_in(3)) bitset(cur + 30240, 64, 1 + (int)(rnd() % 4));
    if (one_in(3)) bitset(cur + 30304, 64, 1 + (int)(rnd() % 4));
    if (one_in(3)) bitset(cur + 31440, 64, (int)(rnd() % 3));
    if (one_in(2)) L[cur + 0x68] = (uint8_t)rnd();
    if (one_in(3)) sw(cur + 0x64, rnd());
    if (one_in(4)) sh(cur, rnd() % 200);
    const uint32_t mats = 1 + rnd() % 60;
    if (one_in(2)) nudge(cur + 1312, 16 * mats, one_in(2) ? 0.02f : 1.5f, odd && one_in(3));
    if (one_in(2)) nudge(cur + 0x70, 16, one_in(2) ? 0.05f : 2.0f, odd && one_in(3));
    uint32_t to = M + 2096;
    for (uint32_t k = 0; k < 16; k++) {
        const uint32_t A = M + 48 + 80 * k, B = M + 1328 + 48 * k;
        if (one_in(3)) L[A + 0x1D] = (uint8_t)rnd();
        if (one_in(3)) L[A + 0x22] = (uint8_t)(rnd() % 3);
        if (one_in(3)) sh(A + 0x2C, rnd() % 200);
        if (one_in(3)) sh(A + 0x30, one_in(3) ? 0xFFFF : rnd() % 60);
        if (one_in(3)) sw(A + 0x38, one_in(3) ? (one_in(2) ? 0 : 0x00400000u) : one_in(20) ? 0x7F7FFFFFu : fbits((float)(rnd() % 100000) / 16.0f));
        if (one_in(3)) sh(A + 0x28, one_in(3) ? rnd() & 1 : rnd() % 24);
        if (one_in(3)) sw(B + 12, one_in(2) ? 0 : one_in(4) ? 0x00012345u : fbits((float)(rnd() % 20000) / 64.0f));
        else if (one_in(2)) sw(B + 12, 0);
        if (one_in(3)) nudge(B, 12, 0.1f, odd && one_in(4));
        const uint32_t n = rh(A + 0x28);
        if (n > 1) sw(M + 10288 + 4 * k, to);
        const int balls = !(L[A + 0x1D] & 4);
        for (uint32_t i = 0; i < (n > 1 ? n : 1) && to + 16 * i < M + 10288; i++) {
            const uint32_t R = n > 1 ? to + 16 * i : A;
            if (one_in(3) || n > 1) {
                if (balls) { for (int w = 0; w < 3; w++) sw(R + 4 * w, odd && one_in(8) ? oddf() : fbits(((float)(rnd() & 0xFFFF) - 32768.0f) / 256.0f)); sw(R + 12, (rnd() % 60) << 24 | (one_in(20) ? rnd() & 0xFF : 0x7Fu + rnd() % 14) << 16 | (rnd() & 0x3FFF)); }
                else { for (int w = 0; w < 3; w++) sw(R + 4 * w, one_in(12) ? oddf() : rnd()); sw(R + 12, (rnd() % 60) << 24 | (rnd() & 0x3FFF)); }
            }
        }
        if (n > 1 && to + 16 * n < M + 8000) to += 16 * n;
    }
    /* the views and their occluders */
    for (uint32_t v = 0; v < 4; v++) {
        const uint32_t V = J + 18720 + 384 * v, Q = J + 20272 + 288 * v;
        if (one_in(3)) nudge(Q + 0x60, 48, one_in(2) ? 0.05f : 1.5f, odd && one_in(3));
        if (one_in(40)) for (int k = 0; k < 24; k++) if (one_in(6)) sw(Q + 4 * k, one_in(2) ? rnd() : 0);   /* corner masks of another kind */
        if (one_in(3)) nudge(V + 0x40, 48, 0.1f, odd && one_in(3));
        if (one_in(4)) sh(V + 0x170, rnd() % 5);
        if (one_in(4)) sw(V + 0x16C, ea() & ~15u);
        if (one_in(3)) {
            const uint32_t n = rnd() % 6; sw(0xEC80 + 4 * v, n);
            const int big = one_in(2);   /* planes a box can be behind */
            for (uint32_t i = 0; i < n; i++) for (uint32_t q = 0; q < 6; q++) for (uint32_t w = 0; w < 4; w++)
                sw(J + 4608 * v + 96 * i + 16 * q + 4 * w, odd && one_in(40) ? oddf() : q < 5 && w == 0 ? rnd() : fbits(((float)(rnd() & 0xFFFF) - (big ? 6000.0f : 32768.0f)) / (q == 5 ? 64.0f : 32768.0f)));
            if (one_in(2)) for (uint32_t i = 0; i < n; i++) for (uint32_t q = 0; q < 5; q++) {   /* the spheres' kind: normals and distances */
                for (uint32_t w = 0; w < 3; w++) sw(J + 3840 * v + 80 * i + 16 * q + 4 * w, fbits(((float)(rnd() & 0xFFFF) - 32768.0f) / 32768.0f));
                sw(J + 3840 * v + 80 * i + 16 * q + 12, odd && one_in(20) ? oddf() : fbits(((float)(rnd() & 0xFFFF) - (big ? 6000.0f : 32768.0f)) / 16.0f)); }
        }
    }
    if (!whole && one_in(400)) { L[J + 21436 + (rnd() & 1)] = 2; sw(J + 21428, ~0u); sw(J + 21432, ~0u); sw(J + 0x1E680, 0); }   /* no such slot */
    if (L[J + 20259] > 4) { sw(J + 21428, ~0u); sw(J + 0x1E680, 0); }
    /* more than 16 parts a batch go past the job's own arrays (then its result is what the stack held): single calls only */
    if (whole) for (uint32_t i = 0; i < 2; i++) {
        if (rh(J + 0x17250 + 10480 * i) > 16) sh(J + 0x17250 + 10480 * i, rnd() % 17);
        if (rh(J + 21680 + 36560 * i + 0xBE) > 16) sh(J + 21680 + 36560 * i + 0xBE, rnd() % 17);
    }
    /* what the game had not filled holds anything: sizes a loader could take */
    for (uint32_t v = 0; v < 4; v++) sw(J + 18720 + 384 * v + 0x16C, rw(J + 18720 + 384 * v + 0x16C) & ~15u);
    for (uint32_t v = 0; v < 4; v++) if (rh(J + 18720 + 384 * v + 0x170) > 20) sh(J + 18720 + 384 * v + 0x170, rnd() % 5);
    for (uint32_t i = 0; i < 2; i++) { const uint32_t I = J + 21680 + 36560 * i; if (rh(I + 0x40) * rh(I + 0x42) > 2000) { sh(I + 0x40, rnd() % 40); sh(I + 0x42, 1 + rnd() % 4); } }
    for (uint32_t i = 0; i < 2; i++) for (uint32_t k = 0; k < 16; k++) { const uint32_t A = J + 0x17250 + 10480 * i + 48 + 80 * k; if (rh(A + 0x28) > 60) sh(A + 0x28, rnd() % 24); }
    if (one_in(30)) for (int k = 0; k < 4; k++) sw(0x2D420 + 4 * k, one_in(2) ? oddf() : fbits((float)(rnd() % 100) - 50.0f));
}
typedef struct job { const char* name; int cap; uint32_t entry, end; int r3; } job;
int main(int ac, char** av)
{
    static const job T[] = {{"89E0", 17, 0x89E0, ~0u, 1}, {"8820", 18, 0x8820, ~0u, 0}, {"6160", 24, 0x6160, ~0u, 0}, {"object", 21, 0x9FD8, 0xA928, 0}, {"object, 89E0 off", 21, 0x9FD8, 0xA928, 0}};
    const long N = atol(av[2]); s_rng += (uint64_t)atol(av[3]) * 0xD1B54A32D192ED03ull; for (int i = 0; i < 8; i++) rnd();
    spu_context *a = rj_new(), *b = rj_new(), *z = rj_new(), *y = rj_new(); int fail = 0; const char* only = getenv("ONLY");
    int id89 = -1; for (int k = 0; k < EDGE_HOOK_MAX; k++) if (s_hook_name[k] && !strcmp(s_hook_name[k], "R10/89E0")) id89 = k;
    for (unsigned t = 0; t < sizeof T / sizeof *T; t++) {
        if (only && strcmp(only, T[t].name)) continue;
        char p[512]; snprintf(p, sizeof p, "%s/cap_%d.bin", av[1], T[t].cap);
        rj_set s = rj_open(p); rj_ret = T[t].end;
        const int whole = T[t].end != ~0u; volatile long bad = 0, n = 0, stuck = 0;
        if (t == 4) g_edge_off[id89 / 64] |= 1ull << (id89 % 64); else g_edge_off[id89 / 64] &= ~(1ull << (id89 % 64));
        const long calls = t == 4 ? N / 4 : N;
        for (volatile long i = 0; i < 4 * s.n + calls; i++) {
            s_flat = whole; rj_hide = hide;
            const long k = i < 4 * s.n ? i / 4 : (long)(rnd() % (uint32_t)s.n);
            rj_ie = i < 4 * s.n ? (int)(i & 1) : (int)(rnd() & 1);
            rj_mem = 0; s_odd = 6;
            if (i >= 4 * s.n && one_in(2)) {   /* what the GETs bring: another state */
                rj_load(y, &s, (long)(rnd() % (uint32_t)s.n)); L = y->ls; change(y->gpr[whole ? 86 : 3]._u32[0], whole);
                rj_mem = y->ls;
            }
            rj_load(z, &s, k); L = z->ls; rj_stack = z->gpr[1]._u32[0] - DEEP;
            if (i >= 4 * s.n) {
                const uint32_t J = z->gpr[whole ? 86 : 3]._u32[0];
                change(J, whole);
                if (T[t].entry == 0x8820) { for (int r = 4; r < 9; r++) if (one_in(2)) for (int w = 0; w < 4; w++) z->gpr[r]._u32[w] = 0; else if (one_in(2)) for (int w = 0; w < 4; w++) z->gpr[r]._u32[w] = 1; }
                if (T[t].entry == 0x6160) { const uint32_t v = rnd() & 1; for (int w = 0; w < 4; w++) z->gpr[4]._u32[w] = v; }
                /* the registers 0x8978 made for the slots */
                (void)J;
            }
            rj_copy(a, z); rj_copy(b, z);
            const uint32_t sp = z->gpr[1]._u32[0];
            g_edge_mode = 0; s_spoil = 0;
            rj_out_on = 1; if (setjmp(rj_out)) { stuck++; continue; }   /* the lifted code itself halts or waits for the other processors */
            rj_run(a, T[t].entry, &La); rj_out_on = 0;
            g_edge_mode = 1; s_spoil = whole ? 1 : 0; rj_run(b, T[t].entry, &Lb);
            n++;
            if (same(T[t].name, i, a, b, sp, T[t].r3)) bad++;
        }
        printf("%s: %ld calls, %ld differ (%ld more have no end);", T[t].name, n, bad, stuck);
        static const char* const wn[] = {
#define X(n) #n,
            WAYS(X)
#undef X
        };
        for (int w = 0; w < W_END; w++) if (s_way[w]) { printf(" %s %ld", wn[w], s_way[w]); s_way[w] = 0; }
        printf("\n"); fail |= bad != 0; free(s.st);
    }
    return fail;
}
