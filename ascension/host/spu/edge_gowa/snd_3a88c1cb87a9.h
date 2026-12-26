/* The decoder job (jobmod_3a88c1cb87a9_e11A08): its loops as whole functions, 256 bits wide. See snd_common.h. */
#ifndef GOWA_SND_3A88C1CB87A9_H
#define GOWA_SND_3A88C1CB87A9_H
#include "snd_common.h"
#ifdef SND_NATIVE
#define SM_CODE_END 0x22000u     /* code and constants end below */
static int sm_14380(spu_context* ctx) { return snd_resample4(ctx, 0x1E330, 0x1F350, 0x1F460, SM_CODE_END); }
static int sm_14D80(spu_context* ctx) { return snd_ramp_add(ctx, 0x1F780, SM_CODE_END); }
static int sm_14700(spu_context* ctx) { return snd_ramp_copy(ctx, 0x1F490, SM_CODE_END); }
static int sm_1A000(spu_context* ctx) { return snd_weave(ctx, 0x1F990, SM_CODE_END); }
static int sm_1A100(spu_context* ctx) { return snd_unweave(ctx, 0x1FA30, SM_CODE_END); }
static int sm_14A80(spu_context* ctx) { return snd_biquad(ctx, 0x1F740, SM_CODE_END); }
/* ---- 13A00, 13C80: pairs of values out of the bit stream (big values), the second with "linbits" (r10 of them) after a
 * 15. r3 -> the stream's address, r4 -> the bit buffer (a quadword), r5 pairs, r6 -> bits in the buffer, r7 the code
 * tree (halfwords: -n: an inner node, its 1 branch n further on than its 0 branch, which is next; else x * 16 + y),
 * r8 -> bits left outside the buffer, r9 -> the output's address.
 * The buffer is filled where the lifted code fills it (what is left in the cells depends on it): at the start with no
 * more than 120 bits in it; between x and y of a pair when the pair before left no more than 40 (4 (linbits + 10)).
 * Not written: words 1-3 of the bit count's and the bits left's cells. The lifted code runs the same subtractions on
 * them with what its vectors hold there. The cells are in the frame of the only caller, 115F8 (20 and 40 off its r1),
 * which loads them for word 0 only (its stores put word 0 into the quadword: shufb with a cwd mask), as these two do. */
SND_INL unsigned __int128 sm_be128(const uint8_t* p) { uint64_t h, l; memcpy(&h, p, 8); memcpy(&l, p + 8, 8); return (unsigned __int128)__builtin_bswap64(h) << 64 | __builtin_bswap64(l); }
SND_INL uint32_t sm_be32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
SND_INL void sm_wr32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
/* The trees are tables of the game's (halfwords in preorder, at most 512 nodes, a table for each kind of code): what the first 9 bits
 * lead to is worked out once for each and kept with a copy of the table, which is compared at every call. Filled once
 * and never changed after "ready": two SPUs may look at them at the same time, and one that finds no ready one walks
 * the tree. An entry: bits used << 8 | x << 4 | y, or 8000 | the inner node 9 bits lead to. */
typedef struct { uint32_t state, len; uint8_t src[1024]; uint16_t to[512]; } sm_tree;      /* state 0 empty, 1 being filled, 2 ready */
static sm_tree sm_trees[32]; static uint32_t sm_tree_bad;
static __attribute__((noinline)) int sm_tree_fill(sm_tree* e, const uint8_t* t)
{
    uint32_t open = 1, n = 0;
    while (open) { if (n >= 512) return 0; open += (t[2 * n] & 0x80) ? 1 : -1u; n++; }
    e->len = (2 * n + 31) & ~31u; memcpy(e->src, t, e->len);
    for (uint32_t c = 0; c < 512; c++) {
        uint32_t p = 0, d = 0; int32_t node;
        for (;;) {
            if (p >= n) return 0;
            node = (int16_t)(e->src[2 * p] << 8 | e->src[2 * p + 1]);
            if (node >= 0 || d == 9) break;
            p += 1 + ((c >> (8 - d) & 1) ? (uint32_t)-node : 0); d++;
        }
        if (node > 255) return 0;
        e->to[c] = (uint16_t)(node < 0 ? 0x8000u | p : d << 8 | (uint32_t)node);
    }
    return 1;
}
SND_INL const uint16_t* sm_tree_of(const uint8_t* t)
{
    uint64_t k; memcpy(&k, t, 8);
    uint32_t i = (uint32_t)((k * 0x9E3779B97F4A7C15ull) >> 59);
    for (int probe = 0; probe < 32; probe++, i = (i + 1) & 31) {
        sm_tree* const e = &sm_trees[i];
        uint32_t s = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
        if (SND_LIKELY(s == 2)) {
            __m256i d = _mm256_setzero_si256();
            for (uint32_t o = 0; o < e->len; o += 32) d = _mm256_or_si256(d, _mm256_xor_si256(_mm256_loadu_si256((const __m256i*)(e->src + o)), _mm256_loadu_si256((const __m256i*)(t + o))));
            if (_mm256_testz_si256(d, d)) return e->to;
            continue;
        }
        if (s == 0 && __atomic_load_n(&sm_tree_bad, __ATOMIC_RELAXED) < 16 && __atomic_compare_exchange_n(&e->state, &s, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            if (sm_tree_fill(e, t)) { __atomic_store_n(&e->state, 2, __ATOMIC_RELEASE); return e->to; }
            __atomic_store_n(&e->state, 0, __ATOMIC_RELEASE); __atomic_fetch_add(&sm_tree_bad, 1, __ATOMIC_RELAXED);        /* no tree: a few tries, then no more */
        }
        return 0;
    }
    return 0;
}
SND_INL int sm_pairs(spu_context* ctx, const int lin)
{
    if (SPU_X_IRQ(ctx)) return 0;
    uint8_t* const ls = ctx->ls;
    const uint32_t cp = SND_R(ctx, 3), cb = SND_R(ctx, 4), cn = SND_R(ctx, 6), tab = SND_R(ctx, 7), cr = SND_R(ctx, 8), co = SND_R(ctx, 9), lb = lin ? SND_R(ctx, 10) : 0;
    const int32_t count = (int32_t)SND_R(ctx, 5);
    if (count <= 0 || count > 0x200 || (cn & 15) || cn < SM_CODE_END || cn > SPU_LS_SIZE - 0x50 || co != cn + 16 || cr != cn + 32 || cb != cn + 64 || !snd_out_ok(cp, 16, SM_CODE_END) || !snd_apart(cp, 16, cn, 0x50) || (tab & 15) || tab > SPU_LS_SIZE - 0x1000) return 0;
    if (lin && (lb == 0 || lb > 13 || sm_be32(ls + 0x1E250) != 8)) return 0;
    uint32_t ptr = sm_be32(ls + cp), out = sm_be32(ls + co);
    const uint32_t len = 8 * (uint32_t)count;
    int32_t bits = (int32_t)sm_be32(ls + cn), rem = (int32_t)sm_be32(ls + cr);
    if ((out & 7) || out < SM_CODE_END || out > SPU_LS_SIZE - len || bits < 0 || bits > 128 || rem < -0x100000 || rem > 0x100000 || !snd_apart(out, len, cn, 0x50) || !snd_apart(out, len, cp, 16) || !snd_apart(out, len, tab, 0x1000)) return 0;
    uint64_t hi, lo;
    { const unsigned __int128 b = sm_be128(ls + cb); hi = (uint64_t)(b >> 64); lo = (uint64_t)b; }
    const int32_t few = lin ? 4 * ((int32_t)lb + 10) : 40;
#define SM_FILL() do { \
        if (SND_UNLIKELY(bits < 0 || bits > 120 || ptr > SPU_LS_SIZE - 32 || !snd_apart(ptr & ~15u, 32, out, len))) return 0; \
        const uint32_t r = (uint32_t)-bits & 7, by = (uint32_t)(bits + 7) >> 3, ad = (uint32_t)(128 - bits) >> 3; \
        unsigned __int128 b = (unsigned __int128)hi << 64 | lo; \
        b = ((b >> r) | (sm_be128(ls + ptr) >> (8 * by))) << r; \
        hi = (uint64_t)(b >> 64); lo = (uint64_t)b; ptr += ad; rem -= (int32_t)(8 * ad); bits += (int32_t)(8 * ad); } while (0)
#define SM_SKIP(n) do { const uint32_t n_ = (n); hi = hi << n_ | (lo >> 1) >> (63 - n_); lo <<= n_; bits -= (int32_t)n_; } while (0)
    if (bits <= 120) SM_FILL();
    int full = bits > few;
    if (!(bits > -rem)) return 0;
    const uint8_t* const t0 = ls + tab;
    const uint16_t* const to = sm_tree_of(t0);
    uint8_t* o = ls + out;
    int32_t left = count;
    do {
        uint64_t w = hi; uint32_t n = 0, p = 0;
        int32_t node;
        if (SND_LIKELY(to != 0)) {
            const uint32_t e = to[w >> 55];
            n = e >> 8; node = (int32_t)(e & 255);
            if (SND_UNLIKELY(e & 0x8000)) { n = 9; p = 2 * (e & 0x1FF); uint16_t v; memcpy(&v, t0 + p, 2); node = (int16_t)__builtin_bswap16(v); }
            w <<= n;
        }
        else node = (int16_t)(t0[0] << 8 | t0[1]);
        while (SND_UNLIKELY(node < 0)) {
            p += 2 + ((uint32_t)(-2 * node) & (uint32_t)((int64_t)w >> 63));
            w <<= 1; n++;
            if (SND_UNLIKELY(n > 24 || p > 0xFFE)) return 0;
            uint16_t h; memcpy(&h, t0 + p, 2); node = (int16_t)__builtin_bswap16(h);
        }
        uint32_t x = (uint32_t)node >> 4, y = (uint32_t)node & 15;
        if (lin && x >= 15) { x += (uint32_t)(w >> (64 - lb)); w <<= lb; n += lb; }
        const uint32_t sx = (uint32_t)((int64_t)w >> 63);
        { const uint32_t c = x != 0; w <<= c; n += c; }
        if (!full) { SM_SKIP(n); n = 0; SM_FILL(); w = hi; }
        if (lin && y == 15) { y += (uint32_t)(w >> (64 - lb)); w <<= lb; n += lb; }
        const uint32_t sy = (uint32_t)((int64_t)w >> 63);
        n += y != 0;
        SM_SKIP(n);
        full = bits > few;
        sm_wr32(o, (x ^ sx) - sx); sm_wr32(o + 4, (y ^ sy) - sy); o += 8;
        left--;
    } while (left > 0 && bits > -rem);
#undef SM_FILL
#undef SM_SKIP
    sm_wr32(ls + cp, ptr); sm_wr32(ls + cn, (uint32_t)bits); sm_wr32(ls + cr, (uint32_t)rem);
    { const uint64_t a = __builtin_bswap64(hi), b = __builtin_bswap64(lo); memcpy(ls + cb, &a, 8); memcpy(ls + cb + 8, &b, 8); }
    { __m128i q = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + co)), snd_rev1()); q = _mm_add_epi32(q, lin ? _mm_setr_epi32(8 * (count - left), 0, 0, 0) : _mm_set1_epi32(8 * (count - left))); _mm_storeu_si128((__m128i*)(ls + co), _mm_shuffle_epi8(q, snd_rev1())); }
    if (lin) snd_st4(ls + 0x1E240, snd_r(ctx, 1));      /* its save of r1 */
    return 1;
}
static int sm_13A00(spu_context* ctx) { return sm_pairs(ctx, 0); }
static int sm_13C80(spu_context* ctx) { return sm_pairs(ctx, 1); }

