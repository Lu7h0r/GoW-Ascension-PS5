/* v01.01: the EDGE geometry job (jobmod_7868e9b847d1, image 218) from its main function to its return. The largest job
 * of a frame, and only SPUs 0-3 may run it.
 *
 * The job manager loads the module to 0x4000 and enters it at 0xAD98; 0x5110 and 0x51B0 set it up and end in a branch to
 * 0x44E0. From there one job is one mesh segment: its descriptor and tables (0x51D0), the fetches of its streams with
 * their tag waits, the space in the frame's output buffer (0x9080, 0x88B0, 0x4030), the vertex programs the job brings
 * with it (called through a register), the vertex and index loops, and the commands and reports it writes back. The
 * loops had natives already, inside lifted functions (hooks of kind "antes"). What was left was spread thin: about 50
 * lifted functions with their channel writes, calls and interrupt switches, and the runtime between them.
 *
 * The native: edge_rgn_gen.h is 0x44E0 with what it calls (48 functions, 5,700 instructions) made again by
 * tools/spu_region.py from the same instructions: words in plain variables, plain loads and stores, C calls, no steps
 * of the runtime between, all channel commands as they were and in the same order. Left lifted and called, because their
 * loops' natives work on the context's registers: 0x73E0, 0xF538, 0xA880, 0xBBC8, 0xE550, 0xD618, 0xDCB0, 0xCC98, 0x9A60
 * (--direct: by their C names, so their hooks run), and what the job calls through a register (--icall): the vertex
 * programs and the job manager's callbacks. The stage driver's hooks read registers of their callers (0xF538: 0, 3 to 6,
 * 81, 84, 86, 89; 0xA880: 86, 87, 92; 0x73E0: 3 to 14): those are given to them and put back at the end. Its two hooks at
 * the entries of 0x51D0 and 0x9080 (edge_gpu_nt_51d0, edge_gpu_nt_9080) are called at the entries of the region's own.
 *
 * Dead, and not as the lifted code leaves it: the volatile registers (2, 4 to 79) and the stack below the stack pointer.
 * The code after the return (the job manager's, 0xAE44) reads registers 1, 126 and 80 to 82 and a channel. Register 3 is
 * written whole. pc at an assertion (stop) is another one; the assertion still stops the job.
 *
 * It declines (and the lifted code runs) when the stack pointer is not a multiple of 16, one of the module's constants
 * that are built in is not as in the game, the runtime's journal is on, or in the check build's comparison mode
 * (GOWA_EDGE=2: the transfers would be done twice; the hooks inside the lifted functions still compare).
 *
 * A pending SPU interrupt is taken in the lifted functions the region calls, or at the first transfer after it.
 *
 * Off: GOWA_EDGE_OFF=JOB, or live with the lab's "edge disable JOB". Test: tests/run_edge_rgn.sh (its REGEN=1 has the
 * command line that made edge_rgn_gen.h). */
