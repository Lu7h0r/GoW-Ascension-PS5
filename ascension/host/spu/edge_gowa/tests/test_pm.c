/* The job manager's native flows (host/spu/edge_gowa/pm_native.h) against the lifted module on turns recorded in the game, through the
 * SPU runtime itself, everything from outside served from the recording.
 *   test_pm <recording> [time]
 * A turn: from the main loop or a job's return to the next job's start (or the module's end), or one interrupt. Compared:
 * the whole local store but the interrupt routine's own places, the registers the next job gets, the channels' state, and
 * every transfer, atomic and channel read in its order (each has to be the recording's next). COV=<file>: the blocks run. */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "spu_context.h"
#include "spu_iojrn.h"
#include "occl_rdiag.h"
#include "../../runtime/spu/spu_helpers.h"
#define F(x) extern void spu_wws_pm_at_0077CA80_spu_func_0000##x(spu_context*);
F(0A2C) F(2CD0) F(3368) F(2DB0)
static uint8_t s_cov[2][0x10000]; uint8_t* pm_cov_irq; int pm_tr; int pm_trf(uint32_t pc) { printf("      . block %X\n", pc); return 0; }
void jobmod_7868e9b847d1_e6D98_spu_recomp_register(void) {}
void ascension_pic_register_all(void) {}
#define RGN_COV(pc) (s_cov[0][(pc) >> 2 & 0xFFFF] = 1)
static jmp_buf s_end; static int s_how; static int s_kind; static uint32_t s_srr0;
static void turn_ends(spu_context* c, int how) { if (how == 4 && c->irq_saved) { memcpy(c->gpr, c->irq_gpr, sizeof c->gpr); } s_how = how; longjmp(s_end, 1); }
#define PM_JOB(ctx) turn_ends(ctx, 1)
#include "edge_gowa/pm_native.h"
#undef F
#define __wrap_spu_indirect_branch __wrap_unused
#include "edge_rt_host.h"
#undef __wrap_spu_indirect_branch
typedef struct { uint32_t magic, kind, how, size, n, tagc, r5, pc, pad[8]; } rec_h;
static const uint8_t *s_j, *s_je; static char s_why[256]; static int s_io, s_quiet;
static int s_trace; static void tr(const char* w, uint32_t a, uint32_t b, uint32_t c) { if (s_trace) printf("      %d %s %X %X %X\n", s_io, w, a, b, c); }
static void fail(const char* f, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { if (!s_why[0]) snprintf(s_why, sizeof s_why, f, a, b, c, d); longjmp(s_end, 2); }
/* the native leaves out a read of the tag status or the atomic status whose value nothing uses (field loads, no effect) */
static int s_skips; static long s_nskip;
static void skip(uint32_t kind, uint32_t a) { while (s_skips && s_j < s_je) { const uint32_t* h = (const uint32_t*)s_j; if (h[0] != 3 || (h[1] != MFC_RdTagStat && h[1] != MFC_RdAtomicStat) || (kind == 3 && h[1] == a)) break; s_j += 32; s_nskip++; } }
static uint32_t dec_value(spu_context* c, uint32_t ch) { (void)c; (void)ch; tr("dec", 0, 0, 0); return 0x7A000000u - (uint32_t)s_io * 0x1357u; }   /* the decrementer: the same at the same place */
static const uint32_t* next(uint32_t kind, uint32_t a)
{
    skip(kind, a);
    if (s_j >= s_je) fail("op %u: kind %u %X past the recording's end", s_io, kind, a, 0);
    const uint32_t* h = (const uint32_t*)s_j; tr("op", kind, a, h[2]); if (s_trace && kind < 3) printf("      main %X size %X\n", h[3], h[4]); if (h[0] != kind || h[1] != a) fail("op %u: kind %u %X, recorded %u", s_io, kind, a, h[0] << 16 | h[1]);
    s_j += 32 + ((h[6] + 15u) & ~15u); if (h[0] != 3 || (h[1] != MFC_RdTagStat && h[1] != MFC_RdAtomicStat)) s_io++; return h;
}
/* turns made from recorded ones (fuzz): the lifted code runs on a changed state against a memory put together from all the
 * recordings, and what it does and reads is a new recording that the native is held to like the others */
static long s_unknown; static long s_selfw;   /* runs of the lifted code after which the module's code or its command table is another */
static int self_written(const spu_context* c, const uint8_t* was) { return memcmp(c->ls + 0x1680, was + 0x1680, 32) || memcmp(c->ls + 0x16D0, was + 0x16D0, 0x3A00 - 0x16D0); }
static long s_wild[2];   /* in the recorded turns, where neither may happen: jumps below the module, transfers over it */
static int s_gen; static uint8_t* s_world; static uint8_t* s_g; static uint32_t s_gn; enum { GCAP = 4 << 20 };
static uint64_t s_rng = 88172645463325252ull; static uint32_t rnd(uint32_t n) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 32) % n; }
static int s_mut;   /* one in so many reads gets something changed */
static void change(uint8_t* p, uint32_t n)   /* a word or a command somewhere in what is read */
{
    if (n < 8) return; const uint32_t at = rnd(n / 8) * 8; uint8_t* q = p + at; uint8_t* o = p + rnd(n / 8) * 8;
    switch (rnd(8)) {
    case 0: q[7] = (uint8_t)rnd(256); break; case 1: memset(q, 0, 8); break; case 2: q[rnd(8)] ^= 1 << rnd(8); break; case 3: { uint8_t t[8]; memcpy(t, o, 8); memcpy(q, t, 8); break; }
    case 4: memset(q, 0, 7); q[7] = (uint8_t)rnd(128); break; case 5: q[7] = (uint8_t)((q[7] & 0xF8) | rnd(8)); break; case 6: q[4 * rnd(2) + 3] = (uint8_t)rnd(20); break; default: q[rnd(8)] = (uint8_t)rnd(4); break; }
}
static uint32_t* gput(uint32_t kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t n, uint32_t g)
{ tr("did", kind, a, b); if (s_trace && kind < 3) printf("      main %X size %X\n", c, d); if (s_gn + 64 + n > GCAP || s_io > 600) fail("too long", 0, 0, 0, 0); uint32_t* h = (uint32_t*)(s_g + s_gn); const uint32_t v[8] = { kind, a, b, c, d, e, n, g }; memcpy(h, v, 32); s_gn += 32 + ((n + 15u) & ~15u);
  if (kind != 3 || (a != MFC_RdTagStat && a != MFC_RdAtomicStat)) s_io++; return h; }
