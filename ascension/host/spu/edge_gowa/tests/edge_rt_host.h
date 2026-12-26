/* The SPU runtime itself (ps3kit runtime/spu) under a test, with the EDGE module, the job manager's module and the
 * vertex plugins registered as the game has them: what the runtime wants from the rest of the port, main memory with
 * the game's executable in it, the captured states, and a log of every MFC command in the order given. For
 * test_edge_rgn.c; run_edge_rgn.sh links it (spu_wrch and spu_rdch wrapped). */
#ifndef EDGE_RT_HOST_H
#define EDGE_RT_HOST_H
/* ---- what the runtime wants from the rest of the port (stubs) ---- */
uint8_t* vm_base;
uint32_t ppu_hle_inject_base = 0x2F000000u;
uint8_t g_vm_page_bitmap[65536 / 8];
uint32_t g_barrier_sync_watch;
int g_cri_video_dma;
occl_rdiag_line g_occl_rdiag_line;   /* g_occl_rdiag_fn */
uint32_t g_spu_image_ls_start, g_spu_image_span, g_spu_image_src_ea;
const spu_iojrn_rt* g_spu_iojrn_rt;
__thread volatile unsigned g_spurs_pm_exited, g_spurs_pm_polls, g_wws_batch_gets;
__thread const spu_iojrn_ops* t_spu_iojrn;
uint32_t g_wtrace_lo, g_wtrace_lo2, g_wtrace_span, g_wtrace_span2;
uint32_t g_ydkj_real_taskset_ea;
volatile int g_yz_lockstep_on;
static uint32_t s_park;
const volatile uint32_t* cellGcm_park_ea_ptr(void) { return &s_park; }
#ifndef EDGE_GPU   /* else edge_gpu_light.c itself (gpu_shim.c) */
int edge_gpu_light_73e0(spu_context* ctx) { (void)ctx; return 0; }
int edge_gpu_bin_a928(spu_context* ctx) { (void)ctx; return 0; }   /* hook A880/GPU (edge_gpu_light.c): the loop runs */
#endif
unsigned long long ps3_ms_now(void) { return 0; }
unsigned long long ps3_qpc_us(void) { return 0; }
uint16_t spu_ef_bits_take(uint32_t a) { (void)a; return 0; }
int spu_taskset_consume_wake(uint32_t a) { (void)a; return 0; }
void spu_taskset_line_committed(uint32_t l) { (void)l; }
void spu_taskset_note_wait_link(uint32_t l) { (void)l; }
void spu_taskset_parked_add(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
void spu_taskset_parked_del(uint32_t a, uint32_t b) { (void)a; (void)b; }
int spu_taskset_wait_signal(uint32_t a, uint32_t b) { (void)a; (void)b; return 0; }
int spu_workload_current_task(void) { return 0; }
void spu_wtrace_dump(uint32_t a, uint32_t b, unsigned c, const char* d) { (void)a; (void)b; (void)c; (void)d; }
void spu_wtrace_dump_hdr(unsigned m, const char* t) { (void)m; (void)t; }
void spu_wtrace_hdr_commit(uint32_t ea, const uint8_t* o, const uint8_t* n, uint32_t s) { (void)ea; (void)o; (void)n; (void)s; }
uint32_t spu_wtrace_last_ppu_d(uint32_t ea, uint32_t n) { (void)ea; (void)n; return 0; }
uint32_t spu_wtrace_last_ppu_e(uint32_t ea, uint32_t n) { (void)ea; (void)n; return 0; }
void spu_wtrace_rec(char w, uint32_t ea, uint32_t n, const void* d, uint32_t a, uint32_t b, uint32_t c, uint32_t e, void* f)
{ (void)w; (void)ea; (void)n; (void)d; (void)a; (void)b; (void)c; (void)e; (void)f; }
void spurs_ef_set_from_spu(uint32_t a, uint16_t b) { (void)a; (void)b; }
void spurs_kernel_temp_area_refresh(spu_context* c) { (void)c; }
uint32_t spurs_poll_select(uint32_t ea, uint32_t cur, uint32_t spu) { (void)ea; (void)spu; return cur; }
int spurs_ready_level(void) { return 0; }
void spurs_poll_soon(uint8_t* ls) { (void)ls; }   /* tools/pollsoon_patch.py: no work is announced here */
void yz_lockstep_block_begin(spu_context* c) { (void)c; }
void yz_lockstep_block_end(spu_context* c) { (void)c; }
void yz_lockstep_register(spu_context* c) { (void)c; }
void yz_lockstep_tick(spu_context* c) { (void)c; }
void yz_lockstep_unregister(spu_context* c) { (void)c; }

#ifndef EDGE_GPU
int edge_gpu_nt_f538(spu_context* c) { (void)c; return 0; }
int edge_gpu_nt_bbc8(spu_context* c) { (void)c; return 0; }
#endif
int edge_gpu_nt_9080(spu_context* c); int edge_gpu_nt_51d0(spu_context* c);   /* (the test has them) */
volatile int g_ps3_tr_on; void ps3_tr_set_ovl(int o) { (void)o; }
/* ---- main memory: 4 GB of zero pages, the executable's segments in place ---- */
#include <sys/mman.h>
static uint32_t rt_be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t rt_be64(const uint8_t* p) { return (uint64_t)rt_be32(p) << 32 | rt_be32(p + 4); }
static void rt_memory_elf(const char* elf);
static void rt_memory(const char* elf)
{
    vm_base = (uint8_t*)mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (vm_base == (uint8_t*)MAP_FAILED) { perror("mmap"); exit(2); }
    memset(g_vm_page_bitmap, 0xFF, sizeof g_vm_page_bitmap); rt_memory_elf(elf);
}
static void rt_memory_elf(const char* elf)
{
    FILE* f = fopen(elf, "rb"); if (!f) { fprintf(stderr, "no %s\n", elf); exit(2); }
    fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = (uint8_t*)malloc((size_t)n);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) exit(2); fclose(f);
    const uint64_t ph = rt_be64(b + 32); const int k = b[56] << 8 | b[57];
    for (int i = 0; i < k; i++) { const uint8_t* p = b + ph + 56 * i; if (rt_be32(p) != 1) continue;
        const uint64_t off = rt_be64(p + 8), va = rt_be64(p + 16), fs = rt_be64(p + 32); if (off + fs <= (uint64_t)n) memcpy(vm_base + (uint32_t)va, b + off, fs); }
    free(b);
}
/* the output rings' lines (one an SPU, 128 bytes) and the RSX's labels, as the captured states have them: both rings
 * empty, or with `used` bytes behind the write pointers */