#ifndef GOWA_EDGE_RGN_H
#define GOWA_EDGE_RGN_H
#include "spu_region.h"
/* the stage driver (edge_gpu_light.c), GOWA_EDGE_NT */
int edge_gpu_nt_51d0(spu_context* ctx);
int edge_gpu_nt_9080(spu_context* ctx);
/* the lab's joblog: when a job came to these places of the region (kind 9 of ps3_trace.h) */
#ifndef RGN_TEST
extern volatile int g_ps3_jl_on __attribute__((weak));
static struct { const spu_context* ctx; uint32_t n, w[192]; } s_jm[8];   /* by context: the SPUs' numbers are not each their own */
static uint32_t edge_rgn_slot(const spu_context* ctx)
{
    for (uint32_t i = 0; i < 8u; i++) if (__atomic_load_n(&s_jm[i].ctx, __ATOMIC_RELAXED) == ctx) return i;
    for (uint32_t i = 0; i < 8u; i++) { const spu_context* z = 0; if (__atomic_compare_exchange_n(&s_jm[i].ctx, &z, ctx, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return i; }
    return 8u;
}
static __attribute__((noinline, cold)) void edge_rgn_mark(const spu_context* ctx, uint32_t pc)
{ const uint32_t i = edge_rgn_slot(ctx); if (i < 8u && s_jm[i].n < 96u) { uint32_t* w = &s_jm[i].w[2u * s_jm[i].n++]; w[0] = pc; w[1] = (uint32_t)__rdtsc(); } }
#define EDGE_MARK_PC(p) ((p) == 0x4568 || (p) == 0x45AC || (p) == 0x4690 || (p) == 0x471C || (p) == 0x4838 || (p) == 0x8DA0 || (p) == 0x4928 || (p) == 0x496C || (p) == 0x4A30 || (p) == 0x4A5C \
    || (p) == 0x4AA0 || (p) == 0x4F14 || (p) == 0x4F90 || (p) == 0x5328 || (p) == 0x533C || (p) == 0x5390 || (p) == 0x53B8 || (p) == 0xE4D0 || (p) == 0xE538 || (p) == 0x67C0 \
    || (p) == 0x6858 || (p) == 0x6948 || (p) == 0x6A54 || (p) == 0x6A8C || (p) == 0x53E4 || (p) == 0x5418 || (p) == 0x54A0 || (p) == 0x5500 || (p) == 0x5538 || (p) == 0x5570 \
    || (p) == 0x55C0 || (p) == 0x4B18 || (p) == 0x9128 || (p) == 0x91F8 || (p) == 0x9228 || (p) == 0xBB38 || (p) == 0xC628 || (p) == 0xC340 || (p) == 0xD158 || (p) == 0xC490 \
    || (p) == 0xC9A8 || (p) == 0x5D68 || (p) == 0x84C0 || (p) == 0x9318 || (p) == 0x9360 || (p) == 0xB3D0 || (p) == 0xB2D0 || (p) == 0xB1A8 || (p) == 0x9458 || (p) == 0x9560 \
    || (p) == 0x95B8 || (p) == 0x9678 || (p) == 0x9698 || (p) == 0x971C || (p) == 0x9758 || (p) == 0x9768 || (p) == 0x97CC || (p) == 0x9190 || (p) == 0x462C)
#undef RGN_COV
#define RGN_COV(pc) do { if (EDGE_MARK_PC(pc) && __builtin_expect(&g_ps3_jl_on && g_ps3_jl_on, 0)) edge_rgn_mark(ctx, pc); } while (0)
#endif
/* the index decompression: edge_idx.h, else the lifted function */
#include "edge_idx.h"
#ifdef EDGE_IDX
#ifdef RGN_TEST
static void (*edge_idx_seen)(const spu_context*);   /* the tests: what comes here */
#endif
static __attribute__((noinline)) void edge_idx_dcb0(spu_context* ctx)
{
#ifdef RGN_TEST
    if (edge_idx_seen) edge_idx_seen(ctx);
#endif
    if (edge_idx_on() && edge_idx_run(ctx->ls, ctx->gpr[3]._u32[0] & SPU_LS_MASK, ctx->gpr[4]._u32[0])) { ctx->pc = ctx->gpr[0]._u32[0]; return; }
    jobmod_7868e9b847d1_e6D98_spu_func_0000DCB0(ctx);
}
#define jobmod_7868e9b847d1_e6D98_spu_func_0000DCB0 edge_idx_dcb0
#endif
/* v01.08, LD_IDX_NOTE (rsx_live_draw.c): the culled index list is about to go out (0xC340's transfer): the renderer is told its range here,
 * where the list is at hand. One line in edge_rgn_gen.h, before that transfer (tools/spu_region.py --insert puts it there). */
#ifndef RGN_TEST
#include "ps3emu/ld_idx_note.h"
extern ld_idx_note g_ld_idx_note[LD_IDX_NOTES] __attribute__((weak));
extern volatile int g_ld_idx_note_on __attribute__((weak));
__attribute__((target("avx2"))) static __attribute__((noinline)) void edge_idx_out(const uint8_t* ls, uint32_t lsa, uint32_t ea, uint32_t n)
{
    if (!&g_ld_idx_note_on || g_ld_idx_note_on <= 0 || !n || n > 16384u) return;
    lsa &= 0x3FFFFu;
    if (lsa + 2u * n > 0x40000u) return;
    const uint8_t* const p = ls + lsa;
    const __m256i sw = _mm256_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14, 1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
    uint32_t i = 0, mn = 0xFFFFu, mx = 0;
    if (n >= 16u) {
        __m256i a = _mm256_set1_epi16(-1), b = _mm256_setzero_si256();
        for (; i + 16u <= n; i += 16u) {
            const __m256i v = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(p + 2u * i)), sw);
            a = _mm256_min_epu16(a, v); b = _mm256_max_epu16(b, v);
        }
        const __m128i a2 = _mm_min_epu16(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1));
        const __m128i b2 = _mm_max_epu16(_mm256_castsi256_si128(b), _mm256_extracti128_si256(b, 1));
        mn = (uint32_t)_mm_extract_epi16(_mm_minpos_epu16(a2), 0);
        mx = 0xFFFFu - (uint32_t)_mm_extract_epi16(_mm_minpos_epu16(_mm_xor_si128(b2, _mm_set1_epi16(-1))), 0);
    }
    for (; i < n; i++) { const uint32_t e = ((uint32_t)p[2u * i] << 8) | p[2u * i + 1u]; if (e < mn) mn = e; if (e > mx) mx = e; }
    ld_idx_note* const t = &g_ld_idx_note[LD_IDX_NOTE_AT(ea)];
    __atomic_store_n(&t->ea, 0u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    t->n = n; t->range = mx << 16 | mn; t->when = (uint32_t)(__rdtsc() >> 10);
    __atomic_store_n(&t->ea, ea, __ATOMIC_RELEASE);
}
#define EDGE_IDX_OUT(l, lsa, ea, n) edge_idx_out(l, lsa, ea, n)
#else
#define EDGE_IDX_OUT(l, lsa, ea, n) ((void)0)
#endif
#include "edge_rgn_gen.h"
#undef jobmod_7868e9b847d1_e6D98_spu_func_0000DCB0
#if EDGE_NATIVE_CHECK
#define EDGE_RGN_COMPARING() (g_edge_mode == 2)
#else
#define EDGE_RGN_COMPARING() 0
#endif
/* the lab's joblog (ps3_trace.h): what a job was given and how long it took. Its inputs' list is the last 176 bytes of its
 * buffer set (0x11000 to 0x1CFFF or 0x1D000 to 0x28FFF, the one its matrixes are in). */
