/* What the headers tools/spu_region.py writes are made of (that file says what they are): loads and stores of parts of a
 * quadword, the job's own assertion, a call of a function left to the lifted code. For a file that has spu_helpers.h. */
#ifndef GOWA_SPU_REGION_H
#define GOWA_SPU_REGION_H
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <immintrin.h>
#define RGN_I static inline __attribute__((always_inline))
/* tests: which bytes are read and written, which blocks run */
#ifndef RGN_RD
#define RGN_RD(p, n) ((void)0)
#define RGN_WR(p, n) ((void)0)
#endif
#ifndef RGN_COV
#define RGN_COV(pc) ((void)0)
#endif
RGN_I u128 rgn_lq(spu_context* ctx, const uint8_t* ls, uint32_t a) { RGN_RD(ls + (a & 0x3FFF0u), 16); return spu_xls_read(ctx, ls, a); }
RGN_I void rgn_sq(spu_context* ctx, uint8_t* ls, uint32_t a, u128 v) { RGN_WR(ls + (a & 0x3FFF0u), 16); spu_xls_write(ctx, ls, a, v); }
RGN_I uint32_t rgn_l8(const uint8_t* p) { RGN_RD(p, 1); return *p; }
RGN_I uint32_t rgn_l16(const uint8_t* p) { RGN_RD(p, 2); uint16_t w; memcpy(&w, p, 2); return __builtin_bswap16(w); }
RGN_I uint32_t rgn_l32(const uint8_t* p) { RGN_RD(p, 4); uint32_t w; memcpy(&w, p, 4); return __builtin_bswap32(w); }
RGN_I void rgn_s8(uint8_t* p, uint32_t v) { RGN_WR(p, 1); *p = (uint8_t)v; }
RGN_I void rgn_s16(uint8_t* p, uint32_t v) { RGN_WR(p, 2); const uint16_t w = __builtin_bswap16((uint16_t)v); memcpy(p, &w, 2); }
RGN_I void rgn_s32(uint8_t* p, uint32_t v) { RGN_WR(p, 4); const uint32_t w = __builtin_bswap32(v); memcpy(p, &w, 4); }
RGN_I void rgn_s64(uint8_t* p, __m128i v) { RGN_WR(p, 8); const uint64_t w = __builtin_bswap64((uint64_t)_mm_cvtsi128_si64(_mm_shuffle_epi32(v, 1))); memcpy(p, &w, 8); }
/* a word or a half read by rotating its quadword: one that would leave the quadword comes round to its start */
static __attribute__((noinline, cold)) uint32_t rgn_wrap(const uint8_t* ls, uint32_t a, uint32_t n)
{ RGN_RD(ls + (a & 0x3FFF0u), 16); uint32_t v = 0; for (uint32_t k = 0; k < n; k++) v = v << 8 | ls[(a & 0x3FFF0u) + ((a + k) & 15u)]; return v; }
RGN_I uint32_t rgn_l32a(const uint8_t* ls, uint32_t a) { return __builtin_expect((a & 15u) > 12u, 0) ? rgn_wrap(ls, a, 4) : rgn_l32(ls + (a & 0x3FFFFu)); }
RGN_I uint32_t rgn_l16a(const uint8_t* ls, uint32_t a) { return __builtin_expect((a & 15u) > 14u, 0) ? rgn_wrap(ls, a, 2) : rgn_l16(ls + (a & 0x3FFFFu)); }
RGN_I uint32_t rgn_at(uint32_t a, uint32_t o) { return (a & 0x3FFF0u) + ((a + o) & 15u); }
RGN_I uint32_t rgn_l32r(const uint8_t* ls, uint32_t a, uint32_t o) { return rgn_l32a(ls, rgn_at(a, o)); }
RGN_I uint32_t rgn_l16r(const uint8_t* ls, uint32_t a, uint32_t o) { return rgn_l16a(ls, rgn_at(a, o)); }
RGN_I uint32_t rgn_b(int x) { return x ? 0xFFFFFFFFu : 0u; }
RGN_I uint32_t rgn_sel(uint32_t a, uint32_t b, uint32_t c) { return a ^ ((a ^ b) & c); }
RGN_I uint32_t rgn_shl(uint32_t a, uint32_t n) { n &= 63u; return n > 31u ? 0u : a << n; }
#ifdef RGN_CHECK
extern void rgn_elsewhere_failed(uint32_t pc);
#define RGN_NOTE(x) x
#define RGN_ELSEWHERE(a, b, pc) do { if ((((a) ^ (b)) & 0x3FFF0u) == 0) rgn_elsewhere_failed(pc); } while (0)
#else
#define RGN_NOTE(x) ((void)0)
#define RGN_ELSEWHERE(a, b, pc) ((void)0)
#endif
/* --batch: float operations of a run, tested together. rgn_f_*: the host's instruction, as the helpers' fast path
 * (spu_helpers.h, SPU_XFLOAT_RESULT_CHECK: the SPU's float mode is on, round towards zero, denormals 0), -0 made +0; rgn_g_*:
 * -0 stays, for a result that only goes into others of them. `far` keeps the largest magnitude, doubled. RGN_FAR: one was
 * FLT_MAX or above (an overflow, or an operand in the SPU's extended range), the helpers' own test: the run is done again
 * with rgn_o_*, one test each, where only what is out of range goes to the helpers (rgn_x_*, out of line). */
