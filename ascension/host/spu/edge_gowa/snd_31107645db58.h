/* The mixer job (jobmod_31107645db58_e16A80): its sample loops as whole functions, 256 bits wide. See snd_common.h
 * for the rules. Buffers are blocks of 128 or 256 samples; "frames" are quadwords (4 channels), a stride of 16 << s.
 *   19D00  resampler: 4-tap filter, 256 phases (table at 228D0)      19280  dst += src * gain ramp
 *   1A080  resampler: nearest sample                                 1A680  dst = src * gain ramp (frames)
 *   1A200  biquad, 4 channels at once                                1EF80  4 mono blocks -> frames
 *   4F30   envelope of |x| (attack / release), with its min and max  1F080  frames -> 4 mono blocks
 *   50D0   the same of x * x                                         19780  the reverb's 16-point Hadamard mix
 *   5268   envelope -> gain (log2, threshold, ratio, exp2)           58C8   4 x 4 mix matrix added to frames
 *   4A78   dst = src * (gain * a + b)
 */
#ifndef GOWA_SND_31107645DB58_H
#define GOWA_SND_31107645DB58_H
#include "snd_common.h"
#ifdef SND_NATIVE
#define SA_CODE_END 0x24000u     /* code and constants: nothing the natives write may lie in them */

/* the functions both jobs have (snd_common.h) */
static int sa_19D00(spu_context* ctx) { return snd_resample4(ctx, 0x228D0, 0x238F0, 0x23A00, SA_CODE_END); }
static int sa_19280(spu_context* ctx) { return snd_ramp_add(ctx, 0x22680, SA_CODE_END); }
static int sa_1A500(spu_context* ctx) { return snd_ramp_copy(ctx, 0x23BD0, SA_CODE_END); }
static int sa_1EF80(spu_context* ctx) { return snd_weave(ctx, 0x23D00, SA_CODE_END); }
static int sa_1F080(spu_context* ctx) { return snd_unweave(ctx, 0x23DA0, SA_CODE_END); }
static int sa_1A200(spu_context* ctx) { return snd_biquad(ctx, 0x23B90, SA_CODE_END); }

/* ---- 1A080: r3 step, r4 start, r5 source, r6 out, r7 count: out[i] = source[floor(p)]. Leaves r3 = the end's fraction. */
static int sa_1A080(spu_context* ctx)
{
    static const uint32_t k[] = { 0, 0x3F800000, 0x40000000, 0x40400000, 0x40800000, 0x40A00000, 0x40C00000, 0x40E00000, 0, 0, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0, 0, 0, 0, 0, 0xFFFFFFFF };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t out = SND_R(ctx, 6), n = SND_R(ctx, 7), src = SND_R(ctx, 5);
    /* 8: the lifted loop leaves after its first pass, whose stores are not samples yet */
    if (n < 16 || (n & 7) || n > 0x1000 || (src & 3) || src >= SPU_LS_SIZE || !snd_out_ok(out, 4 * n, SA_CODE_END) || !snd_same(ls + 0x23A40, k, 20)) return 0;
    const __m128 r3 = snd_r(ctx, 3), r4 = snd_r(ctx, 4), step = _mm_permute_ps(r3, 0), p00 = _mm_permute_ps(r4, 0);
    { const float st = _mm_cvtss_f32(r3), p = _mm_cvtss_f32(r4); if (!(st >= 0.0f && p >= 0.0f && st < 65536.0f && p < 65536.0f && st * (float)(n + 8) + p < 65535.0f)) return 0;
      const uint32_t first = src + 4 * (uint32_t)p, last = src + 4 * (uint32_t)(st * (float)n + p + 1.0f) + 4;
      if (last > SPU_LS_SIZE || !snd_apart(first, last - first, out, 4 * n)) return 0; }
    const uint8_t* const x = ls + src;
    const __m256 s = snd_2(step), step8 = _mm256_mul_ps(s, _mm256_set1_ps(8.0f));
    __m256 p = _mm256_fmadd_ps(_mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7), s, snd_2(p00));
    uint8_t* o = ls + out;
    for (uint32_t i = 0; i < n; i += 8, o += 32) {
        const __m256i q = _mm256_cvttps_epi32(p);
        p = _mm256_add_ps(step8, p);
        uint32_t a[8] __attribute__((aligned(32))); _mm256_store_si256((__m256i*)a, q);
        if (a[7] - a[0] == 7) {          /* the positions go up: eight in a row, mostly */
            const __m256i d = _mm256_sub_epi32(q, _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7));
            if (SND_LIKELY(_mm256_testc_si256(_mm256_cmpeq_epi32(d, _mm256_broadcastd_epi32(_mm256_castsi256_si128(d))), _mm256_set1_epi32(-1)))) { _mm256_storeu_si256((__m256i*)o, _mm256_loadu_si256((const __m256i*)(x + 4 * (size_t)a[0]))); continue; }
        }
        for (int j = 0; j < 8; j++) { uint32_t w; memcpy(&w, x + 4 * (size_t)a[j], 4); memcpy(o + 4 * j, &w, 4); }
    }
    { const u128 end = spu_fma(ctx->gpr[3], spu_cuflt(ctx->gpr[7], 155), ctx->gpr[4]); ctx->gpr[3] = spu_fs(end, spu_cuflt(spu_cfltu(end, 173), 155)); }
    return 1;
}