static void rt_be(uint32_t ea, uint32_t v) { uint8_t* p = vm_base + ea; p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void rt_rings(uint32_t used_v, uint32_t used_c, uint32_t base)   /* base: the second ring's start moved */
{
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t L = 0x14257500u + 128u * i, v = 0x14257880u + 0x2C0000u * i, c = 0x12966300u + 0x60000u * i + base;
        const uint32_t w[16] = { v, v - 0x11000000u, v + 0x2C0000u, v + used_v, 1, 0x2F000C80u + 16u * i, v + 0x2C0000u, 0x2F000CE0u + 16u * i, c, 0x60000u, c, c + used_c, c - 0x11000000u, 0, 0, 0 };
        for (uint32_t k = 0; k < 32; k++) rt_be(L + 4 * k, k < 16 ? w[k] : 0);
        for (uint32_t k = 0; k < 4; k++) { rt_be(0x2F000C80u + 16u * i + 4 * k, v); rt_be(0x2F000CE0u + 16u * i + 4 * k, c); }
    }
}
/* ---- the images ---- */
extern void spu_begin_image(int image_id);
extern void spu_register_function(uint32_t addr, void (*fn)(spu_context*));
extern void spu_overlay_register_sig(const uint8_t sig[16], int image_id);
extern void spu_overlay_note_get(spu_context* ctx, uint32_t ea, const uint8_t* ls, uint32_t size);
extern void spu_wws_pm_at_0077CA80_spu_recomp_register(void);
extern void jobmod_7868e9b847d1_e6D98_spu_recomp_register(void);
extern void ascension_pic_register_all(void);
extern int spu_run_with_halt(void (*entry)(spu_context*), spu_context* ctx);
extern void spu_mfc_release(spu_context* ctx);
static void rt_images(void)
{
    static const uint8_t sig[16] = {0x43,0xD4,0x52,0x02,0x43,0x5E,0x02,0x82,0x43,0x3E,0x21,0x02,0x43,0xC5,0xD7,0x82};
    spu_begin_image(5); spu_wws_pm_at_0077CA80_spu_recomp_register();
    spu_begin_image(218); jobmod_7868e9b847d1_e6D98_spu_recomp_register(); spu_overlay_register_sig(sig, 218);
    ascension_pic_register_all(); spu_begin_image(0);
}
/* ---- the captured states ---- */
#define RT_REC (2048u + SPU_LS_SIZE)
typedef struct { uint8_t* st; long n; } rt_cap;
static rt_cap rt_open(const char* p)
{
    rt_cap c = { 0, 0 }; FILE* f = fopen(p, "rb"); if (!f) return c;
    fseek(f, 0, SEEK_END); c.n = ftell(f) / (long)RT_REC; fseek(f, 0, SEEK_SET); c.st = (uint8_t*)malloc((size_t)c.n * RT_REC);
    if (fread(c.st, RT_REC, (size_t)c.n, f) != (size_t)c.n) exit(2); fclose(f); return c;
}
static spu_context* rt_new(void)
{ uint8_t* m = (uint8_t*)mmap(0, sizeof(spu_context) + 0x6000, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); mprotect(m + 0x2000, (sizeof(spu_context) + 0xFFF) & ~(size_t)0xFFF, PROT_READ | PROT_WRITE);
  spu_context* c = (spu_context*)(m + 0x2000); memset(c, 0, sizeof *c); spu_context_init(c, 0); return c; }