#define OVER(lsa, size, cmd) ((cmd) & 0x40u && ((lsa) & SPU_LS_MASK) < 0x3A00u && ((lsa) & SPU_LS_MASK) + (size) > 0x1540u)
static int g_dma(spu_context* c, uint32_t lsa, uint64_t ea, uint32_t size, uint32_t cmd)
{ uint8_t* l = c->ls + (lsa & SPU_LS_MASK); const uint32_t get = cmd & 0x40u && size <= 0x4000u && (lsa & SPU_LS_MASK) + size <= SPU_LS_SIZE && (uint32_t)ea <= 0xF0000000u ? size : 0;
  if (OVER(lsa, size, cmd)) fail("a transfer over the module", 0, 0, 0, 0);
  uint32_t* h = gput(1, cmd, lsa, (uint32_t)ea, size, 0, get, 0x100u | (c->mfc_tag & 31u));   /* the tag as well */ if ((uint32_t)ea > 0xF0000000u) return 0;
  if (get) { uint8_t* d = (uint8_t*)(h + 8); memcpy(d, s_world + (uint32_t)ea, get); if (get <= 0x400u && !rnd((uint32_t)s_mut)) change(d, get); memcpy(l, d, get); }
  else if (size <= 0x4000u && (lsa & SPU_LS_MASK) + size <= SPU_LS_SIZE) memcpy(s_world + (uint32_t)ea, l, size);
  return 0; }
