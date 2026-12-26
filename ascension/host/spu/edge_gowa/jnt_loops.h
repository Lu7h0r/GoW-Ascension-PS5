/* The joints job's hot loops (jnt_step.h), eight at a time (AVX2, FMA); jnt_step_gen.h calls them at the loops' heads (tools/spu_region.py
 * --hand). Each does the loop's passes in order and writes what they write; what it does not do (odd addresses, lists and
 * points that overlap, a float result that is no plain number) it leaves to the loop as translated, at the first pass not
 * done: 0. 1: the loop is done.
 * Floats: the ops are the translated ones, in their order. spu_helpers.h's fast path is the host's op with the result
 * + 0.0 (-0 is +0) unless |result| >= 0x7F7FFFFF, where the SPU's numbers differ from the host's. Here a sign of a zero
 * runs through (in a sum, a product and a compare it changes no value) and is taken off where a word is stored or its bits
 * are used; jy_chk keeps the largest |result| of the block in `acc`, or a bound on the inputs says that none can be large
 * (jl_c5c40); a block that fails is not stored. */
#ifndef JNT_LOOPS_H
#define JNT_LOOPS_H
#include "edge_lut.h"
#ifndef JL_NOTE
#define JL_NOTE(k) ((void)0)   /* tests: what is left to the translated loop */
#endif
#ifndef JL_ON
#define JL_ON 1                /* tests: 0, everything is left to it */
#endif
#define JL_I static inline __attribute__((always_inline))
typedef __m256 y8;
#define JY_K(v) _mm256_set1_epi32((int)(v))
#define JY_F(v) _mm256_set1_ps(v)
JL_I __m256i jy_i(y8 x) { return _mm256_castps_si256(x); }
JL_I y8 jy_f(__m256i x) { return _mm256_castsi256_ps(x); }
JL_I y8 jy_neg(y8 x) { return _mm256_xor_ps(x, _mm256_set1_ps(-0.0f)); }
JL_I y8 jy_abs(y8 x) { return _mm256_andnot_ps(_mm256_set1_ps(-0.0f), x); }
/* acc: the largest r << 1 */
JL_I y8 jy_chk(y8 r, __m256i* acc) { const __m256i b = jy_i(r); *acc = _mm256_max_epu32(*acc, _mm256_add_epi32(b, b)); return r; }
JL_I int jy_bad(__m256i acc, uint32_t from) { return !_mm256_testz_si256(_mm256_cmpeq_epi32(_mm256_max_epu32(acc, JY_K(from)), acc), _mm256_set1_epi32(-1)); }
#define JL_BIG 0xFEFFFFFEu   /* 0x7F7FFFFF << 1 */
JL_I __m256i jy_swap(void) { return _mm256_broadcastsi128_si256(_mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)); }
JL_I __m128i jx_swap(void) { return _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); }
JL_I y8 jy_ld2(const uint8_t* lo, const uint8_t* hi)
{ RGN_RD(lo, 16); RGN_RD(hi, 16); return jy_f(_mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)lo)), _mm_loadu_si128((const __m128i*)hi), 1), jy_swap())); }
JL_I void jy_st2(uint8_t* lo, uint8_t* hi, y8 v)
{ RGN_WR(lo, 16); RGN_WR(hi, 16); const __m256i b = _mm256_shuffle_epi8(jy_i(v), jy_swap()); _mm_storeu_si128((__m128i*)lo, _mm256_castsi256_si128(b)); _mm_storeu_si128((__m128i*)hi, _mm256_extracti128_si256(b, 1)); }
JL_I __m128 jx_ld(const uint8_t* p) { RGN_RD(p, 16); return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), jx_swap())); }
JL_I void jx_st(uint8_t* p, __m128 v) { RGN_WR(p, 16); _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(_mm_castps_si128(v), jx_swap())); }
JL_I __m128 jx_pz(__m128 v) { return _mm_add_ps(v, _mm_setzero_ps()); }
JL_I __m128 jx_chk(__m128 r, __m128i* acc) { const __m128i b = _mm_castps_si128(r); *acc = _mm_max_epu32(*acc, _mm_add_epi32(b, b)); return r; }
JL_I int jx_bad(__m128i acc) { const __m128i k = _mm_set1_epi32((int)JL_BIG); return !_mm_testz_si128(_mm_cmpeq_epi32(_mm_max_epu32(acc, k), acc), _mm_set1_epi32(-1)); }

/* fi(x, frest(x)) and fi(x, frsqest(x)) in one, for x positive with an exponent of 1..252: spu_frest / spu_frsqest pick a
 * line by the exponent and the mantissa's top bits (13 bits of base, 10 of slope), spu_fi goes along it by the low 19 */