/* a context as the job has it: the state's registers and local store, the plugins in it found as the GETs find them */
static void rt_load(spu_context* c, const uint8_t* rec)
{
    spu_mfc_release(c); memset(c, 0, sizeof *c); spu_context_init(c, 0);
    memcpy(c->gpr, rec, 2048); memcpy(c->ls, rec + 2048, SPU_LS_SIZE);
    c->image_id = 5; c->policy_mode = 1; c->status = SPU_STATUS_RUNNING;
    spu_overlay_note_get(c, 0x40000000u, c->ls + 0x11000, 0x2F000);
    c->resident_ovl = 218; c->int_enable = 1; c->event_mask = 0; c->event_status = 0;
}
/* the same again for the next run of the same state (same plugins at the same places) */
static void rt_copy(spu_context* d, const spu_context* s)
{ spu_mfc_release(d); memcpy(d, s, sizeof *d); d->ls = d->ls_store; d->mfc_engine = 0; d->mfc_engine_ctx = 0; d->rc_span_ctx = 0; }
/* ---- the log: every command, with what it sends ---- */
typedef struct { uint32_t kind, a, b, c, d; uint64_t sum; } rt_op;
static rt_op rt_log[8192]; static int rt_n, rt_on; static uint32_t rt_dec; static int rt_raise;
static int rt_irq, rt_when[3], rt_raised, rt_acks;   /* interrupts: raised at these commands (each counted from the one before); the handler's own channels are not logged */
static uint64_t rt_sum(const uint8_t* p, uint32_t n)
{ uint64_t h = 0xCBF29CE484222325ull ^ n; while (n >= 8) { uint64_t v; memcpy(&v, p, 8); h = (h ^ v) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; p += 8; n -= 8; } while (n--) h = (h ^ *p++) * 0x100000001B3ull; return h; }
static void rt_note(uint32_t k, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint64_t s)
{ if (rt_n < 8192) rt_log[rt_n] = (rt_op){ k, a, b, c, d, s }; rt_n++; }
extern void __real_spu_wrch(spu_context* ctx, uint32_t ch, u128 v);
extern u128 __real_spu_rdch(spu_context* ctx, uint32_t ch);
/* what a GET finds, in the test with changed data: bytes made from the address (the same for both sides) */
static int rt_fill; static uint32_t rt_seed;
static void rt_feed(uint32_t ea, uint32_t n)
{ if (n > 0x4000u || ea < 0x02000000u || (ea >= 0x14257000u && ea < 0x14258000u) || ea >= 0x2F000000u) return;
  for (uint32_t k = 0; k < n; k++) { uint32_t h = ((ea + k) >> 2) * 0x9E3779B1u ^ rt_seed; h ^= h >> 15; h *= 0x85EBCA77u; vm_base[(uint32_t)(ea + k)] = h & 0x30000u ? 0 : (uint8_t)(h >> (8 * ((ea + k) & 3))); } }