/* ---- 1A680: r3 source, r4 destination, r5 frames, r6 gain (4 channels), r7 its step a frame, r8 s. Leaves r3 = the gain after. */
static int sa_1A680(spu_context* ctx)
{
    static const uint32_t k[] = { 0x40000000, 0x40000000, 0x40000000, 0x40000000, 0x40400000, 0x40400000, 0x40400000, 0x40400000, 0x40800000, 0x40800000, 0x40800000, 0x40800000 };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t src = SND_R(ctx, 3), dst = SND_R(ctx, 4), n = SND_R(ctx, 5), s = SND_R(ctx, 8);
    if (n == 0 || (n & 3) || n > 0x400 || s > 1) return 0;
    const uint32_t st = 16u << s, len = n * st - (st - 16);
    if (!snd_in_ok(src, len) || !snd_out_ok(dst, len, SA_CODE_END) || !(src == dst || snd_apart(src, len, dst, len)) || !snd_same(ls + 0x23C60, k, 12)) return 0;
    const __m128 g = snd_r(ctx, 6), h = snd_r(ctx, 7);
    __m256 g0 = snd_pair(g, _mm_add_ps(h, g)), g1 = snd_pair(_mm_fmadd_ps(h, _mm_set1_ps(2.0f), g), _mm_fmadd_ps(h, _mm_set1_ps(3.0f), g));
    const __m256 h4 = snd_2(_mm_mul_ps(_mm_set1_ps(4.0f), h));
    __m256i acc = _mm256_setzero_si256();
    uint8_t keep[0x2000]; if (len > sizeof keep) return 0; if (src == dst) memcpy(keep, ls + dst, len);
    const uint8_t* a = ls + src; uint8_t* d = ls + dst;
    for (uint32_t i = 0; i < n; i += 4, a += 4 * st, d += 4 * st) {
        const __m256 r0 = snd_p0(_mm256_mul_ps(g0, snd_ld44(a, a + st))), r1 = snd_p0(_mm256_mul_ps(g1, snd_ld44(a + 2 * st, a + 3 * st)));
        g0 = _mm256_add_ps(g0, h4); g1 = _mm256_add_ps(g1, h4);
        acc = snd_acc(snd_acc(acc, r0), r1);
        snd_st44(d, d + st, r0); snd_st44(d + 2 * st, d + 3 * st, r1);
    }
    acc = snd_acc(acc, g0);
    if (snd_bad(acc)) { if (src == dst) memcpy(ls + dst, keep, len); return 0; }
    /* r3: the gain of the pass that leaves, as the lifted code has it: the register itself, or a sum */
    snd_w(ctx, 3, snd_p0x(_mm256_castps256_ps128(g0)));
    return 1;
}