JL_I __m256i jy_line(__m256i fr, __m256i x, __m256i exp23)
{
    const __m256i A = _mm256_or_si256(_mm256_slli_epi32(_mm256_and_si256(fr, JY_K(0x7FFC00)), 8), JY_K(0x80000000u));
    const __m256i P = _mm256_mullo_epi32(_mm256_and_si256(fr, JY_K(0x3FF)), _mm256_and_si256(x, JY_K(0x7FFFF)));
    const __m256i m = _mm256_sub_epi32(A, _mm256_srli_epi32(_mm256_add_epi32(P, JY_K(1)), 1));
    /* the top bit gone: one place to the left, the exponent one less. The leading one is taken off with the exponent */
    const __m256i hi = _mm256_add_epi32(_mm256_sub_epi32(exp23, JY_K(1 << 23)), _mm256_srli_epi32(m, 8));
    const __m256i lo = _mm256_add_epi32(_mm256_sub_epi32(exp23, JY_K(2 << 23)), _mm256_srli_epi32(m, 7));
    return jy_i(_mm256_blendv_ps(jy_f(lo), jy_f(hi), jy_f(m)));
}
JL_I y8 jy_rcp0(y8 v)
{
    const __m256i x = jy_i(v), idx = _mm256_and_si256(_mm256_srli_epi32(x, 18), JY_K(0x1F));
    return jy_f(jy_line(edge_lut32(spu_frest_fraction_lut, idx), x, _mm256_sub_epi32(JY_K(253 << 23), _mm256_and_si256(x, JY_K(0x7F800000)))));
}
JL_I y8 jy_rsq0(y8 v)
{
    const __m256i x = jy_i(v), idx = _mm256_and_si256(_mm256_srli_epi32(x, 18), JY_K(0x3F));
    const __m256i e = _mm256_srli_epi32(_mm256_add_epi32(_mm256_srli_epi32(x, 23), JY_K(1)), 1);
    return jy_f(jy_line(edge_lut64(spu_frsqest_fraction_lut, idx), x, _mm256_slli_epi32(_mm256_sub_epi32(JY_K(190), e), 23)));
}
/* e: 1 - est * v; est + e * est */
JL_I y8 jy_rcp1(y8 v, y8 est) { return _mm256_fmadd_ps(_mm256_fmadd_ps(jy_neg(est), v, JY_F(1.0f)), est, est); }
JL_I y8 jy_rsq1(y8 v, y8 est)
{ return _mm256_fmadd_ps(_mm256_fmadd_ps(jy_neg(v), _mm256_mul_ps(est, est), JY_F(1.0f)), _mm256_mul_ps(est, JY_F(0.5f)), est); }
/* some lane of the bits of v is not in [lo, hi) (as signed numbers: v positive) */
JL_I __m256i jy_out(y8 v, uint32_t lo, uint32_t hi)
{ return _mm256_or_si256(_mm256_cmpgt_epi32(JY_K(lo), jy_i(v)), _mm256_cmpgt_epi32(jy_i(v), JY_K(hi - 1u))); }
JL_I void jy_xyz(y8 a, y8 b, y8 c, y8 d, y8* x, y8* y, y8* z)
{
    const __m256d t0 = _mm256_castps_pd(_mm256_unpacklo_ps(a, b)), t1 = _mm256_castps_pd(_mm256_unpackhi_ps(a, b));
    const __m256d t2 = _mm256_castps_pd(_mm256_unpacklo_ps(c, d)), t3 = _mm256_castps_pd(_mm256_unpackhi_ps(c, d));
    *x = _mm256_castpd_ps(_mm256_unpacklo_pd(t0, t2)); *y = _mm256_castpd_ps(_mm256_unpackhi_pd(t0, t2)); *z = _mm256_castpd_ps(_mm256_unpacklo_pd(t1, t3));
}
/* and back, w = 0 */
JL_I void jy_vec(y8 x, y8 y, y8 z, y8* v)
{
    const y8 o = _mm256_setzero_ps();
    const __m256d t0 = _mm256_castps_pd(_mm256_unpacklo_ps(x, y)), t1 = _mm256_castps_pd(_mm256_unpackhi_ps(x, y));
    const __m256d t2 = _mm256_castps_pd(_mm256_unpacklo_ps(z, o)), t3 = _mm256_castps_pd(_mm256_unpackhi_ps(z, o));
    v[0] = _mm256_castpd_ps(_mm256_unpacklo_pd(t0, t2)); v[1] = _mm256_castpd_ps(_mm256_unpackhi_pd(t0, t2));
    v[2] = _mm256_castpd_ps(_mm256_unpacklo_pd(t1, t3)); v[3] = _mm256_castpd_ps(_mm256_unpackhi_pd(t1, t3));
}
/* [a, a + n) and [b, b + m) apart, both within the local store */
JL_I int jl_apart(uint32_t a, uint32_t n, uint32_t b, uint32_t m)
{ return a < 0x40000u && b < 0x40000u && n <= 0x40000u - a && m <= 0x40000u - b && (a + n <= b || b + m <= a); }

/* ---- 5A00: the constraints' stiffness ----
 * k = 1 - (1 - s s) ^ (count x power): log2's and exp2's series as the job has them. x = 1 - s s in [0, 1] and the power
 * in [2^-60, 2^20) are tested, so nothing in here is large and the reciprocals' inputs are 1.7 .. 2.5 and 0.6 .. 1.5. x = 0
 * (s = 1, half of the game's calls): the log of 0 is the SPU's largest number, the power of it 0 and k 1. */
static __attribute__((noinline)) int jl_c5a00(spu_context* ctx, uint8_t* ls, uint32_t S, uint32_t base, uint32_t rec, __m128i s_, uint32_t n, uint32_t* rec_, uint32_t* base_, __m128i* sum_, __m128i* k_)
{
    if (!JL_ON) return 0;
    const __m128 one = _mm_set1_ps(1.0f), zero = _mm_setzero_ps(), s = _mm_castsi128_ps(s_);
#define JK(v) _mm_castsi128_ps(_mm_set1_epi32((int)(v)))
#define JI(v) _mm_castps_si128(v)
    if (n == 0 || !_mm_testz_si128(_mm_loadu_si128((const __m128i*)(ls + 0xC4B0u)), _mm_set1_epi32(-1)) ||
        !_mm_test_all_ones(_mm_cmpeq_epi32(JI(jx_ld(ls + 0xC4D0u)), JI(one)))) { JL_NOTE(18); return 0; }
    const __m128 x = _mm_fnmadd_ps(s, s, one), pw = _mm_mul_ps(_mm_cvtepi32_ps(_mm_set1_epi32((int)rgn_l32(ls + ((S + 0x280u) & 0x3FFF0u)))), jx_ld(ls + ((S + 0xB80u) & 0x3FFF0u)));
    const int z = _mm_movemask_ps(_mm_cmpeq_ps(x, zero));
    if ((_mm_movemask_ps(_mm_and_ps(_mm_and_ps(_mm_cmpge_ps(x, zero), _mm_cmple_ps(x, one)), _mm_and_ps(_mm_cmpge_ps(pw, JK(0x21800000)), _mm_cmplt_ps(pw, JK(0x49800000))))) != 15) | (z != 0 && z != 15)) { JL_NOTE(19); return 0; }
    *rec_ = rec; *base_ = base; *sum_ = _mm_setzero_si128();
    if (z) { *k_ = JI(one); return 1; }
    const __m128i em = _mm_set1_epi32(0x7F800000);
    /* x = m 2^e, m in [sqrt(1/2), sqrt(2)); u = (m - 1) / (m + 1) */
    const __m128 h = _mm_or_ps(_mm_andnot_ps(_mm_castsi128_ps(em), x), JK(0x3F000000)), lt = _mm_cmpgt_ps(JK(0x3F3504F3), h), m = _mm_blendv_ps(h, _mm_add_ps(h, h), lt);
    const __m128 e = _mm_cvtepi32_ps(_mm_add_epi32(_mm_add_epi32(_mm_srli_epi32(JI(x), 23), _mm_set1_epi32(-126)), JI(lt)));
    const __m128 p1 = _mm_add_ps(m, one), m1 = _mm_sub_ps(m, one), r0 = _mm256_castps256_ps128(jy_rcp0(_mm256_castps128_ps256(p1)));
    const __m128 u0 = _mm_mul_ps(m1, r0), u = _mm_fmadd_ps(_mm_fnmadd_ps(p1, r0, JK(0x3F800001)), u0, u0), u2 = _mm_mul_ps(u, u);
    const __m128 c = _mm_fmadd_ps(_mm_fmadd_ps(u2, JK(0x3E990214), JK(0x3ECCAE10)), u2, JK(0x3F2AAABF));
    const __m128 ln = _mm_add_ps(_mm_fmadd_ps(e, JK(0x3F317215), m1), _mm_fmadd_ps(e, JK(0x33FBE8E7), _mm_mul_ps(u, _mm_fmsub_ps(c, u2, m1))));
    const __m128 a = _mm_mul_ps(ln, pw);
    /* e^a: i = a / ln 2 rounded, the rest by a quotient of two polynomials */
    const __m128i i = _mm_cvttps_epi32(_mm_fmadd_ps(a, JK(0x3FB8AA3B), _mm_blendv_ps(JK(0x3F000000), JK(0xBF000000), _mm_cmpgt_ps(zero, a))));
    const __m128 fi = _mm_cvtepi32_ps(i), f = _mm_fmadd_ps(fi, JK(0xB3FBE8E7), _mm_fmadd_ps(fi, JK(0xBF317216), a)), f2 = _mm_mul_ps(f, f);
    const __m128 ev = _mm_mul_ps(f2, JK(0x3DCCBF9E)), od = _mm_mul_ps(f, _mm_fmadd_ps(f2, JK(0x3C085412), JK(0x3EFFFFFF)));
    const __m128 dn = _mm_add_ps(_mm_sub_ps(ev, od), one), nu = _mm_add_ps(_mm_add_ps(ev, od), one), d0 = _mm256_castps256_ps128(jy_rcp0(_mm256_castps128_ps256(dn)));
    const __m128 q0 = _mm_mul_ps(nu, d0);
    const __m128i q = JI(_mm_fmadd_ps(_mm_fnmadd_ps(dn, d0, JK(0x3F800001)), q0, q0));
    /* the exponent put in; 0 below the smallest (a <= 0: never above the largest) */
    const __m128i ex = _mm_add_epi32(_mm_srli_epi32(_mm_and_si128(q, em), 23), i);
    if (_mm_movemask_epi8(_mm_cmpgt_epi32(ex, _mm_set1_epi32(255)))) { JL_NOTE(20); return 0; }
    const __m128i r = _mm_or_si128(_mm_andnot_si128(em, q), _mm_and_si128(_mm_slli_epi32(ex, 23), em));
    const __m128i o = _mm_or_si128(_mm_cmpgt_epi32(_mm_set1_epi32(-255), i), _mm_cmpgt_epi32(_mm_setzero_si128(), ex));
    *k_ = JI(_mm_sub_ps(one, _mm_castsi128_ps(_mm_andnot_si128(o, r))));
#undef JK
#undef JI
    return 1;
}

