/* rj_host.h's host with a model of the SPU's channels, for functions that transfer data or lock lines.
 * Commands are not carried out but written down (kind, addresses, size, tag, and a sum of the local store they send);
 * a GET leaves the local store as the captured state has it (the buffers hold the previous batch's data) or, with rj_src
 * set, brings the bytes another captured state has there; into the stack it always brings the same made bytes. GETLLAR
 * succeeds, PUTLLC too, or with rj_fail set not every time (by its place in the log). A test can stop a run: rj_die (a transfer out of the local store, a return elsewhere) and the
 * job's own assertion (spu_halt) jump to s_halt_jb while s_halt_on is set. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <time.h>
#include <immintrin.h>
#include <setjmp.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "edge_hook.h"
int g_edge_mode = 0; uint64_t g_edge_off[EDGE_HOOK_MAX / 64]; edge_hook_stat g_edge_stat[EDGE_HOOK_MAX];
#ifndef RJ_HOOK_SLOW
int edge_hook_slow(int id, edge_native_fn fn, spu_context* ctx) { (void)id; (void)fn; (void)ctx; return 0; }
#endif
static const char* s_hook_name[EDGE_HOOK_MAX];
void edge_hook_name(int id, const char* n) { s_hook_name[id] = n; }
#include RJ_SRC
SPU_THREAD_LOCAL spu_hot_tls t_spu_hot;
int g_spu_direct = 0, g_spu_drain_split = 1, g_spu_ch_fast = 0; uint32_t g_spu_depth_max = 1000;
__attribute__((weak)) int g_spu_iojrn_ever; const struct spu_iojrn_ops* spu_iojrn_tls(void) { return 0; }
/* ---- the log ---- */
typedef struct rj_op { uint32_t kind, a, b, c, d, e; uint64_t sum; } rj_op;
typedef struct rj_log { rj_op* op; long n, cap; uint64_t ib, rd, steps; } rj_log;
static rj_log* s_log; static const uint8_t* rj_src; static int rj_int = 1; static uint32_t rj_fail;   /* of 16 */
static uint64_t rj_sum(const uint8_t* p, uint32_t n) { if (!s_log) return 0; uint64_t h = 0xCBF29CE484222325ull ^ n; while (n >= 8) { uint64_t v; memcpy(&v, p, 8); h = (h ^ v) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; p += 8; n -= 8; } while (n--) h = (h ^ *p++) * 0x100000001B3ull; return h; }
static uint8_t* rj_snap; static const uint8_t* rj_snap_ls; static long rj_snap_at;
static void rj_note(uint32_t k, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint64_t s)
{
    rj_log* const l = s_log; if (!l) return;
    if (rj_snap && l->n == rj_snap_at) memcpy(rj_snap, rj_snap_ls, SPU_LS_SIZE);
    if (l->n == l->cap) { l->cap = l->cap ? 2 * l->cap : 1024; l->op = (rj_op*)realloc(l->op, (size_t)l->cap * sizeof *l->op); }
    l->op[l->n++] = (rj_op){ k, a, b, c, d, e, s };
#ifdef RJ_AT_NOTE
    RJ_AT_NOTE(l->n);
#endif
}
static uint32_t s_pcs[32]; static unsigned s_npc;
static jmp_buf s_halt_jb; static int s_halt_on; static char s_why[200];
static void rj_die(const char* w, const spu_context* c)
{
    if (s_halt_on) { snprintf(s_why, sizeof s_why, "%s pc %05X lr %05X", w, (unsigned)c->pc, c->gpr[0]._u32[0]); longjmp(s_halt_jb, 2); }
    fprintf(stderr, "%s at pc %05X lr %05X; last transfers", w, (unsigned)c->pc, c->gpr[0]._u32[0]);
    for (unsigned i = 0; i < 12 && i < s_npc; i++) fprintf(stderr, " %05X", s_pcs[(s_npc - 1 - i) & 31]); fprintf(stderr, "\n"); exit(3);
}
static void (*s_tab[65536])(spu_context*);
static void (*rj_find(uint32_t pc))(spu_context*)
{
    static int on;
    if (!on) { on = 1; for (const spu_func_entry* e = spu_function_table; e->func; ++e) s_tab[e->addr >> 2 & 0xFFFF] = e->func; }
    return s_tab[pc >> 2 & 0xFFFF];
}
static uint32_t s_stop_ret = ~0u;
void spu_indirect_branch(spu_context* ctx)
{
    if (s_log) s_log->ib++;
    s_pcs[s_npc++ & 31] = (uint32_t)ctx->pc & SPU_LS_MASK;
    void (*f)(spu_context*) = rj_find((uint32_t)ctx->pc & SPU_LS_MASK); if (!f) rj_die("no function", ctx); f(ctx);
}
void spu_drain_call(spu_context* ctx, uint32_t ret)
{
    while (g_spu_trampoline_fn) {
        void (*f)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = 0;
        if (f == spu_indirect_branch && (((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK) == 0) return;   /* the return itself */
        f(ctx);
    }
    if ((((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK) != 0) rj_die("return elsewhere", ctx);
}
void spu_register_function(uint32_t a, void (*f)(spu_context*)) { (void)a; (void)f; }
void spu_stop(spu_context* c) { rj_die("stop", c); }
void spu_halt(spu_context* c) { if (s_halt_on) longjmp(s_halt_jb, 1); rj_die("halt", c); }
/* the bytes a GET brings: another state's, or none (what is there stays), but into the stack always some */
static uint32_t rj_dec_step, rj_decs;   /* the decrementer goes down by this a read; its reads in this run */
static uint32_t rj_sp; static int rj_stk_src;   /* 1: the stack's bytes too from the other state */
#ifndef rj_stk_put
#define rj_stk_put(p, n) ((void)0)
#endif
static uint64_t rj_mut; static uint32_t rj_muts;   /* not 0: words of what GETs bring are changed, by this seed and the GET's number in the run */
static void rj_mutate(uint8_t* p, uint32_t n)
{
    uint64_t h = (rj_mut + ++rj_muts) * 0x9E3779B97F4A7C15ull; h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 29; if (n < 4 || (h & 3)) return;
    for (int m = 1 + (int)(h >> 2 & 3); m > 0; m--) {
        h = h * 0x94D049BB133111EBull + 0x632BE5ABull; const uint32_t r = (uint32_t)(h >> 32); uint8_t* const w = p + (r % (n / 4)) * 4; uint32_t v; memcpy(&v, w, 4); v = __builtin_bswap32(v);
        const uint32_t k = (uint32_t)(h >> 8);
        switch (h >> 28 & 7) {
        case 0: v ^= 1u << (k & 31); break; case 1: v += k % 9 - 4; break; case 2: v = k % 64; break; case 3: v ^= 1u << (k & 15); break;
        case 4: v = (v & 0xFFFFu) | (k % 128) << 16; break; case 5: v = (v & 0xFFFF0000u) | k % 128; break; case 6: v = v & 0xFFFFFF00u | (k & 0xFF); break;
        default: { float g; memcpy(&g, &v, 4); g *= (float)(int)(k % 2001) / 250.f - 4.f; if (g == g) memcpy(&v, &g, 4); }
        }
        v = __builtin_bswap32(v); memcpy(w, &v, 4);
    }
}
static void rj_get(spu_context* c, uint32_t lsa, uint32_t n)
{
    lsa &= SPU_LS_MASK;
    if (!rj_stk_src && n && lsa - (rj_sp - 0x2000u) < 0x2000u && lsa + n <= SPU_LS_SIZE) { rj_stk_put(c->ls + lsa, n); for (uint32_t i = 0; i < n; i++) c->ls[lsa + i] = (uint8_t)((lsa + i) * 0x9E3779B1u >> 13); return; }
    if (rj_src && n && lsa + n <= SPU_LS_SIZE) { memcpy(c->ls + lsa, rj_src + lsa, n); rj_stk_put(c->ls + lsa, n); if (rj_mut) rj_mutate(c->ls + lsa, n); }
}
static uint32_t rj_be(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return __builtin_bswap32(w); }
static int rj_rsx; static uint32_t rj_polls;   /* rj_rsx: the RSX's read pointer moves, for jobs that wait for room in the command buffer */
static void rj_mfc(spu_context* c, uint32_t cmd)
{
    const uint32_t lsa = c->mfc_lsa & SPU_LS_MASK, n = c->mfc_size, op = cmd & 0xFF; rj_snap_ls = c->ls;
    if (op == MFC_GETLLAR_CMD) { rj_note(op, lsa, c->mfc_eah, c->mfc_eal, 0, 0, 0); c->atomic_stat = 4; return; }
    if (op == MFC_PUTLLC_CMD || op == MFC_PUTLLUC_CMD || op == MFC_PUTQLLUC_CMD) { rj_note(op, lsa, c->mfc_eah, c->mfc_eal, 0, 0, rj_sum(c->ls + lsa, 128)); c->atomic_stat = op == MFC_PUTLLC_CMD ? (rj_fail && s_log && (uint32_t)(s_log->n * 0x9E3779B1u) >> 28 < rj_fail) : 2; return; }
    const int list = op & 4, put = (op & 0x20) && !(op & 0x40), get = op & 0x40;
    uint64_t s = 0;
    if (n > SPU_LS_SIZE || lsa + n > SPU_LS_SIZE) { if (!list) rj_die("transfer out of the local store", c); }
    if (list) {
        uint32_t la = c->mfc_eal & SPU_LS_MASK, at = lsa; if (n > 0x4000u || la + n > SPU_LS_SIZE) rj_die("a list outside the local store", c); s = rj_sum(c->ls + la, n);
        for (uint32_t i = 0; i < n; i += 8) { const uint32_t z = rj_be(c->ls + la + i) & 0x7FFF, ea = rj_be(c->ls + la + i + 4); at = (at & ~15u) | (ea & 15u); if (at + z > SPU_LS_SIZE) rj_die("a list outside the local store", c); if (put) s = s * 31 + rj_sum(c->ls + at, z); else if (get) rj_get(c, at, z); at = (at + z + 15u) & ~15u; }
    } else if (put) s = rj_sum(c->ls + lsa, n);
    else if (get) rj_get(c, lsa, n);
    if (get && !list && rj_rsx && n == 4 && (c->mfc_eal & 0xFFF) == 0x530 && lsa + 4 <= SPU_LS_SIZE && rj_polls++ % 3) memset(c->ls + lsa, rj_polls % 3 == 2 ? 0 : 0x0F, 4);
    rj_note(op, lsa, c->mfc_eah, c->mfc_eal, n, c->mfc_tag, s);
}
void spu_wrch(spu_context* c, uint32_t ch, u128 v)
{
    const uint32_t x = v._u32[0];
    switch (ch) {
    case MFC_LSA: c->mfc_lsa = x; return;
    case MFC_EAH: c->mfc_eah = x; return;
    case MFC_EAL: c->mfc_eal = x; return;
    case MFC_Size: c->mfc_size = x; return;
    case MFC_TagID: c->mfc_tag = x & 31; return;
    case MFC_WrTagMask: c->mfc_tag_mask = x; return;
    case MFC_WrTagUpdate: rj_note(0x1000, c->mfc_tag_mask, x, 0, 0, 0, 0); c->mfc_tag_status = c->mfc_tag_mask; return;
    case MFC_Cmd: rj_mfc(c, x); return;
    default: rj_note(0x2000 + ch, x, 0, 0, 0, 0, 0); return;
    }
}
u128 spu_rdch(spu_context* c, uint32_t ch)
{
    if (s_log) s_log->rd++;
    switch (ch) {
    case MFC_RdTagStat: return spu_make_preferred_u32(c->mfc_tag_status);
    case MFC_RdAtomicStat: return spu_make_preferred_u32(c->atomic_stat);
    case MFC_RdTagMask: return spu_make_preferred_u32(c->mfc_tag_mask);
    case SPU_RdMachStat: return spu_make_preferred_u32(c->int_enable ? 1u : 0u);
    case SPU_RdDec: return spu_make_preferred_u32(0x12345678u - rj_dec_step * rj_decs++);
    default: fprintf(stderr, "rdch %u ", ch); rj_die("channel", c); { u128 z; memset(&z, 0, 16); return z; }
    }
}
uint32_t spu_rchcnt(spu_context* c, uint32_t ch) { (void)c; (void)ch; return 1; }
static void rj_run(spu_context* c, uint32_t entry)
{
    c->host_depth = 1; c->int_enable = rj_int; c->event_status = 0; c->event_mask = 0; c->pc = entry; g_spu_trampoline_fn = 0;
    const uint32_t ret = c->gpr[0]._u32[0]; void (*f)(spu_context*) = rj_find(entry); if (!f) rj_die("no entry", c);
    f(c); spu_drain_call(c, ret);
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
