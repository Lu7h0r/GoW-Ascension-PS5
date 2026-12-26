/* jobmod_e2b4f0813802_e77C8 (image 228), the loop at 0xA7D8 of its function 0xA388: vertices moved by a sum of waves,
 * and their tangents and binormals made again; ours (v01.06). Chapter 20's sea: 26 jobs a frame, 11 ms of SPU time a
 * frame as lifted code, all of it this loop.
 * A vertex i (r75, up to r85; r70 = 16 i): p = LS[r83 + r70], t = LS[r80 + r70], b = LS[r74 + r70].
 *   e = b * 0.01 + p;  for q of p and e: s(q) = the sum over 16 k of min(A_k(q), B_k(q)), from left to right,
 *   A_k and B_k = sin((q.x * D.x + q.z * D.z) * P.x + P.y) * P.z, P and D the quadwords at r90 + 32 k (B: + 0x200 more)
 *   sin: n = trunc(a * 2/pi +- 0.5), a - n * pi/2 in two steps, a polynomial for sin or cos by n's bit 0, bit 1 the sign
 *   p.y += s(p);  t' = (t * 0.01 + p, y + s(p)) - p;  b' = (e, y + s(e)) - p;  both normalized (length^2 <= 1e-30: as
 *   they are) with the SPU's own estimate and one Newton step;  t'.w = 1, b'.w = 0
 * (The loop works out a third sum, for t * 0.01 + p; its shuffles, LS 0xF420 and 0xF430, give that one p's own products,
 * so it is s(p) bit for bit. The shuffles are compared below, as every constant the loop finds in its registers.)
 * Here eight vertices side by side. The lifted ops are the one host op each in the SPU float mode (round to zero, FTZ, DAZ)
 * plus 0.0 (spu_helpers.h under SPU_XFLOAT_RESULT_CHECK) unless a result reaches FLT_MAX: with every input below 2^40 and
 * every a * 2/pi below 2^23 (tested; another vertex goes to the lifted code) none does. The + 0.0, which makes a -0 a +0, is
 * left out where no result shows it: the sums start at +0 and in round to zero no sum is -0 then, whatever the terms'
 * zeros are. An interrupt is looked for every eight vertices.
 * What the loop leaves behind (r2 to r51, r71, r72) is dead after it: 0xAE38 reads r1, r84 and r87, then calls.
 * tests/run_waves.sh: against the lifted functions, the whole local store. */