/* ---- 5C40: the distance constraints ----
 * A record (64 bytes) is four: the points' indices (a << 16 | b), the lengths l, the weights wa and wb. For each
 *     d = B - A;  L = l - (l * l - d . d) / (2 l) (a step of the root from l);  s = 1 - l / L;  A += d s k wa;  B -= d s k wb
 * with the reciprocals by frest, fi and a Newton step, d . d from 1e-7 up by z, y, x; `sum` gets |s| per column. A record
 * reads its eight points, then writes them (A0 B0 A1 B1 ...); the next one goes on from there. Two records that share no
 * point are done together (all neighbours in the game's lists), one that shares its own, too: the stores' order is kept.
 * The points are apart from the records, or nothing is done.
 * No result is large: |d| < 2^30, l in [2^-30, 2^30), |wa|, |wb| < 2^20, |k| < 2^10 and L >= 2^-30 (L < 2^93) are tested, so
 * that |s| < 2^62 and the step < 2^122; the new points are tested themselves (their w, too). */
#define JL_PLAN 64
static __attribute__((noinline)) int jl_c5c40(spu_context* ctx, uint8_t* ls, uint32_t base, uint32_t n, __m128i k_, uint32_t* rec_, uint32_t* i_, __m128i* sum_)
{
    if (!JL_ON) return 0;
    uint32_t rec = *rec_, left = n - *i_;
    if ((rec | base) & 15u || left - 1u >= 0x1000u || rec >= 0x40000u || left * 64u > 0x40000u - rec) { JL_NOTE(0); return 0; }
    const y8 k = _mm256_broadcast_ps((const __m128*)&k_), one = JY_F(1.0f);
    if (jy_bad(jy_i(jy_abs(k)), 0x44800000u)) { JL_NOTE(1); return 0; }
    __m128 sum = _mm_castsi128_ps(*sum_);
    const __m128i bs16 = _mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14), m12 = _mm_set1_epi16(0xFFF);
    const __m256i vbase = JY_K(base);
    while (left) {
        /* the plan of up to JL_PLAN records: the points' places, and which pairs share none */
        __attribute__((aligned(32))) uint32_t at[JL_PLAN * 8]; uint8_t two[JL_PLAN / 2];
        const uint32_t m = left < JL_PLAN ? left : JL_PLAN;
        __m128i lo = _mm_set1_epi16(-1), hi = _mm_setzero_si128();
        for (uint32_t j = 0; j < m; j += 2) {
            const __m128i a = _mm_and_si128(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + rec + 64u * j)), bs16), m12);
            _mm256_store_si256((__m256i*)(at + 8 * j), _mm256_add_epi32(vbase, _mm256_slli_epi32(_mm256_cvtepu16_epi32(a), 6)));
            lo = _mm_min_epu16(lo, a); hi = _mm_max_epu16(hi, a); two[j / 2] = 0;
            if (j + 1 == m) break;
            const __m128i b = _mm_and_si128(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + rec + 64u * j + 64u)), bs16), m12);
            _mm256_store_si256((__m256i*)(at + 8 * j + 8), _mm256_add_epi32(vbase, _mm256_slli_epi32(_mm256_cvtepu16_epi32(b), 6)));
            lo = _mm_min_epu16(lo, b); hi = _mm_max_epu16(hi, b);
            const __m128i a4 = _mm_shuffle_epi32(a, _MM_SHUFFLE(1, 0, 3, 2));
            __m128i e = _mm_or_si128(_mm_cmpeq_epi16(a, b), _mm_cmpeq_epi16(a4, b));
            e = _mm_or_si128(e, _mm_or_si128(_mm_cmpeq_epi16(_mm_alignr_epi8(a, a, 2), b), _mm_cmpeq_epi16(_mm_alignr_epi8(a, a, 4), b)));
            e = _mm_or_si128(e, _mm_or_si128(_mm_cmpeq_epi16(_mm_alignr_epi8(a, a, 6), b), _mm_cmpeq_epi16(_mm_alignr_epi8(a, a, 10), b)));
            e = _mm_or_si128(e, _mm_or_si128(_mm_cmpeq_epi16(_mm_alignr_epi8(a, a, 12), b), _mm_cmpeq_epi16(_mm_alignr_epi8(a, a, 14), b)));
            two[j / 2] = (uint8_t)_mm_testz_si128(e, e);
        }
        const uint32_t l0 = (uint32_t)_mm_extract_epi16(_mm_minpos_epu16(lo), 0), h0 = 0xFFFFu - (uint32_t)_mm_extract_epi16(_mm_minpos_epu16(_mm_xor_si128(hi, _mm_set1_epi16(-1))), 0);
        if (base >= 0x40000u || !jl_apart(base + (l0 << 6), ((h0 - l0) << 6) + 16u, rec, left * 64u)) { JL_NOTE(2); goto out; }
        for (uint32_t j = 0; j < m;) {
            const uint8_t* const R = ls + rec + 64u * j; const uint32_t* const p = at + 8 * j;
            const int w = !(j & 1u) && two[j / 2];
            /* one record alone: both halves the same */
            const uint8_t* const R2 = w ? R + 64 : R; const uint32_t* const q = w ? p + 8 : p;
            const y8 l = jy_ld2(R + 16, R2 + 16), wa = jy_ld2(R + 32, R2 + 32), wb = jy_ld2(R + 48, R2 + 48);
            const y8 A0 = jy_ld2(ls + p[0], ls + q[0]), B0 = jy_ld2(ls + p[1], ls + q[1]), A1 = jy_ld2(ls + p[2], ls + q[2]), B1 = jy_ld2(ls + p[3], ls + q[3]);
            const y8 A2 = jy_ld2(ls + p[4], ls + q[4]), B2 = jy_ld2(ls + p[5], ls + q[5]), A3 = jy_ld2(ls + p[6], ls + q[6]), B3 = jy_ld2(ls + p[7], ls + q[7]);
            y8 X, Y, Z, va[4], vb[4];
            jy_xyz(_mm256_sub_ps(B0, A0), _mm256_sub_ps(B1, A1), _mm256_sub_ps(B2, A2), _mm256_sub_ps(B3, A3), &X, &Y, &Z);
            const y8 l2 = _mm256_mul_ps(JY_F(2.0f), l), h = jy_rcp1(l2, jy_rcp0(l2));
            const y8 dd = _mm256_fmadd_ps(X, X, _mm256_fmadd_ps(Y, Y, _mm256_fmadd_ps(Z, Z, jy_f(JY_K(0x33D6BF94)))));
            const y8 L = _mm256_fmadd_ps(jy_neg(_mm256_fmsub_ps(l, l, dd)), h, l);
            const y8 s = _mm256_fmadd_ps(jy_neg(jy_rcp1(L, jy_rcp0(L))), l, one);
            /* the tests */
            const __m256i dm = _mm256_max_epi32(_mm256_max_epi32(jy_i(jy_abs(X)), jy_i(jy_abs(Y))), jy_i(jy_abs(Z)));
            const __m256i wm = _mm256_max_epi32(jy_i(jy_abs(wa)), jy_i(jy_abs(wb)));
            __m256i bad = _mm256_or_si256(jy_out(l, 0x30800000u, 0x4E800000u), jy_out(L, 0x30800000u, 0x6E800000u));
            bad = _mm256_or_si256(bad, _mm256_or_si256(_mm256_cmpgt_epi32(dm, JY_K(0x4E7FFFFF)), _mm256_cmpgt_epi32(wm, JY_K(0x497FFFFF))));
            const y8 fx = _mm256_mul_ps(_mm256_mul_ps(X, s), k), fy = _mm256_mul_ps(_mm256_mul_ps(Y, s), k), fz = _mm256_mul_ps(_mm256_mul_ps(Z, s), k);
            jy_vec(_mm256_mul_ps(fx, wa), _mm256_mul_ps(fy, wa), _mm256_mul_ps(fz, wa), va);
            jy_vec(_mm256_mul_ps(fx, wb), _mm256_mul_ps(fy, wb), _mm256_mul_ps(fz, wb), vb);
            __m256i acc = _mm256_setzero_si256();
            const y8 z0 = _mm256_setzero_ps();
#define JL_NEW(P, op, v) const y8 n##P = _mm256_add_ps(jy_chk(op(P, v), &acc), z0)
            JL_NEW(A0, _mm256_add_ps, va[0]); JL_NEW(B0, _mm256_sub_ps, vb[0]); JL_NEW(A1, _mm256_add_ps, va[1]); JL_NEW(B1, _mm256_sub_ps, vb[1]);
            JL_NEW(A2, _mm256_add_ps, va[2]); JL_NEW(B2, _mm256_sub_ps, vb[2]); JL_NEW(A3, _mm256_add_ps, va[3]); JL_NEW(B3, _mm256_sub_ps, vb[3]);
#undef JL_NEW
            bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_max_epu32(acc, JY_K(JL_BIG)), acc));
            if (__builtin_expect(!_mm256_testz_si256(bad, bad), 0)) { JL_NOTE(3); rec += 64u * j; left -= j; goto out; }
            jy_st2(ls + p[0], ls + q[0], nA0); jy_st2(ls + p[1], ls + q[1], nB0); jy_st2(ls + p[2], ls + q[2], nA1); jy_st2(ls + p[3], ls + q[3], nB1);
            jy_st2(ls + p[4], ls + q[4], nA2); jy_st2(ls + p[5], ls + q[5], nB2); jy_st2(ls + p[6], ls + q[6], nA3); jy_st2(ls + p[7], ls + q[7], nB3);
            const y8 sa = jy_abs(s);
            sum = _mm_add_ps(sum, _mm256_castps256_ps128(sa));
            if (w) sum = _mm_add_ps(sum, _mm256_extractf128_ps(sa, 1));
            j += w ? 2u : 1u;
        }
        rec += 64u * m; left -= m;
    }
