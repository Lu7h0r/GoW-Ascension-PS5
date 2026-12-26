/* A host for one lifted SPU module on this PC with a stand-in for the MFC (rj_host.h has none): whole functions of a
 * job run from a saved state, transfers and all.
 *   GET, GETL: the bytes come from a donor's local store at the same addresses (a state saved later in such a job has
 *   there what an earlier transfer brought), or from the state itself where the donor says so; PUT, PUTL and the lock-line commands go into a log. Commands end at once.
 * g_edge_mode 0 runs the lifted code, 1 the natives. rp_run ends at the function's return, or at the RP_MAX-th
 * channel command, a stop or a halt: then the two runs are compared where they stopped. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <setjmp.h>
#include <time.h>
#include <signal.h>
#include <sys/time.h>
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
int g_spu_direct = 1, g_spu_drain_split = 1, g_spu_ch_fast = 1; uint32_t g_spu_depth_max = 1000;
int g_spu_iojrn_ever; const struct spu_iojrn_ops* spu_iojrn_tls(void) { return 0; }
static jmp_buf s_out; static const char* s_why; static long s_cmds, s_puts, s_gets, s_getb; static uint64_t s_log;
static const uint8_t* s_donor;
#ifndef RP_MAX
#define RP_MAX 200000
#endif
static void rp_out(const char* w) { s_why = w; longjmp(s_out, 1); }
static void (*rj_find(uint32_t pc))(spu_context*)
{
    static void (*tab[65536])(spu_context*); static int on;
    if (!on) { on = 1; for (const spu_func_entry* e = spu_function_table; e->func; ++e) tab[e->addr >> 2 & 0xFFFF] = e->func; }
    return tab[pc >> 2 & 0xFFFF];
}
#ifndef RP_IB
#define RP_IB(ctx) ((void)0)
#endif
void spu_indirect_branch(spu_context* ctx) { RP_IB(ctx); void (*f)(spu_context*) = rj_find((uint32_t)ctx->pc & SPU_LS_MASK); if (!f) rp_out("no function"); f(ctx); }
void spu_drain_call(spu_context* ctx, uint32_t ret)
{
    const spu_direct_state was = t_spu_direct; t_spu_direct.depth = ctx->host_depth; t_spu_direct.ret = ret & SPU_LS_MASK;
#ifdef RP_RESUME
    if (!g_spu_trampoline_fn && (((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK)) g_spu_trampoline_fn = spu_indirect_branch;
#endif
    while (g_spu_trampoline_fn) {
#ifdef RP_RESUME   /* as the runtime's loop: a computed branch to the return address ends it, a return to elsewhere goes on there */
        if (g_spu_trampoline_fn == spu_indirect_branch && (((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK) == 0) { g_spu_trampoline_fn = 0; break; }
#endif
        void (*f)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; f(ctx);
#ifdef RP_RESUME
        if (!g_spu_trampoline_fn && (((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK)) g_spu_trampoline_fn = spu_indirect_branch;
#endif
    }
    t_spu_direct = was;
    if ((((uint32_t)ctx->pc ^ ret) & SPU_LS_MASK) != 0) rp_out("return elsewhere");
}
void spu_register_function(uint32_t a, void (*f)(spu_context*)) { (void)a; (void)f; }
void spu_stop(spu_context* c) { (void)c; rp_out("stop"); }
void spu_halt(spu_context* c) { (void)c; rp_out("halt"); }
static void rp_mix(uint64_t v) { s_log = (s_log ^ v) * 0x100000001B3ull; s_log ^= s_log >> 29; }
static void rp_mixn(const uint8_t* p, uint32_t n) { for (uint32_t i = 0; i < n; i++) s_log = (s_log ^ p[i]) * 0x100000001B3ull; rp_mix(n); }
static int s_check = 1;       /* 0: no log of the data (timing) */
/* what a GET brings, where the test knows better than the donor: 1 when it has put it there */
static int (*s_bring)(spu_context* c, uint32_t lsa, uint32_t n, uint32_t ea);
static void rp_move(spu_context* c, uint32_t lsa, uint32_t n, int get, uint32_t ea)
{
    lsa &= SPU_LS_MASK; if (n > SPU_LS_SIZE - lsa) n = SPU_LS_SIZE - lsa;
    if (get) { s_gets++; s_getb += n; if (s_bring && s_bring(c, lsa, n, ea)) return; if (s_donor) memcpy(c->ls + lsa, s_donor + lsa, n); }
    else { s_puts++; if (s_check) rp_mixn(c->ls + lsa, n); }
}
static int s_trace, s_int;
static void rp_cmd(spu_context* c, uint32_t cmd)
{
    if (s_trace) printf("   cmd %02X lsa %05X size %X ea %08X tag %d r0 %05X r2 %05X\n", cmd, c->mfc_lsa, c->mfc_size, c->mfc_eal, c->mfc_tag, c->gpr[0]._u32[0], c->gpr[2]._u32[0]);
    if (++s_cmds > RP_MAX) rp_out("commands");
    rp_mix(cmd); rp_mix((uint64_t)c->mfc_lsa << 32 | c->mfc_size); rp_mix((uint64_t)c->mfc_eal << 32 | c->mfc_tag); rp_mix(c->pc && 0);
    switch (cmd) {
    case 0x40: case 0x41: case 0x42: rp_move(c, c->mfc_lsa, c->mfc_size, 1, c->mfc_eal); break;
    case 0x20: case 0x21: case 0x22: rp_move(c, c->mfc_lsa, c->mfc_size, 0, c->mfc_eal); break;
    case 0x44: case 0x45: case 0x46: case 0x24: case 0x25: case 0x26: {
        uint32_t lsa = c->mfc_lsa & ~15u; const uint32_t la = c->mfc_eal & SPU_LS_MASK & ~7u;
        if (c->mfc_size > SPU_LS_SIZE - la) rp_out("a list outside the local store");
        rp_mixn(c->ls + la, c->mfc_size);
        for (uint32_t i = 0; i + 8 <= c->mfc_size && la + i + 8 <= SPU_LS_SIZE; i += 8) {
            const uint32_t sz = ((uint32_t)c->ls[la + i + 2] << 8 | c->ls[la + i + 3]) & 0x7FFF, ea = __builtin_bswap32(*(uint32_t*)(c->ls + la + i + 4));
            rp_move(c, lsa + (sz < 16 ? ea & 15 : 0), sz, (cmd & 0x40) != 0, ea); lsa = (lsa + sz + 15) & ~15u;
        } } break;
    case 0xD0: { if (s_donor) memcpy(c->ls + (c->mfc_lsa & (SPU_LS_MASK & ~127u)), s_donor + (c->mfc_lsa & (SPU_LS_MASK & ~127u)), 128); c->atomic_stat = 4; } break;
    case 0xB4: rp_mixn(c->ls + (c->mfc_lsa & (SPU_LS_MASK & ~127u)), 128); c->atomic_stat = 0; break;
    case 0xB0: rp_mixn(c->ls + (c->mfc_lsa & (SPU_LS_MASK & ~127u)), 128); c->atomic_stat = 2; break;
    default: break;
    }
}
void spu_wrch(spu_context* c, uint32_t ch, u128 v)
{
    const uint32_t f = v._u32[0];
    switch (ch) {
    case MFC_LSA: c->mfc_lsa = f; break; case MFC_EAH: c->mfc_eah = f; break; case MFC_EAL: c->mfc_eal = f; break;
    case MFC_Size: c->mfc_size = f; break; case MFC_TagID: c->mfc_tag = f & 31; break; case MFC_WrTagMask: c->mfc_tag_mask = f; break;
    case MFC_WrTagUpdate: c->mfc_tag_status = c->mfc_tag_mask; rp_mix(0x1000 + f); rp_mix(c->mfc_tag_mask); break;
    case MFC_Cmd: rp_cmd(c, f); break;
    default: rp_mix((uint64_t)ch << 32 | f); if (++s_cmds > RP_MAX) rp_out("commands"); break;
    }
}
u128 spu_rdch(spu_context* c, uint32_t ch)
{
    uint32_t r = 0; if (ch != SPU_RdMachStat && ++s_cmds > RP_MAX) rp_out("commands");   /* reading its own state is no event */
    switch (ch) { case MFC_RdTagStat: r = c->mfc_tag_status; break; case MFC_RdAtomicStat: r = c->atomic_stat; break;
    case SPU_RdMachStat: r = c->int_enable != 0; break; default: rp_mix(ch); break; }
    u128 z; memset(&z, 0, 16); z._u32[0] = r; return z;
}
uint32_t spu_rchcnt(spu_context* c, uint32_t ch) { (void)c; (void)ch; if (++s_cmds > RP_MAX) rp_out("commands"); return 1; }
static uint32_t s_stop, s_stops[4];   /* the piece ends here (or at one of these) */
static int rp_at_stop(uint32_t pc) { pc &= SPU_LS_MASK; return pc == s_stop || (s_stops[0] && (pc == s_stops[0] || pc == s_stops[1] || pc == s_stops[2] || pc == s_stops[3])); }
static int s_guard;            /* 1: a run of more than 100 ms ends as "endless" (a changed constant can do that) */
static void rp_late(int n) { (void)n; rp_out("endless"); }
static void rp_timer(int ms)
{
    static int on; if (!on) { struct sigaction a; memset(&a, 0, sizeof a); a.sa_handler = rp_late; a.sa_flags = SA_NODEFER; sigaction(SIGALRM, &a, 0); on = 1; }
    struct itimerval v; memset(&v, 0, sizeof v); v.it_value.tv_usec = ms * 1000; setitimer(ITIMER_REAL, &v, 0);
}
static const char* rp_run(spu_context* c, uint32_t entry, uint32_t end)
{   /* end: the pc the function returns to, or 0: r0's */
    c->host_depth = 1; c->int_enable = s_int; c->event_status = 0; c->event_mask = 0; c->pc = entry; c->steps = 0; c->mfc_tag_status = 0; c->atomic_stat = 0;
    c->mfc_lsa = c->mfc_eah = c->mfc_eal = c->mfc_size = c->mfc_tag = c->mfc_tag_mask = 0; c->hot = &t_spu_hot;
    s_cmds = s_puts = s_gets = s_getb = 0; s_log = 1; s_why = "returned"; g_spu_trampoline_fn = rj_find(entry); t_spu_direct.depth = ~0u;
    _mm_setcsr(0x1F80 | SPU_MXCSR_SPU_BITS);   /* a signal handler left by longjmp leaves the host's mode */
    if (s_guard) rp_timer(100);
    if (!setjmp(s_out)) {
        if (!s_stop) spu_drain_call(c, end ? end : c->gpr[0]._u32[0]);
        else {   /* piece by piece, to a piece's address: only the calls inside it run on */
            while (g_spu_trampoline_fn && !rp_at_stop(c->pc)) { void (*f)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; f(c); }
            g_spu_trampoline_fn = 0; if (!rp_at_stop(c->pc)) s_why = "went elsewhere";
        }
    }
    if (s_guard) rp_timer(0);
    return s_why;
}
static spu_context* rj_new(void)
{
    spu_context* c = (spu_context*)aligned_alloc(64, (sizeof(spu_context) + 63) & ~(size_t)63);
    memset(c, 0, sizeof *c); c->ls = c->ls_store; return c;
}
#define RJ_REC (2048u + SPU_LS_SIZE)
typedef struct { uint8_t* p; long n; } rj_file;
static rj_file rj_open(const char* dir, int id)
{
    char p[512]; snprintf(p, sizeof p, "%s/cap_%d.bin", dir, id);
    FILE* f = fopen(p, "rb"); if (!f) { fprintf(stderr, "no %s\n", p); exit(2); }
    rj_file r; fseek(f, 0, SEEK_END); r.n = ftell(f) / (long)RJ_REC; fseek(f, 0, SEEK_SET);
    r.p = (uint8_t*)malloc((size_t)r.n * RJ_REC);
    if (fread(r.p, RJ_REC, (size_t)r.n, f) != (size_t)r.n) exit(2);
    fclose(f); _mm_setcsr(_mm_getcsr() | SPU_MXCSR_SPU_BITS); return r;
}
static const uint8_t* rj_ls(const rj_file* f, long i) { return f->p + (size_t)i * RJ_REC + 2048; }
static void rj_load(spu_context* c, const rj_file* f, long i)
{ memcpy(c->gpr, f->p + (size_t)i * RJ_REC, 2048); memcpy(c->ls, rj_ls(f, i), SPU_LS_SIZE); }
static void rj_copy(spu_context* d, const spu_context* s) { memcpy(d->gpr, s->gpr, 2048); memcpy(d->ls, s->ls, SPU_LS_SIZE); }
static uint64_t s_rng = 0x9E3779B97F4A7C15ull;
static inline uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 16); }
static double now_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }
static uint32_t ls_r(const spu_context* c, uint32_t a) { uint32_t x; memcpy(&x, c->ls + (a & 0x3FFFC), 4); return __builtin_bswap32(x); }
static void ls_w(spu_context* c, uint32_t a, uint32_t x) { x = __builtin_bswap32(x); memcpy(c->ls + (a & 0x3FFFC), &x, 4); }
static uint32_t fb(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float ff(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static float frnd(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