/* ---- 19780: r3-r6 in, r7-r10 out, r11 quadwords, r12 scale: a 16-point Hadamard transform of each 4 x 4 samples, times scale / 4 */
static int sa_19780(spu_context* ctx)
{
    static const uint32_t k[] = { 0x00010203, 0x08090A0B, 0x10111213, 0x18191A1B, 0x04050607, 0x0C0D0E0F, 0x14151617, 0x1C1D1E1F };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t n = SND_R(ctx, 11);
    if (n == 0 || (n & 1) || n > 0x400 || !snd_same(ls + 0x227D0, k, 8)) return 0;
    uint32_t in[4], out[4]; uint8_t* o[4]; const uint8_t* a[4];
    for (int i = 0; i < 4; i++) { in[i] = SND_R(ctx, 3 + i); out[i] = SND_R(ctx, 7 + i); if (!snd_in_ok(in[i], 16 * n) || !snd_out_ok(out[i], 16 * n, SA_CODE_END)) return 0; a[i] = ls + in[i]; o[i] = ls + out[i]; }
    for (int i = 0; i < 4; i++) { for (int j = 0; j < 4; j++) if (!snd_apart(in[i], 16 * n, out[j], 16 * n)) return 0; for (int j = 0; j < i; j++) if (!snd_apart(out[i], 16 * n, out[j], 16 * n)) return 0; }
    const __m256 g = snd_2(_mm_mul_ps(_mm_set1_ps(0.25f), _mm_permute_ps(snd_r(ctx, 12), 0)));
    __m256i acc = _mm256_setzero_si256();
#define SA_EV(a, b) _mm256_shuffle_ps((a), (b), 0x88)
#define SA_OD(a, b) _mm256_shuffle_ps((a), (b), 0xDD)
    for (uint32_t i = 0; i < 16 * n; i += 32) {
        const __m256 x0 = snd_ld8(a[0] + i), x1 = snd_ld8(a[1] + i), x2 = snd_ld8(a[2] + i), x3 = snd_ld8(a[3] + i);
        const __m256 e0 = SA_EV(x0, x1), d0 = SA_OD(x0, x1), e1 = SA_EV(x2, x3), d1 = SA_OD(x2, x3);
        const __m256 s0 = _mm256_add_ps(d0, e0), t0 = _mm256_sub_ps(e0, d0), s1 = _mm256_add_ps(e1, d1), t1 = _mm256_sub_ps(e1, d1);
        const __m256 e2 = SA_EV(s0, s1), d2 = SA_OD(s0, s1), e3 = SA_EV(t0, t1), d3 = SA_OD(t0, t1);
        const __m256 s2 = _mm256_add_ps(d2, e2), t2 = _mm256_sub_ps(e2, d2), s3 = _mm256_add_ps(e3, d3), t3 = _mm256_sub_ps(e3, d3);
        const __m256 e4 = SA_EV(s2, s3), d4 = SA_OD(s2, s3), e5 = SA_EV(t2, t3), d5 = SA_OD(t2, t3);
        const __m256 s4 = _mm256_add_ps(d4, e4), t4 = _mm256_sub_ps(e4, d4), s5 = _mm256_add_ps(e5, d5), t5 = _mm256_sub_ps(e5, d5);
        const __m256 e6 = SA_EV(s4, s5), d6 = SA_OD(s4, s5), e7 = SA_EV(t4, t5), d7 = SA_OD(t4, t5);
        const __m256 r0 = snd_p0(_mm256_mul_ps(_mm256_add_ps(d6, e6), g)), r2 = snd_p0(_mm256_mul_ps(g, _mm256_sub_ps(e6, d6))), r1 = snd_p0(_mm256_mul_ps(_mm256_add_ps(e7, d7), g)), r3 = snd_p0(_mm256_mul_ps(_mm256_sub_ps(e7, d7), g));
        acc = snd_acc(snd_acc(snd_acc(snd_acc(acc, r0), r1), r2), r3);
        snd_st8(o[0] + i, r0); snd_st8(o[1] + i, r1); snd_st8(o[2] + i, r2); snd_st8(o[3] + i, r3);
    }
    return !snd_bad(acc);
}