static int g_atomic(spu_context* c, uint32_t cmd)
{ const uint32_t lsa = c->mfc_lsa & SPU_LS_MASK & ~127u, ea = c->mfc_eal & ~127u; uint32_t* h = gput(2, cmd, lsa, c->mfc_eal, 128, 0, 128, 0); uint8_t* d = (uint8_t*)(h + 8);
  if ((cmd & 0xFFu) == 0xD0u) { memcpy(d, s_world + ea, 128); if (!rnd((uint32_t)s_mut)) change(d, 128); memcpy(c->ls + lsa, d, 128); c->resv_ea = ea; c->resv_valid = 1; c->atomic_stat = 4; }
  else { memcpy(d, c->ls + lsa, 128); if ((cmd & 0xFFu) == 0xB4u) { const int ok = rnd(12) != 0; if (ok) memcpy(s_world + ea, d, 128); c->atomic_stat = ok ? 0 : 1; c->resv_valid = 0; } else { memcpy(s_world + ea, d, 128); c->atomic_stat = 2; } }
  h[7] = c->atomic_stat | (uint32_t)(c->resv_valid != 0) << 31; h[5] = 1; return 1; }
static int p_dma(spu_context* c, uint32_t lsa, uint64_t ea, uint32_t size, uint32_t cmd, spu_iojrn_dma_fn real)
{ (void)real; if (s_gen) return g_dma(c, lsa, ea, size, cmd); s_wild[1] += OVER(lsa, size, cmd); const uint32_t* h = next(1, cmd); if (h[7] && h[7] != (0x100u | (c->mfc_tag & 31u))) fail("op %u: tag %u, recorded %u", s_io, c->mfc_tag, h[7] & 31u, 0); if (h[2] != lsa || h[3] != (uint32_t)ea || h[4] != size) fail("op %u: transfer LS %X, main %X, size %X", s_io, lsa, (uint32_t)ea, size); if (h[6]) memcpy(c->ls + (lsa & SPU_LS_MASK), h + 8, h[6]); return (int)h[5]; }
static int p_atomic(spu_context* c, uint32_t cmd, spu_iojrn_atomic_fn real)
{ (void)real; if (s_gen) return g_atomic(c, cmd); const uint32_t* h = next(2, cmd); const uint32_t lsa = c->mfc_lsa & SPU_LS_MASK & ~127u; if (h[2] != lsa || h[3] != c->mfc_eal) fail("op %u: atomic LS %X main %X", s_io, lsa, c->mfc_eal, 0);
  if ((cmd & 0xFFu) == 0xD0u) { memcpy(c->ls + lsa, h + 8, 128); c->resv_ea = c->mfc_eal & ~127u; } else if (memcmp(c->ls + lsa, h + 8, 128)) fail("op %u: the line stored to %X differs", s_io, c->mfc_eal, 0, 0);
  c->resv_valid = (int)(h[7] >> 31); c->atomic_stat = h[7] & 0x7FFFFFFFu; return (int)h[5]; }
/* */
static uint32_t p_rd(spu_context* c, uint32_t ch, spu_iojrn_ch_fn real) { if (s_gen) { const uint32_t w = real(c, ch); gput(3, ch, w, 0, 0, 0, 0, 0); return w; }
  const uint32_t* h = next(3, ch); const uint32_t v = ch == SPU_RdEventStat ? h[2] : real(c, ch);   /* (a lost reservation is another SPU's doing) */
  while (s_skips && v != h[2] && s_j < s_je && ((const uint32_t*)s_j)[0] == 3 && ((const uint32_t*)s_j)[1] == ch && (ch == MFC_RdTagStat || ch == MFC_RdAtomicStat)) { h = next(3, ch); s_nskip++; }   /* (two in a row: the first was left out) */
  if (v != h[2]) fail("op %u: channel %u reads %X, recorded %X", s_io, ch, v, h[2]); return v; }