/* ---- 14000: values -> samples: r3 values, r4 the scale's index for each, r5 out, r6 scales, r7 |x| ^ (4/3) (to 1026), r8 count.
 * out = sign(x) | (|x| > 1023 ? pow[|x| >> 3] * 16 : pow[|x|]) * scale[an index outside 0..127: 127] */
SND_INL __m256 sm_pick8(const uint8_t* t, const uint32_t* i)
{
#define SM_L(j) _mm_insert_epi32(_mm_insert_epi32(_mm_insert_epi32(_mm_loadu_si32(t + 4 * (size_t)i[j]), *(const int32_t*)(t + 4 * (size_t)i[(j) + 1]), 1), *(const int32_t*)(t + 4 * (size_t)i[(j) + 2]), 2), *(const int32_t*)(t + 4 * (size_t)i[(j) + 3]), 3)
    return _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(SM_L(0)), SM_L(4), 1), snd_rev()));
#undef SM_L
}
static int sm_14000(spu_context* ctx)
{
    static const uint32_t k[] = { 0, 0xFFFFFFFC, 0xFFFFFFF8, 0xFFFFFFF4, 0x3FF, 0x3FF, 0x3FF, 0x3FF, 0x41800000, 0x41800000, 0x41800000, 0x41800000, 0x80000000, 0x80000000, 0x80000000, 0x80000000, 0xFFFFFFFF, 0, 0, 0, 0, 0, 0xFFFFFFFF, 0, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0 };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t in = SND_R(ctx, 3), ix = SND_R(ctx, 4), out = SND_R(ctx, 5), sc = SND_R(ctx, 6), pw = SND_R(ctx, 7), n = SND_R(ctx, 8);
    if (n == 0 || (n & 7) || n > 0x1000 || !snd_in_ok(in, 4 * n) || !snd_in_ok(ix, 4 * n) || !snd_out_ok(out, 4 * n, SM_CODE_END) || !snd_in_ok(sc, 0x200) || !snd_in_ok(pw, 0x1010) || !snd_apart(in, 4 * n, out, 4 * n) || !snd_apart(ix, 4 * n, out, 4 * n) || !snd_apart(sc, 0x200, out, 4 * n) || !snd_apart(pw, 0x1010, out, 4 * n) || !snd_same(ls + 0x1E260, k, 28)) return 0;
    const int zero = sm_be32(ls + pw) == 0;     /* 0 ^ (4/3): 0 times any scale is 0 on the SPU */
    __m256i acc = _mm256_setzero_si256(), top = acc;
    /* (a value past the table reads anywhere: seen before anything is written) */
    for (uint32_t i = 0; i < 4 * n; i += 32) top = _mm256_max_epu32(top, _mm256_abs_epi32(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + in + i)), snd_rev())));
    if (!_mm256_testz_si256(top, _mm256_set1_epi32((int)0xFFFFE000u))) return 0;
    for (uint32_t i = 0; i < 4 * n; i += 32) {
        const __m256i x = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + in + i)), snd_rev());
        if (_mm256_testz_si256(x, x) && zero) { _mm256_storeu_si256((__m256i*)(ls + out + i), x); continue; }
        const __m256i a = _mm256_abs_epi32(x), big = _mm256_cmpgt_epi32(a, _mm256_set1_epi32(0x3FF));
        const __m256i ip = _mm256_blendv_epi8(a, _mm256_srli_epi32(a, 3), big);
        uint32_t p[8] __attribute__((aligned(32))), s[8] __attribute__((aligned(32)));
        _mm256_store_si256((__m256i*)p, ip);
        _mm256_store_si256((__m256i*)s, _mm256_min_epu32(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + ix + i)), snd_rev()), _mm256_set1_epi32(127)));
        __m256 v = sm_pick8(ls + pw, p);
        if (!_mm256_testz_si256(big, big)) v = _mm256_blendv_ps(v, _mm256_mul_ps(v, _mm256_set1_ps(16.0f)), _mm256_castsi256_ps(big));
        const __m256 r = snd_p0(_mm256_mul_ps(v, sm_pick8(ls + sc, s)));
        acc = snd_acc(acc, r);
        snd_st8(ls + out + i, _mm256_or_ps(r, _mm256_and_ps(_mm256_castsi256_ps(x), _mm256_set1_ps(-0.0f))));
    }
    if (snd_bad(acc)) return 0;
    /* r28-r32: the alias loop 14280 stores them before its first pass is done; with one subband in use there is no other
     * pass, and what it stored stays among the channel's lines */
    snd_wi(ctx, 28, _mm_set1_epi32(127)); snd_wi(ctx, 29, _mm_setzero_si128());
    for (int i = 0; i < 3; i++) { static const uint32_t at[3] = { 0x1E260, 0x1E2B0, 0x1E2C0 }; snd_w(ctx, 30 + i, snd_ld4(ls + at[i])); }
    return 1;
}

