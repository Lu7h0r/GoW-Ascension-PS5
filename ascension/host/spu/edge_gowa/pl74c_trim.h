/* v00.99: the 54-byte packer (plugin 0x74C580, edge_otavix/pl_0074C580.h) for a job the GPU lights (gpu_trim.h), four
 * vertexes a pass instead of two. In such a job a vertex past the first two is its first 36 bytes only: the position
 * (0..11, copied), attribute 3 as four signed 16-bit numbers (12..19), attribute 4 as 11:11:10 (20..23) and
 * attribute 27 (24..35, copied); bytes 36..53 are left alone.
 *
 * The same bytes with fewer steps:
 *  - trunc(rz(x * m + a) * 2^k) is one fma with m * 2^k and a * 2^k: the rounding is relative, so the power of two may
 *    come first (nothing here is near the smallest or the largest number).
 *  - the input's limit (|x| >= 2^16 counts as 2^16, whatever its exponent) and the result's (at most 0x7FFFFFFF) are
 *    one limit on x: K, the last number whose result is below 2^31. Only the top 16, 11 or 10 bits of a result are
 *    kept, and those are the same at K as at 0x7FFFFFFF. An integer minimum with K does it for what the PC calls Inf and
 *    NaN too, and leaves negative numbers alone: past -2^31, and for -Inf and a NaN with the sign set, the conversion
 *    gives 0x80000000, which is the limit there.
 *  - a denormal is 0 to the fma: the SPU threads run with DAZ (SPU_SX_DAZ).
 *  - a vertex is three stores: 16 bytes at 0, 8 at 12, 16 at 20.
 * tests/test_pl74c_trim.c runs both of a number's ways on all 2^32 inputs of each kind, and the packers on made jobs.
 *
 * GOWA_PL74C_TRIM (g_edge_sw99[ESW_PL74C_TRIM]): 1 on, 0 the packer's own loop alone, 2 check (this loop writes to a
 * buffer beside, the packer's own loop does its work, the two are compared). Reason for leaving a call to the old loop:
 * 1 the output runs over an array it is made from (the old loop's order of reads and writes counts then). */
#ifndef GOWA_PL74C_TRIM_H
#define GOWA_PL74C_TRIM_H
#include "edge_sw99.h"
#include <immintrin.h>

/* eight big-endian words: held at K, x * M + A rounded to zero, truncated */
static inline __attribute__((always_inline)) __m256i pl74f_8(const uint8_t* p, __m256i k, __m256 m, __m256 a)
{
    const __m256i be = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12,
                                        3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    __m256i x = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)p), be);
    x = _mm256_min_epi32(x, k);
    return _mm256_cvttps_epi32(_mm256_fmadd_ps(_mm256_castsi256_ps(x), m, a));
}