/* ---- 58C8: r3 source frames, r4 destination frames, r5 frames (rounded down to 4), r6-r9 the gains (a vector of 4
 * output channels for each input channel): dst += sum of g[c] * src[c]. All four 0: leaves with r3 = 0; else r3 = r6. */
static int sa_58C8(spu_context* ctx)
{
    static const uint32_t k[] = { 0 };
    (void)k;
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t src = SND_R(ctx, 3), dst = SND_R(ctx, 4), n = SND_R(ctx, 5) & ~3u, sp = SND_R(ctx, 1);
    const __m128 g0 = snd_r(ctx, 6), g1 = snd_r(ctx, 7), g2 = snd_r(ctx, 8), g3 = snd_r(ctx, 9), z = _mm_setzero_ps();
    if ((int32_t)SND_R(ctx, 5) < 0 || (sp & 15) || sp < SA_CODE_END + 0x40 || sp > SPU_LS_SIZE - 16) return 0;
    if (_mm_movemask_ps(_mm_and_ps(_mm_and_ps(_mm_cmpeq_ps(g0, z), _mm_cmpeq_ps(g1, z)), _mm_and_ps(_mm_cmpeq_ps(g2, z), _mm_cmpeq_ps(g3, z)))) == 15) {
        snd_st4(ls + sp - 0x30, snd_r(ctx, 1)); snd_wi(ctx, 3, _mm_setzero_si128()); return 1;
    }
    if (n == 0 || n > 0x400 || !snd_in_ok(src, 16 * n) || !snd_out_ok(dst, 16 * n, SA_CODE_END) || !snd_apart(src, 16 * n, dst, 16 * n) || !snd_apart(dst, 16 * n, sp - 0x30, 16) || !snd_apart(src, 16 * n, sp - 0x30, 16)) return 0;
    const __m256 a = snd_2(g0), b = snd_2(g1), c = snd_2(g2), d = snd_2(g3);
    __m256i acc = _mm256_setzero_si256();
    uint8_t keep[0x2000]; if (16 * n > sizeof keep) return 0; memcpy(keep, ls + dst, 16 * (size_t)n);
    const uint8_t* p = ls + src; uint8_t* o = ls + dst;
    for (uint32_t i = 0; i < n; i += 4, p += 64, o += 64) {
        const __m256 x = snd_ld8(p), y = snd_ld8(p + 32);
        const __m256 u = _mm256_fmadd_ps(d, _mm256_permute_ps(x, 0xFF), _mm256_fmadd_ps(c, _mm256_permute_ps(x, 0xAA), _mm256_fmadd_ps(b, _mm256_permute_ps(x, 0x55), _mm256_mul_ps(a, _mm256_permute_ps(x, 0)))));
        const __m256 v = _mm256_fmadd_ps(d, _mm256_permute_ps(y, 0xFF), _mm256_fmadd_ps(c, _mm256_permute_ps(y, 0xAA), _mm256_fmadd_ps(b, _mm256_permute_ps(y, 0x55), _mm256_mul_ps(a, _mm256_permute_ps(y, 0)))));
        const __m256 r0 = snd_p0(_mm256_add_ps(snd_ld8(o), u)), r1 = snd_p0(_mm256_add_ps(snd_ld8(o + 32), v));
        acc = snd_acc(snd_acc(acc, r0), r1);
        snd_st8(o, r0); snd_st8(o + 32, r1);
    }
    if (snd_bad(acc)) { memcpy(ls + dst, keep, 16 * (size_t)n); return 0; }
    snd_st4(ls + sp - 0x30, snd_r(ctx, 1));     /* the frame's back chain, as the lifted code leaves it below the stack */
    snd_w(ctx, 3, g0);
    return 1;
}