/* what the first of the two runs writes into main memory, put back before the second */
static struct { uint32_t ea, n; uint8_t* was; } rt_undo[4096]; static int rt_nundo, rt_keep; static uint8_t rt_heap[1 << 24]; static uint32_t rt_nheap;
static void rt_was(uint32_t ea, uint32_t n)
{ if (!rt_keep || !n || n > 0x4000u || rt_nundo == 4096 || rt_nheap + n > sizeof rt_heap) return; uint8_t* w = rt_heap + rt_nheap; rt_nheap += n; for (uint32_t k = 0; k < n; k++) w[k] = vm_base[(uint32_t)(ea + k)]; rt_undo[rt_nundo].ea = ea; rt_undo[rt_nundo].n = n; rt_undo[rt_nundo++].was = w; }
static void rt_back(int put)
{ while (rt_nundo) { rt_nundo--; uint8_t* w = rt_undo[rt_nundo].was; if (put) for (uint32_t k = 0; k < rt_undo[rt_nundo].n; k++) vm_base[(uint32_t)(rt_undo[rt_nundo].ea + k)] = w[k]; } rt_nheap = 0; }
static void rt_note_put(const spu_context* ctx, uint32_t op)
{
    if (op == 0xB4 || op == 0xB0 || op == 0xB8) rt_was(ctx->mfc_eal & ~127u, 128);
    else if ((op & 0x64) == 0x20) rt_was(ctx->mfc_eal, ctx->mfc_size);
    else if ((op & 0x64) == 0x24) for (uint32_t q = 0; q + 8 <= ctx->mfc_size && q < 0x4000u; q += 8) { const uint8_t* e = ctx->ls + ((ctx->mfc_eal + q) & 0x3FFF8u); rt_was(rt_be32(e + 4), rt_be32(e) & 0x7FFFu); }
}
static volatile int rt_stop; extern void spu_halt(spu_context*);
static inline void rt_end(spu_context* ctx) { if (rt_stop) { ctx->status = SPU_STATUS_STOPPED_BY_HALT; spu_halt(ctx); } }
static void (*rt_got)(uint32_t lsa, uint32_t n);   /* the job fetches something */
static int rt_noirq;   /* the job manager may not ask for interrupts: they come at moments of their own */
void __wrap_spu_wrch(spu_context* ctx, uint32_t ch, u128 v)
{
    rt_end(ctx);
    if (rt_on) {
        const uint32_t x = v._u32[0];
        if (ch == MFC_Cmd) {
            const uint32_t op = x & 0xFFu, lsa = ctx->mfc_lsa & SPU_LS_MASK, n = ctx->mfc_size; uint64_t s = 0;
            if (op == 0xB4 || op == 0xB0 || op == 0xB8) s = rt_sum(ctx->ls + (lsa & ~127u), 128);
            else if (op != 0xD0 && (op & 4)) { if ((ctx->mfc_eal & SPU_LS_MASK) + n <= SPU_LS_SIZE) s = rt_sum(ctx->ls + (ctx->mfc_eal & SPU_LS_MASK), n); }
            else if (op != 0xD0 && (op & 0x20) && !(op & 0x40) && lsa + n <= SPU_LS_SIZE) s = rt_sum(ctx->ls + lsa, n);
            rt_note(x, lsa, ctx->mfc_eal, n, ctx->mfc_tag, s);
        } else if ((ch > MFC_Cmd || ch < MFC_LSA) && !(rt_irq && ch < 16u)) rt_note(0x1000 + ch, x, ctx->mfc_tag_mask, 0, 0, 0);
    }
    if (rt_fill && ch == MFC_Cmd && (v._u32[0] & 0xFFu) == 0x40u) rt_feed(ctx->mfc_eal, ctx->mfc_size);
    if (rt_got && ch == MFC_Cmd && (v._u32[0] & 0x40u)) rt_got(ctx->mfc_lsa & SPU_LS_MASK, (v._u32[0] & 0xFFu) == 0xD0u ? 128u : ctx->mfc_size);
    if ((rt_noirq || rt_irq) && ch == SPU_WrEventMask) v = spu_make_preferred_u32(rt_irq ? 2u : 0u);
    if (rt_keep && ch == MFC_Cmd) rt_note_put(ctx, v._u32[0] & 0xFFu);
    if (rt_raise && ch == MFC_Cmd && --rt_raise == 0) { ctx->event_status |= 2u; if (++rt_raised < 3) rt_raise = rt_when[rt_raised]; }   /* the in-job interrupt's event */
    if (ch == SPU_WrEventAck) rt_acks++;
    __real_spu_wrch(ctx, ch, v);
}
u128 __wrap_spu_rdch(spu_context* ctx, uint32_t ch)
{
    rt_end(ctx);
    if (ch == SPU_RdDec) { rt_dec -= 977u; if (rt_on) rt_note(0x2000 + ch, 0, 0, 0, 0, 0); return spu_make_preferred_u32(rt_dec); }
    if (rt_on && ch != SPU_RdMachStat && !(rt_irq && (ch < 16u || ch == MFC_RdListStallStat))) rt_note(0x2000 + ch, 0, 0, 0, 0, 0);
    return __real_spu_rdch(ctx, ch);
}
/* The vertex plugins write whole groups of vertexes, and what they make past the last one comes from whatever follows the
 * stream in the local store; one of them (0x751450) then looks its constants up past the end of its table, in the frames
 * of its callers, whose dead slots the region does not write. So that both sides give the same there, a plugin that gets
 * no pointer into the stack sees zeros in its callers' frames, and below (rt_quiet; the frames are put back after it). */