extern volatile int g_ps3_jl_on __attribute__((weak));
extern void ps3_jl_put(int kind, const uint32_t* w, uint32_t n) __attribute__((weak));
extern uint8_t* vm_base;
static __attribute__((noinline, cold)) int edge_rgn_logged(spu_context* ctx)
{
    uint32_t w[160]; uint32_t n = 0; const uint8_t* const ls = ctx->ls;
#define JL_BE(p) __builtin_bswap32(*(const uint32_t*)(p))
    const uint32_t mx = JL_BE(ls + 0x106F8) & SPU_LS_MASK, my = JL_BE(ls + 0x106FC) & SPU_LS_MASK, vb = JL_BE(ls + 0x106F4) & SPU_LS_MASK;
    const uint32_t list = mx >= 0x1D000u ? 0x28F50u : 0x1CF50u, hole = JL_BE(ls + 0x10654);
    w[n++] = ctx->spu_id; w[n++] = 0; w[n++] = 0; w[n++] = 0;   /* 1 its cycles, 2 its draw's index address, 3 the record's count */
    for (uint32_t i = 14; i < 40; i++) w[n++] = JL_BE(ls + 0x10610 + 4 * i);
    for (uint32_t i = 0; i < 44; i++) w[n++] = JL_BE(ls + list + 4 * i);
    for (uint32_t i = 0; i < 16; i++) w[n++] = mx ? JL_BE(ls + mx + 4 * i) : 0;
    for (uint32_t i = 0; i < 16; i++) w[n++] = my ? JL_BE(ls + my + 4 * i) : 0;
    for (uint32_t i = 0; i < 40; i++) w[n++] = vb ? JL_BE(ls + (vb & 0x3FFF0u) + 4 * i) : 0;
    w[n++] = mx; w[n++] = my; w[n++] = vb;
#ifndef RGN_TEST
    const uint32_t me = edge_rgn_slot(ctx); if (me < 8u) s_jm[me].n = 0; edge_rgn_mark(ctx, 0x44E0);
#endif
    const unsigned long long t0 = __rdtsc();
    const int r = ergn_run(ctx);
    w[1] = (uint32_t)(__rdtsc() - t0);
    if (hole && vm_base) for (uint32_t i = 0; i < 116; i++) if (JL_BE(vm_base + hole + 4 * i) == 0x0008181Cu) { w[2] = JL_BE(vm_base + hole + 4 * i + 4); break; }
    w[3] = w[4 + 22 - 14] ? JL_BE(ctx->ls + 0x10718) : 0xFFFFFFFFu;
    ps3_jl_put(1, w, n);
#ifndef RGN_TEST
    edge_rgn_mark(ctx, 0xFFFF);
    if (me < 8u) {
    uint32_t m[6 + 192]; m[0] = ctx->spu_id; m[1] = w[1]; m[2] = w[4 + 19 - 14]; m[3] = w[4 + 34 - 14]; m[4] = w[3]; m[5] = w[4 + 22 - 14]; const uint32_t k = s_jm[me].n; memcpy(m + 6, s_jm[me].w, 8u * k); ps3_jl_put(9, m, 6u + 2u * k); __atomic_store_n(&s_jm[me].ctx, 0, __ATOMIC_RELEASE); }
#endif
    return r;
}
static int edge_rgn_44e0(spu_context* ctx)
{
    if (__builtin_expect(&g_ps3_jl_on && g_ps3_jl_on, 0) && ps3_jl_put) return edge_rgn_logged(ctx);
    return EDGE_RGN_COMPARING() ? 0 : ergn_run(ctx);
}
#endif