/* ---- 4F30, 50D0: r3 in, r4 out, r5 frames (rounded up to 4), r6 s, r7 -> the falling factor, r8 -> the rising one,
 * r9 -> the envelope, r10 -> where the largest goes, r11 -> the smallest (null: nowhere).
 *   x = |in| (4F30) or in * in (50D0); e = (e - x) * (x > e ? *r7 : *r8) + x */
SND_INL int sa_env(spu_context* ctx, const int sq)
{
    static const uint32_t sg[] = { 0x80000000, 0x80000000, 0x80000000, 0x80000000 };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t in = SND_R(ctx, 3), out = SND_R(ctx, 4), n = (SND_R(ctx, 5) + 3) & ~3u, s = SND_R(ctx, 6);
    const uint32_t c0 = SND_R(ctx, 7), c1 = SND_R(ctx, 8), pe = SND_R(ctx, 9), hi = SND_R(ctx, 10), lo = SND_R(ctx, 11);
    if (SND_R(ctx, 5) == 0 || SND_R(ctx, 5) > 0x400 || s > 2) return 0;
    const uint32_t st = 16u << s, len = n * st - (st - 16);
    if (!snd_in_ok(in, len) || !snd_out_ok(out, len, SA_CODE_END) || !(in == out || snd_apart(in, len, out, len)) || !snd_in_ok(c0, 16) || !snd_in_ok(c1, 16) || !snd_out_ok(pe, 16, SA_CODE_END) || !snd_apart(pe, 16, out, len) || !snd_apart(pe, 16, in, len) ||
        (hi && (!snd_out_ok(hi, 16, SA_CODE_END) || !snd_apart(hi, 16, out, len) || hi == pe)) || (lo && (!snd_out_ok(lo, 16, SA_CODE_END) || !snd_apart(lo, 16, out, len) || lo == pe)) || (!sq && !snd_same(ls + 0x22580, sg, 4))) return 0;
    const __m128 kr = snd_ld4(ls + c0), kf = snd_ld4(ls + c1), ab = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    __m128 e = snd_ld4(ls + pe), z = e, mx = _mm_setzero_ps(), mn = _mm_castsi128_ps(_mm_set1_epi32(0x501502F9));
    __m128i acc = _mm_setzero_si128();
    uint8_t keep[0x2000]; if (len > sizeof keep) return 0; if (in == out) memcpy(keep, ls + out, len);
    const uint8_t* p = ls + in; uint8_t* o = ls + out;
    for (uint32_t i = 0; i < n; i++, p += st, o += st) {
        const __m128 q = snd_ld4(p), x = sq ? _mm_mul_ps(q, q) : _mm_and_ps(q, ab);
        const __m128 k = _mm_blendv_ps(kf, kr, _mm_cmpgt_ps(x, e));
        e = _mm_fmadd_ps(k, _mm_sub_ps(e, x), x);
        z = snd_p0x(e);
        acc = snd_accx(acc, z);
        mx = _mm_max_ps(z, mx); mn = _mm_min_ps(z, mn);
        snd_st4(o, z);
    }
    /* the factor not taken is not looked at here; the lifted code computes both. Neither can matter to it unless it is
     * out of range: then the lifted code runs */
    if (snd_badx(snd_accx(snd_accx(acc, kr), kf))) { if (in == out) memcpy(ls + out, keep, len); return 0; }
    snd_st4(ls + pe, z);
    if (hi) snd_st4(ls + hi, mx);
    if (lo) snd_st4(ls + lo, mn);
    return 1;
}
static int sa_4F30(spu_context* ctx) { return sa_env(ctx, 0); }
static int sa_50D0(spu_context* ctx) { return sa_env(ctx, 1); }