out:
    *rec_ = rec; *i_ = n - left; *sum_ = _mm_castps_si128(sum);
    return left == 0;
}

/* ---- 74E0: the points the joints carry ----
 * Groups (192 bytes) of four points: their places, for each the weights and the numbers of four joints. A point is
 *     M (sum over its joints of w (A588 of the joint's keys at the time) x (the joint's matrix at rest)) place
 * the game computes the joint's product for every point and joint; here once per joint (a cloth has 1 to 3 in the recorded
 * steps, 32 to 352 calls of A588), by the translated A588 and the ops of the loop, and only the sums are per point. The
 * products stay the same as long as the points written are apart from the keys and matrices: tested. */
typedef struct { __m128 r[4]; } jl_mat;
static __attribute__((noinline)) void jl_joint(spu_context* ctx, uint8_t* ls, uint32_t frame, uint32_t key, uint32_t rest, __m128i t, jl_mat* o)
{
    jnt_0A588(ctx, ls, frame + 0x20u, key, t); ls = ctx->ls;
    const u128 a0 = rgn_lq(ctx, ls, frame + 0x20u), a1 = rgn_lq(ctx, ls, frame + 0x30u), a2 = rgn_lq(ctx, ls, frame + 0x40u), a3 = rgn_lq(ctx, ls, frame + 0x50u);
    for (int k = 0; k < 4; k++) {
        const __m128i b = spu_xv(rgn_lq(ctx, ls, rest + 16u * (uint32_t)k));
        u128 r = spu_fm(a0, spu_xu(_mm_shuffle_epi32(b, 0x00)));
        r = spu_fma(a1, spu_xu(_mm_shuffle_epi32(b, 0x55)), r); r = spu_fma(a2, spu_xu(_mm_shuffle_epi32(b, 0xAA)), r); r = spu_fma(a3, spu_xu(_mm_shuffle_epi32(b, 0xFF)), r);
        o->r[k] = _mm_castsi128_ps(spu_xv(r));
    }
}
#define JL_JOINTS 32
static __attribute__((noinline)) int jl_c74e0(spu_context* ctx, uint8_t* ls, uint32_t frame, uint32_t rest, uint32_t keys, __m128i t, uint32_t out, uint32_t n,
                                              __m128i m0, __m128i m1, __m128i m2, __m128i m3, uint32_t* grp_, uint32_t* off_, uint32_t* i_)
{
    if (!JL_ON) return 0;
    uint32_t i = *i_, grp = *grp_, off = *off_; const uint32_t left = n - i, dst = out + off;
    if ((frame | rest | keys | dst | grp) & 15u || left - 1u >= 0x1000u || frame >= 0x40000u || frame < 0x2000u ||
        !jl_apart(dst, left * 64u, grp, left * 192u) || !jl_apart(dst, left * 64u, frame - 0x2000u, 0x2100u)) { JL_NOTE(4); return 0; }
    __attribute__((aligned(16))) jl_mat J[JL_JOINTS]; uint32_t tag[JL_JOINTS];   /* a joint's number + 1 */
    memset(tag, 0, sizeof tag);
    const __m128 M0 = _mm_castsi128_ps(m0), M1 = _mm_castsi128_ps(m1), M2 = _mm_castsi128_ps(m2), M3 = _mm_castsi128_ps(m3);
    int all = 1;
    for (; i < n; i++, grp += 192u, off += 64u) {
        const uint8_t* const G = ls + grp;
        __m128 v[4]; __m128i acc = _mm_setzero_si128(); __m256i acy = _mm256_setzero_si256();
        for (uint32_t p = 0; p < 4; p++) {
            const jl_mat* j[4];
            for (uint32_t q = 0; q < 4; q++) {
                const uint32_t id = rgn_l16(G + 0xA0u + 8u * p + 2u * q), c = id % JL_JOINTS;
                if (__builtin_expect(tag[c] != id + 1u, 0)) {
                    const uint32_t key = (keys + 112u * id) & 0x3FFFFu, r = (rest + 64u * id) & 0x3FFFFu;
                    if (!jl_apart(dst, left * 64u, key, 112u) || !jl_apart(dst, left * 64u, r, 64u) || !jl_apart(frame - 0x2000u, 0x2100u, key, 112u) || !jl_apart(frame - 0x2000u, 0x2100u, r, 64u)) { JL_NOTE(5); all = 0; goto out; }
                    for (uint32_t z = 0; z < q; z++) if (j[z] == &J[c]) { JL_NOTE(6); all = 0; goto out; }   /* two of a point's joints in one place of the table */
                    jl_joint(ctx, ls, frame, key, r, t, &J[c]); tag[c] = id + 1u;
                }
                j[q] = &J[c];
            }
            const __m128 w = jx_ld(G + 0x60u + 16u * p), P = jx_ld(G + 16u * p);
            const y8 w0 = _mm256_broadcastss_ps(w), w1 = _mm256_broadcastss_ps(_mm_shuffle_ps(w, w, 0x55)), w2 = _mm256_broadcastss_ps(_mm_shuffle_ps(w, w, 0xAA)), w3 = _mm256_broadcastss_ps(_mm_shuffle_ps(w, w, 0xFF));
            /* sums from 0: a zero's sign is all that 0 + would change */
#define JL_ROWS(k) jy_chk(_mm256_fmadd_ps(_mm256_loadu_ps((const float*)&j[3]->r[k]), w3, jy_chk(_mm256_fmadd_ps(_mm256_loadu_ps((const float*)&j[2]->r[k]), w2, \
                   jy_chk(_mm256_fmadd_ps(_mm256_loadu_ps((const float*)&j[1]->r[k]), w1, jy_chk(_mm256_mul_ps(_mm256_loadu_ps((const float*)&j[0]->r[k]), w0), &acy)), &acy)), &acy)), &acy)
            const y8 s01 = JL_ROWS(0), s23 = JL_ROWS(2);