static uint32_t p_cnt(spu_context* c, uint32_t ch, spu_iojrn_ch_fn real) { if (s_gen) { const uint32_t w = real(c, ch); gput(4, ch, w, 0, 0, 0, 0, 0); return w; } const uint32_t* h = next(4, ch); const uint32_t v = real(c, ch); if (v != h[2]) fail("op %u: channel %u counts %X, recorded %X", s_io, ch, v, h[2]); return v; }
static void p_irq(spu_context* c, uint32_t srr0, uint32_t t) { (void)c; if (s_kind == 3 && !s_io) return; if (s_gen) { gput(5, srr0, t, 0, 0, 0, 0, 0); return; } const uint32_t* h = next(5, srr0); (void)h; (void)t; }
static void p_ksvc(spu_context* c, uint32_t pc, void (*real)(spu_context*)) { (void)real; if (s_gen) fail("kernel", 0, 0, 0, 0); const uint32_t* h = next(6, pc); memcpy(c->ls + 0x100, h + 8, 128); memcpy(&c->gpr[3], (const uint8_t*)(h + 8) + 128, 16); }
static void step(spu_context* c, void (*f)(spu_context*)) { (void)f; printf("      . at %X\n", (unsigned)c->pc & SPU_LS_MASK); }
static spu_iojrn_ops s_ops = { p_dma, p_atomic, p_rd, p_cnt, p_irq, 0, p_ksvc };
/* the interrupts taken inside the native: the recording has a note of each */
extern int gowa_pm_irq_(spu_context*); static int s_nirq; static uint64_t s_tirq;
int gowa_pm_irq(spu_context* c) { tr("native takes one: status, mask", c->event_status, c->event_mask, 0); skip(5, 0); const uint32_t* h = (const uint32_t*)s_j; if (s_j < s_je && h[0] == 5) { s_j += 32; s_io++; } else fail("op %u: an interrupt (events %X) that the recording has not here", s_io, c->event_status, 0, 0); s_nirq++; return gowa_pm_irq_(c); }
/* the lifted turn ends where the module goes to the job, or out, or back from the interrupt */
extern void __real_spu_wrch(spu_context*, uint32_t, u128);
static void lifted(spu_context* c)
{ c->host_depth++; c->pc = s_kind == 1 ? 0x2CD0 : s_kind == 2 ? 0x3368 : s_srr0;
  if (s_kind == 3) { c->irq_saved = 0; c->int_enable = 1; }   /* the runtime takes it, as in the game */ g_spu_trampoline_fn = spu_indirect_branch; SPU_CALL_END(c, 0x3FFFC, 5); turn_ends(c, 9); }