/* ---- 12E00: the synthesis filter bank of a granule: 18 times E8A8 (a 32-point cosine transform of 32 subbands, into a
 * column of each half of the ring V) and 15400 (32 samples out: V times the window, 16 products a sample).
 * r3 -> the channel (its word 2 -> x, x + 200 -> the ring's place), r4 samples out (18 x 32, 16 bits), r5 subbands
 * (18 x 32), r6 V: two halves 480 apart, 16 rows of 16 slots and a 17th (even slots only). Leaves r3 = the new place.
 * Here the ring and the window are turned round (a vector is 8 rows of one slot, not 4 slots of a row) and 8 of the 18
 * transforms go at once; each sample is the same sum in the same order: a chain over slots j, j + 4, j + 8, j + 12
 * for each j of 0-3, then (0 + 1) + (2 + 3).
 * All of V but row 16's odd slots is written anew by the 18 steps, so it is stored once, at the end. */
SND_INL void sm_turn8(__m256* r)
{
    const __m256 a0 = _mm256_unpacklo_ps(r[0], r[1]), a1 = _mm256_unpackhi_ps(r[0], r[1]), a2 = _mm256_unpacklo_ps(r[2], r[3]), a3 = _mm256_unpackhi_ps(r[2], r[3]);
    const __m256 a4 = _mm256_unpacklo_ps(r[4], r[5]), a5 = _mm256_unpackhi_ps(r[4], r[5]), a6 = _mm256_unpacklo_ps(r[6], r[7]), a7 = _mm256_unpackhi_ps(r[6], r[7]);
    const __m256 b0 = _mm256_shuffle_ps(a0, a2, 0x44), b1 = _mm256_shuffle_ps(a0, a2, 0xEE), b2 = _mm256_shuffle_ps(a1, a3, 0x44), b3 = _mm256_shuffle_ps(a1, a3, 0xEE);
    const __m256 b4 = _mm256_shuffle_ps(a4, a6, 0x44), b5 = _mm256_shuffle_ps(a4, a6, 0xEE), b6 = _mm256_shuffle_ps(a5, a7, 0x44), b7 = _mm256_shuffle_ps(a5, a7, 0xEE);
    r[0] = _mm256_permute2f128_ps(b0, b4, 0x20); r[1] = _mm256_permute2f128_ps(b1, b5, 0x20); r[2] = _mm256_permute2f128_ps(b2, b6, 0x20); r[3] = _mm256_permute2f128_ps(b3, b7, 0x20);
    r[4] = _mm256_permute2f128_ps(b0, b4, 0x31); r[5] = _mm256_permute2f128_ps(b1, b5, 0x31); r[6] = _mm256_permute2f128_ps(b2, b6, 0x31); r[7] = _mm256_permute2f128_ps(b3, b7, 0x31);
}
/* E8A8 for 8 steps: x[i] the 32 subbands, k its constants (window table + 880), a / b the two columns' rows */
static __attribute__((noinline)) __m256i sm_dct32(const __m256* const x, const float* const kk, __m256* const a, __m256* const b, __m256i acc)
{
#define A(p, q) _mm256_add_ps(p, q)
#define S(p, q) _mm256_sub_ps(p, q)
#define M(p, q) _mm256_mul_ps(p, q)
#define k(i) _mm256_broadcast_ss(kk + (i))
#define Z(v) snd_p0(v)
    const __m256 t1 = A(x[0], x[31]), t2 = A(x[15], x[16]), t3 = A(t1, t2), t4 = A(x[7], x[24]), t5 = A(x[8], x[23]);
    const __m256 t6 = A(t4, t5), t7 = A(t3, t6), t8 = A(x[3], x[28]), t9 = A(x[12], x[19]), t10 = A(t8, t9);
    const __m256 t11 = A(x[4], x[27]), t12 = A(x[11], x[20]), t13 = A(t11, t12), t14 = A(t10, t13), t15 = A(t7, t14);
    const __m256 t16 = A(x[1], x[30]), t17 = A(x[14], x[17]), t18 = A(t16, t17), t19 = A(x[6], x[25]);
    const __m256 t20 = A(x[9], x[22]), t21 = A(t19, t20), t22 = A(t18, t21), t23 = A(x[2], x[29]);
    const __m256 t24 = A(x[13], x[18]), t25 = A(t23, t24), t26 = A(x[5], x[26]), t27 = A(x[10], x[21]);
    const __m256 t28 = A(t26, t27), t29 = A(t25, t28), t30 = A(t22, t29), t31 = M(S(t15, t30), k(32));
    const __m256 t32 = M(S(x[7], x[24]), k(8)), t33 = M(S(x[8], x[23]), k(7)), t34 = M(S(t32, t33), k(16));
    const __m256 t35 = M(S(x[0], x[31]), k(15)), t36 = M(S(x[15], x[16]), k(0)), t37 = M(S(t35, t36), k(23)), t38 = A(t34, t37);
    const __m256 t39 = M(S(x[4], x[27]), k(11)), t40 = M(S(x[11], x[20]), k(4)), t41 = M(S(t39, t40), k(19));
    const __m256 t42 = M(S(x[3], x[28]), k(12)), t43 = M(S(x[12], x[19]), k(3)), t44 = M(S(t42, t43), k(20)), t45 = A(t41, t44);
    const __m256 t46 = M(S(t38, t45), k(28)), t47 = M(S(x[6], x[25]), k(9)), t48 = M(S(x[9], x[22]), k(6));
    const __m256 t49 = M(S(t47, t48), k(17)), t50 = M(S(x[1], x[30]), k(14)), t51 = M(S(x[14], x[17]), k(1));
    const __m256 t52 = M(S(t50, t51), k(22)), t53 = A(t49, t52), t54 = M(S(x[5], x[26]), k(10)), t55 = M(S(x[10], x[21]), k(5));
    const __m256 t56 = M(S(t54, t55), k(18)), t57 = M(S(x[2], x[29]), k(13)), t58 = M(S(x[13], x[18]), k(2));
    const __m256 t59 = M(S(t57, t58), k(21)), t60 = A(t56, t59), t61 = M(S(t53, t60), k(29)), t62 = M(S(t46, t61), k(32));
    const __m256 t63 = A(A(t46, t61), t62), t64 = M(S(t37, t34), k(27)), t65 = M(S(t44, t41), k(24)), t66 = M(S(t64, t65), k(28));
    const __m256 t67 = M(S(t52, t49), k(26)), t68 = M(S(t59, t56), k(25)), t69 = M(S(t67, t68), k(29));
    const __m256 t70 = M(S(t66, t69), k(32)), t71 = A(A(t66, t69), t70), t72 = A(t65, t64), t73 = A(t68, t67);
    const __m256 t74 = M(S(t72, t73), k(32)), t75 = A(t71, t74), t76 = A(t63, t75), t77 = A(t36, t35);
    const __m256 t78 = A(t33, t32), t79 = A(t77, t78), t80 = A(t43, t42), t81 = A(t40, t39), t82 = A(t80, t81);
    const __m256 t83 = M(S(t79, t82), k(28)), t84 = A(t51, t50), t85 = A(t48, t47), t86 = A(t84, t85);
    const __m256 t87 = A(t58, t57), t88 = A(t55, t54), t89 = A(t87, t88), t90 = M(S(t86, t89), k(29));
    const __m256 t91 = M(S(t83, t90), k(32)), t92 = A(A(t83, t90), t91), t93 = M(S(t7, t14), k(28)), t94 = M(S(t22, t29), k(29));
    const __m256 t95 = M(S(t93, t94), k(32)), t96 = M(S(t10, t13), k(24)), t97 = M(S(t3, t6), k(27)), t98 = A(t96, t97);
    const __m256 t99 = M(S(t25, t28), k(25)), t100 = M(S(t18, t21), k(26)), t101 = A(t99, t100), t102 = M(S(t97, t96), k(28));
    const __m256 t103 = M(S(t100, t99), k(29)), t104 = M(S(t102, t103), k(32)), t105 = A(A(t102, t103), t104);
    const __m256 t106 = M(S(t4, t5), k(16)), t107 = M(S(t1, t2), k(23)), t108 = A(t106, t107), t109 = M(S(t11, t12), k(19));
    const __m256 t110 = M(S(t8, t9), k(20)), t111 = A(t109, t110), t112 = M(S(t108, t111), k(28)), t113 = M(S(t19, t20), k(17));
    const __m256 t114 = M(S(t16, t17), k(22)), t115 = A(t113, t114), t116 = M(S(t26, t27), k(18)), t117 = M(S(t23, t24), k(21));
    const __m256 t118 = A(t116, t117), t119 = M(S(t115, t118), k(29)), t120 = M(S(t112, t119), k(32));
    const __m256 t121 = A(A(t112, t119), t120), t122 = M(S(t107, t106), k(27)), t123 = M(S(t110, t109), k(24));
    const __m256 t124 = M(S(t122, t123), k(28)), t125 = M(S(t114, t113), k(26)), t126 = M(S(t117, t116), k(25));
    const __m256 t127 = M(S(t125, t126), k(29)), t128 = M(S(t124, t127), k(32)), t129 = A(A(t124, t127), t128);
    const __m256 t130 = A(t123, t122), t131 = A(t126, t125), t132 = M(S(t130, t131), k(32)), t133 = A(t129, t132);
    const __m256 t134 = M(S(t77, t78), k(27)), t135 = M(S(t80, t81), k(24)), t136 = M(S(t134, t135), k(28));
    const __m256 t137 = M(S(t84, t85), k(26)), t138 = M(S(t87, t88), k(25)), t139 = M(S(t137, t138), k(29));
    const __m256 t140 = M(S(t136, t139), k(32)), t141 = A(A(t136, t139), t140), t142 = A(t135, t134), t143 = A(t138, t137);
    const __m256 t144 = M(S(t142, t143), k(32)), t145 = A(t141, t144), t146 = A(t38, t45), t147 = A(t53, t60);
    const __m256 t148 = M(S(t146, t147), k(32)), t149 = A(t75, t148), t150 = A(A(t72, t73), t71), t151 = A(t150, t63);
    const __m256 t152 = A(A(t130, t131), t129), t153 = A(t79, t82), t154 = A(t86, t89), t155 = M(S(t153, t154), k(32));
    const __m256 t156 = A(t108, t111), t157 = A(t115, t118), t158 = M(S(t156, t157), k(32)), t159 = A(A(t142, t143), t141);
    const __m256 t160 = A(A(t146, t147), t150), t161 = M(S(t98, t101), k(32)), t162 = A(t74, t70), t163 = A(t148, t162);
    const __m256 t164 = A(t132, t128), t165 = A(t144, t140), t166 = A(t162, t62), t167 = A(t62, t70);
    a[0] = Z(t31); a[1] = Z(A(t149, t155)); a[2] = Z(A(t133, t158)); a[3] = Z(A(t149, t145)); a[4] = Z(A(t105, t161)); a[5] = Z(A(t76, t145)); a[6] = Z(A(t121, t133)); a[7] = Z(A(t76, t92));
    a[8] = Z(A(A(t93, t94), t95)); a[9] = Z(A(t151, t92)); a[10] = Z(A(t152, t121)); a[11] = Z(A(t151, t159)); a[12] = Z(A(A(t98, t101), t105)); a[13] = Z(A(t160, t159));
    a[14] = Z(A(A(t156, t157), t152)); a[15] = Z(A(t160, A(t153, t154))); a[16] = Z(A(t15, t30)); b[0] = Z(t31); b[1] = Z(A(t163, t155)); b[2] = Z(A(t158, t164)); b[3] = Z(A(t163, t165));
    b[4] = Z(A(t161, t104)); b[5] = Z(A(t166, t165)); b[6] = Z(A(t164, t120)); b[7] = Z(A(t166, t91)); b[8] = Z(t95); b[9] = Z(A(t167, t91)); b[10] = Z(A(t120, t128)); b[11] = Z(A(t167, t140));
    b[12] = Z(t104); b[13] = Z(A(t140, t70)); b[14] = Z(t128); b[15] = Z(t70);
#undef A
#undef S
#undef M
#undef k
#undef Z
    for (int i = 0; i < 16; i++) acc = snd_acc(snd_acc(acc, a[i]), b[i]);
    return snd_acc(acc, a[16]);
}
static int sm_12E00(spu_context* ctx)
{
    static const uint32_t kc[] = { 0x46FFFE00, 0x46FFFE00, 0x46FFFE00, 0x46FFFE00, 0x0C0D0E0F, 0x08090A0B, 0x04050607, 0x00010203, 0x08090A0B, 0x0C0D0E0F, 0x0C0D0E0F, 0x0C0D0E0F, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0x10111213, 0x04050607, 0x00010203, 0x0C0D0E0F, 0x08090A0B, 0x03030303, 0x03030303, 0x03030303, 0x03030303,
        0x02030607, 0x0A0B0E0F, 0x12131617, 0x1A1B1E1F, 0x00010203, 0x08090A0B, 0x10111213, 0x18191A1B, 0x00010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F, 0, 0x80000000, 0, 0x80000000 };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t r3 = SND_R(ctx, 3), out = SND_R(ctx, 4), in = SND_R(ctx, 5), V = SND_R(ctx, 6), sp = SND_R(ctx, 1);
    if (!snd_in_ok(r3, 16) || (sp & 15) || sp < SM_CODE_END + 0x90 || sp > SPU_LS_SIZE - 32 || !snd_same(ls + 0x1D6F0, kc, 40)) return 0;
    const uint32_t x = sm_be32(ls + r3 + 8), tb = sm_be32(ls + 0x207C0), pl = (x + 0x200) & (SPU_LS_SIZE - 16);
    const uint32_t nx = 0x480, nin = 0x900, nV = 0x8C0, ntb = 0x910;
    if (!snd_out_ok(out, nx, SM_CODE_END) || !snd_in_ok(in, nin) || !snd_out_ok(V, nV, SM_CODE_END) || !snd_in_ok(tb, ntb) || !snd_apart(out, nx, in, nin) || !snd_apart(out, nx, V, nV) || !snd_apart(out, nx, tb, ntb) || !snd_apart(V, nV, in, nin) || !snd_apart(V, nV, tb, ntb)) return 0;
    { const uint32_t f = sp - 0x90, nf = 0xB0; if (!snd_apart(f, nf, out, nx) || !snd_apart(f, nf, in, nin) || !snd_apart(f, nf, V, nV) || !snd_apart(f, nf, tb, ntb) || !snd_apart(f, nf, r3, 16) || !snd_apart(f, nf, pl, 16)) return 0; }
    __m256 v[2][16][2], wt[32][2];                 /* rows 0-7, 8-15 of a slot */
    float v16[2][16] __attribute__((aligned(32))), w16[40] __attribute__((aligned(32))), kk[40] __attribute__((aligned(32)));
    const uint8_t* const t = ls + tb;
    for (int c = 0; c < 32; c += 8) for (int h = 0; h < 2; h++) { __m256 q[8]; for (int i = 0; i < 8; i++) q[i] = snd_ld8(t + 128 * (8 * h + i) + 4 * c); sm_turn8(q); for (int i = 0; i < 8; i++) wt[c + i][h] = q[i]; }
    for (int c = 0; c < 32; c += 8) _mm256_store_ps(w16 + c, snd_ld8(t + 2048 + 4 * c));
    for (int c = 0; c < 32; c += 8) _mm256_store_ps(kk + c, snd_ld8(t + 0x880 + 4 * c));
    kk[32] = _mm_cvtss_f32(snd_ld4(t + 0x900));
    for (int b = 0; b < 2; b++) {
        const uint8_t* const p = ls + V + 0x480u * (uint32_t)b;
        for (int c = 0; c < 16; c += 8) for (int h = 0; h < 2; h++) { __m256 q[8]; for (int i = 0; i < 8; i++) q[i] = snd_ld8(p + 64 * (8 * h + i) + 4 * c); sm_turn8(q); for (int i = 0; i < 8; i++) v[b][c + i][h] = q[i]; }
        _mm256_store_ps(v16[b], snd_ld8(p + 1024)); _mm256_store_ps(v16[b] + 8, snd_ld8(p + 1056));
    }
    __m128i place = _mm_loadu_si128((const __m128i*)(ls + pl));
    { /* rotqby by x's place in its quadword (the sum is not rounded: 200 is a multiple of 16) */
      uint8_t w[32]; _mm_storeu_si128((__m128i*)w, place); _mm_storeu_si128((__m128i*)(w + 16), place); place = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(w + (x & 15))), snd_rev1()); }
    uint32_t at = (uint32_t)_mm_cvtsi128_si32(place);
    __m256i acc = _mm256_setzero_si256();
    const __m256 k32768 = _mm256_set1_ps(32768.0f), hi = _mm256_set1_ps(32767.0f), lo = _mm256_set1_ps(-32768.0f), zero = _mm256_setzero_ps();
    const __m256i bsw = _mm256_broadcastsi128_si256(_mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14));
    uint8_t* o = ls + out; uint32_t sl = 0; __m128 el = _mm_setzero_ps();
    for (int g = 0; g < 18; g += 8) {
        __m256 xs[32], ca[2][17], cb[2][16];
        const int m = g == 16 ? 2 : 8;
        for (int c = 0; c < 32; c += 8) { __m256* const q = xs + c; for (int i = 0; i < 8; i++) q[i] = i < m ? snd_ld8(ls + in + 128 * (uint32_t)(g + i) + 4 * c) : zero; sm_turn8(q); }
        acc = sm_dct32(xs, kk, ca[0], cb[0], acc);
        float a16[8] __attribute__((aligned(32))); _mm256_store_ps(a16, ca[0][16]);
        sm_turn8(ca[0]); sm_turn8(ca[0] + 8); sm_turn8(cb[0]); sm_turn8(cb[0] + 8);
        for (int i = 0; i < m; i++, o += 64) {
            const uint32_t q = at - 1, odd = q & 1, sa = ((q & 15) + odd) & 15, sb = (q & 15) | 1; at = q & 15;
            v[odd][sa][0] = ca[0][i]; v[odd][sa][1] = ca[0][8 + i]; v16[odd][sa] = a16[i];
            const uint32_t b = odd ^ 1;
            v[b][sb][0] = cb[0][i]; v[b][sb][1] = cb[0][8 + i];
            __m256 (*const x)[2] = v[b]; __m256 (*const wu)[2] = wt + 16 - sb; __m256 (*const wd)[2] = wt + 15 + sb;
            __m256i s[4];
            for (int h = 0; h < 2; h++) {
                __m256 a0 = _mm256_mul_ps(x[0][h], wu[0][h]), a1 = _mm256_fnmadd_ps(x[1][h], wu[1][h], zero), a2 = _mm256_mul_ps(x[2][h], wu[2][h]), a3 = _mm256_fnmadd_ps(x[3][h], wu[3][h], zero);
                __m256 d0 = _mm256_fnmadd_ps(x[0][h], wd[0][h], zero), d1 = _mm256_fnmadd_ps(x[1][h], wd[-1][h], zero), d2 = _mm256_fnmadd_ps(x[2][h], wd[-2][h], zero), d3 = _mm256_fnmadd_ps(x[3][h], wd[-3][h], zero);
#define SM_K(j) a0 = _mm256_fmadd_ps(x[j][h], wu[j][h], a0); d0 = _mm256_fnmadd_ps(x[j][h], wd[-(j)][h], d0); a1 = _mm256_fnmadd_ps(x[(j) + 1][h], wu[(j) + 1][h], a1); d1 = _mm256_fnmadd_ps(x[(j) + 1][h], wd[-(j) - 1][h], d1); \
                a2 = _mm256_fmadd_ps(x[(j) + 2][h], wu[(j) + 2][h], a2); d2 = _mm256_fnmadd_ps(x[(j) + 2][h], wd[-(j) - 2][h], d2); a3 = _mm256_fnmadd_ps(x[(j) + 3][h], wu[(j) + 3][h], a3); d3 = _mm256_fnmadd_ps(x[(j) + 3][h], wd[-(j) - 3][h], d3);
                SM_K(4) SM_K(8) SM_K(12)
#undef SM_K
                __m256 u = _mm256_add_ps(_mm256_add_ps(a0, a1), _mm256_add_ps(a2, a3)), w = _mm256_add_ps(_mm256_add_ps(d0, d1), _mm256_add_ps(d2, d3));
                if (h == 0) w = _mm256_blend_ps(w, zero, 1);        /* row 0 has no second sample */
                acc = snd_acc(snd_acc(acc, u), w);
                s[h] = _mm256_cvttps_epi32(_mm256_min_ps(_mm256_max_ps(_mm256_mul_ps(u, k32768), lo), hi));
                s[2 + h] = _mm256_cvttps_epi32(_mm256_min_ps(_mm256_max_ps(_mm256_mul_ps(w, k32768), lo), hi));
            }
            /* sample 16: row 16, the even slots */
            const float *const z = v16[b], *const y = w16 + 16 - sb;
#define SM_E(p) _mm_shuffle_ps(_mm_loadu_ps(p), _mm_loadu_ps((p) + 4), 0x88)
            const __m128 e = _mm_fmadd_ps(SM_E(z + 8), SM_E(y + 8), _mm_mul_ps(SM_E(z), SM_E(y)));
#undef SM_E
            sl = sb; el = e;
            const __m128 f = _mm_add_ps(e, _mm_movehdup_ps(e)), r = _mm_add_ss(f, _mm_movehl_ps(f, f));
            acc = snd_acc(acc, _mm256_blend_ps(zero, _mm256_castps128_ps256(r), 1));
            const __m128i s16 = _mm_cvttps_epi32(_mm_min_ss(_mm_max_ss(_mm_mul_ss(r, _mm256_castps256_ps128(k32768)), _mm256_castps256_ps128(lo)), _mm256_castps256_ps128(hi)));
            const __m256i p0 = _mm256_permute4x64_epi64(_mm256_packs_epi32(s[0], s[1]), 0xD8);
            /* rows 15 .. 1 after sample 16 */
            __m256i p1 = _mm256_permute4x64_epi64(_mm256_packs_epi32(s[2], s[3]), 0x8D);                                    /* rows 8-15, 0-7 */
            p1 = _mm256_shuffle_epi8(p1, _mm256_broadcastsi128_si256(_mm_setr_epi8(14, 15, 12, 13, 10, 11, 8, 9, 6, 7, 4, 5, 2, 3, 0, 1)));      /* 15 .. 0 */
            p1 = _mm256_alignr_epi8(p1, _mm256_permute2x128_si256(p1, _mm256_castsi128_si256(_mm_slli_si128(s16, 14)), 0x02), 14);
            _mm256_storeu_si256((__m256i*)o, _mm256_shuffle_epi8(p0, bsw)); _mm256_storeu_si256((__m256i*)(o + 32), _mm256_shuffle_epi8(p1, bsw));
        }
    }
    /* r28-r32 as the last slot's window loop leaves them (as after 14000: the next channel's alias loop may store them) */
    const __m128 eh = _mm_hadd_ps(el, el), r30 = _mm_add_ps(_mm_shuffle_ps(eh, eh, 0x50), _mm_shuffle_ps(eh, eh, 0x55));
    acc = snd_acc(acc, snd_2(r30));
    if (snd_bad(acc)) return 0;
    for (int b = 0; b < 2; b++) {
        uint8_t* const p = ls + V + 0x480u * (uint32_t)b;
        for (int c = 0; c < 16; c += 8) for (int h = 0; h < 2; h++) { __m256 q[8]; for (int i = 0; i < 8; i++) q[i] = v[b][c + i][h]; sm_turn8(q); for (int i = 0; i < 8; i++) snd_st8(p + 64 * (8 * h + i) + 4 * c, q[i]); }
        for (int c = 0; c < 16; c += 2) { uint32_t w; memcpy(&w, v16[b] + c, 4); sm_wr32(p + 1024 + 4 * c, w); }
    }
    /* its frame: what the lifted code saves there */
    { static const uint8_t rg[7] = { 80, 81, 82, 83, 84, 85, 86 }; for (int i = 0; i < 7; i++) snd_st4(ls + sp - 0x10 * (uint32_t)(i + 1), snd_r(ctx, rg[i])); }
    snd_st4(ls + sp + 0x10, snd_r(ctx, 0)); snd_st4(ls + sp - 0x90, snd_r(ctx, 1));
    { const uint8_t* const q = t + ((2048 + 64 - 4 * sl) & ~15u); snd_w(ctx, 32, snd_ld4(q)); snd_w(ctx, 31, snd_ld4(q + 16)); snd_w(ctx, 29, snd_ld4(q + 32)); snd_w(ctx, 28, snd_ld4(q + 48)); snd_w(ctx, 30, snd_p0x(r30)); }
    snd_wi(ctx, 3, _mm_and_si128(_mm_sub_epi32(place, _mm_set1_epi32(18)), _mm_set1_epi32(15)));
    return 1;
}

