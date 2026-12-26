/* rj_host.h's little host with an MFC model, for RenJob10 (jobmod_bf8bf67dc387_e6978): its functions wait for tags and start
 * transfers, which rj_host.h does not model. Here a GET moves nothing (what it would bring is what the saved
 * state holds there, an earlier record's) or, with rj_mem set, brings what another state (rj_mem) holds at the same
 * place, so that both runs must read before and after it alike; every command is noted (its parameters, the interrupt enable, and a hash of the
 * local store a list or a PUT reads), and every tag is complete at once, as in the title's MFC (spu_dma.h). Two runs of a
 * function are the same when their notes, registers and local stores are. Direct transfers (SPU_DIRECT=1, the shipped
 * setting) are on, as spu_drain.c does them. */
#ifndef RJ10_HOST_H
#define RJ10_HOST_H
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
static const char* s_hook_name[EDGE_HOOK_MAX];
void edge_hook_name(int id, const char* n) { s_hook_name[id] = n; }
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
#include RJ_SRC
SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_direct = 1, g_spu_drain_split = 1, g_spu_ch_fast = 1; uint32_t g_spu_depth_max = 1000;
__attribute__((weak)) int g_spu_iojrn_ever; const struct spu_iojrn_ops* spu_iojrn_tls(void) { return 0; }
static jmp_buf rj_out; static int rj_out_on;
static void rj_die(const char* w, const spu_context* c) { if (rj_out_on) { rj_out_on = 0; longjmp(rj_out, 1); } fprintf(stderr, "%s at pc %05X lr %05X, natives %s\n", w, (unsigned)c->pc, c->gpr[0]._u32[0], g_edge_mode ? "on" : "off"); exit(3); }
static void (*rj_tab[65536])(spu_context*);
static void (*rj_find(uint32_t pc))(spu_context*)
{
    static int on;
    if (!on) { on = 1; for (const spu_func_entry* e = spu_function_table; e->func; ++e) rj_tab[e->addr >> 2 & 0xFFFF] = e->func; }
    return rj_tab[pc >> 2 & 0xFFFF];
}
static int (*rj_outside)(spu_context*);   /* a branch out of the module (the job manager's services): 1 = answered */
static uint64_t rj_n_ib, rj_n_step, rj_n_drain;
void spu_indirect_branch(spu_context* ctx)
{
    rj_n_ib++;
    void (*f)(spu_context*) = rj_find((uint32_t)ctx->pc & SPU_LS_MASK);
    if (!f) { if (rj_outside && rj_outside(ctx)) return; rj_die("no function", ctx); }
    __attribute__((musttail)) return f(ctx);
}
void spu_drain_call(spu_context* ctx, uint32_t ret)
{
    const spu_direct_state old = t_spu_direct;
    rj_n_drain++;
    t_spu_direct.depth = ctx->host_depth; t_spu_direct.ret = ret & SPU_LS_MASK;
    while (g_spu_trampoline_fn) { void (*f)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; rj_n_step++; f(ctx); }
    t_spu_direct = old;
    if ((((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK) != 0) rj_die("return elsewhere", ctx);
}
void spu_register_function(uint32_t a, void (*f)(spu_context*)) { (void)a; (void)f; }
void spu_stop(spu_context* c) { rj_die("stop", c); }
void spu_halt(spu_context* c) { rj_die("halt", c); }
typedef struct rj_note { uint32_t what, lsa, eah, eal, size, tag, ie; uint64_t hash; } rj_note;
#define RJ_NOTES 4096
typedef struct rj_log { uint32_t n; rj_note e[RJ_NOTES]; } rj_log;
static rj_log* rj_cur; static int rj_hash = 1;
static uint64_t rj_h(const uint8_t* p, uint32_t n) { uint64_t h = 1469598103934665603ull; while (n >= 8) { uint64_t v; memcpy(&v, p, 8); h = (h ^ v) * 1099511628211ull; h ^= h >> 29; p += 8; n -= 8; } while (n--) h = (h ^ *p++) * 1099511628211ull; return h; }
static void (*rj_hide)(uint8_t* p, uint32_t n);   /* takes out of a copy of a PUT's bytes what nobody wrote */
static void rj_put(spu_context* c, uint32_t what, uint32_t v)
{
    rj_log* const l = rj_cur; if (!l) return;
    if (l->n >= RJ_NOTES) rj_die("too many notes", c);
    rj_note* const e = &l->e[l->n++]; memset(e, 0, sizeof *e);
    e->what = what << 16 | (v & 0xFFFF); e->ie = c->int_enable;
    if (what == MFC_Cmd) {
        e->lsa = c->mfc_lsa; e->eah = c->mfc_eah; e->eal = c->mfc_eal; e->size = c->mfc_size; e->tag = c->mfc_tag;
        if (rj_hash && !(v & 0x80)) {
            const uint32_t at = v & 4 ? c->mfc_eal : c->mfc_lsa, n = c->mfc_size & 0xFFFF;   /* a list's own words, or a PUT's bytes */
            if (((v & 4) || (v & 0x20)) && (at & SPU_LS_MASK) + n <= SPU_LS_SIZE) {
                static uint8_t t[65536] __attribute__((aligned(16)));
                memcpy(t, c->ls + (at & SPU_LS_MASK), n);
                if (rj_hide && !(v & 4)) rj_hide(t, n);
                e->hash = rj_h(t, n);
            }
        }
    } else if (what == MFC_WrTagUpdate) e->tag = c->mfc_tag_mask;
}
static const uint8_t* rj_mem; static uint32_t rj_stack = SPU_LS_SIZE;   /* from rj_stack on: bytes made of the address */
static void rj_bring(spu_context* c, uint32_t lsa, uint32_t ea, uint32_t n)
{
    for (uint32_t k = 0; k < n; k++) { const uint32_t a = (lsa + k) & SPU_LS_MASK; c->ls[a] = a >= rj_stack ? (uint8_t)((ea + k) * 167u >> 3 & 0x70u) : rj_mem[a]; }
}
static void rj_move(spu_context* c, uint32_t cmd)
{
    if (!rj_mem || !(cmd & 0x40) || (cmd & 0x80)) return;
    if (!(cmd & 4)) { rj_bring(c, c->mfc_lsa, c->mfc_eal, c->mfc_size & 0x7FFF); return; }
    uint32_t at = c->mfc_lsa;
    for (uint32_t k = 0; k + 8 <= (c->mfc_size & 0x7FFF); k += 8) {
        uint32_t e[2]; memcpy(e, c->ls + ((c->mfc_eal + k) & (SPU_LS_MASK & ~7u)), 8);
        const uint32_t n = __builtin_bswap32(e[0]) & 0x7FFF; rj_bring(c, at, __builtin_bswap32(e[1]), n); at += (n + 15) & ~15u;
    }
}
static uint64_t rj_n_ch;
void spu_wrch(spu_context* c, uint32_t ch, u128 v)
{
    const uint32_t x = v._u32[0]; rj_n_ch++;
    switch (ch) {
    case MFC_LSA: c->mfc_lsa = x; return;
    case MFC_EAH: c->mfc_eah = x; return;
    case MFC_EAL: c->mfc_eal = x; return;
    case MFC_Size: c->mfc_size = x; return;
    case MFC_TagID: c->mfc_tag = x & 0x1F; return;
    case MFC_WrTagMask: c->mfc_tag_mask = x; return;
    case MFC_WrTagUpdate: rj_put(c, ch, x); c->mfc_tag_status = c->mfc_tag_mask; return;
    case MFC_Cmd:   /* the atomic commands' answers: GETLLAR done, PUTLLC took, PUTLLUC done */
        rj_put(c, ch, x); rj_move(c, x);
        if (x == 0xD0) c->atomic_stat = 4; else if (x == 0xB4) c->atomic_stat = 0; else if (x == 0xB0) c->atomic_stat = 2;
        return;
    default: fprintf(stderr, "wrch %u ", ch); rj_die("channel", c);
    }
}
u128 spu_rdch(spu_context* c, uint32_t ch)
{
    u128 z; memset(&z, 0, 16); rj_n_ch++;
    switch (ch) {
    case SPU_RdMachStat: z._u32[0] = c->int_enable & 1u; return z;
    case MFC_RdTagStat: z._u32[0] = c->mfc_tag_status; return z;
    default: fprintf(stderr, "rdch %u ", ch); rj_die("channel", c);
    }
    return z;
}
uint32_t spu_rchcnt(spu_context* c, uint32_t ch) { (void)ch; rj_die("rchcnt", c); return 0; }
static int rj_ie = 1; static uint32_t rj_ret = ~0u;   /* where the run ends, ~0: at the caller's r0 */
static void rj_run(spu_context* c, uint32_t entry, rj_log* l)
{
    c->host_depth = 1; c->int_enable = (uint32_t)rj_ie; c->event_status = 0; c->event_mask = 0; c->pc = entry; g_spu_trampoline_fn = 0;
    c->mfc_lsa = c->mfc_eah = c->mfc_eal = c->mfc_size = c->mfc_tag = c->mfc_tag_mask = c->mfc_tag_status = 0; t_spu_direct.depth = ~0u;
    rj_cur = l; if (l) l->n = 0;
    void (*f)(spu_context*) = rj_find(entry); if (!f) rj_die("no entry", c);
    g_spu_trampoline_fn = f; spu_drain_call(c, rj_ret != ~0u ? rj_ret : c->gpr[0]._u32[0]);
}
static spu_context* rj_new(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    memset(c, 0, sizeof *c); c->ls = c->ls_store; return c;
}
#define RJ_REC (2048u + SPU_LS_SIZE)
typedef struct rj_set { uint8_t* st; long n; } rj_set;
static rj_set rj_open(const char* p)
{
    rj_set s; FILE* f = fopen(p, "rb"); if (!f) { fprintf(stderr, "no %s\n", p); exit(2); }
    fseek(f, 0, SEEK_END); s.n = ftell(f) / (long)RJ_REC; fseek(f, 0, SEEK_SET);
    s.st = (uint8_t*)malloc((size_t)s.n * RJ_REC);
    if (fread(s.st, RJ_REC, (size_t)s.n, f) != (size_t)s.n) exit(2);
    fclose(f); _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS); return s;
}
static void rj_load(spu_context* c, const rj_set* s, long i)
{ memcpy(c->gpr, s->st + (size_t)i * RJ_REC, 2048); memcpy(c->ls, s->st + (size_t)i * RJ_REC + 2048, SPU_LS_SIZE); }
static void rj_copy(spu_context* d, const spu_context* s) { memcpy(d->gpr, s->gpr, 2048); memcpy(d->ls, s->ls, SPU_LS_SIZE); }
static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static inline uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }
#endif