static int s_watch;
void t_iret(spu_context* c) { if (s_watch && s_kind == 3) turn_ends(c, 4); }
void t_job(spu_context* c) { if (s_watch && s_kind != 3) turn_ends(c, 1); }
void t_out(spu_context* c) { if (s_watch && s_kind != 3) turn_ends(c, 3); }   /* (run_pm.sh puts it at the lifted 0x2DB0) */
void __wrap_spu_indirect_branch(spu_context* c)
{
    const uint32_t pc = (uint32_t)c->pc & SPU_LS_MASK; tr("branch", pc, c->int_enable, c->irq_saved);
    if (s_watch && pc < 0xA00u) { s_wild[0]++; if (s_gen) fail("jumps to %X: a link was written over", pc, 0, 0, 0); }
    if (s_watch && s_kind == 3 && c->int_enable && pc == s_srr0) { if (c->irq_saved) memcpy(c->gpr, c->irq_gpr, sizeof c->gpr); turn_ends(c, 4); }   /* back from it */
    if (s_watch && s_kind != 3 && pc >= 0x3A00u && pc < 0x3FE80u) turn_ends(c, 1);
    __real_spu_indirect_branch(c);
}
static void native_turn(spu_context* c) { if (s_kind == 3) { gowa_pm_irq_(c); while (SPU_X_IRQ(c)) gowa_pm_irq(c); /* another came meanwhile */ s_how = 4; } else { if (s_kind == 1) pmm_run_10000(c); else pmm_run_12890(c); s_how = (int)c->gpr[48]._u32[0]; } }
#include <signal.h>
#include <sys/time.h>
static void late(int n) { (void)n; if (!s_why[0]) strcpy(s_why, "never ends"); longjmp(s_end, 2); }
static void limit(int ms) { const struct itimerval t = { { 0, 0 }, { 0, ms * 1000 } }; setitimer(ITIMER_REAL, &t, 0); }
static int run(spu_context* c, const rec_h* h, int native)
{
    s_kind = (int)h->kind; s_srr0 = c->srr0 & SPU_LS_MASK; if (h->n != ~0u) { s_j = (const uint8_t*)(h + 1) + h->size; s_je = s_j + h->n; } s_io = 0; s_how = 0; s_why[0] = 0; s_nirq = 0; rt_dec = 0x7A000000u; s_skips = native; t_spu_dec_hook = dec_value; t_spu_iojrn = &s_ops; s_watch = !native; g_spu_trampoline_fn = 0;
    if (g_spu_iojrn_rt) g_spu_iojrn_rt->tag_completed_set(c, h->tagc);
    const int j = setjmp(s_end);
    if (!j) {
        if (!native) spu_run_with_halt(lifted, c);
        else spu_run_with_halt(native_turn, c);
    }
    if (j != 2) skip(0, 0);
    s_watch = 0; t_spu_iojrn = 0; return j == 2 ? -1 : s_how;
}
static spu_context *A, *B, *S;
static void load(spu_context* c, const rec_h* h)
{ spu_mfc_release(c); memcpy(c, h + 1, sizeof *c); c->ls = c->ls_store; c->hot = 0; c->mfc_engine = 0; c->mfc_engine_ctx = 0; c->rc_span_ctx = 0; c->irq_frame = 0; c->halt_pad = 0; c->halt_pad_owner = 0; c->ch_wait_cv = c->ch_wait_lock = 0; c->host_depth = 0; c->image_id = 5; c->tls_array = c->tls_armed_obj = 0; }
/* places the interrupt's routine keeps registers in (0x3F9C0 to 0x3FE80: 0 to 75, absolute; 76 to 79 and what follows; 0x1590),
 * and the frames of the module's own subroutines, below the stack pointer */