#undef JL_ROWS
#define JL_FMA(a, b, c) jx_chk(_mm_fmadd_ps((a), (b), (c)), &acc)
            __m128 s = jx_chk(_mm_mul_ps(_mm256_castps256_ps128(s01), _mm_shuffle_ps(P, P, 0x00)), &acc);
            s = JL_FMA(_mm256_extractf128_ps(s01, 1), _mm_shuffle_ps(P, P, 0x55), s);
            s = JL_FMA(_mm256_castps256_ps128(s23), _mm_shuffle_ps(P, P, 0xAA), s);
            s = JL_FMA(_mm256_extractf128_ps(s23, 1), _mm_shuffle_ps(P, P, 0xFF), s);
            __m128 r = jx_chk(_mm_mul_ps(M0, _mm_shuffle_ps(s, s, 0x00)), &acc);
            r = JL_FMA(M1, _mm_shuffle_ps(s, s, 0x55), r); r = JL_FMA(M2, _mm_shuffle_ps(s, s, 0xAA), r); r = JL_FMA(M3, _mm_shuffle_ps(s, s, 0xFF), r);
#undef JL_FMA
            v[p] = jx_pz(r);
        }
        if (__builtin_expect(jx_bad(_mm_max_epu32(acc, _mm_max_epu32(_mm256_castsi256_si128(acy), _mm256_extracti128_si256(acy, 1)))), 0)) { JL_NOTE(7); all = 0; goto out; }
        for (uint32_t p = 0; p < 4; p++) jx_st(ls + out + off + 16u * p, v[p]);
    }
out:
    *grp_ = grp; *off_ = off; *i_ = i;
    return all;
}

/* ---- 4ED0 and 5198: the points against a capsule and against a sphere ----
 * A point (64 bytes) is its place P and its last place Q. The capsule: C = A + t D, t = (P - A) . D x inv within [0, 1], the
 * speed there W = Wa (1 - t) + Wb t; the sphere: C, W. With d = P - C, the distance e = |d| (frsqest, fi, a Newton step; 0
 * below the smallest normal), the normal N = d / (e + 0.001), it is a contact if e < radius or
 * ((P - Q) - W) . N + (e - radius) < 0. A contact is a record of 96 bytes: the point's number and the shape's, 0, N, the
 * direction of ((P - Q) - W) less its part along N, W, N radius + C; the loop ends when the records are full.
 * Eight points are tested together; a contact is then done on its own, in the points' order. The radius' four words are
 * compared as the job does (all four must say so), W's and N's fourth words are kept. */
typedef struct { __m128 A, D, inv, Wa, Wb, rad; int capsule; uint32_t shape, rec, full; } jl_shape;
/* the point's contact, record `at`; 0: not a plain number */
static __attribute__((noinline)) int jl_contact(uint8_t* ls, const jl_shape* S, uint32_t point, uint32_t num, uint32_t at)
{
    __m128i acc = _mm_setzero_si128(); const __m128 one = _mm_set1_ps(1.0f), P = jx_ld(ls + point), Q = jx_ld(ls + point + 16u);
    const __m128 xyz = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0));
