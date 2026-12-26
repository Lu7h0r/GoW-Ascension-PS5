/* A small host for one lifted SPU module on this PC: runs a function of it from a saved state until it returns.
 * The module is the shipped source (spu_recomp.c with its hooks): g_edge_mode 0 runs the lifted code, 1 the natives.
 * Channel commands are not modelled: a function that uses one stops the test. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <time.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
int g_edge_mode = 0; uint64_t g_edge_off[EDGE_HOOK_MAX / 64]; edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
static const char* s_hook_name[EDGE_HOOK_MAX];
void edge_hook_name(int id, const char* n) { s_hook_name[id] = n; }
#include RJ_SRC
SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_direct = 0, g_spu_drain_split = 0, g_spu_ch_fast = 0; uint32_t g_spu_depth_max = 1000;
__attribute__((weak)) int g_spu_iojrn_ever; const struct spu_iojrn_ops* spu_iojrn_tls(void) { return 0; }
static void rj_die(const char* w, const spu_context* c) { fprintf(stderr, "%s at pc %05X lr %05X\n", w, (unsigned)c->pc, c->gpr[0]._u32[0]); exit(3); }
static void (*rj_find(uint32_t pc))(spu_context*)
{
    static void (*tab[65536])(spu_context*); static int on;
    if (!on) { on = 1; for (const spu_func_entry* e = spu_function_table; e->func; ++e) tab[e->addr >> 2 & 0xFFFF] = e->func; }
    return tab[pc >> 2 & 0xFFFF];
}
void spu_indirect_branch(spu_context* ctx) { void (*f)(spu_context*) = rj_find((uint32_t)ctx->pc & SPU_LS_MASK); if (!f) rj_die("no function", ctx); f(ctx); }
void spu_drain_call(spu_context* ctx, uint32_t ret)
{
    while (g_spu_trampoline_fn) { void (*f)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; f(ctx); }
    if ((((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK) != 0) rj_die("return elsewhere", ctx);
}
void spu_register_function(uint32_t a, void (*f)(spu_context*)) { (void)a; (void)f; }
void spu_stop(spu_context* c) { rj_die("stop", c); }
void spu_halt(spu_context* c) { rj_die("halt", c); }
void spu_wrch(spu_context* c, uint32_t ch, u128 v) { (void)v; fprintf(stderr, "wrch %u ", ch); rj_die("channel", c); }
u128 spu_rdch(spu_context* c, uint32_t ch) { fprintf(stderr, "rdch %u ", ch); rj_die("channel", c); u128 z; memset(&z, 0, 16); return z; }
uint32_t spu_rchcnt(spu_context* c, uint32_t ch) { (void)ch; rj_die("rchcnt", c); return 0; }
static void rj_run(spu_context* c, uint32_t entry)
{
    c->host_depth = 1; c->int_enable = 0; c->event_status = 0; c->event_mask = 0; c->pc = entry; g_spu_trampoline_fn = 0;
    void (*f)(spu_context*) = rj_find(entry); if (!f) rj_die("no entry", c);
    f(c); spu_drain_call(c, c->gpr[0]._u32[0]);
}
static spu_context* rj_new(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    memset(c, 0, sizeof *c); c->ls = c->ls_store; return c;
}
#define RJ_REC (2048u + SPU_LS_SIZE)
static uint8_t* s_st; static long s_n;
static void rj_open(const char* p)
{
    FILE* f = fopen(p, "rb"); if (!f) { fprintf(stderr, "no %s\n", p); exit(2); }
    fseek(f, 0, SEEK_END); s_n = ftell(f) / (long)RJ_REC; fseek(f, 0, SEEK_SET);
    s_st = (uint8_t*)malloc((size_t)s_n * RJ_REC);
    if (fread(s_st, RJ_REC, (size_t)s_n, f) != (size_t)s_n) exit(2);
    fclose(f); _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS); t_spu_direct.depth = ~0u;
}
static void rj_load(spu_context* c, long i)
{ memcpy(c->gpr, s_st + (size_t)i * RJ_REC, 2048); memcpy(c->ls, s_st + (size_t)i * RJ_REC + 2048, SPU_LS_SIZE); }
static void rj_copy(spu_context* d, const spu_context* s) { memcpy(d->gpr, s->gpr, 2048); memcpy(d->ls, s->ls, SPU_LS_SIZE); }
static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static inline uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }
