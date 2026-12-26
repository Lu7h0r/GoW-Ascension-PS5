/* What the natives of the two sound jobs share (snd_31107645db58.h, the mixer; snd_3a88c1cb87a9.h, the MP3 decoder).
 *
 * Whole SPU functions done with the host's 256-bit operations, bit for bit what the lifted code leaves:
 *   - a float op of the lifted code is one host instruction in the SPU's float mode (round to zero, denormals 0) whose
 *     result it tests for the SPU's extended range (exponent 255) and frees of -0. Here the same instructions run in
 *     the same order on the same operands; only a value that leaves the float ops is tested and freed of -0:
 *       an operand or a result in the extended range makes an Inf or a NaN on the host, and neither goes away again in
 *       an add, a mul or a fma, so it is in the value that is stored: SND_ACC gathers those, SND_BAD tests them;
 *       a result past 2^128 is made FLT_MAX by the rounding mode, which could hide: it sets MXCSR's sticky overflow
 *       bit, which SND_BAD reads (SND_ENTER has cleared it);
 *       a -0 or +0 operand only decides the sign of a zero result, so freeing the last value is enough.
 *   - on trouble the function has changed nothing that the lifted code does not write again from unchanged inputs (what
 *     is changed in place is kept in a copy and put back): it returns 0 and the lifted code runs.
 *   - ranges of the local store that run into each other in a way the lifted loop would see, a length the loop is not
 *     made for, an address not on its boundary: 0 as well.
 *   - registers that the callers do not read are left alone: each native says which it writes. The volatile registers
 *     (r2-r79) it leaves were checked two ways: every path from every caller's return point to the first write of the
 *     register, in the disassembly, and stretches of whole jobs run with those registers overwritten after each call
 *     (tests/test_snd_poison.c). What reads them: the first pass of the module's software-pipelined loops, whose store
 *     the second pass repeats at the same address (or that goes to a scratch line nothing reads), and the register
 *     save of the error printer. The one loop the game may run for a single pass (the decoder's alias loop) gets them
 *     as the lifted code leaves them (sm_14000, sm_12E00).
 * Tests: tests/run_snd.sh. Off: GOWA_EDGE_OFF=SND (all), or by name (SND/12E00).
 */
#ifndef GOWA_SND_COMMON_H
#define GOWA_SND_COMMON_H
#include <stdint.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_ASSUME_SPU_FP) && defined(SPU_XFLOAT_RESULT_CHECK) && !defined(SPU_XFLOAT_APPROX)
#define SND_NATIVE 1      /* elsewhere every one is a function that returns 0 */
#define SND_INL static inline __attribute__((always_inline))
#define SND_LIKELY(x) __builtin_expect(!!(x), 1)
#define SND_UNLIKELY(x) __builtin_expect(!!(x), 0)

SND_INL __m256i snd_rev(void) { return _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); }
SND_INL __m128i snd_rev1(void) { return _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); }
/* local store <-> floats in order (words big-endian) */
SND_INL __m256 snd_ld8(const uint8_t* p) { return _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)p), snd_rev())); }
SND_INL __m128 snd_ld4(const uint8_t* p) { return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), snd_rev1())); }
SND_INL __m256 snd_ld44(const uint8_t* p, const uint8_t* q)
{ return _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)p)), _mm_loadu_si128((const __m128i*)q), 1), snd_rev())); }
SND_INL void snd_st8(uint8_t* p, __m256 v) { _mm256_storeu_si256((__m256i*)p, _mm256_shuffle_epi8(_mm256_castps_si256(v), snd_rev())); }
SND_INL void snd_st4(uint8_t* p, __m128 v) { _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(_mm_castps_si128(v), snd_rev1())); }
SND_INL void snd_st44(uint8_t* p, uint8_t* q, __m256 v)
{ const __m256i b = _mm256_shuffle_epi8(_mm256_castps_si256(v), snd_rev()); _mm_storeu_si128((__m128i*)p, _mm256_castsi256_si128(b)); _mm_storeu_si128((__m128i*)q, _mm256_extracti128_si256(b, 1)); }
/* a register: word 0 (the preferred one) in lane 0 */
SND_INL __m128 snd_r(const spu_context* c, int r) { return _mm_loadu_ps((const float*)&c->gpr[r]); }
SND_INL __m128i snd_ri(const spu_context* c, int r) { return _mm_loadu_si128((const __m128i*)&c->gpr[r]); }
SND_INL void snd_w(spu_context* c, int r, __m128 v) { _mm_storeu_ps((float*)&c->gpr[r], v); }
SND_INL void snd_wi(spu_context* c, int r, __m128i v) { _mm_storeu_si128((__m128i*)&c->gpr[r], v); }
#define SND_R(c, r) ((c)->gpr[r]._u32[0])
SND_INL __m256 snd_2(__m128 v) { return _mm256_insertf128_ps(_mm256_castps128_ps256(v), v, 1); }
SND_INL __m256 snd_pair(__m128 a, __m128 b) { return _mm256_insertf128_ps(_mm256_castps128_ps256(a), b, 1); }
/* no -0 */
SND_INL __m256 snd_p0(__m256 v) { return _mm256_add_ps(v, _mm256_setzero_ps()); }
SND_INL __m128 snd_p0x(__m128 v) { return _mm_add_ps(v, _mm_setzero_ps()); }

/* MXCSR's sticky overflow bit around a function's float ops. The compiler takes the ops for pure and may move them across
 * a plain _mm_getcsr / _mm_setcsr, so both go through volatile asm: snd_enter before anything is loaded (no load moves
 * above its memory clobber), and snd_bad reads the bit after the gathered value, which every op leads to, is there. */
SND_INL unsigned snd_csr(void) { unsigned v; __asm__ volatile("stmxcsr %0" : "=m"(v) : : "memory"); return v; }
SND_INL void snd_enter(void) { unsigned m = snd_csr(); if (SND_UNLIKELY(m & 0x8u)) { m &= ~0x8u; __asm__ volatile("ldmxcsr %0" : : "m"(m) : "memory"); } }
SND_INL __m256i snd_acc(__m256i acc, __m256 v) { const __m256i i = _mm256_castps_si256(v); return _mm256_max_epu32(acc, _mm256_add_epi32(i, i)); }
SND_INL __m128i snd_accx(__m128i acc, __m128 v) { const __m128i i = _mm_castps_si128(v); return _mm_max_epu32(acc, _mm_add_epi32(i, i)); }
SND_INL int snd_over(__m256i acc) { const __m256i k = _mm256_set1_epi32((int)0xFF000000u); return _mm256_movemask_epi8(_mm256_cmpeq_epi32(_mm256_max_epu32(acc, k), acc)) != 0; }
SND_INL int snd_bad(__m256i acc) { __asm__ volatile("" : "+x"(acc)); return snd_over(acc) || (snd_csr() & 0x8u); }
SND_INL int snd_badx(__m128i acc) { return snd_bad(_mm256_castsi128_si256(acc)); }

/* [a, a + n) and [b, b + m) apart */
SND_INL int snd_apart(uint32_t a, uint32_t n, uint32_t b, uint32_t m) { return a + n <= b || b + m <= a; }
/* a quadword-aligned range inside the local store, clear of the module's code and constants [0x3000, code_end) */
SND_INL int snd_out_ok(uint32_t a, uint32_t n, uint32_t code_end) { return (a & 15) == 0 && a >= code_end && a + n <= SPU_LS_SIZE && a + n > a; }
SND_INL int snd_in_ok(uint32_t a, uint32_t n) { return (a & 15) == 0 && a < SPU_LS_SIZE && a + n <= SPU_LS_SIZE; }
/* the module's constants as they were read off it (n quadwords; k in the local store's byte order) */
SND_INL int snd_same(const uint8_t* p, const uint32_t* k, int words)
{
    __m128i d = _mm_setzero_si128();
    for (int i = 0; i < words; i += 4) d = _mm_or_si128(d, _mm_xor_si128(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 4 * i)), snd_rev1()), _mm_loadu_si128((const __m128i*)(k + i))));
    return _mm_testz_si128(d, d);
}

/* ---- the resampler (mixer 19D00, decoder 14380): r3 step, r4 start (samples, fractions), r5 source, r6 out, r7 count. Leaves r3 = where the next block
 * starts, less its whole samples. out[i] = (x1 t1 + x3 t3) + (x2 t2 + x0 t0), x at source - 12 + 4 floor(p), t the
 * filter for p's next 8 bits; p goes up by 4 steps for each 4 outputs, truncated each time, as the lifted code's. */
static int snd_resample4(spu_context* ctx, const uint32_t table, const uint32_t ka, const uint32_t kb, const uint32_t code_end)
{
    static const uint32_t k0[] = { 0x00010203, 0x10111213, 0x04050607, 0x14151617, 0x08090A0B, 0x18191A1B, 0x0C0D0E0F, 0x1C1D1E1F, 0x04050607, 0x14151617, 0x00010203, 0x10111213, 0x0C0D0E0F, 0x1C1D1E1F, 0x08090A0B, 0x18191A1B,
        0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617, 0x00010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617, 0x0C0D0E0F, 0x10111213, 0x14151617, 0x18191A1B };
    static const uint32_t k1[] = { 0, 0, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0x3F800000, 0x40000000, 0x40400000 };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t out = SND_R(ctx, 6), n = SND_R(ctx, 7), src = SND_R(ctx, 5);
    if (n == 0 || (n & 7) || n > 0x1000 || (src & 3) || src < 16 || src >= SPU_LS_SIZE || !snd_out_ok(out, 4 * n, code_end)) return 0;
    if (!snd_same(ls + ka, k0, 36) || !snd_same(ls + kb, k1, 8)) return 0;
    const __m128 r3 = snd_r(ctx, 3), r4 = snd_r(ctx, 4), step = _mm_permute_ps(r3, 0), p00 = _mm_permute_ps(r4, 0);
    /* positions inside the local store: 0 <= start, 0 <= step, the end below 2^16 samples (so no overflow either) */
    { const float st = _mm_cvtss_f32(r3), p = _mm_cvtss_f32(r4); if (!(st >= 0.0f && p >= 0.0f && st < 65536.0f && p < 65536.0f && st * (float)(n + 8) + p < 65535.0f)) return 0;
      const uint32_t first = src - 12 + 4 * (uint32_t)p, last = src - 12 + 4 * (uint32_t)(st * (float)n + p + 1.0f) + 16;
      if (last > SPU_LS_SIZE || !snd_apart(first, last - first, out, 4 * n)) return 0; }
    const uint8_t *const x = ls + src - 12, *const t = ls + table;
    const __m128 step4 = _mm_mul_ps(_mm_set1_ps(4.0f), step);
    __m128 p0 = _mm_fmadd_ps(_mm_setr_ps(0.0f, 1.0f, 2.0f, 3.0f), step, p00), p1;
    __m256i acc = _mm256_setzero_si256();
    uint8_t* o = ls + out;
    for (uint32_t i = 0; i < n; i += 8, o += 32) {
        p1 = _mm_add_ps(step4, p0);
        const __m256i q = _mm256_cvttps_epi32(_mm256_mul_ps(snd_pair(p0, p1), _mm256_set1_ps(4096.0f)));
        p0 = _mm_add_ps(step4, p1);
        uint32_t a[8] __attribute__((aligned(32))), b[8] __attribute__((aligned(32)));
        _mm256_store_si256((__m256i*)a, _mm256_slli_epi32(_mm256_srli_epi32(q, 12), 2));
        _mm256_store_si256((__m256i*)b, _mm256_and_si256(q, _mm256_set1_epi32(0xFF0)));
#define SND_M(j) _mm256_mul_ps(snd_ld44(x + a[j], x + a[j + 4]), snd_ld44(t + b[j], t + b[j + 4]))
        const __m256 m0 = SND_M(0), m1 = SND_M(1), m2 = SND_M(2), m3 = SND_M(3);
#undef SND_M
        const __m256 u = _mm256_add_ps(_mm256_unpacklo_ps(m0, m1), _mm256_unpackhi_ps(m0, m1));      /* t0 + t2 (0, 1), t1 + t3 (0, 1) */
        const __m256 v = _mm256_add_ps(_mm256_unpacklo_ps(m2, m3), _mm256_unpackhi_ps(m2, m3));
        const __m256 r = snd_p0(_mm256_add_ps(_mm256_shuffle_ps(u, v, 0x44), _mm256_shuffle_ps(u, v, 0xEE)));
        acc = snd_acc(acc, r);
        snd_st8(o, r);
    }
    if (snd_bad(acc)) return 0;
    { u128 s, p; _mm_storeu_ps((float*)&s, step); _mm_storeu_ps((float*)&p, p00);
      const u128 end = spu_fma(s, spu_cuflt(ctx->gpr[7], 155), p);
      ctx->gpr[3] = spu_fs(end, spu_cuflt(spu_cfltu(end, 173), 155)); }
    return 1;
}

/* ---- mono mix (mixer 19280, decoder 14D80): r3 source, r4 destination, r5 count, r6 gain, r7 its step a sample: dst += src * (gain + i step). A gain
 * of 0 that stays 0 leaves at once; so does a null pointer (the lifted code does that one). Leaves r3 = the gain (a vector) after. */
static int snd_ramp_add(spu_context* ctx, const uint32_t ka, const uint32_t code_end)
{
    static const uint32_t k[] = { 0, 0x3F800000, 0x40000000, 0x40400000, 0x40800000, 0x40A00000, 0x40C00000, 0x40E00000, 0x41000000, 0x41100000, 0x41200000, 0x41300000, 0x41400000, 0x41500000, 0x41600000, 0x41700000 };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t src = SND_R(ctx, 3), dst = SND_R(ctx, 4), n = SND_R(ctx, 5);
    if (src == 0 || dst == 0 || n == 0 || (n & 15) || n > 0x1000 || !snd_in_ok(src, 4 * n) || !snd_out_ok(dst, 4 * n, code_end) || !(src == dst || snd_apart(src, 4 * n, dst, 4 * n)) || !snd_same(ls + ka, k, 16)) return 0;
    const __m128 r6 = snd_r(ctx, 6), r7 = snd_r(ctx, 7);
    { const __m128 z = _mm_setzero_ps(); if (_mm_comieq_ss(r6, z) && _mm_comieq_ss(r7, z)) { snd_w(ctx, 3, z); return 1; } }
    const __m256 g = snd_2(_mm_permute_ps(r6, 0)), s = snd_2(_mm_permute_ps(r7, 0)), s16 = _mm256_mul_ps(_mm256_set1_ps(16.0f), s);
    __m256 g0 = _mm256_fmadd_ps(_mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7), s, g), g1 = _mm256_fmadd_ps(_mm256_setr_ps(8, 9, 10, 11, 12, 13, 14, 15), s, g);
    __m256i acc = _mm256_setzero_si256();
    uint8_t keep[0x2000]; if (4 * n > sizeof keep) return 0; memcpy(keep, ls + dst, 4 * (size_t)n);
    const uint8_t* a = ls + src; uint8_t* d = ls + dst;
    for (uint32_t i = 0; i < n; i += 16, a += 64, d += 64) {
        const __m256 r0 = snd_p0(_mm256_fmadd_ps(snd_ld8(a), g0, snd_ld8(d))), r1 = snd_p0(_mm256_fmadd_ps(snd_ld8(a + 32), g1, snd_ld8(d + 32)));
        g0 = _mm256_add_ps(s16, g0); g1 = _mm256_add_ps(s16, g1);
        acc = snd_acc(snd_acc(acc, r0), r1);
        snd_st8(d, r0); snd_st8(d + 32, r1);
    }
    acc = snd_acc(acc, g0);
    if (snd_bad(acc)) { memcpy(ls + dst, keep, 4 * (size_t)n); return 0; }
    snd_w(ctx, 3, snd_p0x(_mm256_castps256_ps128(g0)));
    return 1;
}

/* ---- mono copy with a gain ramp (mixer 1A500, decoder 14700): r3 source (on any word), r4 destination, r5 count, r6
 * gain, r7 its step a sample: dst = src * (gain + i step). Leaves r3 = the gain (a vector) after. */
static int snd_ramp_copy(spu_context* ctx, const uint32_t ka, const uint32_t code_end)
{
    static const uint32_t k[] = { 0, 0x3F800000, 0x40000000, 0x40400000, 0x40800000, 0x40A00000, 0x40C00000, 0x40E00000, 0x41000000, 0x41100000, 0x41200000, 0x41300000, 0x41400000, 0x41500000, 0x41600000, 0x41700000 };
    static const uint32_t ks[] = { 0x00010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617, 0x0C0D0E0F, 0x10111213, 0x14151617, 0x18191A1B };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t src = SND_R(ctx, 3), dst = SND_R(ctx, 4), n = SND_R(ctx, 5);
    /* (the lifted loop loads a pass ahead: a destination that begins inside the source it has still to read is not for this one) */
    if (n == 0 || (n & 15) || n > 0x1000 || (src & 3) || src >= SPU_LS_SIZE || src + 4 * n + 16 > SPU_LS_SIZE || !snd_out_ok(dst, 4 * n, code_end) || !(src == dst || snd_apart(src & ~15u, 4 * n + 80, dst, 4 * n)) || !snd_same(ls + ka, k, 16) || !snd_same(ls + ka + 0x50, ks, 16)) return 0;
    const __m256 g = snd_2(_mm_permute_ps(snd_r(ctx, 6), 0)), s = snd_2(_mm_permute_ps(snd_r(ctx, 7), 0)), s16 = _mm256_mul_ps(_mm256_set1_ps(16.0f), s);
    __m256 g0 = _mm256_fmadd_ps(_mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7), s, g), g1 = _mm256_fmadd_ps(_mm256_setr_ps(8, 9, 10, 11, 12, 13, 14, 15), s, g);
    __m256i acc = _mm256_setzero_si256();
    uint8_t keep[0x2000]; const int same = src == dst; if (4 * n > sizeof keep) return 0; if (same) memcpy(keep, ls + dst, 4 * (size_t)n);
    const uint8_t* a = ls + src; uint8_t* d = ls + dst;
    for (uint32_t i = 0; i < n; i += 16, a += 64, d += 64) {
        const __m256 r0 = snd_p0(_mm256_mul_ps(snd_ld8(a), g0)), r1 = snd_p0(_mm256_mul_ps(snd_ld8(a + 32), g1));
        g0 = _mm256_add_ps(s16, g0); g1 = _mm256_add_ps(s16, g1);
        acc = snd_acc(snd_acc(acc, r0), r1);
        snd_st8(d, r0); snd_st8(d + 32, r1);
    }
    acc = snd_acc(acc, g0);
    if (snd_bad(acc)) { if (same) memcpy(ls + dst, keep, 4 * (size_t)n); return 0; }
    snd_w(ctx, 3, snd_p0x(_mm256_castps256_ps128(g0)));
    return 1;
}

/* ---- interleave (mixer 1EF80, decoder 1A000): r3-r6 four mono blocks (null: silence), r7 out, r8 samples (its low 2 bits dropped), r9 s: frames */
static int snd_weave(spu_context* ctx, const uint32_t ka, const uint32_t code_end)
{
    static const uint32_t k[] = { 0x00010203, 0x10111213, 0x04050607, 0x14151617, 0x08090A0B, 0x18191A1B, 0x0C0D0E0F, 0x1C1D1E1F, 0x04050607, 0x14151617, 0x00010203, 0x10111213, 0x0C0D0E0F, 0x1C1D1E1F, 0x08090A0B, 0x18191A1B, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617 };
    static const uint32_t k2[] = { 0, 0, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0, 0, 0, 3, 0, 0, 0, 0x10, 0, 0, 0 };
    if (SPU_X_IRQ(ctx)) return 0;
    uint8_t* const ls = ctx->ls;
    const uint32_t out = SND_R(ctx, 7), n = SND_R(ctx, 8) & ~3u, s = SND_R(ctx, 9);
    if (n == 0 || n > 0x400 || s > 2) return 0;
    const uint32_t st = 16u << s, len = n * st - (st - 16);
    if (!snd_out_ok(out, len, code_end) || !snd_same(ls + ka, k, 20) || !snd_same(ls + ka + 0x60, k2, 16)) return 0;
    const uint8_t* p[4]; size_t inc[4];
    for (int i = 0; i < 4; i++) { uint32_t a = SND_R(ctx, 3 + i); inc[i] = a ? 16 : 0; if (!a) a = ka + 0x70; else if (!snd_in_ok(a, 4 * n) || !snd_apart(a, 4 * n, out, len)) return 0; p[i] = ls + a; }
    uint8_t* o = ls + out;
    for (uint32_t i = 0; i < n; i += 4, o += 4 * st) {
        const __m128i a = _mm_loadu_si128((const __m128i*)p[0]), b = _mm_loadu_si128((const __m128i*)p[1]), c = _mm_loadu_si128((const __m128i*)p[2]), d = _mm_loadu_si128((const __m128i*)p[3]);
        p[0] += inc[0]; p[1] += inc[1]; p[2] += inc[2]; p[3] += inc[3];
        const __m128i ab = _mm_unpacklo_epi32(a, b), AB = _mm_unpackhi_epi32(a, b), cd = _mm_unpacklo_epi32(c, d), CD = _mm_unpackhi_epi32(c, d);
        _mm_storeu_si128((__m128i*)o, _mm_unpacklo_epi64(ab, cd)); _mm_storeu_si128((__m128i*)(o + st), _mm_unpackhi_epi64(ab, cd));
        _mm_storeu_si128((__m128i*)(o + 2 * st), _mm_unpacklo_epi64(AB, CD)); _mm_storeu_si128((__m128i*)(o + 3 * st), _mm_unpackhi_epi64(AB, CD));
    }
    return 1;
}

/* ---- deinterleave (mixer 1F080, decoder 1A100): r3 frames, r4-r7 four mono blocks (null: to the module's sink line, ka + 70), r8 samples, r9 s */
static int snd_unweave(spu_context* ctx, const uint32_t ka, const uint32_t code_end)
{
    static const uint32_t k[] = { 0x00010203, 0x10111213, 0x04050607, 0x14151617, 0x08090A0B, 0x18191A1B, 0x0C0D0E0F, 0x1C1D1E1F, 0x04050607, 0x14151617, 0x00010203, 0x10111213, 0x0C0D0E0F, 0x1C1D1E1F, 0x08090A0B, 0x18191A1B, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x14151617 };
    static const uint32_t k1[] = { 0, 0, 0xFFFFFFFF, 0xFFFFFFFF }, k2[] = { 3, 0, 0, 0, 0x10, 0, 0, 0 };
    if (SPU_X_IRQ(ctx)) return 0;
    uint8_t* const ls = ctx->ls;
    const uint32_t src = SND_R(ctx, 3), n = SND_R(ctx, 8) & ~3u, s = SND_R(ctx, 9);
    if (n == 0 || n > 0x400 || s > 2) return 0;
    const uint32_t st = 16u << s, len = n * st - (st - 16);
    if (!snd_in_ok(src, len) || !snd_same(ls + ka, k, 20) || !snd_same(ls + ka + 0x60, k1, 4) || !snd_same(ls + ka + 0x80, k2, 8)) return 0;
    uint8_t* p[4]; size_t inc[4]; uint32_t ad[4];
    for (int i = 0; i < 4; i++) { uint32_t a = SND_R(ctx, 4 + i); ad[i] = a; inc[i] = a ? 16 : 0; if (!a) a = ka + 0x70; else if (!snd_out_ok(a, 4 * n, code_end) || !snd_apart(a, 4 * n, src, len)) return 0; p[i] = ls + a;
        for (int j = 0; j < i; j++) if (a != ka + 0x70 && ad[j] && !snd_apart(a, 4 * n, ad[j], 4 * n)) return 0; }
    const uint8_t* q = ls + src;
    for (uint32_t i = 0; i < n; i += 4, q += 4 * st) {
        const __m128i a = _mm_loadu_si128((const __m128i*)q), b = _mm_loadu_si128((const __m128i*)(q + st)), c = _mm_loadu_si128((const __m128i*)(q + 2 * st)), d = _mm_loadu_si128((const __m128i*)(q + 3 * st));
        const __m128i ab = _mm_unpacklo_epi32(a, b), AB = _mm_unpackhi_epi32(a, b), cd = _mm_unpacklo_epi32(c, d), CD = _mm_unpackhi_epi32(c, d);
        /* the lifted code's order: 0, 2, 1, 3 (the sink keeps the last) */
        _mm_storeu_si128((__m128i*)p[0], _mm_unpacklo_epi64(ab, cd)); _mm_storeu_si128((__m128i*)p[2], _mm_unpacklo_epi64(AB, CD));
        _mm_storeu_si128((__m128i*)p[1], _mm_unpackhi_epi64(ab, cd)); _mm_storeu_si128((__m128i*)p[3], _mm_unpackhi_epi64(AB, CD));
        p[0] += inc[0]; p[1] += inc[1]; p[2] += inc[2]; p[3] += inc[3];
    }
    return 1;
}

