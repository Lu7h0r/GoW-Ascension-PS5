/* One lifted SPU module on this PC for the tests of snd_*.h: the shipped source (spu_recomp.c with its hooks), run from a
 * saved state, next to the interpreter (spu_interp.c) for getting from a captured state to a function's entry.
 * DMA is not modelled: a command is taken and nothing is copied (the buffers keep what the capture had). Anything else
 * the job would wait for ends the run (siglongjmp to J, the reason in why). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <time.h>
#include <setjmp.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
int g_edge_mode = 0; uint64_t g_edge_off[EDGE_HOOK_MAX / 64]; edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
static const char* s_hook_name[EDGE_HOOK_MAX];
void edge_hook_name(int id, const char* n) { s_hook_name[id] = n; }
/* the hooks of snd_*.h (their names begin with SND/) on or off; the others stay as shipped, on */
static void snd_hooks(int on) { for (int i = 0; i < EDGE_HOOK_MAX; i++) if (s_hook_name[i] && !strncmp(s_hook_name[i], "SND/", 4)) { if (on) g_edge_off[i >> 6] &= ~(1ull << (i & 63)); else g_edge_off[i >> 6] |= 1ull << (i & 63); } }
#include RJ_SRC
SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_direct = 0, g_spu_drain_split = 0, g_spu_ch_fast = 0; uint32_t g_spu_depth_max = 1000;
__attribute__((weak)) int g_spu_iojrn_ever; const struct spu_iojrn_ops* spu_iojrn_tls(void) { return 0; }
static sigjmp_buf J; static char why[200];
static void rj_die(const char* w, const spu_context* c) { (void)c; strcat(why, " "); strcat(why, w); siglongjmp(J, 1); }
static void (*rj_find(uint32_t pc))(spu_context*)
{
    static void (*tab[65536])(spu_context*); static int on;
    if (!on) { on = 1; for (const spu_func_entry* e = spu_function_table; e->func; ++e) tab[e->addr >> 2 & 0xFFFF] = e->func; }
    return tab[pc >> 2 & 0xFFFF];
}
void spu_indirect_branch(spu_context* ctx) { void (*f)(spu_context*) = rj_find((uint32_t)ctx->pc & SPU_LS_MASK); if (!f) rj_die("no function", ctx); f(ctx); }
void spu_drain_call(spu_context* ctx, uint32_t ret)
{
    while (g_spu_trampoline_fn) { void (*f)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; if (f == spu_indirect_branch && ((((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK) == 0)) break; f(ctx); }
    if ((((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK) != 0) rj_die("return elsewhere", ctx);
}
void spu_register_function(uint32_t a, void (*f)(spu_context*)) { (void)a; (void)f; }
void spu_stop(spu_context* c) { rj_die("stop", c); }
void spu_halt(spu_context* c) { rj_die("halt", c); }
static uint32_t s_ch[64];
void spu_wrch(spu_context* c, uint32_t ch, u128 v) { if (ch < 16 || ch > 25) { sprintf(why, "wrch %u ", ch); rj_die("channel", c); } s_ch[ch] = v._u32[0]; }
u128 spu_rdch(spu_context* c, uint32_t ch)
{
    u128 z; memset(&z, 0, 16);
    if (ch == 24) { z._u32[0] = s_ch[22]; return z; }
    if (ch == 27) return z;
    if (ch == 8) { static uint32_t dec = 0x7FFFFFFF; z._u32[0] = dec -= 100; return z; }
    sprintf(why, "rdch %u ", ch); rj_die("channel", c); return z;
}
uint32_t spu_rchcnt(spu_context* c, uint32_t ch) { (void)c; return ch == 21 ? 16 : 1; }
static void rj_run(spu_context* c, uint32_t entry)
{
    c->host_depth = 1; c->int_enable = 0; c->event_status = 0; c->event_mask = 0; c->pc = entry; g_spu_trampoline_fn = 0;
    void (*f)(spu_context*) = rj_find(entry); if (!f) rj_die("no entry", c);
    const uint32_t ret0 = c->gpr[0]._u32[0]; f(c); spu_drain_call(c, ret0);
}
static spu_context* rj_new(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    memset(c, 0, sizeof *c); c->ls = c->ls_store; return c;
}
#define RJ_REC (2048u + SPU_LS_SIZE)      /* a saved state: r0-r127 as in ctx->gpr, the local store */
static uint8_t* s_st; static long s_n;
static void rj_float_mode(void) { _mm_setcsr((_mm_getcsr() & ~0x3Fu) | SPU_MXCSR_SPU_BITS); t_spu_direct.depth = ~0u; }
static void rj_open(const char* p)
{
    FILE* f = fopen(p, "rb"); if (!f) { fprintf(stderr, "no %s\n", p); exit(2); }
    fseek(f, 0, SEEK_END); s_n = ftell(f) / (long)RJ_REC; fseek(f, 0, SEEK_SET);
    s_st = (uint8_t*)malloc((size_t)s_n * RJ_REC);
    if (fread(s_st, RJ_REC, (size_t)s_n, f) != (size_t)s_n) exit(2);
    fclose(f); rj_float_mode();
}
static void rj_load(spu_context* c, long i)
{ memcpy(c->gpr, s_st + (size_t)i * RJ_REC, 2048); memcpy(c->ls, s_st + (size_t)i * RJ_REC + 2048, SPU_LS_SIZE); }
static void rj_copy(spu_context* d, const spu_context* s) { memcpy(d->gpr, s->gpr, 2048); memcpy(d->ls, s->ls, SPU_LS_SIZE); }
static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static inline uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }

/* the natives of the module under test. w: the registers of r2-r79 a native leaves as the lifted code does (the others
 * nobody reads: they may be the lifted code's or untouched); [lo, hi): a scratch line; q: registers that point at
 * quadwords of which only word 0 is read; end: a loop inside a function, up to there (w: the registers that are dead
 * there). fn 0: a caller, run whole through the hooks; fr: words 1-3 of these quadwords, off the entry's r1, are 115F8's cells. */
typedef struct { uint32_t pc; int (*fn)(spu_context*); uint64_t w[2]; uint32_t lo, hi; uint8_t q[4]; uint32_t end; int32_t fr[4]; } snd_ent;
#define R3 8ull
#define R28_32 (31ull << 28)
static const snd_ent snd_table[] = {
#ifdef SND_MIX
    { 0x19D00, sa_19D00, { R3 } }, { 0x1A080, sa_1A080, { R3 } }, { 0x19280, sa_19280, { R3 } }, { 0x1A680, sa_1A680, { R3 } }, { 0x1A500, sa_1A500, { R3 } }, { 0x1EF80, sa_1EF80, { 0 } }, { 0x1F080, sa_1F080, { 0 } },
    { 0x19780, sa_19780, { 0 } }, { 0x058C8, sa_58C8, { R3 } }, { 0x1A200, sa_1A200, { 0 }, 0x23A90, 0x23B90 }, { 0x04F30, sa_4F30, { 0 } }, { 0x050D0, sa_50D0, { 0 } }, { 0x05268, sa_5268w, { 0 } }, { 0x04A78, sa_4A78, { 0 } },
    { 0x12748, 0 }, { 0x0EE38, 0 }, { 0x09C58, 0 }, { 0x13AC0, 0 }, { 0x09F20, 0 }, { 0x10160, 0, { 0 }, 0x23A90, 0x23B90 }, { 0x12BB0, 0 },
#else
    { 0x14380, sm_14380, { R3 } }, { 0x14D80, sm_14D80, { R3 } }, { 0x1A000, sm_1A000, { 0 } }, { 0x1A100, sm_1A100, { 0 } }, { 0x14A80, sm_14A80, { 0 }, 0x1F640, 0x1F740 }, { 0x14700, sm_14700, { R3 } },
    { 0x12838, sm_quads, { ~3ull, 0x7FFFFull }, 0, 0, { 0 }, 0x128BC }, { 0x13A00, sm_13A00, { 0 }, 0, 0, { 6, 8 } }, { 0x13C80, sm_13C80, { 0 }, 0, 0, { 6, 8 } },
    { 0x14000, sm_14000, { R28_32 } }, { 0x12E00, sm_12E00, { R3 | R28_32 } }, { 0x0EE50, sm_0EE50, { 0 } },
    { 0x115F8, 0, { 0 }, 0, 0, { 0 }, 0, { -288 + 0x20, -288 + 0x40 } }, { 0x0A900, 0, { 0 }, 0x1F640, 0x1F740 }, { 0x08668, 0 },
#endif
};
#define NT ((int)(sizeof snd_table / sizeof snd_table[0]))
#include "spu_interp.c"
void spu_spurs_taskset_syscall(spu_context* c) { (void)c; }
int spu_lifted_probe(spu_context* c, uint32_t l) { (void)c; (void)l; return 0; }
spu_lifted_fn spu_lifted_lookup(const spu_context* c, uint32_t l) { (void)c; (void)l; return 0; }
void (*spu_lookup(uint32_t a, int b))(spu_context*) { (void)a; (void)b; return 0; }
uint32_t spu_fn_next_entry(int a, uint32_t b) { (void)a; (void)b; return 0; }