#if defined(SPU_ASSUME_SPU_FP) && defined(SPU_XFLOAT_RESULT_CHECK) && !defined(SPU_XFLOAT_APPROX) && defined(__FMA__)
#ifndef RGN_FORCE   /* tests: 1 = every run again */
#define RGN_FORCE 0
#endif
#define RGN_FAR(m) __builtin_expect(RGN_FORCE || _mm_movemask_epi8(_mm_cmpeq_epi32(_mm_max_epu32(m, _mm_set1_epi32((int)0xFEFFFFFEu)), m)), 0)
#define RGN_HOST 1
RGN_I __m128i rgn_far(__m128i* far, __m128 r) { const __m128i v = _mm_castps_si128(r); *far = _mm_max_epu32(*far, _mm_add_epi32(v, v)); return v; }
RGN_I __m128i rgn_pos0(__m128i v) { return _mm_castps_si128(_mm_add_ps(_mm_castsi128_ps(v), _mm_setzero_ps())); }
#define RGN_P(x) _mm_castsi128_ps(x)
RGN_I __m128i rgn_g_fa(__m128i* far, __m128i a, __m128i b) { return rgn_far(far, _mm_add_ps(RGN_P(a), RGN_P(b))); }
RGN_I __m128i rgn_g_fs(__m128i* far, __m128i a, __m128i b) { return rgn_far(far, _mm_sub_ps(RGN_P(a), RGN_P(b))); }
RGN_I __m128i rgn_g_fm(__m128i* far, __m128i a, __m128i b) { return rgn_far(far, _mm_mul_ps(RGN_P(a), RGN_P(b))); }
RGN_I __m128i rgn_g_fma(__m128i* far, __m128i a, __m128i b, __m128i c) { return rgn_far(far, _mm_fmadd_ps(RGN_P(a), RGN_P(b), RGN_P(c))); }
RGN_I __m128i rgn_g_fms(__m128i* far, __m128i a, __m128i b, __m128i c) { return rgn_far(far, _mm_fmsub_ps(RGN_P(a), RGN_P(b), RGN_P(c))); }
RGN_I __m128i rgn_g_fnms(__m128i* far, __m128i a, __m128i b, __m128i c) { return rgn_far(far, _mm_fnmadd_ps(RGN_P(a), RGN_P(b), RGN_P(c))); }
#else   /* no such fast path: every operation by its helper */
#define RGN_FAR(m) ((void)(m), 0)
RGN_I __m128i rgn_pos0(__m128i v) { return v; }
RGN_I __m128i rgn_g_fa(__m128i* far, __m128i a, __m128i b) { (void)far; return spu_xv(spu_fa(spu_xu(a), spu_xu(b))); }
RGN_I __m128i rgn_g_fs(__m128i* far, __m128i a, __m128i b) { (void)far; return spu_xv(spu_fs(spu_xu(a), spu_xu(b))); }
RGN_I __m128i rgn_g_fm(__m128i* far, __m128i a, __m128i b) { (void)far; return spu_xv(spu_fm(spu_xu(a), spu_xu(b))); }
RGN_I __m128i rgn_g_fma(__m128i* far, __m128i a, __m128i b, __m128i c) { (void)far; return spu_xv(spu_fma(spu_xu(a), spu_xu(b), spu_xu(c))); }
RGN_I __m128i rgn_g_fms(__m128i* far, __m128i a, __m128i b, __m128i c) { (void)far; return spu_xv(spu_fms(spu_xu(a), spu_xu(b), spu_xu(c))); }
RGN_I __m128i rgn_g_fnms(__m128i* far, __m128i a, __m128i b, __m128i c) { (void)far; return spu_xv(spu_fnms(spu_xu(a), spu_xu(b), spu_xu(c))); }
#endif
RGN_I __m128i rgn_f_fa(__m128i* far, __m128i a, __m128i b) { return rgn_pos0(rgn_g_fa(far, a, b)); }
RGN_I __m128i rgn_f_fs(__m128i* far, __m128i a, __m128i b) { return rgn_pos0(rgn_g_fs(far, a, b)); }
RGN_I __m128i rgn_f_fm(__m128i* far, __m128i a, __m128i b) { return rgn_pos0(rgn_g_fm(far, a, b)); }
RGN_I __m128i rgn_f_fma(__m128i* far, __m128i a, __m128i b, __m128i c) { return rgn_pos0(rgn_g_fma(far, a, b, c)); }
RGN_I __m128i rgn_f_fms(__m128i* far, __m128i a, __m128i b, __m128i c) { return rgn_pos0(rgn_g_fms(far, a, b, c)); }
RGN_I __m128i rgn_f_fnms(__m128i* far, __m128i a, __m128i b, __m128i c) { return rgn_pos0(rgn_g_fnms(far, a, b, c)); }
#ifndef RGN_AGAIN
#define RGN_AGAIN(n) ((void)0)
#endif
#ifndef RGN_COLD
#define RGN_COLD static __attribute__((noinline, cold, unused))
#endif
#ifdef SPU__XW     /* (spu_helpers.h: the exact operation, no second test) */
#define RGN_X2(op) return op == 'm' ? spu__xw_fm(a, b) : spu__xw_fa(a, op == 's' ? _mm_xor_si128(b, _mm_set1_epi32((int)0x80000000u)) : b)
#define RGN_X3(p, n) return spu__xw_fma(_mm_xor_si128(a, _mm_set1_epi32((int)p)), b, _mm_xor_si128(c, _mm_set1_epi32((int)n)))
RGN_COLD __m128i rgn_x_fa(__m128i a, __m128i b) { RGN_X2('a'); }
RGN_COLD __m128i rgn_x_fs(__m128i a, __m128i b) { RGN_X2('s'); }
RGN_COLD __m128i rgn_x_fm(__m128i a, __m128i b) { RGN_X2('m'); }
RGN_I __m128i rgn_x_fma(__m128i a, __m128i b, __m128i c) { RGN_X3(0, 0); }
RGN_I __m128i rgn_x_fms(__m128i a, __m128i b, __m128i c) { RGN_X3(0, 0x80000000u); }
RGN_I __m128i rgn_x_fnms(__m128i a, __m128i b, __m128i c) { RGN_X3(0x80000000u, 0); }
#else
RGN_COLD __m128i rgn_x_fa(__m128i a, __m128i b) { return spu_xv(spu_fa(spu_xu(a), spu_xu(b))); }
RGN_COLD __m128i rgn_x_fs(__m128i a, __m128i b) { return spu_xv(spu_fs(spu_xu(a), spu_xu(b))); }
RGN_COLD __m128i rgn_x_fm(__m128i a, __m128i b) { return spu_xv(spu_fm(spu_xu(a), spu_xu(b))); }
RGN_COLD __m128i rgn_x_fma(__m128i a, __m128i b, __m128i c) { return spu_xv(spu_fma(spu_xu(a), spu_xu(b), spu_xu(c))); }
RGN_COLD __m128i rgn_x_fms(__m128i a, __m128i b, __m128i c) { return spu_xv(spu_fms(spu_xu(a), spu_xu(b), spu_xu(c))); }
RGN_COLD __m128i rgn_x_fnms(__m128i a, __m128i b, __m128i c) { return spu_xv(spu_fnms(spu_xu(a), spu_xu(b), spu_xu(c))); }
#endif
/* one operation with its own test: the run done again, and the operations next to an estimate of 1/x (see batch()) */
#define RGN_ONE(op, P, A) RGN_I __m128i rgn_o_##op P { __m128i m = _mm_setzero_si128(), r = rgn_f_##op A; return RGN_FAR(m) ? rgn_x_##op RGN_REST A : r; }
#define RGN_REST(m, ...) (__VA_ARGS__)
RGN_ONE(fa, (__m128i a, __m128i b), (&m, a, b))
RGN_ONE(fs, (__m128i a, __m128i b), (&m, a, b))
RGN_ONE(fm, (__m128i a, __m128i b), (&m, a, b))
RGN_ONE(fma, (__m128i a, __m128i b, __m128i c), (&m, a, b, c))
RGN_ONE(fms, (__m128i a, __m128i b, __m128i c), (&m, a, b, c))
RGN_ONE(fnms, (__m128i a, __m128i b, __m128i c), (&m, a, b, c))
/* shufb of one register twice: bit 4 of the selector is nothing then */
RGN_COLD __m128i rgn_x_shufb1(__m128i a, __m128i c) { return spu_xv(spu_shufb(spu_xu(a), spu_xu(a), spu_xu(c))); }
RGN_I __m128i rgn_shufb1(__m128i a, __m128i c)
{
    if (__builtin_expect(_mm_movemask_epi8(c) != 0, 0)) return rgn_x_shufb1(a, c);     /* a constant in it */
    return _mm_shuffle_epi8(a, _mm_and_si128(_mm_xor_si128(c, _mm_set1_epi8(3)), _mm_set1_epi8(15)));
}
/* cuflt and csflt whose result stays below 2^128 whatever the word: one host conversion and a power of two */
RGN_COLD __m128i rgn_x_cuflt(__m128i a, int i8) { return spu_xv(spu_cuflt(spu_xu(a), i8)); }
RGN_COLD __m128i rgn_x_csflt(__m128i a, int i8) { return spu_xv(spu_csflt(spu_xu(a), i8)); }
RGN_I __m128i rgn_cvt(__m128i a, int e)
{ const __m128 f = _mm_cvtepi32_ps(a); return _mm_castps_si128(e ? _mm_mul_ps(f, _mm_castsi128_ps(_mm_set1_epi32((e + 127) << 23))) : f); }
#ifdef RGN_HOST
#define RGN_CVT(i8) ((i8 & 0xFF) - 155 >= -126 && (i8 & 0xFF) - 155 < 96)
#else
#define RGN_CVT(i8) 0
#endif
RGN_I __m128i rgn_csflt(__m128i a, int i8) { return RGN_CVT(i8) ? rgn_cvt(a, (i8 & 0xFF) - 155) : rgn_x_csflt(a, i8); }
RGN_I __m128i rgn_cuflt(__m128i a, int i8)
{ return RGN_CVT(i8) && !__builtin_expect(_mm_movemask_ps(_mm_castsi128_ps(a)), 0) ? rgn_cvt(a, (i8 & 0xFF) - 155) : rgn_x_cuflt(a, i8); }
/* the float ops with a result of which only the words in l (bit k: word k) are read: the others may be anything, and do not
 * send the op the slow way (a w that is no number, the reciprocal of a zero in a word nobody uses) */