static int rt_pm;   /* the job called the job manager */
static int rt_quiet; extern void __real_spu_indirect_branch(spu_context* ctx);
void __wrap_spu_indirect_branch(spu_context* ctx)
{
    const uint32_t pc = (uint32_t)ctx->pc & SPU_LS_MASK, sp = ctx->gpr[1]._u32[0]; int into = 0;
    rt_end(ctx);
    if (pc >= 0x100u && pc < 0x4000u) rt_pm = 1;
    if (!rt_quiet || pc < 0x10C00u || pc >= 0x3F000u) { __real_spu_indirect_branch(ctx); return; }
    for (int r = 3; r <= 10; r++) into |= ctx->gpr[r]._u32[0] - (sp - 0x800u) < 0x1000u;
    if (into) { __real_spu_indirect_branch(ctx); return; }
    uint8_t keep[0x200]; const uint32_t n = sp + sizeof keep <= SPU_LS_SIZE ? sizeof keep : SPU_LS_SIZE - sp;
    memcpy(keep, ctx->ls + sp, n); memset(ctx->ls + sp - 0x800u, 0, 0x800u + n);
    const uint32_t ret = ctx->gpr[0]._u32[0] & SPU_LS_MASK; const int32_t si = (int32_t)ctx->image_id; const int q = rt_quiet; rt_quiet = 0;
    ctx->host_depth++; __real_spu_indirect_branch(ctx); SPU_CALL_END(ctx, ret, si);
    rt_quiet = q; memcpy(ctx->ls + sp, keep, n); ctx->pc = ret; if (ctx->host_depth == 0) g_spu_trampoline_fn = __wrap_spu_indirect_branch;
}
/* odd data sent the job to code that is not lifted: it depends on registers that are dead otherwise */
static int rt_interp; extern uint32_t __real_spu_interp_run_until(spu_context* ctx, uint32_t a, uint32_t b);
uint32_t __wrap_spu_interp_run_until(spu_context* ctx, uint32_t a, uint32_t b) { rt_interp = 1; return __real_spu_interp_run_until(ctx, a, b); }
static uint64_t rt_rng = 0x9E3779B97F4A7C15ull;
static inline uint32_t rt_rnd(void) { rt_rng ^= rt_rng << 13; rt_rng ^= rt_rng >> 7; rt_rng ^= rt_rng << 17; return (uint32_t)(rt_rng >> 16); }
static double rt_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e9 + ts.tv_nsec; }
#endif