#define JX(e) jx_chk((e), &acc)
#define JX_SUM(v) JX(_mm_add_ps(JX(_mm_add_ps((v), _mm_shuffle_ps((v), (v), 0x55))), _mm_shuffle_ps((v), (v), 0xAA)))   /* word 0: (x + y) + z */
#define JX_YZX(v) _mm_shuffle_ps((v), (v), _MM_SHUFFLE(3, 0, 2, 1))
    __m128 C = S->A, W = S->Wa;
    if (S->capsule) {
        const __m128 a = JX(_mm_mul_ps(JX(_mm_sub_ps(P, S->A)), S->D)), dt = JX_SUM(a);
        const __m128 t = _mm_max_ps(_mm_min_ps(JX(_mm_mul_ps(_mm_shuffle_ps(dt, dt, 0), S->inv)), one), _mm_setzero_ps());
        C = JX(_mm_fmadd_ps(S->D, t, S->A));
        W = JX(_mm_fmadd_ps(S->Wa, JX(_mm_sub_ps(one, t)), JX(_mm_mul_ps(S->Wb, t))));
    }
    const __m128 d = JX(_mm_sub_ps(P, C)), V = JX(_mm_sub_ps(JX(_mm_sub_ps(P, Q)), W)), dd = JX(_mm_mul_ps(d, d));
    __m128 q = JX_SUM(dd); q = _mm_shuffle_ps(q, q, 0);
#define JX8(e) _mm256_castps256_ps128(e)
#define J8X(e) _mm256_castps128_ps256(e)
    const int far = _mm_comigt_ss(q, _mm_castsi128_ps(_mm_set1_epi32(0x00800000)));
    const __m128 q1 = far ? q : one, rt = JX8(jy_rsq1(J8X(q1), jy_rsq0(J8X(q1))));
    const __m128 e = far ? JX(_mm_mul_ps(JX(rt), q)) : _mm_setzero_ps(), e1 = JX(_mm_add_ps(e, _mm_castsi128_ps(_mm_set1_epi32(0x3A83126E))));
    const __m128 N = JX(_mm_mul_ps(d, JX(JX8(jy_rcp1(J8X(e1), jy_rcp0(J8X(e1))))))), N1 = JX_YZX(N);
    const __m128 a = JX(_mm_mul_ps(N, JX_YZX(V)));
    const __m128 X = _mm_and_ps(JX_YZX(JX(_mm_fnmadd_ps(V, N1, a))), xyz);   /* V x N */
    const __m128 T = _mm_and_ps(JX_YZX(JX(_mm_fnmadd_ps(N, JX_YZX(X), JX(_mm_mul_ps(X, N1))))), xyz);
    const __m128 tt = JX(_mm_mul_ps(T, T));
    __m128 g = JX_SUM(tt); g = JX(_mm_add_ps(_mm_shuffle_ps(g, g, 0), _mm_castsi128_ps(_mm_set1_epi32(0x3A83126E))));
    const __m128 U = JX(_mm_mul_ps(T, JX(JX8(jy_rsq1(J8X(g), jy_rsq0(J8X(g))))))), R = JX(_mm_fmadd_ps(N, S->rad, C));
    /* the reciprocals' inputs: in [0.001, 2^125) */
    if (jx_bad(acc) || _mm_movemask_ps(_mm_cmplt_ps(_mm_max_ps(_mm_max_ps(e1, g), q), _mm_set1_ps(4.0e37f))) != 0xF) return 0;
    const uint32_t shape = rgn_l16r(ls, S->shape + 0xB8u, 2);
    rgn_s16(ls + at, num); jx_st(ls + at + 0x10u, _mm_setzero_ps()); rgn_s16(ls + at + 2u, shape);
    jx_st(ls + at + 0x50u, jx_pz(R)); jx_st(ls + at + 0x40u, jx_pz(W)); jx_st(ls + at + 0x20u, jx_pz(N)); jx_st(ls + at + 0x30u, jx_pz(U));
    return 1;