#if defined(SPU_XFLOAT_RESULT_CHECK) && !defined(SPU_XFLOAT_APPROX) && defined(__FMA__)
RGN_I int rgn_fine(__m128 r, int l)
{ return !(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(_mm_and_si128(_mm_castps_si128(r), _mm_set1_epi32(0x7FFFFFFF)), _mm_set1_epi32(0x7F7FFFFE)))) & l); }
#define RGN_FP(x) _mm_castsi128_ps(spu_xv(x))
#define RGN_FN(x) _mm_xor_ps(RGN_FP(x), _mm_set1_ps(-0.0f))
#define RGN_FOP(e, slow) do { if (spu__fp_spu_mode()) { const __m128 r = (e); if (__builtin_expect(rgn_fine(r, l), 1)) return spu_xu(_mm_castps_si128(_mm_add_ps(r, _mm_setzero_ps()))); } return slow; } while (0)
RGN_I u128 rgn_fa(u128 a, u128 b, int l) { RGN_FOP(_mm_add_ps(RGN_FP(a), RGN_FP(b)), spu_fa(a, b)); }
RGN_I u128 rgn_fs(u128 a, u128 b, int l) { RGN_FOP(_mm_add_ps(RGN_FP(a), RGN_FN(b)), spu_fs(a, b)); }
RGN_I u128 rgn_fm(u128 a, u128 b, int l) { RGN_FOP(_mm_mul_ps(RGN_FP(a), RGN_FP(b)), spu_fm(a, b)); }
RGN_I u128 rgn_fma(u128 a, u128 b, u128 c, int l) { RGN_FOP(_mm_fmadd_ps(RGN_FP(a), RGN_FP(b), RGN_FP(c)), spu_fma(a, b, c)); }
RGN_I u128 rgn_fms(u128 a, u128 b, u128 c, int l) { RGN_FOP(_mm_fmadd_ps(RGN_FP(a), RGN_FP(b), RGN_FN(c)), spu_fms(a, b, c)); }
RGN_I u128 rgn_fnms(u128 a, u128 b, u128 c, int l) { RGN_FOP(_mm_fmadd_ps(RGN_FN(a), RGN_FP(b), RGN_FP(c)), spu_fnms(a, b, c)); }
#else
#define rgn_fa(a, b, l) spu_fa(a, b)
#define rgn_fs(a, b, l) spu_fs(a, b)
#define rgn_fm(a, b, l) spu_fm(a, b)
#define rgn_fma(a, b, c, l) spu_fma(a, b, c)
#define rgn_fms(a, b, c, l) spu_fms(a, b, c)
#define rgn_fnms(a, b, c, l) spu_fnms(a, b, c)
#endif
/* the job's own assertion */
static __attribute__((noinline, cold)) void rgn_halt(spu_context* ctx, uint32_t pc)
{ fprintf(stderr, "[spu] HALT-ASSERT heqi pc=0x%05X img=%d\n", (unsigned)pc, ctx->image_id); ctx->pc = pc; ctx->status = SPU_STATUS_STOPPED_BY_HALT; spu_halt(ctx); }
/* a function left to the lifted code */
static __attribute__((noinline, cold)) void rgn_lifted(spu_context* ctx, uint32_t pc, uint32_t ret)
{
    const int32_t si = (int32_t)ctx->image_id; const uint32_t em = ctx->event_mask;
    ctx->event_mask = 0;   /* no interrupt in here either: the context's registers are not the job's */
    ctx->gpr[0] = spu_link(ret); ctx->pc = pc; ctx->host_depth++; g_spu_trampoline_fn = spu_indirect_branch;
    SPU_CALL_END(ctx, ret, si);
    ctx->event_mask = em;
}
/* a function left to the lifted code, called by its C name as the lifted code calls it: its natives' hooks run, and a
 * pending interrupt may be taken in it (the context's r1 is the job's stack pointer; the handler puts every register back) */
RGN_I void rgn_direct(spu_context* ctx, void (*fn)(spu_context*), uint32_t ret)
{
    const int32_t si = (int32_t)ctx->image_id;
    ctx->gpr[0] = spu_link(ret); ctx->host_depth++; fn(ctx); SPU_CALL_END(ctx, ret, si);
}
/* the same for a function whose address the job has in a register */
static __attribute__((noinline)) void rgn_icall(spu_context* ctx, uint32_t pc, uint32_t ret)
{
    const int32_t si = (int32_t)ctx->image_id;
    ctx->gpr[0] = spu_link(ret); ctx->pc = pc; ctx->host_depth++; spu_indirect_branch(ctx); SPU_CALL_END(ctx, ret, si);
}
#endif