static uint32_t s_room = 0x800, s_deep; static int dead(uint32_t y, uint32_t sp) { if (y < sp && y >= sp - s_room) { if (sp - y > s_deep) s_deep = sp - y; return 1; } return y >= 0x3F9C0u || y == 0x1590u; }
static int differ(const spu_context* a, const spu_context* b, int how, uint32_t sp, int say)
{
    int bad = 0;
    for (uint32_t y = 0; y < SPU_LS_SIZE; y += 16) if (memcmp(a->ls + y, b->ls + y, 16) && !dead(y, sp)) { if (say && bad++ < 5) printf("    LS %05X: %08X %08X %08X %08X, native %08X %08X %08X %08X\n", y, rt_be32(a->ls + y), rt_be32(a->ls + y + 4), rt_be32(a->ls + y + 8), rt_be32(a->ls + y + 12), rt_be32(b->ls + y), rt_be32(b->ls + y + 4), rt_be32(b->ls + y + 8), rt_be32(b->ls + y + 12)); bad |= 1; }
#define W(f) if (memcmp(&a->f, &b->f, sizeof a->f)) { bad |= 2; if (say) printf("    " #f ": %X, native %X\n", *(const uint32_t*)&a->f, *(const uint32_t*)&b->f); }
    W(event_status) W(event_mask) W(mfc_lsa) W(mfc_eah) W(mfc_eal) W(mfc_size) W(mfc_tag) W(mfc_tag_mask) W(mfc_tag_status) W(resv_ea) W(resv_valid) W(atomic_stat) W(list_stall_mask) W(list_stall_stat) W(list_stall_elem_lsa) W(list_stall_remaining) W(list_stall_dest_lsa) W(list_stall_ea_base) W(list_stall_cmd) W(resident_ovl) W(resident_code)
    static const int r1[] = { 1, 3, 4, 5 };
    if (how == 1) { for (int k = 0; k < 4; k++) if (memcmp(&a->gpr[r1[k]], &b->gpr[r1[k]], 16)) { bad |= 4; if (say) printf("    r%d %08X %08X, native %08X %08X\n", r1[k], a->gpr[r1[k]]._u32[0], a->gpr[r1[k]]._u32[1], b->gpr[r1[k]]._u32[0], b->gpr[r1[k]]._u32[1]); } }
    if (how == 4) { if (memcmp(a->gpr, b->gpr, sizeof a->gpr)) { bad |= 4; if (say) printf("    a register of the interrupted code\n"); } }
    else for (int r = 80; r < 128; r++) if (memcmp(&a->gpr[r], &b->gpr[r], 16)) { bad |= 4; if (say) printf("    r%d\n", r); }
    return bad;
}
int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    vm_base = (uint8_t*)mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); memset(g_vm_page_bitmap, 0xFF, sizeof g_vm_page_bitmap);
    rt_images(); A = rt_new(); B = rt_new(); S = rt_new(); g_spu_iojrn_ever = 1; pm_cov_irq = s_cov[1];
    long n = 0, bad = 0, bothbad = 0, kinds[4] = { 0 }, hows[10] = { 0 }, irqs = 0; double t[4][2] = { { 0 } }; int said = 0;
    if (getenv("ROOM")) s_room = (uint32_t)strtoul(getenv("ROOM"), 0, 0);
    const int timed = argc > 2 && !strcmp(argv[2], "time");
    FILE* f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 2; } fseek(f, 0, SEEK_END); const long sz = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* m = (uint8_t*)aligned_alloc(64, (size_t)(sz + 63) & ~(size_t)63); if (fread(m, 1, (size_t)sz, f) != (size_t)sz) return 2; fclose(f);
    for (long at = 0; at + (long)sizeof(rec_h) < sz; ) {
        const rec_h* h = (const rec_h*)(m + at); if (h->magic != 0x504D5231u || h->size != sizeof(spu_context)) { printf("not a recording at %ld (size %u, here %zu)\n", at, h->size, sizeof(spu_context)); return 2; }
        at += (long)sizeof *h + h->size + h->n; n++; kinds[h->kind & 3]++;
        load(A, h); const uint32_t sp = A->gpr[1]._u32[0]; const int ha = run(A, h, 0); s_unknown += !gowa_pm_is(A); s_selfw += self_written(A, ((const spu_context*)(h + 1))->ls_store); char wa[256]; strcpy(wa, s_why); const long left = s_je - s_j;
        load(B, h); const int hb = run(B, h, 1); irqs += s_nirq; const long leftb = s_je - s_j; hows[ha < 0 ? 0 : ha]++;
        if (h->kind != 3 && ha == 1) B->gpr[0] = A->gpr[0];
        if (getenv("TRACE") && atol(getenv("TRACE")) == n) { s_trace = 1; load(A, h); printf("  lifted\n"); run(A, h, 0); load(B, h); printf("  native\n"); run(B, h, 1); s_trace = 0; }
        const int d = ha >= 0 && hb >= 0 ? differ(A, B, ha, sp, 0) : 8;
        if (ha < 0 || (uint32_t)ha != h->how || left) { bothbad++; if (said++ < 8) printf("turn %ld kind %u: the lifted code does not follow the recording: end %d (recorded %u), %ld left, %s\n", n, h->kind, ha, h->how, left, wa); }
        else if (d || hb != ha || leftb) { bad++; if (said++ < 12) { printf("turn %ld kind %u how %u (%u bytes, sp %05X, at the end %05X): %X, end %d, native %d, %ld left; %s\n", n, h->kind, h->how, h->n, sp, A->gpr[1]._u32[0], d, ha, hb, leftb, s_why); if (hb >= 0) differ(A, B, ha, sp, 1); } }
        else if (timed) for (int k = 0; k < 2; k++) { double best = 1e18; for (int q = 0; q < 15; q++) { spu_context* c = k ? B : A; load(c, h); const double t0 = rt_ns(); run(c, h, k); const double t1 = rt_ns() - t0; if (t1 < best) best = t1; } t[h->kind & 3][k] += best; }
    }
    if (argc > 2 && !strcmp(argv[2], "fuzz")) {
        s_world = (uint8_t*)mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); s_g = (uint8_t*)aligned_alloc(64, GCAP + 0x8000); static const rec_h* r[4096]; int nr = 0;
        struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = late; sa.sa_flags = SA_NODEFER; sigaction(SIGALRM, &sa, 0); if (getenv("SEED")) s_rng ^= strtoull(getenv("SEED"), 0, 0) * 0x9E3779B97F4A7C15ull;
        for (long at = 0; at + (long)sizeof(rec_h) < sz && nr < 4096; ) { const rec_h* h = (const rec_h*)(m + at); at += (long)sizeof *h + h->size + h->n; r[nr++] = h; }
        const double end = rt_ns() + (argc > 3 ? atof(argv[3]) : 20) * 1e9; long made = 0, dropped = 0, diff = 0, ends[10] = { 0 }, ops = 0; spu_context* G = rt_new();
        while (rt_ns() < end) {
            const rec_h* h = r[rnd((uint32_t)nr)]; const uint8_t* p = (const uint8_t*)(h + 1) + h->size; const uint8_t* e = p + h->n;
            while (p < e) { const uint32_t* o = (const uint32_t*)p; if ((o[0] == 1 && o[6]) || o[0] == 2) if (o[3] < 0xF0000000u) memcpy(s_world + (o[0] == 2 ? o[3] & ~127u : o[3]), o + 8, o[6]); p += 32 + ((o[6] + 15u) & ~15u); }
            load(G, h); const spu_context* q = (const spu_context*)(r[rnd((uint32_t)nr)] + 1); s_mut = 2 + (int)rnd(12);
            for (int k = (int)rnd(5); k-- > 0; ) {   /* the module's own data: a piece of another turn's, or a change */
                static const uint32_t area[][2] = { { 0xC00, 0x280 }, { 0x1200, 0x4D0 }, { 0x1280, 0x100 }, { 0x1330, 0x250 }, { 0xE00, 0x400 } }; const int w = (int)rnd(5); const uint32_t n = 4u << rnd(4), at = area[w][0] + rnd(area[w][1] / n) * n;
                if ((at < 0x15E0u && at + n > 0x1540u) || (at < 0x16D0u && at + n > 0x15E0u)) continue;   /* (links and the command table) */
                if (rnd(3)) memcpy(G->ls + at, q->ls_store + at, n); else if (n >= 8) change(G->ls + at, n); }
            if (!rnd(8)) { const uint32_t v = __builtin_bswap32(rnd(3)); for (int k = 0; k < 4; k++) memcpy(G->ls + 0x12F0 + 4 * k, &v, 4); if (h->kind == 3 && rnd(2)) { G->list_stall_stat |= 1u << 6; G->event_status |= 2u; } }   /* a job's notice waits to be sent */
            { int odd = 0; static const uint32_t ix[] = { 0x12B0, 0x12E0, 0x12F0, 0x1300 }; for (int k = 0; k < 4; k++) { const int32_t v = (int32_t)rt_be32(G->ls + ix[k]); odd |= v < -1 || v > 3; } if (odd) continue; }   /* a job slot's number out of range: the module writes over its own links then */
            memcpy(A, G, sizeof *A); A->ls = A->ls_store; memcpy(B, G, sizeof *B); B->ls = B->ls_store;
            rec_h g = *h; g.n = ~0u; s_trace = pm_tr = getenv("TRACEM") && atol(getenv("TRACEM")) == made + 1; s_ops.step = pm_tr ? step : 0; tr("LIFTED", 0, 0, 0); s_gen = 1; s_gn = 0; s_j = s_je = 0; limit(40); const int ha = run(A, &g, 0); s_gen = 0; char wa[64]; snprintf(wa, sizeof wa, "%s", s_why);
            if (ha >= 0 && !getenv("KEEP") && self_written(A, G->ls)) { limit(0); dropped++; continue; }   /* (a transfer larger than the local store: its list runs over the module) */
            if (ha < 0) { limit(0); dropped++; if (getenv("WHY")) printf("dropped: %s\n", wa); continue; }
            s_j = s_g; s_je = s_g + s_gn; ops += s_io; tr("NATIVE", 0, 0, 0); limit(900); const int hb = run(B, &g, 1); limit(0); ends[ha]++; made++;
            const long left = s_je - s_j; if (h->kind != 3 && ha == 1) B->gpr[0] = A->gpr[0]; const uint32_t sp = G->gpr[1]._u32[0];
            const int d = hb != ha || left ? 8 : ha ? differ(A, B, ha, sp, 0) : 0;
            if (d) { diff++; if (diff <= 12) { printf("made turn %ld (from kind %u): %X, end %d, native %d, %ld left; %s\n", made, h->kind, d, ha, hb, left, s_why); if (hb == ha && !left) differ(A, B, ha, sp, 1); }
                if (d && getenv("TRACED")) for (int k = 0; k < 2; k++) { spu_context* c = k ? B : A; memcpy(c, G, sizeof *c); c->ls = c->ls_store; s_trace = pm_tr = 1; s_ops.step = step; printf("      %s\n", k ? "NATIVE" : "LIFTED"); s_j = s_g; s_je = s_g + s_gn; run(c, &g, k); s_trace = pm_tr = 0; s_ops.step = 0; } }
        }
        printf("%ld turns made (%ld transfers, atomics and reads; ends: job %ld, out %ld, interrupt %ld, halted %ld; %ld left out: the lifted code goes astray): %ld different\n", made, ops, ends[1], ends[3], ends[4], ends[0], dropped, diff); bad += diff;
    }
    printf("%ld turns (loop %ld, after a job %ld, interrupts %ld; %ld interrupts inside): %ld different, %ld the lifted code did not replay; ends: job %ld, out %ld, interrupt %ld; status reads left out %ld, deepest frame that differs %X; jumps astray %ld, transfers over the module %ld, module changed %ld, not recognised %ld\n", n, kinds[1], kinds[2], kinds[3], irqs, bad, bothbad, hows[1], hows[3], hows[4], s_nskip, s_deep, s_wild[0], s_wild[1], s_selfw, s_unknown);
    if (timed) for (int k = 1; k < 4; k++) if (kinds[k]) printf("  %s: %.0f ns lifted, %.0f native (the replay's own work in both)\n", k == 1 ? "loop" : k == 2 ? "after a job" : "interrupt", t[k][0] / kinds[k], t[k][1] / kinds[k]);
    if (getenv("COV")) { FILE* o = fopen(getenv("COV"), "ab"); for (int k = 0; k < 2; k++) for (uint32_t i = 0; i < 0x10000; i++) if (s_cov[k][i]) fprintf(o, "%c %X\n", k ? 'i' : 'm', i << 2 | (i << 2 < 0x8000u ? 0x10000u : 0)); fclose(o); }
    return bad != 0;
}
