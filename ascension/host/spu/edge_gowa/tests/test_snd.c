/* test_snd <cap dir> <id:entry,...> <function> <trials> <seed> [states of each capture]: a native of snd_*.h against the
 * lifted code. The states are the function's entries met by interpreting on from the captured ones (kept in a file
 * here); the first trials are these as they are, then changed ones: 1 low mantissa bits, 2 numbers of all sizes, 3 odd
 * ones (0, -0, denormals, extended range, FLT_MAX, anything). Compared: every register (r2-r79 only where it is read
 * or the native wrote it) and the whole local store. A native that declines must have left what the lifted code
 * needs: it is run on. Every state is also run through the hook in the lifted function. */
#include "snd_host.h"
#include <signal.h>
#include <sys/time.h>
static uint32_t odd(void) { switch (rnd() % 6) { case 0: return 0; case 1: return 0x80000000u; case 2: return rnd() & 0x807FFFFFu; case 3: return 0x7F800000u | (rnd() & 0x807FFFFFu); case 4: return 0x7F7FFFFFu | (rnd() & 0x80000000u); default: return rnd(); } }
static volatile long s_cur; static long s_last = -1;
static void on_alarm(int x) { (void)x; if (s_cur == s_last) { s_last = -1; strcpy(why, "time"); siglongjmp(J, 1); } s_last = s_cur; }
#define MAXS 240
static uint8_t* S; static int nS;
static void ref_run(spu_context* c, uint32_t fn, uint32_t end)      /* a loop inside a function: interpreted up to its end */
{
    if (!end) { rj_run(c, fn); return; }
    c->pc = fn; for (long n = 0; n < 3000000; n++) { if ((c->pc & 0x3FFFC) == end) return; if (spu_step(c)) break; }
    strcpy(why, "end"); siglongjmp(J, 1);
}
static void states(const char* dir, char* ids, uint32_t fn, int per, spu_context* s)
{
    char cf[300]; sprintf(cf, "st_%s_%05X.bin", STN, fn); FILE* f = fopen(cf, "rb");
    S = (uint8_t*)malloc((size_t)MAXS * RJ_REC); rj_float_mode();
    if (fn == 0x1A500) fn = 0x1A680;      /* none of the captures comes by: another with the same arguments */
    if (f) { nS = (int)fread(S, RJ_REC, MAXS, f); fclose(f); return; }
    for (char* p = strtok(ids, ","); p; p = strtok(0, ",")) {
        char path[300]; uint32_t e; int id; if (sscanf(p, "%d:%x", &id, &e) != 2) continue; snprintf(path, sizeof path, "%s/cap_%d.bin", dir, id); rj_open(path);
        for (long r = 0; r < s_n && nS < MAXS; r++) {
            rj_load(s, r); s->pc = e; int got = 0, skip = 0; if (sigsetjmp(J, 1)) continue; why[0] = 0;
            for (long n = 0; n < 400000 && got < per && nS < MAXS; n++) {
                if ((s->pc & 0x3FFFC) == fn && skip-- <= 0) { memcpy(S + (size_t)nS * RJ_REC, s->gpr, 2048); memcpy(S + (size_t)nS * RJ_REC + 2048, s->ls, SPU_LS_SIZE); nS++; got++; skip = (int)(rnd() % 7); }
                if (spu_step(s)) break;
            }
        }
        free(s_st);
    }
    f = fopen(cf, "wb"); if (f) { fwrite(S, RJ_REC, (size_t)nS, f); fclose(f); }
}
/* b against a; s: before the call */
static int differs(const snd_ent* t, const spu_context* s, const spu_context* a, spu_context* b, uint64_t* dr)
{
    int d = 0;
    if (t->hi) memcpy(b->ls + t->lo, a->ls + t->lo, t->hi - t->lo);
    for (int j = 0; j < 4; j++) {
        if (t->q[j]) { const uint32_t x = s->gpr[t->q[j]]._u32[0] & 0x3FFF0; memcpy(b->ls + x + 4, a->ls + x + 4, 12); }
        if (t->fr[j]) { const uint32_t x = (s->gpr[1]._u32[0] + (uint32_t)t->fr[j]) & 0x3FFF0; memcpy(b->ls + x + 4, a->ls + x + 4, 12); }
    }
    for (int g = 0; g < 128; g++) if (memcmp(&a->gpr[g], &b->gpr[g], 16)) {
        const int in = t->w[g >> 6] >> (g & 63) & 1, dead = t->end ? in : g >= 2 && g < 80 && !in;
        if (dead && (!t->fn || !memcmp(&s->gpr[g], &b->gpr[g], 16))) continue;
        d = 1; dr[g >> 6] |= 1ull << (g & 63);
    }
    return d | (memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0);
}
int main(int argc, char** argv)
{
    if (argc < 6) return 2;
    const uint32_t fn = (uint32_t)strtoul(argv[3], 0, 16); const long trials = atol(argv[4]); const snd_ent* t = 0;
    for (int i = 0; i < NT; i++) if (snd_table[i].pc == fn) t = &snd_table[i];
    if (!t) { printf("no %05X\n", fn); return 2; }
    spu_context *a = rj_new(), *b = rj_new(), *s = rj_new(), *h = rj_new();
    states(argv[1], argv[2], fn, argc > 6 ? atoi(argv[6]) : 3, s);
    if (!nS) { printf("%05X: the captures do not come by\n", fn); return 0; }
    s_rng = 0x9E3779B97F4A7C15ull + (uint64_t)atoi(argv[5]) * 0xD1B54A32D192ED03ull; rj_float_mode(); s_st = S; s_n = nS;
    long bad = 0, hbad = 0, served[4] = { 0 }, kinds[4] = { 0 }, died = 0; uint64_t dr[2] = { 0, 0 };
    signal(SIGALRM, on_alarm); struct itimerval iv = { { 0, 60000 }, { 0, 60000 } }; setitimer(ITIMER_REAL, &iv, 0);
    for (long n = 0; n < trials; n++) {
        s_cur = n; const int kind = n < s_n ? 0 : (int)(rnd() % 4); rj_load(s, n < s_n ? n : (long)(rnd() % (uint32_t)s_n));
        if ((kind && fn == 0x14700) || fn == 0x1A500) s->gpr[3]._u32[0] += 4 * (rnd() & 3);      /* their source may start on any word */
        if (kind) {      /* words near the addresses in its registers */
            for (int k = (int)(rnd() % (kind == 3 ? 6 : 60)); k; k--) {
                const uint32_t g = 3 + rnd() % 14; uint32_t ad = s->gpr[g]._u32[rnd() % 8 ? 0 : rnd() % 4]; if (ad < 0x1000 || ad > 0x3FFFF) continue;
                ad = (ad + (rnd() % 0x240) * 4 - (rnd() % 8 ? 0 : 0x100)) & 0x3FFFC; if (ad >= 0x4000 && ad < CODEEND) continue;
                uint32_t x; memcpy(&x, s->ls + ad, 4); x = __builtin_bswap32(x);
                if (kind == 1) x ^= rnd() & 0x007FFFFF; else if (kind == 2) x = (rnd() & 0x807FFFFF) | (0x60 + rnd() % 0x30) << 23; else x = odd();
                x = __builtin_bswap32(x); memcpy(s->ls + ad, &x, 4);
            }
            if (kind == 3 && rnd() % 4 == 0) { uint32_t* q = &s->gpr[3 + rnd() % 8]._u32[rnd() % 4]; if ((*q >> 23 & 255) > 0x40 && (*q >> 23 & 255) < 0xFE) *q = odd(); }
        }
        rj_copy(a, s); why[0] = 0;
        _mm_setcsr(0x1F80u | SPU_MXCSR_SPU_BITS | (rnd() & 1 ? 0x3Fu : 0));      /* the sticky bits as other work left them; a trial the alarm ended leaves the mode off */
        if (sigsetjmp(J, 1)) { died++; continue; }
        g_edge_mode = kind ? 0 : 1; snd_hooks(0); ref_run(a, fn, t->end);      /* the captured ones: as shipped before (its natives on) */
        kinds[kind]++; int d = 0;
        if (t->fn) {
            rj_copy(b, s); b->host_depth = 1; b->int_enable = 0;
            const int r = t->fn(b);
            if (r) { served[kind]++; d = differs(t, s, a, b, dr); }
            else { d = memcmp(s->gpr, b->gpr, 2048) != 0; g_edge_mode = 0; ref_run(b, fn, t->end); d |= memcmp(a->gpr, b->gpr, 2048) || memcmp(a->ls, b->ls, SPU_LS_SIZE); }
        }
        if (d && ++bad <= 4) { fprintf(stderr, "%05X trial %ld kind %d: local store", fn, n, kind); int m = 0; for (uint32_t x = 0; x < SPU_LS_SIZE && m < 12; x += 4) if (memcmp(a->ls + x, b->ls + x, 4)) { fprintf(stderr, " %05X", x); m++; } fprintf(stderr, "\n"); }
        if (!t->end) {
            rj_copy(h, s); g_edge_mode = 1; snd_hooks(1); rj_run(h, fn); uint64_t q[2] = { 0, 0 }; snd_ent u = *t; u.fn = 0;
            d = differs(&u, s, a, h, q); if (d && ++hbad <= 4) { fprintf(stderr, "%05X trial %ld kind %d, by the hook: registers %016lX%016lX, local store", fn, n, kind, q[1], q[0]); int m = 0; for (uint32_t x = 0; x < SPU_LS_SIZE && m < 12; x += 4) if (memcmp(a->ls + x, h->ls + x, 4)) { fprintf(stderr, " %05X", x); m++; } fprintf(stderr, "\n"); }
        }
    }
    memset(&iv, 0, sizeof iv); setitimer(ITIMER_REAL, &iv, 0);
    /* the time of a call, warm, on the states as they are: as shipped before, and with the new natives (by the hook) */
    rj_float_mode(); double tot[2] = { 0, 0 }; int nt = 0; static uint32_t ln[4096]; g_edge_mode = 1;
    if (!t->end) for (int i = 0; i < s_n; i++) {
        rj_load(s, i); rj_copy(a, s); if (sigsetjmp(J, 1)) continue; snd_hooks(0); rj_run(a, fn);
        int n = 0; for (uint32_t x = 0; x < SPU_LS_SIZE; x += 64) if (memcmp(a->ls + x, s->ls + x, 64) && n < 4096) ln[n++] = x;
        for (int w = 0; w < 2; w++) {
            double best = 1e30; snd_hooks(w);
            for (int pass = 0; pass < 10; pass++) { memcpy(a->gpr, s->gpr, 2048); for (int k = 0; k < n; k++) memcpy(a->ls + ln[k], s->ls + ln[k], 64); const double t0 = now_ns(); rj_run(a, fn); const double e = now_ns() - t0; if (e < best) best = e; }
            tot[w] += best;
        }
        nt++;
    }
    printf("%05X: %d states, trials %ld (as captured %ld, bits %ld, sizes %ld, odd %ld), served %ld %ld %ld %ld; wrong %ld, by the hook %ld (registers %016lX%016lX), stopped %ld", fn, nS, trials, kinds[0], kinds[1], kinds[2], kinds[3], served[0], served[1], served[2], served[3], bad, hbad, dr[1], dr[0], died);
    if (nt) printf("; %.0f -> %.0f ns a call, %.2fx", tot[0] / nt, tot[1] / nt, tot[0] / tot[1]);
    printf("\n");
    return bad || hbad;
}
