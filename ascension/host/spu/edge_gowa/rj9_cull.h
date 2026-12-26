/* v00.97: RenJob9's sphere test (jobmod_78608e19aeca, workload 9): the loop of 0x5BF8 at 0x5CC8.
 *
 * 0x5BF8 walks n records of 32 bytes (r80; ~250 in the town) and n of 32 bytes beside them (r82), and sets record i's
 * bit in a mask (r84) when all of these hold: the record's flag words pass the call's tests, one of the first three
 * numbers beside it is not tiny, and its sphere (x, y, z, radius) meets the call's (r86). A pass was ~100 SPU
 * operations, most of them one flag bit at a time: ~14% of the job.
 *
 * The native does the rest of the loop, eight records at a time in AVX2 (the lifted code jumps in past the hook, so it
 * does the first records up to one that is rejected), and leaves for 0x5E34, where the lifted code loads
 * r80-r86 back: all the loop leaves is the mask, its other registers are volatile and dead at the return. A record with
 * a distance or radius the host's floats cannot hold (Inf, NaN, FLT_MAX: the SPU's range is wider) stops it: the lifted
 * loop then goes on, over bits already set, which are the same.
 * Off: GOWA_EDGE_OFF=R9, or live with the lab's "edge disable R9/5CC8". Test: tests/run_rj_cull.sh. */
#ifndef GOWA_RJ9_CULL_H
#define GOWA_RJ9_CULL_H
#include <stdint.h>
#include <string.h>
#include <immintrin.h>

static __attribute__((noinline)) int rj9_cull_5cc8(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    const u128* const g = ctx->gpr;
    const uint32_t i0 = g[12]._u32[0], n = g[83]._u32[0], m = g[84]._u32[0], eps = g[13]._u32[0];
    if (i0 >= n || n > 0x1FFFu || g[80]._u32[0] < 32u * i0 || g[82]._u32[0] < 32u * i0) return 0;
    const uint32_t a = g[80]._u32[0] - 32u * i0, b = g[82]._u32[0] - 32u * i0;   /* record 0's */
    if ((a | b) & 15u) return 0;
    if (a > SPU_LS_SIZE - 32u * n || b > SPU_LS_SIZE - 32u * n || m > SPU_LS_SIZE - 0x500u) return 0;
    const uint32_t me = m + ((n + 7u) >> 3);   /* the mask apart from what is read */
    if ((m < a + 32u * n && me > a) || (m < b + 32u * n && me > b)) return 0;
    /* the constants the code before the loop makes */
    if (eps != 0x3727C5ACu || g[13]._u32[1] != eps || g[13]._u32[2] != eps || g[21]._u32[0] != 0x04050607u || g[22]._u32[0] != 0x08090A0Bu ||
        g[14]._u32[0] > 1u) return 0;
    /* the flag word (+0x18): the bits that reject a record when set, and when clear */
    const uint32_t set = (g[15]._u32[0] == 0 ? 0x10u : 0) | (g[17]._u32[0] != 0 ? 0x0Cu : 0) | (g[14]._u32[0] ? 0x01000000u : 0);
    const uint32_t clr = (g[16]._u32[0] == 0 ? 0x10u : 0) | (g[14]._u32[0] ? 0 : 0x01000000u);
    const __m256i sw = _mm256_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3);
    const __m256i vset = _mm256_set1_epi32((int)set), vclr = _mm256_set1_epi32((int)clr), zero = _mm256_setzero_si256();
    const __m256i k0 = _mm256_set1_epi32((int)g[85]._u32[0]), k1 = _mm256_set1_epi32((int)g[85]._u32[1]);
    const __m256i mag = _mm256_set1_epi32(0x7FFFFFFF), veps = _mm256_set1_epi32((int)eps);
    float s[4]; memcpy(s, &g[86], 16);
    const __m256 sx = _mm256_set1_ps(s[0]), sy = _mm256_set1_ps(s[1]), sz = _mm256_set1_ps(s[2]), sr = _mm256_set1_ps(s[3]);
    const __m256 big = _mm256_castsi256_ps(_mm256_set1_epi32(0x7F7FFFFF));
    const uint8_t *ra = ls + a, *rb = ls + b;
    for (uint32_t i = i0 & ~7u; i < n; i += 8) {
        /* past the end: the last record again, its bits dropped */
        const uint32_t left = n - i, keep = (left >= 8 ? 0xFFu : (1u << left) - 1u) & (i < i0 ? 0xFFu << (i0 - i) : 0xFFu);
        uint32_t o[8]; for (uint32_t j = 0; j < 8; j++) o[j] = 32u * (i + (j < left ? j : left - 1u));
#define R9_LD(p, off, x, y) _mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)((p) + o[x] + (off)))), \
                                                _mm_loadu_si128((const __m128i*)((p) + o[y] + (off))), 1), sw)
        /* the flag words first: most records go here */
        const __m256i q0 = R9_LD(ra, 16, 0, 4), q1 = R9_LD(ra, 16, 1, 5), q2 = R9_LD(ra, 16, 2, 6), q3 = R9_LD(ra, 16, 3, 7);
        const __m256i l0 = _mm256_unpacklo_epi32(q0, q1), l1 = _mm256_unpacklo_epi32(q2, q3);
        const __m256i f0 = _mm256_unpacklo_epi64(l0, l1), f1 = _mm256_unpackhi_epi64(l0, l1);
        const __m256i f2 = _mm256_unpacklo_epi64(_mm256_unpackhi_epi32(q0, q1), _mm256_unpackhi_epi32(q2, q3));
        __m256i out = _mm256_cmpeq_epi32(_mm256_or_si256(_mm256_and_si256(f0, k0), _mm256_and_si256(f1, k1)), zero);
        const __m256i bad = _mm256_or_si256(_mm256_and_si256(f2, vset), _mm256_andnot_si256(f2, vclr));
        const __m256i in = _mm256_andnot_si256(out, _mm256_cmpeq_epi32(bad, zero));
        uint32_t bits = (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(in)) & keep;
        if (!bits) continue;
        /* |any of the three numbers| > eps, by the words' magnitudes (the SPU's compare; a denormal is a zero, below eps too) */
        const __m256i w0 = R9_LD(rb, 0, 0, 4), w1 = R9_LD(rb, 0, 1, 5), w2 = R9_LD(rb, 0, 2, 6), w3 = R9_LD(rb, 0, 3, 7);