/* ---- 5268: r3 levels, r4 gains out, r5 frames (rounded up to 4), r6 s, r7 -> threshold (4 channels, dB / 3.01), r8 ->
 * slope, r9 (a byte) levels are squares already. gain = 2 ^ max(slope * over(level), -126.99..) */
static int sa_5268w(spu_context* ctx)
{
    static const uint32_t sg[] = { 0x80000000, 0x80000000, 0x80000000, 0x80000000 };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t in = SND_R(ctx, 3), out = SND_R(ctx, 4), n = (SND_R(ctx, 5) + 3) & ~3u, s = SND_R(ctx, 6), c0 = SND_R(ctx, 7), c1 = SND_R(ctx, 8);
    if (SND_R(ctx, 5) == 0 || SND_R(ctx, 5) > 0x400 || s > 2) return 0;
    const uint32_t st = 16u << s, len = n * st - (st - 16);
    if (!snd_in_ok(in, len) || !snd_out_ok(out, len, SA_CODE_END) || !(in == out || snd_apart(in, len, out, len)) || !snd_in_ok(c0, 16) || !snd_in_ok(c1, 16) || !snd_same(ls + 0x22580, sg, 4)) return 0;
#define SA_C(x) _mm256_castsi256_ps(_mm256_set1_epi32((int)(x)))
    const __m128 k = _mm_castsi128_ps(_mm_set1_epi32((SND_R(ctx, 9) & 0xFF) ? 0x3E2A152D : 0x3EAA152D));
    const __m256 slope = snd_p0(snd_2(_mm_mul_ps(snd_ld4(ls + c1), k))), thr = _mm256_xor_ps(snd_2(snd_ld4(ls + c0)), SA_C(0x80000000)), zero = _mm256_setzero_ps(), one = SA_C(0x3F800000), low = SA_C(0xC2FDFFFE);
    const __m256 up = _mm256_cmp_ps(slope, zero, _CMP_GT_OQ);
    __m256i acc = snd_acc(snd_acc(_mm256_setzero_si256(), slope), thr);
    uint8_t keep[0x2000]; if (len > sizeof keep) return 0; if (in == out) memcpy(keep, ls + out, len);
    const uint8_t* p = ls + in; uint8_t* o = ls + out;
    for (uint32_t i = 0; i < n; i += 2, p += 2 * st, o += 2 * st) {
        const __m256i x = _mm256_castps_si256(snd_ld44(p, p + st));
        const __m256 m = _mm256_or_ps(_mm256_castsi256_ps(_mm256_and_si256(x, _mm256_set1_epi32(0x7FFFFF))), one);
        const __m256 ex = _mm256_cvtepi32_ps(_mm256_sub_epi32(_mm256_srli_epi32(_mm256_slli_epi32(x, 1), 24), _mm256_set1_epi32(127)));
        const __m256 l = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_fmadd_ps(m, SA_C(0x3E515A4B), SA_C(0xBF8649E8)), m, SA_C(0x401221A2)), _mm256_sub_ps(m, one), ex);
        const __m256 v = _mm256_fmadd_ps(l, SA_C(0x4040A8C1), thr);
        const __m256 w = _mm256_mul_ps(_mm256_andnot_ps(_mm256_xor_ps(up, _mm256_cmp_ps(v, zero, _CMP_LT_OQ)), v), slope);
        acc = snd_acc(snd_acc(acc, v), w);
        const __m256 y = _mm256_max_ps(w, low);
        const __m256i q = _mm256_add_epi32(_mm256_cvttps_epi32(y), _mm256_castps_si256(_mm256_cmp_ps(y, zero, _CMP_LT_OQ)));
        const __m256 f = _mm256_sub_ps(y, _mm256_cvtepi32_ps(q));
        const __m256 g = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_fmadd_ps(f, SA_C(0x3D9FCB51), SA_C(0x3E677E26)), f, SA_C(0x3F322225)), f, SA_C(0x3F7FFB19));
        const __m256 r = snd_p0(_mm256_mul_ps(g, _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_add_epi32(q, _mm256_set1_epi32(127)), 23))));
        acc = snd_acc(acc, r);
        snd_st44(o, o + st, r);
    }