#undef JX
#undef JX_SUM
#undef JX_YZX
#undef JX8
#undef J8X
}
/* the points from *num on (at *pt) to `end`: 1 done, 0 the rest is for the translated loop */
JL_I int jl_points(uint8_t* ls, const jl_shape* S, uint32_t end, uint32_t* num_, uint32_t* pt_, uint32_t* contacts_, uint32_t* here_)
{
    uint32_t num = *num_, pt = *pt_, nc = *contacts_; const uint32_t n = end - num;
    if ((pt | S->rec) & 15u || n - 1u >= 0x1000u || nc >= S->full || S->full > 0x1000u || pt >= 0x40000u ||
        !jl_apart(pt, n * 64u, S->rec + 96u * nc, 96u * (S->full - nc))) { JL_NOTE(8); return 0; }
#define J8(v, k) _mm256_broadcastss_ps(_mm_permute_ps(v, 0x55 * (k)))
    const y8 Ax = J8(S->A, 0), Ay = J8(S->A, 1), Az = J8(S->A, 2), Dx = J8(S->D, 0), Dy = J8(S->D, 1), Dz = J8(S->D, 2), one = JY_F(1.0f), zero = _mm256_setzero_ps();
    const y8 ax = J8(S->Wa, 0), ay = J8(S->Wa, 1), az = J8(S->Wa, 2), bx = J8(S->Wb, 0), by = J8(S->Wb, 1), bz = J8(S->Wb, 2), inv = J8(S->inv, 0), rad = J8(S->rad, 0);
#undef J8
    int all = 1;
    for (uint32_t i = 0; i < n;) {
        const uint32_t m = n - i < 8u ? n - i : 8u; const uint8_t* p[8];
        for (uint32_t k = 0; k < 8; k++) p[k] = ls + pt + 64u * (k < m ? k : m - 1u);
        /* [P | Q] of each; points 0-3 in the low halves of the results, 4-7 in the high ones */
        __m256i acc = _mm256_setzero_si256();
#define JC(e) jy_chk((e), &acc)
        y8 Px, Py, Pz, Vx, Vy, Vz;
        {
            const y8 P0 = jy_ld2(p[0], p[4]), P1 = jy_ld2(p[1], p[5]), P2 = jy_ld2(p[2], p[6]), P3 = jy_ld2(p[3], p[7]);
            const y8 Q0 = jy_ld2(p[0] + 16, p[4] + 16), Q1 = jy_ld2(p[1] + 16, p[5] + 16), Q2 = jy_ld2(p[2] + 16, p[6] + 16), Q3 = jy_ld2(p[3] + 16, p[7] + 16);
            jy_xyz(P0, P1, P2, P3, &Px, &Py, &Pz);
            jy_xyz(_mm256_sub_ps(P0, Q0), _mm256_sub_ps(P1, Q1), _mm256_sub_ps(P2, Q2), _mm256_sub_ps(P3, Q3), &Vx, &Vy, &Vz);
            JC(Vx); JC(Vy); JC(Vz);
        }
        y8 dx = JC(_mm256_sub_ps(Px, Ax)), dy = JC(_mm256_sub_ps(Py, Ay)), dz = JC(_mm256_sub_ps(Pz, Az)), Wx = ax, Wy = ay, Wz = az;
        if (S->capsule) {
            const y8 a = JC(_mm256_add_ps(JC(_mm256_add_ps(JC(_mm256_mul_ps(dx, Dx)), JC(_mm256_mul_ps(dy, Dy)))), JC(_mm256_mul_ps(dz, Dz))));
            const y8 t = _mm256_max_ps(_mm256_min_ps(JC(_mm256_mul_ps(a, inv)), one), zero), u = _mm256_sub_ps(one, t);
            dx = JC(_mm256_sub_ps(Px, JC(_mm256_fmadd_ps(Dx, t, Ax)))); dy = JC(_mm256_sub_ps(Py, JC(_mm256_fmadd_ps(Dy, t, Ay)))); dz = JC(_mm256_sub_ps(Pz, JC(_mm256_fmadd_ps(Dz, t, Az))));
            Wx = JC(_mm256_fmadd_ps(ax, u, JC(_mm256_mul_ps(bx, t)))); Wy = JC(_mm256_fmadd_ps(ay, u, JC(_mm256_mul_ps(by, t)))); Wz = JC(_mm256_fmadd_ps(az, u, JC(_mm256_mul_ps(bz, t))));
        }
        const y8 q = JC(_mm256_add_ps(JC(_mm256_add_ps(JC(_mm256_mul_ps(dx, dx)), JC(_mm256_mul_ps(dy, dy)))), JC(_mm256_mul_ps(dz, dz))));
        const y8 far = _mm256_cmp_ps(q, jy_f(JY_K(0x00800000)), _CMP_GT_OQ), q1 = _mm256_blendv_ps(one, q, far);
        const y8 e = _mm256_and_ps(JC(_mm256_mul_ps(JC(jy_rsq1(q1, jy_rsq0(q1))), q)), far), e1 = _mm256_add_ps(e, jy_f(JY_K(0x3A83126E)));
        const y8 g = JC(jy_rcp1(e1, jy_rcp0(e1))), gap = JC(_mm256_sub_ps(e, rad));
        const y8 nx = JC(_mm256_mul_ps(JC(_mm256_sub_ps(Vx, Wx)), JC(_mm256_mul_ps(dx, g)))), ny = JC(_mm256_mul_ps(JC(_mm256_sub_ps(Vy, Wy)), JC(_mm256_mul_ps(dy, g))));
        const y8 nz = JC(_mm256_mul_ps(JC(_mm256_sub_ps(Vz, Wz)), JC(_mm256_mul_ps(dz, g))));
        const y8 vn = JC(_mm256_add_ps(JC(_mm256_add_ps(nx, ny)), nz));
        const y8 hit = _mm256_or_ps(_mm256_cmp_ps(gap, zero, _CMP_LT_OQ), _mm256_cmp_ps(JC(_mm256_add_ps(vn, gap)), zero, _CMP_LT_OQ));
#undef JC
        if (__builtin_expect(jy_bad(acc, JL_BIG) | (_mm256_movemask_ps(_mm256_cmp_ps(q, JY_F(4.0e37f), _CMP_NLT_UQ)) != 0), 0)) { JL_NOTE(9); all = 0; break; }
        uint32_t h = (uint32_t)_mm256_movemask_ps(hit) & ((1u << m) - 1u);
        uint32_t done = m;
        while (h) {
            const uint32_t k = (uint32_t)__builtin_ctz(h); h &= h - 1u;
            /* the last record: the loop ends in there */
            if (nc + 1u >= S->full || !jl_contact(ls, S, pt + 64u * k, num + k, S->rec + 96u * nc)) { JL_NOTE(10); done = k; all = 0; break; }
            nc++; ++*here_;
        }
        i += done; num += done; pt += 64u * done;
        if (!all) break;
    }
    *num_ = num; *pt_ = pt; *contacts_ = nc;
    return all;
}
JL_I int jl_same(__m128i v) { return _mm_test_all_ones(_mm_cmpeq_epi32(v, _mm_shuffle_epi32(v, 0))); }
static __attribute__((noinline)) int jl_c4ed0(spu_context* ctx, uint8_t* ls, uint32_t shape, uint32_t rec, uint32_t full, uint32_t end, __m128i A, __m128i D, __m128i inv,
                                              __m128i Wa, __m128i Wb, __m128i rad, uint32_t* num, uint32_t* q, uint32_t* contacts, uint32_t* here)
{
    if (!JL_ON) return 0;
    if (!jl_same(rad) || !jl_same(inv)) { JL_NOTE(11); return 0; }
    const jl_shape S = { _mm_castsi128_ps(A), _mm_castsi128_ps(D), _mm_castsi128_ps(inv), _mm_castsi128_ps(Wa), _mm_castsi128_ps(Wb), _mm_castsi128_ps(rad), 1, shape, rec, full };
    uint32_t p = *q - 16u; const int r = jl_points(ls, &S, end, num, &p, contacts, here); *q = p + 16u; return r;
}
static __attribute__((noinline)) int jl_c5198(spu_context* ctx, uint8_t* ls, uint32_t shape, uint32_t rec, uint32_t full, uint32_t end, __m128i C, __m128i W, __m128i rad,
                                              uint32_t* num, uint32_t* p, uint32_t* contacts, uint32_t* here)
{
    if (!JL_ON) return 0;
    if (!jl_same(rad)) { JL_NOTE(11); return 0; }
    const __m128 o = _mm_setzero_ps();
    const jl_shape S = { _mm_castsi128_ps(C), o, o, _mm_castsi128_ps(W), o, _mm_castsi128_ps(rad), 0, shape, rec, full };
    return jl_points(ls, &S, end, num, p, contacts, here);
}

/* ---- 5908: the points' motion ----
 * f = clamp(drag (y grow + ...)) from the point's third quadword (its x is kept, its y taken and cleared):
 * P' = P + (P - Q) (1 - f) r + G r with r = 1 / (1 + f + eps); Q' = P; the w of both the word at C4DC. Two points at a time. */