/* `n` vertexes (a multiple of four, not vertex 0) to `o`, 54 bytes apart, from the four arrays */
static __attribute__((noinline)) void pl74f_trim(uint8_t* o, const uint8_t* pos, const uint8_t* a3, const uint8_t* a4,
                                                 const uint8_t* a27, uint32_t n)
{
    const __m256i k3 = _mm256_set1_epi32(0x3F800100);
    const __m256 m3 = _mm256_set1_ps(0x1.fffep+30f), s3 = _mm256_set1_ps(-0x1p+15f);      /* 32767.5 and -0.5, x 2^16 */
    const __m256i k4 = _mm256_setr_epi32(0x3F802004, 0x3F802004, 0x3F804010, 0, 0x3F802004, 0x3F802004, 0x3F804010, 0);
    /* 2047/2048 and -1/2048, 1023/1024 and -1/1024, x 2^31 */
    const __m256 m4 = _mm256_setr_ps(0x1.ffcp+30f, 0x1.ffcp+30f, 0x1.ff8p+30f, 0, 0x1.ffcp+30f, 0x1.ffcp+30f, 0x1.ff8p+30f, 0);
    const __m256 s4 = _mm256_setr_ps(-0x1p+20f, -0x1p+20f, -0x1p+21f, 0, -0x1p+20f, -0x1p+20f, -0x1p+21f, 0);
    const __m256i down = _mm256_setr_epi32(21, 10, 0, 0, 21, 10, 0, 0);     /* the top bits to 0, 11 and 22 */
    const __m256i bits = _mm256_setr_epi32(0x7FF, 0x3FF800, (int)0xFFC00000, 0, 0x7FF, 0x3FF800, (int)0xFFC00000, 0);
    /* two vertexes' halves, one's in the words' low and the other's in their high 16 bits, apart and big-endian */
    const __m256i apart = _mm256_setr_epi8(1, 0, 5, 4, 9, 8, 13, 12, 3, 2, 7, 6, 11, 10, 15, 14,
                                           1, 0, 5, 4, 9, 8, 13, 12, 3, 2, 7, 6, 11, 10, 15, 14);
    const __m256i be = _mm256_setr_epi8(3, 2, 1, 0, -1, -1, -1, -1, 11, 10, 9, 8, -1, -1, -1, -1,
                                        3, 2, 1, 0, -1, -1, -1, -1, 11, 10, 9, 8, -1, -1, -1, -1);
    for (; n; n -= 4, pos += 64, a3 += 64, a4 += 64, a27 += 64, o += 216) {
        /* low half: vertexes 0 and 2, high half: 1 and 3 */
        const __m256i t = _mm256_shuffle_epi8(_mm256_blend_epi16(_mm256_srli_epi32(pl74f_8(a3, k3, m3, s3), 16),
                                                                 pl74f_8(a3 + 32, k3, m3, s3), 0xAA), apart);
        const __m256i u = _mm256_and_si256(_mm256_srlv_epi32(pl74f_8(a4, k4, m4, s4), down), bits);
        const __m256i w = _mm256_and_si256(_mm256_srlv_epi32(pl74f_8(a4 + 32, k4, m4, s4), down), bits);
        __m256i f = _mm256_or_si256(_mm256_unpacklo_epi64(u, w), _mm256_unpackhi_epi64(u, w));   /* x | z, y */
        f = _mm256_shuffle_epi8(_mm256_or_si256(f, _mm256_srli_epi64(f, 32)), be);
        const __m128i t0 = _mm256_castsi256_si128(t), t1 = _mm256_extracti128_si256(t, 1);
        const __m128i f0 = _mm256_castsi256_si128(f), f1 = _mm256_extracti128_si256(f, 1);
        /* 16 bytes from 4 before attribute 27: the first word is replaced by attribute 4 */
#define PL74F_V(v, half, F) \
        _mm_storeu_si128((__m128i*)(o + 54 * (v)), _mm_loadu_si128((const __m128i*)(pos + 16 * (v)))); \
        half; \
        _mm_storeu_si128((__m128i*)(o + 54 * (v) + 20), _mm_blend_epi32(_mm_loadu_si128((const __m128i*)(a27 + 16 * (v) - 4)), F, 1))
        PL74F_V(0, _mm_storel_epi64((__m128i*)(o + 12), t0), f0);
        PL74F_V(1, _mm_storel_epi64((__m128i*)(o + 54 + 12), t1), f1);
        PL74F_V(2, _mm_storeh_pd((double*)(o + 108 + 12), _mm_castsi128_pd(t0)), _mm_unpackhi_epi64(f0, f0));
        PL74F_V(3, _mm_storeh_pd((double*)(o + 162 + 12), _mm_castsi128_pd(t1)), _mm_unpackhi_epi64(f1, f1));
#undef PL74F_V
    }
}

/* The packer's loop is at vertex 2 of `n` (a multiple of eight, not 0), `o` its place in the output: the vertexes done here
 * (`n` - 4: the packer does the last two), 0 when it does them all. In check mode 0, and *other is what this loop
 * made (pl74f_compare). */
static inline __attribute__((always_inline)) uint32_t pl74f_do(uint8_t* ls, uint8_t* o, const uint32_t* p, uint32_t n, uint8_t** other)
{
    const int mode = esw_mode(ESW_PL74C_TRIM);
    if (!mode) return 0;
    const uint32_t at = (uint32_t)(o - ls) - 108u, m = n - 4u;
    uint32_t over = 0;
    for (int i = 0; i < 4; i++) over |= p[i] < at + 54u * n + 16u && at < p[i] + 16u * n;
    if (__builtin_expect(over, 0)) { esw_left(ESW_PL74C_TRIM, 1); return 0; }
    uint8_t* to = o;
    if (__builtin_expect(mode == 2, 0)) {
        if (!(*other = to = (uint8_t*)malloc(54u * m))) return 0;
        memcpy(to, o, 54u * m);
    }
    pl74f_trim(to, ls + p[0] + 32, ls + p[1] + 32, ls + p[2] + 32, ls + p[3] + 32, m);
    if (to != o) return 0;
    esw_done(ESW_PL74C_TRIM);
    return m;
}

/* check mode, after the packer's loop: `o` is vertex 2 of its output */
ESW_FN void pl74f_compare(const uint8_t* o, uint8_t* other, uint32_t n)
{
    uint32_t b = 0;
    while (b < 54u * (n - 4u) && o[b] == other[b]) b++;
    esw_checked(ESW_PL74C_TRIM, b == 54u * (n - 4u), "vertex, byte", b / 54u + 2u, b % 54u);
    free(other);
}
#endif