/* ---- a biquad (mixer 1A200, decoder 14A80), 4 channels at once: r3 its block (<< s: a1 0, a2 10, b0 20, b1 30, b2 40, x[-2] 50, x[-1] 60,
 * y[-2] 70, y[-1] 80, "does nothing" 90), r4 in, r5 out, r6 frames, r7 s.
 *   y = ((b0 x + b1 x[-1] + b2 x[-2]) - a2 y[-2]) - a1 y[-1], in that order.
 * The lifted loop's first pass stores 8 quadwords of what its registers held to a scratch area (the mixer's 23A90-23B90,
 * the decoder's 1F640-1F740, read by nothing in the modules); the native does not. */
static int snd_biquad(spu_context* ctx, const uint32_t ka, const uint32_t code_end)
{
    static const uint32_t k[] = { 0, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80, 0x80, 0x80, 0x80, 0x90, 0, 0, 0 };
    if (SPU_X_IRQ(ctx) || !snd_same(ctx->ls + ka, k, 16)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t st0 = SND_R(ctx, 3), in = SND_R(ctx, 4), out = SND_R(ctx, 5), n = SND_R(ctx, 6), s = SND_R(ctx, 7);
    if (s > 1 || n == 0 || (n & 7) || n > 0x400) return 0;
    const uint32_t st = 16u << s, len = n * st - (st - 16), bl = 0x90u << s;
    if (!snd_out_ok(st0, bl + 16, code_end) || !snd_in_ok(in, len) || !snd_out_ok(out, len, code_end) || !(in == out || snd_apart(in, len, out, len)) || !snd_apart(st0, bl + 16, in, len) || !snd_apart(st0, bl + 16, out, len)) return 0;
    uint8_t* const f = ls + st0;
    { const __m128i q = _mm_loadu_si128((const __m128i*)(f + bl)); if (in == out && _mm_testz_si128(q, q)) return 1; }
    const __m128 a1 = snd_ld4(f), a2 = snd_ld4(f + (0x10u << s));
    const __m256 b0 = snd_2(snd_ld4(f + (0x20u << s))), b1 = snd_2(snd_ld4(f + (0x30u << s))), b2 = snd_2(snd_ld4(f + (0x40u << s)));
    __m256 xp = snd_pair(snd_ld4(f + (0x50u << s)), snd_ld4(f + (0x60u << s)));
    __m128 y2 = snd_ld4(f + (0x70u << s)), y1 = snd_ld4(f + (0x80u << s));
    __m128i acc = _mm_setzero_si128();
    uint8_t keep[0x2000]; if (len > sizeof keep) return 0; if (in == out) memcpy(keep, ls + out, len);
    const uint8_t* p = ls + in; uint8_t* o = ls + out;
    const uint8_t* const e = p + (size_t)n * st;
    __m128 z1 = y1;
    for (; p < e; p += 2 * st, o += 2 * st) {
        const __m256 x = snd_ld44(p, p + st), x1 = _mm256_permute2f128_ps(xp, x, 0x21);
        const __m256 t = _mm256_fmadd_ps(xp, b2, _mm256_fmadd_ps(x1, b1, _mm256_mul_ps(b0, x)));
        xp = x;
        y2 = _mm_fnmadd_ps(y1, a1, _mm_fnmadd_ps(y2, a2, _mm256_castps256_ps128(t)));
        y1 = _mm_fnmadd_ps(y2, a1, _mm_fnmadd_ps(y1, a2, _mm256_extractf128_ps(t, 1)));
        const __m128 z2 = snd_p0x(y2); z1 = snd_p0x(y1);
        acc = snd_accx(snd_accx(acc, z2), z1);
        snd_st4(o, z2); snd_st4(o + st, z1);
        y2 = z2;            /* (only its zero's sign: the same value) */
    }
    if (snd_badx(acc)) { if (in == out) memcpy(ls + out, keep, len); return 0; }
    snd_st4(f + (0x50u << s), _mm256_castps256_ps128(xp)); snd_st4(f + (0x60u << s), _mm256_extractf128_ps(xp, 1));
    snd_st4(f + (0x70u << s), y2); snd_st4(f + (0x80u << s), z1);
    return 1;
}
#endif
#endif