#define R9_GT(v) _mm256_cmpgt_epi32(_mm256_and_si256(v, mag), veps)
        const __m256i n0 = _mm256_unpacklo_epi32(w0, w1), n1 = _mm256_unpacklo_epi32(w2, w3);
        const __m256i any = _mm256_or_si256(_mm256_or_si256(R9_GT(_mm256_unpacklo_epi64(n0, n1)), R9_GT(_mm256_unpackhi_epi64(n0, n1))),
                                            R9_GT(_mm256_unpacklo_epi64(_mm256_unpackhi_epi32(w0, w1), _mm256_unpackhi_epi32(w2, w3))));
        bits &= (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(any));
        if (!bits) continue;
        const __m256i p0 = R9_LD(ra, 0, 0, 4), p1 = R9_LD(ra, 0, 1, 5), p2 = R9_LD(ra, 0, 2, 6), p3 = R9_LD(ra, 0, 3, 7);
        const __m256i m0 = _mm256_unpacklo_epi32(p0, p1), m1 = _mm256_unpacklo_epi32(p2, p3), h0 = _mm256_unpackhi_epi32(p0, p1), h1 = _mm256_unpackhi_epi32(p2, p3);
        const __m256 dx = _mm256_sub_ps(_mm256_castsi256_ps(_mm256_unpacklo_epi64(m0, m1)), sx), dy = _mm256_sub_ps(_mm256_castsi256_ps(_mm256_unpackhi_epi64(m0, m1)), sy);
        const __m256 dz = _mm256_sub_ps(_mm256_castsi256_ps(_mm256_unpacklo_epi64(h0, h1)), sz), r = _mm256_add_ps(sr, _mm256_castsi256_ps(_mm256_unpackhi_epi64(h0, h1)));
        const __m256 d2 = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dx, dx), _mm256_mul_ps(dy, dy)), _mm256_mul_ps(dz, dz)), r2 = _mm256_mul_ps(r, r);
        const uint32_t fin = (uint32_t)_mm256_movemask_ps(_mm256_and_ps(_mm256_cmp_ps(d2, big, _CMP_LT_OQ), _mm256_cmp_ps(r2, big, _CMP_LT_OQ)));
        if (bits & ~fin) return 0;
        bits &= (uint32_t)_mm256_movemask_ps(_mm256_cmp_ps(d2, r2, _CMP_LE_OQ));
        ls[m + (i >> 3)] |= (uint8_t)bits;
#undef R9_LD
#undef R9_GT
    }
    return 1;
}
#endif