#ifndef GOWA_WAVES_E2B4_H
#define GOWA_WAVES_E2B4_H
#include <stdint.h>
#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_ASSUME_SPU_FP) && defined(SPU_XFLOAT_RESULT_CHECK) && !defined(SPU_XFLOAT_APPROX) && SPU_H2
#include <immintrin.h>
#define WV_I static inline __attribute__((always_inline))
#define WV_BIG 0xA7000000u   /* 2^40, doubled */
WV_I __m256i wv_bs(__m256i x) { return _mm256_shuffle_epi8(x, _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)); }
/* eight quadwords in a row <-> their words side by side */
WV_I void wv_ld(const uint8_t* p, __m256 v[4])
{
#define WV_L2(a, b) _mm256_castsi256_ps(wv_bs(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)(p + 16 * (a)))), _mm_loadu_si128((const __m128i*)(p + 16 * (b))), 1)))
    const __m256 a = WV_L2(0, 4), b = WV_L2(1, 5), c = WV_L2(2, 6), d = WV_L2(3, 7);
#undef WV_L2
    const __m256 e = _mm256_unpacklo_ps(a, b), f = _mm256_unpackhi_ps(a, b), g = _mm256_unpacklo_ps(c, d), h = _mm256_unpackhi_ps(c, d);
    v[0] = _mm256_shuffle_ps(e, g, 0x44); v[1] = _mm256_shuffle_ps(e, g, 0xEE); v[2] = _mm256_shuffle_ps(f, h, 0x44); v[3] = _mm256_shuffle_ps(f, h, 0xEE);
}
WV_I void wv_st(uint8_t* p, __m256 x, __m256 y, __m256 z, __m256 w)
{
    const __m256 e = _mm256_unpacklo_ps(x, y), f = _mm256_unpackhi_ps(x, y), g = _mm256_unpacklo_ps(z, w), h = _mm256_unpackhi_ps(z, w);
    const __m256i r[4] = { wv_bs(_mm256_castps_si256(_mm256_shuffle_ps(e, g, 0x44))), wv_bs(_mm256_castps_si256(_mm256_shuffle_ps(e, g, 0xEE))),
                           wv_bs(_mm256_castps_si256(_mm256_shuffle_ps(f, h, 0x44))), wv_bs(_mm256_castps_si256(_mm256_shuffle_ps(f, h, 0xEE))) };
    for (int i = 0; i < 4; i++) { _mm_storeu_si128((__m128i*)(p + 16 * i), _mm256_castsi256_si128(r[i])); _mm_storeu_si128((__m128i*)(p + 16 * i + 64), _mm256_extracti128_si256(r[i], 1)); }
}
WV_I __m256 wv_c(uint32_t u) { return _mm256_castsi256_ps(_mm256_set1_epi32((int)u)); }
WV_I __m256 wv_p0(__m256 v) { return _mm256_add_ps(v, _mm256_setzero_ps()); }
WV_I __m256i wv_mag(__m256i m, __m256 v) { const __m256i x = _mm256_castps_si256(v); return _mm256_max_epu32(m, _mm256_add_epi32(x, x)); }
typedef struct { __m256 dx, dz, f, ph, am; } wv_wave;
/* one wave at the positions (x, z); *far keeps the largest |a * 2/pi| */
WV_I __m256 wv_sin(const wv_wave* w, __m256 x, __m256 z, __m256* far)
{
    const __m256 sg = wv_c(0x80000000u);
    const __m256 a = _mm256_fmadd_ps(_mm256_add_ps(_mm256_mul_ps(x, w->dx), _mm256_mul_ps(z, w->dz)), w->f, w->ph);
    const __m256 t = _mm256_mul_ps(a, wv_c(0x3F22F983u));
    *far = _mm256_max_ps(*far, _mm256_andnot_ps(sg, t));
    const __m256i n = _mm256_cvttps_epi32(_mm256_add_ps(t, _mm256_or_ps(wv_c(0x3F000000u), _mm256_and_ps(t, sg))));
    const __m256 k = _mm256_cvtepi32_ps(n);
    const __m256 r = _mm256_fnmadd_ps(k, wv_c(0x33A22168u), _mm256_fnmadd_ps(k, wv_c(0x3FC90FD9u), a));
    const __m256 q = _mm256_mul_ps(r, r);
    const __m256 c = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_fmadd_ps(q, wv_c(0xBAB24992u), wv_c(0x3D2AA035u)), q, wv_c(0xBEFFFFDFu)), q, wv_c(0x3F800000u));
    const __m256 s = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_fmadd_ps(q, wv_c(0xB94C8C6Du), wv_c(0x3C088342u)), q, wv_c(0xBE2AAAA1u)), _mm256_mul_ps(q, r), r);
    const __m256 v = _mm256_blendv_ps(s, c, _mm256_castsi256_ps(_mm256_slli_epi32(n, 31)));
    return _mm256_mul_ps(_mm256_xor_ps(v, _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_and_si256(n, _mm256_set1_epi32(2)), 30))), w->am);
}
/* x / |x| as the loop has it: d the vector, l its length squared */
WV_I __m256 wv_rlen(__m256 l)
{
    const __m256i b = _mm256_castps_si256(l);
    const __m256i fr = _mm256_i32gather_epi32((const int*)spu_frsqest_fraction_lut, _mm256_and_si256(_mm256_srli_epi32(b, 18), _mm256_set1_epi32(0x3F)), 4);
    const __m256i ex = _mm256_and_si256(_mm256_srli_epi32(b, 23), _mm256_set1_epi32(0xFF));
    const __m256i re = _mm256_blendv_epi8(_mm256_sub_epi32(_mm256_set1_epi32(190), _mm256_srli_epi32(_mm256_add_epi32(ex, _mm256_set1_epi32(1)), 1)), _mm256_set1_epi32(0xFF), _mm256_cmpeq_epi32(ex, _mm256_setzero_si256()));
    const __m256i e = _mm256_or_si256(_mm256_slli_epi32(re, 23), _mm256_and_si256(fr, _mm256_set1_epi32(0x7FFFFF)));
    /* spu_fi, eight wide (spu_helpers.h; e is positive and its exponent far from 1) */
    const __m256i A = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(e, 10), _mm256_set1_epi32(0x1FFF)), _mm256_set1_epi32(1 << 13));
    const __m256i P = _mm256_mullo_epi32(_mm256_and_si256(e, _mm256_set1_epi32(0x3FF)), _mm256_and_si256(b, _mm256_set1_epi32(0x7FFFF)));
    const __m256i m = _mm256_sub_epi32(_mm256_slli_epi32(A, 18), _mm256_srli_epi32(_mm256_add_epi32(P, _mm256_set1_epi32(1)), 1));
    const __m256i lo = _mm256_cmpgt_epi32(m, _mm256_set1_epi32(-1));
    const __m256i f = _mm256_and_si256(_mm256_blendv_epi8(_mm256_srli_epi32(m, 8), _mm256_srli_epi32(m, 7), lo), _mm256_set1_epi32(0x7FFFFF));
    const __m256 g = _mm256_castsi256_ps(_mm256_or_si256(_mm256_slli_epi32(_mm256_add_epi32(re, lo), 23), f));
    return _mm256_fmadd_ps(_mm256_fnmadd_ps(l, _mm256_mul_ps(g, g), wv_c(0x3F800000u)), _mm256_mul_ps(g, wv_c(0x3F000000u)), g);
}
WV_I void wv_norm(__m256 v[3])
{
    const __m256 l = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(v[0], v[0]), _mm256_mul_ps(v[1], v[1])), _mm256_mul_ps(v[2], v[2]));
    const __m256 ok = _mm256_cmp_ps(l, wv_c(0x0DA2425Fu), _CMP_GT_OQ), r = wv_rlen(l);
    for (int i = 0; i < 3; i++) v[i] = _mm256_blendv_ps(v[i], wv_p0(_mm256_mul_ps(v[i], r)), ok);
}
WV_I uint32_t wv_w(const uint8_t* p) { uint32_t u; __builtin_memcpy(&u, p, 4); return __builtin_bswap32(u); }
static int wv_consts(const spu_context* ctx)
{
    static const struct { uint8_t r; uint32_t w[4]; } k[] = {
#define WV_S(r, x) { r, { x, x, x, x } }
        WV_S(78, 0x3C23D70Au), WV_S(62, 0x3F22F983u), WV_S(61, 0x3FC90FD9u), WV_S(59, 0x33A22168u), WV_S(60, 0xBAB24992u), WV_S(58, 0x3D2AA035u), WV_S(56, 0xB94C8C6Du),
        WV_S(57, 0x3C088342u), WV_S(55, 0xBEFFFFDFu), WV_S(54, 0xBE2AAAA1u), WV_S(79, 0x0DA2425Fu), WV_S(53, 0x3F000000u), WV_S(49, 0x80000000u), WV_S(52, 0x3F800000u),
        WV_S(73, 0x00010203u), WV_S(81, 0u), WV_S(69, 0x00010203u), WV_S(67, 0x04050607u), WV_S(68, 0x08090A0Bu),
#undef WV_S
        { 66, { 0x00010203u, 0x10111213u, 0x00010203u, 0x00010203u } }, { 64, { 0x08090A0Bu, 0x18191A1Bu, 0x08090A0Bu, 0x08090A0Bu } },
        { 65, { 0x00010203u, 0x00010203u, 0x10111213u, 0x00010203u } }, { 63, { 0x08090A0Bu, 0x08090A0Bu, 0x18191A1Bu, 0x08090A0Bu } },
        { 86, { 0x04050607u, 0x08090A0Bu, 0x0C0D0E0Fu, 0x10111213u } }, { 88, { 0x08090A0Bu, 0x0C0D0E0Fu, 0x10111213u, 0x14151617u } },
        { 77, { 0u, 0xFFFFFFFFu, 0u, 0u } }, { 76, { 0u, 0u, 0u, 0xFFFFFFFFu } }, { 82, { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u } },
    };
    uint32_t d = 0;
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) for (int j = 0; j < 4; j++) d |= ctx->gpr[k[i].r]._u32[j] ^ k[i].w[j];
    return d == 0;
}
/* 0: nothing done (the lifted code goes on); 1: the whole loop; 2: some vertices (r70 and r75 moved on) */
static int wv_a7d8(spu_context* ctx)
{
    u128* const g = ctx->gpr; uint8_t* const ls = ctx->ls;
    const uint32_t i0 = g[75]._u32[0], n = g[85]._u32[0] - i0, o = g[70]._u32[0];
    const uint32_t a = (g[83]._u32[0] + o) & 0x3FFF0u, t = (g[80]._u32[0] + o) & 0x3FFF0u, b = (g[74]._u32[0] + o) & 0x3FFF0u, w = g[90]._u32[0] & 0x3FFF0u;
    if (n - 1u >= 0x4000u || SPU_X_IRQ(ctx) || !wv_consts(ctx)) return 0;
    const uint32_t z = 16u * n;
    if (a + z > 0x40000u || t + z > 0x40000u || b + z > 0x40000u || w + 0x400u > 0x40000u) return 0;
#define WV_APART(x, nx, y, ny) ((x) + (nx) <= (y) || (y) + (ny) <= (x))
    if (!WV_APART(a, z, t, z) || !WV_APART(a, z, b, z) || !WV_APART(t, z, b, z) || !WV_APART(a, z, w, 0x400u) || !WV_APART(t, z, w, 0x400u) || !WV_APART(b, z, w, 0x400u)) return 0;
#undef WV_APART
    wv_wave W[32]; uint32_t big = 0;
    for (uint32_t k = 0; k < 32; k++) {
        const uint8_t* p = ls + w + 32u * k; const uint32_t v[5] = { wv_w(p + 16), wv_w(p + 24), wv_w(p), wv_w(p + 4), wv_w(p + 8) };
        for (int j = 0; j < 5; j++) big |= (v[j] << 1) >= WV_BIG;
        wv_wave* q = &W[(k & 15u) * 2u + (k >> 4)]; q->dx = wv_c(v[0]); q->dz = wv_c(v[1]); q->f = wv_c(v[2]); q->ph = wv_c(v[3]); q->am = wv_c(v[4]);
    }
    if (big) return 0;
    uint32_t i = 0;
    while (i < n) {
        if (i && SPU_X_IRQ(ctx)) break;
        const uint32_t m = n - i < 8u ? n - i : 8u; uint8_t* A = ls + a + 16u * i, *T = ls + t + 16u * i, *B = ls + b + 16u * i; uint8_t tmp[3][128];
        if (m < 8u) { for (uint32_t j = 0; j < 8u; j++) { const uint32_t q = 16u * (j < m ? j : 0u); __builtin_memcpy(tmp[0] + 16u * j, A + q, 16); __builtin_memcpy(tmp[1] + 16u * j, T + q, 16); __builtin_memcpy(tmp[2] + 16u * j, B + q, 16); } A = tmp[0]; T = tmp[1]; B = tmp[2]; }
        __m256 p[4], u[4], v[4], e[3], h[3]; __m256i mg = _mm256_setzero_si256();
        wv_ld(A, p); wv_ld(T, u); wv_ld(B, v);
        for (int j = 0; j < 3; j++) mg = wv_mag(wv_mag(wv_mag(mg, p[j]), u[j]), v[j]);
        if (_mm256_movemask_epi8(_mm256_cmpeq_epi32(_mm256_max_epu32(mg, _mm256_set1_epi32((int)WV_BIG)), mg))) break;
        for (int j = 0; j < 3; j++) { h[j] = wv_p0(_mm256_fmadd_ps(u[j], wv_c(0x3C23D70Au), p[j])); e[j] = wv_p0(_mm256_fmadd_ps(v[j], wv_c(0x3C23D70Au), p[j])); }
        __m256 s0 = _mm256_setzero_ps(), s2 = s0, far = s0;
        for (int k = 0; k < 32; k += 2) {
            const __m256 a0 = wv_sin(&W[k], p[0], p[2], &far), b0 = wv_sin(&W[k + 1], p[0], p[2], &far);
            const __m256 a2 = wv_sin(&W[k], e[0], e[2], &far), b2 = wv_sin(&W[k + 1], e[0], e[2], &far);
            s0 = _mm256_add_ps(s0, _mm256_min_ps(b0, a0)); s2 = _mm256_add_ps(s2, _mm256_min_ps(b2, a2));   /* min: b < a ? b : a */
        }
        if (_mm256_movemask_ps(_mm256_cmp_ps(far, wv_c(0x4B000000u), _CMP_NLT_UQ))) break;
        p[1] = _mm256_add_ps(p[1], s0); h[1] = _mm256_add_ps(h[1], s0); e[1] = _mm256_add_ps(e[1], s2);
        for (int j = 0; j < 3; j++) { h[j] = wv_p0(_mm256_sub_ps(h[j], p[j])); e[j] = wv_p0(_mm256_sub_ps(e[j], p[j])); }
        wv_norm(h); wv_norm(e);
        wv_st(A, p[0], p[1], p[2], p[3]); wv_st(T, h[0], h[1], h[2], wv_c(0x3F800000u)); wv_st(B, e[0], e[1], e[2], _mm256_setzero_ps());
        if (m < 8u) { __builtin_memcpy(ls + a + 16u * i, tmp[0], 16u * m); __builtin_memcpy(ls + t + 16u * i, tmp[1], 16u * m); __builtin_memcpy(ls + b + 16u * i, tmp[2], 16u * m); }
        i += m;
    }
    if (!i) return 0;
    for (int j = 0; j < 4; j++) { g[75]._u32[j] += i; g[70]._u32[j] += 16u * i; }
    return i == n ? 1 : 2;
}
#else
static int wv_a7d8(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