static __attribute__((noinline)) int jl_c5908(spu_context* ctx, uint8_t* ls, uint32_t n, __m128i cap_, __m128i grow_, __m128i G_, __m128i drag_, uint32_t* pt_, uint32_t* i_)
{
    if (!JL_ON) return 0;
    uint32_t pt = *pt_, i = *i_; const uint32_t left = n - i;
    if (pt & 15u || left - 1u >= 0x1000u || !jl_apart(pt, left * 64u, 0xC4D0u, 0x50u)) { JL_NOTE(12); return 0; }
    const y8 one = JY_F(1.0f), zero = _mm256_setzero_ps();
    const y8 cap = _mm256_broadcast_ps((const __m128*)&cap_), grow = _mm256_broadcast_ps((const __m128*)&grow_), G = _mm256_broadcast_ps((const __m128*)&G_), drag = _mm256_broadcast_ps((const __m128*)&drag_);
    const __m128 kw_ = jx_ld(ls + 0xC4D0u), eps_ = jx_ld(ls + 0xC510u);
    const y8 kw = _mm256_broadcast_ps(&kw_), eps = _mm256_broadcast_ps(&eps_);
    int all = 1;
    while (i < n) {
        const uint32_t two = n - i >= 2u; uint8_t* const a = ls + pt; uint8_t* const b = two ? a + 64 : a;
        const y8 P = jy_ld2(a, b), Q = jy_ld2(a + 16, b + 16), M = jy_ld2(a + 32, b + 32), x = _mm256_permute_ps(M, 0x00), y = _mm256_permute_ps(M, 0x55);
        __m256i acc = _mm256_setzero_si256();
#define JC(e) jy_chk((e), &acc)
        const y8 f = JC(_mm256_mul_ps(drag, JC(_mm256_fmadd_ps(JC(_mm256_sub_ps(cap, x)), JC(_mm256_mul_ps(y, grow)), x))));
        const y8 t = _mm256_max_ps(_mm256_min_ps(f, one), zero), d = JC(_mm256_add_ps(_mm256_add_ps(one, t), eps));
        const y8 r = JC(jy_rcp1(d, jy_rcp0(d)));
        const y8 v = JC(_mm256_mul_ps(JC(_mm256_sub_ps(P, Q)), _mm256_sub_ps(one, t)));
        const y8 N = _mm256_add_ps(JC(_mm256_fmadd_ps(G, r, JC(_mm256_fmadd_ps(v, r, P)))), zero);
#undef JC
        const __m256i odd = jy_out(d, 0x30800000u, 0x4E800000u);
        if (__builtin_expect(jy_bad(acc, JL_BIG) || !_mm256_testz_si256(odd, odd), 0)) { JL_NOTE(13); all = 0; break; }
        jy_st2(a + 32, b + 32, _mm256_blend_ps(M, zero, 0x22)); jy_st2(a + 16, b + 16, _mm256_blend_ps(P, kw, 0x88)); jy_st2(a, b, _mm256_blend_ps(N, kw, 0x88));
        i += 1u + two; pt += 64u + 64u * two;
    }
    *pt_ = pt; *i_ = i;
    return all;
}

/* ---- 57C8: the points drawn to where the joints carry them ----
 * Per group of four (192 bytes: the points' numbers at 0x40, their weights w at 0x50): g = 1 - w, r = 1 / (k - g k + g),
 * P += (carried - P) (1 - r g); the w of P the word at C4DC. A point may be in a group
 * twice (the last group is filled up so): the second reads what the first wrote. */
static __attribute__((noinline)) int jl_c57c8(spu_context* ctx, uint8_t* ls, uint32_t pts, __m128i k_, uint32_t n, uint32_t* grp_, uint32_t* i_, uint32_t* from_)
{
    if (!JL_ON) return 0;
    uint32_t grp = *grp_, i = *i_, from = *from_; const uint32_t left = n - i;
    if ((grp | from | pts) & 15u || left - 1u >= 0x1000u || grp >= 0x40000u || from >= 0x40000u || pts >= 0x40000u || left * 192u > 0x40000u - grp || left * 64u > 0x40000u - from) { JL_NOTE(14); return 0; }
    const __m128 k = _mm_castsi128_ps(k_), one = _mm_set1_ps(1.0f), kw = jx_ld(ls + 0xC4D0u);
    if (!jl_same(k_)) { JL_NOTE(15); return 0; }
    int all = 1;
    for (; i < n; i++, grp += 192u, from += 64u) {
        const uint8_t* const g = ls + grp; __m128i acc = _mm_setzero_si128();
#define JX(e) jx_chk((e), &acc)
        const __m128 v = JX(_mm_sub_ps(one, jx_ld(g + 0x50))), d = JX(_mm_add_ps(JX(_mm_fnmadd_ps(k, v, k)), v));
        const __m128 r = JX(_mm256_castps256_ps128(jy_rcp1(_mm256_castps128_ps256(d), jy_rcp0(_mm256_castps128_ps256(d)))));
        const __m128 s = JX(_mm_sub_ps(one, JX(_mm_mul_ps(r, v))));
        const __m128i odd = _mm_or_si128(_mm_cmpgt_epi32(_mm_set1_epi32(0x30800000), _mm_castps_si128(d)), _mm_cmpgt_epi32(_mm_castps_si128(d), _mm_set1_epi32(0x4E7FFFFF)));
        __m128 N[4]; uint32_t at[4];
        const __m128 S[4] = { _mm_shuffle_ps(s, s, 0x00), _mm_shuffle_ps(s, s, 0x55), _mm_shuffle_ps(s, s, 0xAA), _mm_shuffle_ps(s, s, 0xFF) };
        int fine = 1;
        for (uint32_t p = 0; p < 4; p++) {
            at[p] = pts + (rgn_l32(g + 0x40u + 4u * p) << 6);
            fine &= jl_apart(at[p], 16u, grp, left * 192u) && jl_apart(at[p], 16u, from, left * 64u) && jl_apart(at[p], 16u, 0xC4D0u, 16u);
        }
        if (!fine) { JL_NOTE(16); all = 0; break; }
        for (uint32_t p = 0; p < 4; p++) {
            __m128 P = jx_ld(ls + at[p]);
            for (uint32_t z = 0; z < p; z++) if (at[z] == at[p]) P = N[z];
            N[p] = _mm_blend_ps(jx_pz(JX(_mm_fmadd_ps(JX(_mm_sub_ps(jx_ld(ls + from + 16u * p), P)), S[p], P))), kw, 8);
        }
#undef JX
        if (__builtin_expect(jx_bad(acc) || !_mm_testz_si128(odd, odd), 0)) { JL_NOTE(17); all = 0; break; }
        for (uint32_t p = 0; p < 4; p++) jx_st(ls + at[p], N[p]);
    }
    *grp_ = grp; *i_ = i; *from_ = from;
    return all;
}
/* 0x9FB8 to 0x9FC8: n bytes at a, a quadword v at a time (the job's fill of a buffer) */
static __attribute__((noinline)) int jl_c9fb8(spu_context* ctx, uint8_t* ls, uint32_t n, uint32_t a, __m128i v, uint32_t* a_)
{
    (void)ctx;
    if (!JL_ON || ((a | n) & 15u) || !n || n > SPU_LS_SIZE || a > SPU_LS_SIZE - n) return 0;
    RGN_WR(ls + a, (int)n);
    const __m256i b = _mm256_broadcastsi128_si256(_mm_shuffle_epi8(v, jx_swap())); uint8_t* p = ls + a; uint32_t o = 0;
    for (; o + 128u <= n; o += 128u) {
        _mm256_storeu_si256((__m256i*)(p + o), b); _mm256_storeu_si256((__m256i*)(p + o + 32), b);
        _mm256_storeu_si256((__m256i*)(p + o + 64), b); _mm256_storeu_si256((__m256i*)(p + o + 96), b);
    }
    for (; o < n; o += 16u) _mm_storeu_si128((__m128i*)(p + o), _mm256_castsi256_si128(b));
    *a_ = a + n;
    return 1;
}
#endif