/* ---- EE50 (out of 11488): the long blocks' inverse transform: 18 lines of each of r9 subbands (rounded up to 4) -> 18
 * samples of each, windowed and added to what the block before left (16-bit), and the second half, windowed, left for
 * the next one. r3 lines (18 a subband), r4 the kept halves (18 rows of 32), r5 out (18 rows of 32), r6, r7 the
 * transform's constants, r8 the windows. The subbands past r9: only what was kept goes out, and 0 is kept.
 * The lifted code does 4 subbands a pass; here 8, the same operations on each. */
static __attribute__((noinline)) void sm_imdct36(const __m256* const x, const __m256* const ov, const __m256* const h, const float* const c6, const float* const c7, const float* const c8, __m256* const o, __m256* const w)
{
#define A(a, b) _mm256_add_ps(a, b)
#define S(a, b) _mm256_sub_ps(a, b)
#define M(a, b) _mm256_mul_ps(a, b)
#define X(a, b) _mm256_xor_ps(a, b)
#define FMA(a, b, c) _mm256_fmadd_ps(a, b, c)
#define FMS(a, b, c) _mm256_fmsub_ps(a, b, c)
#define FNMS(a, b, c) _mm256_fnmadd_ps(a, b, c)
#define SGN _mm256_set1_ps(-0.0f)
#define K6(i) _mm256_broadcast_ss(c6 + (i))
#define K7(i) _mm256_broadcast_ss(c7 + (i))
#define K8(i) _mm256_broadcast_ss(c8 + (i))
    const __m256 t1 = A(x[16], x[15]), t2 = A(x[4], x[3]), t3 = A(x[8], x[7]), t4 = A(x[12], x[11]), t5 = FMA(t4, K6(6), x[0]), t6 = FMA(t3, K6(4), t5);
    const __m256 t7 = FMA(t2, K6(2), t6), t8 = FMA(t1, K6(8), t7), t9 = A(x[14], x[13]), t10 = A(x[10], x[9]), t11 = A(x[2], x[1]), t12 = A(x[6], x[5]), t13 = M(t12, K6(3));
    const __m256 t14 = FMA(t11, K6(1), t13), t15 = FMA(t10, K6(5), t14), t16 = FMA(t9, K6(7), t15), t17 = S(t8, t16), t18 = A(x[17], x[16]), t19 = A(x[15], x[14]);
    const __m256 t20 = A(t18, t19), t21 = A(x[5], x[4]), t22 = A(x[3], x[2]), t23 = A(t21, t22), t24 = A(x[9], x[8]), t25 = A(x[7], x[6]), t26 = A(t24, t25);
    const __m256 t27 = A(x[13], x[12]), t28 = A(x[11], x[10]), t29 = A(t27, t28), t30 = A(x[1], x[0]), t31 = FMA(t29, K6(6), t30), t32 = FMA(t26, K6(4), t31);
    const __m256 t33 = FMA(t23, K6(2), t32), t34 = FMA(t20, K6(8), t33), t35 = A(t19, t27), t36 = A(t28, t24), t37 = A(t22, t30), t38 = A(t25, t21), t39 = M(t38, K6(3));
    const __m256 t40 = FMA(t37, K6(1), t39), t41 = FMA(t36, K6(5), t40), t42 = FMA(t35, K6(7), t41), t43 = S(t34, t42), t44 = M(t43, K7(8)), t45 = S(t17, t44);
    const __m256 t47 = FMA(t45, K8(0), ov[0]), t48 = S(t2, t3), t49 = S(t48, t1), t50 = FMS(t49, K6(6), t4), t51 = A(t50, x[0]), t52 = S(t11, t10), t53 = S(t52, t9);
    const __m256 t54 = M(t53, K6(3)), t55 = S(t51, t54), t56 = S(t23, t26), t57 = S(t56, t20), t58 = FMS(t57, K6(6), t29), t59 = A(t58, t30), t60 = S(t37, t36);
    const __m256 t61 = S(t60, t35), t62 = M(t61, K6(3)), t63 = S(t59, t62), t64 = M(t63, K7(7)), t65 = S(t55, t64), t67 = FMA(t65, h[0], ov[1]), t68 = X(t2, SGN);
    const __m256 t69 = M(t3, K6(2)), t70 = FMS(t68, K6(8), t69), t71 = A(t70, t5), t72 = FMA(t1, K6(4), t71), t73 = FMS(t11, K6(5), t13), t74 = FNMS(t10, K6(7), t73);
    const __m256 t75 = FMA(t9, K6(1), t74), t76 = S(t72, t75), t77 = X(t23, SGN), t78 = M(t26, K6(2)), t79 = FMS(t77, K6(8), t78), t80 = A(t79, t31);
    const __m256 t81 = FMA(t20, K6(4), t80), t82 = FMS(t37, K6(5), t39), t83 = FNMS(t36, K6(7), t82), t84 = FMA(t35, K6(1), t83), t85 = S(t81, t84), t86 = M(t85, K7(6));
    const __m256 t87 = S(t76, t86), t89 = FMA(t87, K8(2), ov[2]), t90 = FMA(t3, K6(8), t5), t91 = FMA(t68, K6(4), t90), t92 = FNMS(t1, K6(2), t91);
    const __m256 t93 = FMS(t11, K6(7), t13), t94 = FMA(t10, K6(1), t93), t95 = FNMS(t9, K6(5), t94), t96 = S(t92, t95), t97 = FMA(t26, K6(8), t31);
    const __m256 t98 = FMA(t77, K6(4), t97), t99 = FNMS(t20, K6(2), t98), t100 = FMS(t37, K6(7), t39), t101 = FMA(t36, K6(1), t100), t102 = FNMS(t35, K6(5), t101);
    const __m256 t103 = S(t99, t102), t104 = M(t103, K7(5)), t105 = S(t96, t104), t107 = FMA(t105, h[1], ov[3]), t108 = S(x[0], t2), t109 = A(t108, t3), t110 = S(t109, t4);
    const __m256 t111 = A(t110, t1), t112 = S(t30, t23), t113 = A(t112, t26), t114 = S(t113, t29), t115 = A(t114, t20), t116 = M(t115, K7(4)), t117 = S(t111, t116);
    const __m256 t119 = FMA(t117, K8(4), ov[4]), t120 = A(t95, t92), t121 = A(t102, t99), t122 = M(t121, K7(3)), t123 = S(t120, t122), t125 = FMA(t123, h[2], ov[5]);
    const __m256 t126 = A(t75, t72), t127 = A(t84, t81), t128 = M(t127, K7(2)), t129 = S(t126, t128), t131 = FMA(t129, K8(6), ov[6]), t132 = A(t54, t51), t133 = A(t62, t59);
    const __m256 t134 = M(t133, K7(1)), t135 = S(t132, t134), t137 = FMA(t135, h[3], ov[7]), t138 = A(t16, t8), t139 = A(t42, t34), t140 = M(t139, K7(0));
    const __m256 t141 = S(t138, t140), t143 = FMA(t141, K8(8), ov[8]), t145 = FMA(t141, h[4], ov[9]), t147 = FMA(t135, K8(10), ov[10]), t149 = FMA(t129, h[5], ov[11]);
    const __m256 t151 = FMA(t123, K8(12), ov[12]), t153 = FMA(t117, h[6], ov[13]), t155 = FMA(t105, K8(14), ov[14]), t157 = FMA(t87, h[7], ov[15]);
    const __m256 t159 = FMA(t65, h[8], ov[16]), t161 = FMA(t45, h[10], ov[17]), t162 = A(t17, t44), t163 = M(t162, h[11]), t164 = A(t55, t64), t165 = M(t164, h[13]);
    const __m256 t166 = A(t76, t86), t167 = M(t166, h[14]), t168 = A(t96, t104), t169 = M(t168, h[16]), t170 = A(t111, t116), t171 = M(t170, h[17]), t172 = A(t120, t122);
    const __m256 t173 = M(t172, h[19]), t174 = A(t126, t128), t175 = M(t174, h[20]), t176 = A(t132, t134), t177 = M(t176, h[22]), t178 = A(t138, t140);
    const __m256 t179 = M(t178, h[23]), t180 = M(t178, h[25]), t181 = M(t176, h[26]), t182 = M(t174, h[28]), t183 = M(t172, h[29]), t184 = M(t170, h[31]);
    const __m256 t185 = M(t168, h[32]), t186 = M(t166, h[34]), t187 = M(t164, h[35]), t188 = M(t162, h[37]);
    o[0] = t47; o[1] = t67; o[2] = t89; o[3] = t107; o[4] = t119; o[5] = t125; o[6] = t131; o[7] = t137; o[8] = t143; o[9] = t145; o[10] = t147; o[11] = t149; o[12] = t151;
    o[13] = t153; o[14] = t155; o[15] = t157; o[16] = t159; o[17] = t161; w[0] = t163; w[1] = t165; w[2] = t167; w[3] = t169; w[4] = t171; w[5] = t173; w[6] = t175;
    w[7] = t177; w[8] = t179; w[9] = t180; w[10] = t181; w[11] = t182; w[12] = t183; w[13] = t184; w[14] = t185; w[15] = t186; w[16] = t187; w[17] = t188;
}
static int sm_0EE50(spu_context* ctx)
{
    static const uint32_t ka[] = { 0x00010203, 0x00010203, 0x00010203, 0x00010203, 0x04050607, 0x04050607, 0x04050607, 0x04050607, 0x08090A0B, 0x08090A0B, 0x08090A0B, 0x08090A0B, 0, 0x80000000, 0, 0x80000000, 0x0C0D0E0F, 0x0C0D0E0F, 0x0C0D0E0F, 0x0C0D0E0F };
    if (SPU_X_IRQ(ctx)) return 0;
    snd_enter();
    uint8_t* const ls = ctx->ls;
    const uint32_t in = SND_R(ctx, 3), kept = SND_R(ctx, 4), out = SND_R(ctx, 5), p6 = SND_R(ctx, 6), p7 = SND_R(ctx, 7), p8 = SND_R(ctx, 8), sp = SND_R(ctx, 1), n = (SND_R(ctx, 9) + 3) >> 2;
    if (n > 8 || !snd_in_ok(in, 0x900) || !snd_out_ok(kept, 0x480, SM_CODE_END) || !snd_out_ok(out, 0x900, SM_CODE_END) || !snd_in_ok(p6, 0x30) || !snd_in_ok(p7, 0x30) || !snd_in_ok(p8, 0x90) || (sp & 15) || sp < SM_CODE_END + 0x3F0 || sp > SPU_LS_SIZE - 16) return 0;
    { const uint32_t r[4][2] = { { in, 0x900 }, { p6, 0x30 }, { p7, 0x30 }, { p8, 0x90 } };
      for (int i = 0; i < 4; i++) if (!snd_apart(r[i][0], r[i][1], kept, 0x480) || !snd_apart(r[i][0], r[i][1], out, 0x900) || !snd_apart(r[i][0], r[i][1], sp - 0x3F0, 0x3F0)) return 0;
      if (!snd_apart(kept, 0x480, out, 0x900) || !snd_apart(kept, 0x480, sp - 0x3F0, 0x3F0) || !snd_apart(out, 0x900, sp - 0x3F0, 0x3F0)) return 0; }
    if (!snd_same(ls + 0x1DF10, ka, 20)) return 0;
    if (sm_be32(ls + 0x1E020) | sm_be32(ls + 0x1E024) | sm_be32(ls + 0x1E028) | sm_be32(ls + 0x1E02C)) return 0;
    float c6[16] __attribute__((aligned(32))), c7[16] __attribute__((aligned(32))), c8[40] __attribute__((aligned(32))), e1[4] __attribute__((aligned(16))), e3[4] __attribute__((aligned(16)));
    for (uint32_t i = 0; i < 3; i++) { _mm_store_ps(c6 + 4 * i, snd_ld4(ls + p6 + 16 * i)); _mm_store_ps(c7 + 4 * i, snd_ld4(ls + p7 + 16 * i)); }
    for (uint32_t i = 0; i < 9; i++) _mm_store_ps(c8 + 4 * i, snd_ld4(ls + p8 + 16 * i));
    _mm_store_ps(e1, snd_ld4(ls + 0x1E010)); _mm_store_ps(e3, snd_ld4(ls + 0x1E030));
    const __m256 alt = _mm256_setr_ps(0.0f, -0.0f, 0.0f, -0.0f, 0.0f, -0.0f, 0.0f, -0.0f);
    __m256 h[38];
#define Z(a, b) snd_p0(M(a, b))
#define E1(i) _mm256_broadcast_ss(e1 + (i))
#define E3(i) _mm256_broadcast_ss(e3 + (i))
    h[0] = X(K8(1), alt); h[1] = X(K8(3), alt); h[2] = X(K8(5), alt); h[3] = X(K8(7), alt); h[4] = X(K8(9), alt); h[5] = X(K8(11), alt); h[6] = X(K8(13), alt);
    h[7] = X(K8(15), alt); h[8] = Z(E3(0), K8(16)); h[9] = Z(E3(1), K8(17)); h[10] = X(h[9], alt); h[11] = Z(E3(2), K8(18)); h[12] = Z(E3(3), K8(19));
    h[13] = X(h[12], alt); h[14] = Z(E1(0), K8(20)); h[15] = Z(E1(1), K8(21)); h[16] = X(h[15], alt); h[17] = Z(E1(2), K8(22)); h[18] = Z(E1(3), K8(23));
    h[19] = X(h[18], alt); h[20] = Z(E1(0), K8(24)); h[21] = Z(E1(1), K8(25)); h[22] = X(h[21], alt); h[23] = Z(E1(2), K8(26)); h[24] = Z(E1(3), K8(27));
    h[25] = X(h[24], alt); h[26] = Z(E1(0), K8(28)); h[27] = Z(E1(1), K8(29)); h[28] = X(h[27], alt); h[29] = Z(E1(2), K8(30)); h[30] = Z(E1(3), K8(31));
    h[31] = X(h[30], alt); h[32] = Z(E1(0), K8(32)); h[33] = Z(E1(1), K8(33)); h[34] = X(h[33], alt); h[35] = Z(E1(2), K8(34)); h[36] = Z(E1(3), K8(35));
    h[37] = X(h[36], alt);
    /* the frame: r80-r127, the caller's r1, and what the lifted code spills of the constants above (off its own r1: +20 .. +E0) */
    for (int r = 80; r < 128; r++) snd_st4(ls + sp - 0x10 * (uint32_t)(r - 79), snd_r(ctx, r));
    { uint8_t* const f = ls + sp - 0x3F0;
      snd_st4(f, snd_r(ctx, 1));
#define SM_S(o, v) snd_st4(f + (o), _mm256_castps256_ps128(v))
      SM_S(0x20, K7(8)); SM_S(0x30, K7(7)); SM_S(0x40, K7(6)); SM_S(0x50, K7(3)); SM_S(0x60, h[37]); SM_S(0x70, h[6]); SM_S(0x80, h[5]); SM_S(0x90, h[4]); SM_S(0xA0, h[3]); SM_S(0xB0, h[2]); SM_S(0xC0, h[1]); SM_S(0xD0, h[0]);
#undef SM_S
    }
#undef Z
#undef E1
#undef E3
#undef A
#undef S
#undef M
#undef X
#undef FMA
#undef FMS
#undef FNMS
#undef SGN
#undef K6
#undef K7
#undef K8
    /* what was kept is an integer; csflt 140 (/ 2^15) is exact, so the product with 1DFF0 (1.5) is rounded once either way */
    const __m256 ks = _mm256_mul_ps(snd_2(snd_ld4(ls + 0x1DFF0)), _mm256_set1_ps(0x1p-15f)), k15 = _mm256_set1_ps(32768.0f), zero = _mm256_setzero_ps();
    const __m128i sw = _mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
    const __m256i lo16 = _mm256_broadcastsi128_si256(_mm_setr_epi8(1, 0, 5, 4, 9, 8, 13, 12, 1, 0, 5, 4, 9, 8, 13, 12));
    __m256i acc = _mm256_setzero_si256(), big = acc;
    uint8_t keep[0x480]; memcpy(keep, ls + kept, sizeof keep);
#define SM_OV(p) _mm256_cvtepi32_ps(_mm256_cvtepi16_epi32(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p)), sw)))
    for (uint32_t g = 0; g < 4; g++) {
        const uint8_t* const xi = ls + in + 576 * g; uint8_t* const kp = ls + kept + 16 * g; uint8_t* const op = ls + out + 32 * g;
        if (n <= 2 * g) {
            for (uint32_t r = 0; r < 18; r++) { const __m256 q = snd_p0(_mm256_mul_ps(SM_OV(kp + 64 * r), ks)); acc = snd_acc(acc, q); snd_st8(op + 128 * r, q); _mm_storeu_si128((__m128i*)(kp + 64 * r), _mm_setzero_si128()); }
            continue;
        }
        const int half = n == 2 * g + 1;        /* the last 4 are past r9 */
        __m256 x[18], ov[18], o[18], w[18];
        for (uint32_t c = 0; c < 2; c++) { for (uint32_t l = 0; l < 8; l++) x[8 * c + l] = half && l >= 4 ? zero : snd_ld8(xi + 72 * l + 32 * c); sm_turn8(x + 8 * c); }
#define SM_P(l) _mm_loadl_epi64((const __m128i*)(xi + 72 * (l) + 64))
        { const __m256i a = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_unpacklo_epi32(SM_P(0), SM_P(1))), _mm_unpacklo_epi32(SM_P(4), SM_P(5)), 1), b = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_unpacklo_epi32(SM_P(2), SM_P(3))), _mm_unpacklo_epi32(SM_P(6), SM_P(7)), 1);
          x[16] = _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_unpacklo_epi64(a, b), snd_rev())); x[17] = _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_unpackhi_epi64(a, b), snd_rev()));
          if (half) { x[16] = _mm256_blend_ps(x[16], zero, 0xF0); x[17] = _mm256_blend_ps(x[17], zero, 0xF0); } }