#undef SA_C
    if (snd_bad(acc)) { if (in == out) memcpy(ls + out, keep, len); return 0; }
    return 1;
}

/* ---- 4A78: r3 in, r4 gain, r5 out, r6 -> a (null: 1), r7 -> b (null: 0), r8 samples, r9 s: out = in * (gain * a + b), 8 frames a pass */
static int sa_4A78(spu_context* ctx)
{
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t in = SND_R(ctx, 3), gn = SND_R(ctx, 4), out = SND_R(ctx, 5), pa = SND_R(ctx, 6), pb = SND_R(ctx, 7), s = SND_R(ctx, 9);
    if (s > 2 || SND_R(ctx, 8) == 0 || SND_R(ctx, 8) > 0x400) return 0;
    const uint32_t st = 16u << s, n = 8 * ((2 * SND_R(ctx, 8) + (8u << s) - 1) >> (3 + s)), len = n * st - (st - 16);
    if (!snd_in_ok(in, len) || !snd_in_ok(gn, len) || !snd_out_ok(out, len, SA_CODE_END) || !(in == out || snd_apart(in, len, out, len)) || !(gn == out || snd_apart(gn, len, out, len)) || !snd_in_ok(pa, 16) || !snd_in_ok(pb, 16)) return 0;
    const __m256 a = pa ? snd_2(snd_ld4(ls + pa)) : _mm256_set1_ps(1.0f), b = pb ? snd_2(snd_ld4(ls + pb)) : _mm256_setzero_ps();
    __m256i acc = _mm256_setzero_si256();
    uint8_t keep[0x2000]; const int same = in == out || gn == out; if (len > sizeof keep) return 0; if (same) memcpy(keep, ls + out, len);
    const uint8_t *p = ls + in, *q = ls + gn; uint8_t* o = ls + out;
    for (uint32_t i = 0; i < n; i += 2, p += 2 * st, q += 2 * st, o += 2 * st) {
        const __m256 r = snd_p0(_mm256_mul_ps(snd_ld44(p, p + st), _mm256_fmadd_ps(snd_ld44(q, q + st), a, b)));
        acc = snd_acc(acc, r);
        snd_st44(o, o + st, r);
    }
    if (snd_bad(acc)) { if (same) memcpy(ls + out, keep, len); return 0; }
    return 1;
}

#else
static int sa_19D00(spu_context* ctx) { (void)ctx; return 0; }
static int sa_19280(spu_context* ctx) { (void)ctx; return 0; }
static int sa_1A500(spu_context* ctx) { (void)ctx; return 0; }
static int sa_1EF80(spu_context* ctx) { (void)ctx; return 0; }
static int sa_1F080(spu_context* ctx) { (void)ctx; return 0; }
static int sa_1A200(spu_context* ctx) { (void)ctx; return 0; }
static int sa_1A080(spu_context* ctx) { (void)ctx; return 0; }
static int sa_1A680(spu_context* ctx) { (void)ctx; return 0; }
static int sa_19780(spu_context* ctx) { (void)ctx; return 0; }
static int sa_58C8(spu_context* ctx) { (void)ctx; return 0; }
static int sa_4F30(spu_context* ctx) { (void)ctx; return 0; }
static int sa_50D0(spu_context* ctx) { (void)ctx; return 0; }
static int sa_5268w(spu_context* ctx) { (void)ctx; return 0; }
static int sa_4A78(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