#undef SM_P
        for (uint32_t r = 0; r < 18; r++) ov[r] = _mm256_mul_ps(SM_OV(kp + 64 * r), ks);
        if (n == 2 * g + 1 || n == 2 * g + 2) { const __m256 q = _mm256_mul_ps(SM_OV(kp + 1024), _mm256_set1_ps(0x1p-15f)); snd_st4(ls + sp - 0x3F0 + 0xE0, half ? _mm256_castps256_ps128(q) : _mm256_extractf128_ps(q, 1)); }      /* a spill of the last pass */
        sm_imdct36(x, ov, h, c6, c7, c8, o, w);
        /* (the last 4 of a half pass: x was 0, so o is ov and w is 0, what the second loop does) */
        for (uint32_t r = 0; r < 18; r++) {
            const __m256 q = snd_p0(o[r]); acc = snd_acc(acc, q); snd_st8(op + 128 * r, q);
            const __m256i i = _mm256_cvttps_epi32(_mm256_mul_ps(w[r], k15));
            big = _mm256_or_si256(big, _mm256_cmpeq_epi32(i, _mm256_set1_epi32((int)0x80000000u)));
            const __m256i s = _mm256_shuffle_epi8(i, lo16);
            _mm_storeu_si128((__m128i*)(kp + 64 * r), _mm_unpacklo_epi64(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1)));
        }
    }
#undef SM_OV
    if (snd_bad(acc) || !_mm256_testz_si256(big, big)) { memcpy(ls + kept, keep, sizeof keep); return 0; }
    return 1;
}

/* ---- 115F8's loop at 12838 (to 128BC): the rest of the lines, four at a time, each 0 or +-1 (table A or 4 plain bits),
 * until r87 fours are out or the stream's part ends. r19 fours done, r20 not 0: the plain table, r18 the last four put
 * out (the words of it past the last quadword boundary are not in store yet), r23 the turn by the output's place in a
 * quadword; in the frame: +20 bits in the buffer (+60), +30 the output's address, +40 the bits outside the buffer.
 * What the loop writes in registers is not read after 128BC (test_snd_poison.c): r2-r79, and r80-r82, which the
 * function saved at its start and sets again there before it uses them. */
static int sm_quads(spu_context* ctx)
{
    static const uint32_t kt[] = { 0xB6F6D6E6, 0x76569595, 0x65653535, 0xA5A5C5C5, 0x24242424, 0x14141414, 0x44444444, 0x84848484 };
    if (SPU_X_IRQ(ctx)) return 0;
    uint8_t* const ls = ctx->ls;
    const uint32_t sp = SND_R(ctx, 1), cp = SND_R(ctx, 83), sel = SND_R(ctx, 20);
    const int32_t max = (int32_t)SND_R(ctx, 87); int32_t cnt = (int32_t)SND_R(ctx, 19);
    if (cnt < 0 || max <= cnt || max > 0x200 || !snd_out_ok(sp, 0x70, SM_CODE_END) || !snd_out_ok(cp, 16, SM_CODE_END) || !snd_apart(cp, 16, sp, 0x70) || (sel + 1) > 1 || !snd_same(ls + 0x1C870, kt, 8)) return 0;
    uint32_t out = sm_be32(ls + sp + 0x30), ptr = sm_be32(ls + cp);
    int32_t bits = (int32_t)sm_be32(ls + sp + 0x20), rem = (int32_t)sm_be32(ls + sp + 0x40);
    const uint32_t len = 16 * (uint32_t)(max - cnt), off = out & 15, base = out & ~15u;
    if ((out & 3) || out < SM_CODE_END + 16 || out > SPU_LS_SIZE - len - 16 || bits < 0 || bits > 128 || rem < -0x100000 || rem > 0x100000 || !snd_apart(base, len + 16, sp, 0x70) || !snd_apart(base, len + 16, cp, 16)) return 0;
    { const uint32_t s = 0x10111213u - off * 0x01010101u; const __m128i q = _mm_add_epi32(_mm_set1_epi32((int)s), _mm_setr_epi32(0, 0x04040404, 0x08080808, 0x0C0C0C0C)); const __m128i d = _mm_xor_si128(q, snd_ri(ctx, 23)); if (!_mm_testz_si128(d, d)) return 0; }
    uint64_t hi, lo;
    { const unsigned __int128 b = sm_be128(ls + sp + 0x60); hi = (uint64_t)(b >> 64); lo = (uint64_t)b; }
    for (uint32_t i = 4 - off / 4; i < 4; i++) sm_wr32(ls + base + 4 * i - (16 - off), ctx->gpr[18]._u32[i]);
    uint8_t* o = ls + out;
    do {
        if (bits < 0 || ptr > SPU_LS_SIZE - 32 || !snd_apart(ptr & ~15u, 32, base, len + 16)) return 0;
        { const uint32_t r = (uint32_t)-bits & 7, by = (uint32_t)(bits + 7) >> 3, ad = (uint32_t)(128 - bits) >> 3;
          unsigned __int128 b = (unsigned __int128)hi << 64 | lo;
          b = ((b >> r) | (by < 16 ? sm_be128(ls + ptr) >> (8 * by) : 0)) << r;
          hi = (uint64_t)(b >> 64); lo = (uint64_t)b; ptr += ad; rem -= (int32_t)(8 * ad); bits += (int32_t)(8 * ad); }
        const int32_t few = rem > -11 ? 10 : -rem;
        do {
            uint32_t v, n;
            if (sel) { v = ~(uint32_t)(hi >> 60) & 15; n = 4; }
            else if ((int64_t)hi < 0) { v = 0; n = 1; }
            else { const uint32_t e = ls[0x1C870 + ((hi >> 58) & 31)]; v = e >> 4; n = e & 15; if (SND_UNLIKELY(n == 0 || n > 7)) return 0; }
            uint64_t w = hi << n;
            for (int j = 0; j < 4; j++) {
                const uint32_t z = v >> (3 - j) & 1, s = (uint32_t)((int64_t)w >> 63) | 1;
                sm_wr32(o + 4 * j, s & (0u - z)); w <<= z; n += z;
            }
            hi = hi << n | (lo >> 1) >> (63 - n); lo <<= n; bits -= (int32_t)n;
            o += 16; cnt++;
        } while (cnt != max && bits > few);
        if (rem + bits <= 0) { bits = -rem; break; }
    } while (cnt < max);
    sm_wr32(ls + cp, ptr); sm_wr32(ls + sp + 0x20, (uint32_t)bits); sm_wr32(ls + sp + 0x40, (uint32_t)rem); sm_wr32(ls + sp + 0x30, (uint32_t)(o - ls));
    { const uint64_t a = __builtin_bswap64(hi), b = __builtin_bswap64(lo); memcpy(ls + sp + 0x60, &a, 8); memcpy(ls + sp + 0x68, &b, 8); }
    return 1;
}
#else
static int sm_14380(spu_context* ctx) { (void)ctx; return 0; }
static int sm_14D80(spu_context* ctx) { (void)ctx; return 0; }
static int sm_14700(spu_context* ctx) { (void)ctx; return 0; }
static int sm_1A000(spu_context* ctx) { (void)ctx; return 0; }
static int sm_1A100(spu_context* ctx) { (void)ctx; return 0; }
static int sm_14A80(spu_context* ctx) { (void)ctx; return 0; }
static int sm_13A00(spu_context* ctx) { (void)ctx; return 0; }
static int sm_13C80(spu_context* ctx) { (void)ctx; return 0; }
static int sm_14000(spu_context* ctx) { (void)ctx; return 0; }
static int sm_12E00(spu_context* ctx) { (void)ctx; return 0; }
static int sm_0EE50(spu_context* ctx) { (void)ctx; return 0; }
static int sm_quads(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
