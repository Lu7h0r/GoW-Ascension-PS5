/* The loops of RenJob9 done by hand, as rj9_job_gen.h calls them: the natives of rj9_cull.h and rj9_loops.h (which see for
 * what the loops do) with the registers they read as arguments; what those check of the module's own constants is known here
 * and not checked. Memory read and written is marked for the test (RGN_RD, RGN_WR). */
#ifndef GOWA_RJ9_JOB_LOOPS_H
#define GOWA_RJ9_JOB_LOOPS_H
#include "spu_region.h"
#include "rj9_loops.h"

/* 0x5CC8 to 0x5E34: n records (a, and b beside them) against the sphere; the mask at m. 1: all done. 0: something the
 * loop itself has to do (over bits already set, which are the same) */
static __attribute__((noinline)) int r9j_cull(spu_context* ctx, uint8_t* ls, uint32_t f14, uint32_t f15, uint32_t f16, uint32_t f17,
                                              uint32_t a, uint32_t b, uint32_t n, uint32_t m, __m128i flags, __m128i sphere)
{
    (void)ctx;
    if (n - 1u >= 0x1FFFu || ((a | b) & 15u) || a > SPU_LS_SIZE - 32u * n || b > SPU_LS_SIZE - 32u * n || m > SPU_LS_SIZE - 0x500u || f14 > 1u) return 0;
    const uint32_t me = m + ((n + 7u) >> 3);   /* the mask apart from what is read */
    if ((m < a + 32u * n && me > a) || (m < b + 32u * n && me > b)) return 0;
    RGN_RD(ls + a, (int)(32u * n)); RGN_RD(ls + b, (int)(32u * n)); RGN_RD(ls + m, (int)(me - m)); RGN_WR(ls + m, (int)(me - m));
    /* the flag word (+0x18): the bits that reject a record when set, and when clear */
    const uint32_t set = (f15 == 0 ? 0x10u : 0) | (f17 != 0 ? 0x0Cu : 0) | (f14 ? 0x01000000u : 0), clr = (f16 == 0 ? 0x10u : 0) | (f14 ? 0 : 0x01000000u);
    const __m256i sw = R9L_SWAP, vset = _mm256_set1_epi32((int)set), vclr = _mm256_set1_epi32((int)clr), zero = _mm256_setzero_si256();
    const __m256i k0 = _mm256_broadcastd_epi32(flags), k1 = _mm256_broadcastd_epi32(_mm_shuffle_epi32(flags, 0x55));
    const __m256i mag = _mm256_set1_epi32(0x7FFFFFFF), veps = _mm256_set1_epi32(0x3727C5AC);
    const __m128 s = _mm_castsi128_ps(sphere);
    const __m256 sx = _mm256_broadcastss_ps(s), sy = _mm256_broadcastss_ps(_mm_permute_ps(s, 0x55)), sz = _mm256_broadcastss_ps(_mm_permute_ps(s, 0xAA)), sr = _mm256_broadcastss_ps(_mm_permute_ps(s, 0xFF));
    const __m256 big = _mm256_castsi256_ps(_mm256_set1_epi32(0x7F7FFFFF));
    const uint8_t *ra = ls + a, *rb = ls + b;
    for (uint32_t i = 0; i < n; i += 8) {
        /* past the end: the last record again, its bits dropped */
        const uint32_t left = n - i, keep = left >= 8 ? 0xFFu : (1u << left) - 1u;
        uint32_t o[8]; for (uint32_t j = 0; j < 8; j++) o[j] = 32u * (i + (j < left ? j : left - 1u));
#define R9_LD(p, off, x, y) _mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)((p) + o[x] + (off)))), \
                                                _mm_loadu_si128((const __m128i*)((p) + o[y] + (off))), 1), sw)
        /* the flag words first: most records go here */
        const __m256i q0 = R9_LD(ra, 16, 0, 4), q1 = R9_LD(ra, 16, 1, 5), q2 = R9_LD(ra, 16, 2, 6), q3 = R9_LD(ra, 16, 3, 7);
        const __m256i l0 = _mm256_unpacklo_epi32(q0, q1), l1 = _mm256_unpacklo_epi32(q2, q3);
        const __m256i f0 = _mm256_unpacklo_epi64(l0, l1), f1 = _mm256_unpackhi_epi64(l0, l1);
        const __m256i f2 = _mm256_unpacklo_epi64(_mm256_unpackhi_epi32(q0, q1), _mm256_unpackhi_epi32(q2, q3));
        const __m256i out = _mm256_cmpeq_epi32(_mm256_or_si256(_mm256_and_si256(f0, k0), _mm256_and_si256(f1, k1)), zero);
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
        if (bits & ~fin) return 0;   /* the host's floats cannot hold it (Inf, NaN, FLT_MAX) */
        bits &= (uint32_t)_mm256_movemask_ps(_mm256_cmp_ps(d2, r2, _CMP_LE_OQ));
        ls[m + (i >> 3)] |= (uint8_t)bits;
#undef R9_LD
#undef R9_GT
    }
    return 1;
}

/* 0x5EC0 to 0x5FDC: n matrices a against b: bit i at m where a row's squared distance is over 1e-4; *any: one is */
static __attribute__((noinline)) int r9j_same(spu_context* ctx, uint8_t* ls, uint32_t a, uint32_t b, uint32_t m, uint32_t n, uint32_t* any)
{
    (void)ctx;
    if (n - 1u >= 0x400u || a > SPU_LS_SIZE - 64u * n || b > SPU_LS_SIZE - 64u * n || ((a | b) & 15u) || m > SPU_LS_SIZE - 0x400u) return 0;
    const uint32_t me = m + ((n + 7u) >> 3); if (!r9l_apart(m, me - m, a, 64u * n) || !r9l_apart(m, me - m, b, 64u * n)) return 0;
    RGN_RD(ls + a, (int)(64u * n)); RGN_RD(ls + b, (int)(64u * n)); RGN_RD(ls + m, (int)(me - m)); RGN_WR(ls + m, (int)(me - m));
    const __m256i sw = R9L_SWAP, mag = _mm256_set1_epi32(0x7FFFFFFF), big = _mm256_set1_epi32(R9L_BIG);
    const __m128 eps = _mm_castsi128_ps(_mm_set1_epi32(0x38D1B717)); uint32_t some = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *x = ls + a + 64u * i, *y = ls + b + 64u * i;
#define R9L_DIF(o) _mm256_sub_ps(_mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(x + (o))), sw)), \
                                 _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(y + (o))), sw)))
        const __m256 u = R9L_DIF(0), v = R9L_DIF(32);
#undef R9L_DIF
        const __m256i over = _mm256_cmpgt_epi32(_mm256_max_epi32(_mm256_and_si256(_mm256_castps_si256(u), mag), _mm256_and_si256(_mm256_castps_si256(v), mag)), big);
        if (__builtin_expect(!_mm256_testz_si256(over, over), 0)) return 0;
        const __m256 uu = _mm256_mul_ps(u, u), vv = _mm256_mul_ps(v, v), lo = _mm256_unpacklo_ps(uu, vv), hi = _mm256_unpackhi_ps(uu, vv);
        const __m128 l0 = _mm256_castps256_ps128(lo), l1 = _mm256_extractf128_ps(lo, 1), h0 = _mm256_castps256_ps128(hi), h1 = _mm256_extractf128_ps(hi, 1);
        const __m128 s = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_unpacklo_ps(l0, l1), _mm_unpackhi_ps(l0, l1)), _mm_unpacklo_ps(h0, h1)), _mm_unpackhi_ps(h0, h1));
        if (_mm_movemask_ps(_mm_cmpgt_ps(s, eps))) { some = 1; ls[m + (i >> 3)] |= (uint8_t)(1u << (i & 7u)); }
    }
    *any = some;
    return 1;
}

/* 0x70E0, the head of 0x6FE8's first loop: on to the next light record the flag words let through (or the last) */
static __attribute__((noinline)) void r9j_lights(spu_context* ctx, const uint8_t* ls, uint32_t end, uint32_t at, uint32_t a, uint32_t a2, __m128i flags,
                                                 uint32_t* oat, uint32_t* oa, uint32_t* oa2)
{
    (void)ctx; *oat = at; *oa = a; *oa2 = a2;
    const uint32_t n = end - at - 1u;   /* records before the last */
    if (n - 1u >= 0x1000u || a > SPU_LS_SIZE - 32u - 32u * n || (a & 15u)) return;
    RGN_RD(ls + a, (int)(32u * n));
    /* a record goes on when (word 4 & the flags' first or word 5 & their second) and word 6 & 16: a 64-bit half each */
    const __m256i k = _mm256_broadcastsi128_si256(_mm_unpacklo_epi64(_mm_shuffle_epi8(flags, _mm256_castsi256_si128(R9L_SWAP)), _mm_cvtsi32_si128((int)__builtin_bswap32(16u)))), zero = _mm256_setzero_si256();
    uint64_t k0, k1; memcpy(&k0, &k, 8); memcpy(&k1, (const uint8_t*)&k + 8, 8);
    const uint8_t* const r = ls + a + 16;
    uint32_t i = 0;
    for (; i + 8u <= n; i += 8) {
        const uint8_t* const q = r + 32u * i;
#define R9L_TWO(o) _mm256_cmpeq_epi64(_mm256_and_si256(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)(q + (o)))), \
                                      _mm_loadu_si128((const __m128i*)(q + (o) + 32)), 1), k), zero)
        const __m256i a0 = R9L_TWO(0), a1 = R9L_TWO(64), b0 = R9L_TWO(128), b1 = R9L_TWO(192);
#undef R9L_TWO
        const __m256i x = _mm256_or_si256(_mm256_unpacklo_epi64(a0, a1), _mm256_unpackhi_epi64(a0, a1));   /* records 0 2 1 3: out */
        const __m256i y = _mm256_or_si256(_mm256_unpacklo_epi64(b0, b1), _mm256_unpackhi_epi64(b0, b1));   /* 4 6 5 7 */
        if (!_mm256_testc_si256(_mm256_and_si256(x, y), _mm256_set1_epi32(-1))) break;
    }
    for (; i < n; i++) {
        uint64_t w0, w1; memcpy(&w0, r + 32u * i, 8); memcpy(&w1, r + 32u * i + 8, 8);
        if ((w0 & k0) && (w1 & k1)) break;
    }
    *oat = at + i; *oa = a + 32u * i; *oa2 = a2 + 32u * i;
}

/* 0xAAC8, a pass of the second list begins (at of end are done): on to the last pass, or to numbers that are too large */
static __attribute__((noinline)) void r9j_second(spu_context* ctx, uint8_t* ls, uint32_t d, uint32_t l, uint32_t at, uint32_t end, uint32_t* od, uint32_t* ol, uint32_t* oat)
{
    (void)ctx; *od = d; *ol = l; *oat = at;
    const uint32_t n = end - at - 1u, top = SPU_LS_SIZE - 64u * n - 64u; uint32_t i = 0;
    if (n - 1u >= 0x1000u || d > top || l > top || ((d | l) & 15u)) return;
    RGN_RD(ls + d, (int)(64u * n)); RGN_RD(ls + l, (int)(64u * n));
    for (; i < n; i++) if (!r9l_mul(ls + d + 64u * i, ls + d + 64u * i, ls + l + 64u * i)) break;
    if (i) RGN_WR(ls + d, (int)(64u * i));
    *od = d + 64u * i; *ol = l + 64u * i; *oat = at + i;
}

/* 0xA924, the pass of joint `at` of `end` begins: on to the last joint that has a parent, to one of the other kind (flags
 * 0x6000) or with numbers that are too large; past the last with a parent on to the last */
static __attribute__((noinline)) void r9j_joints(spu_context* ctx, uint8_t* ls, uint32_t sp, uint32_t rec, uint32_t loc, uint32_t dst, uint32_t fl,
                                                 uint32_t at, uint32_t base, uint32_t bit, uint32_t row, uint32_t mask, uint32_t dstb, uint32_t end, uint32_t locb,
                                                 uint32_t* orec, uint32_t* oloc, uint32_t* odst, uint32_t* ofl, uint32_t* oat, uint32_t* obit, uint32_t* orow)
{
    (void)ctx; uint32_t i = 0;
    const uint32_t n = end - at;   /* passes left, this one too */
    if (end <= at || n < 2u || n > 0x1000u) goto out;
    const uint32_t tmp = sp + 0x90u;   /* the lifted code's own copy of the row, on its stack; the game keeps all of it below its stack */
    if (tmp > SPU_LS_SIZE - 0x40u || rec > tmp - 8u * n || loc > tmp - 64u * n || dst > tmp - 64u * n || fl > tmp - n || base > tmp || mask > tmp - 0x400u ||
        bit > 0x1000u || ((loc | dst | base | tmp) & 15u) || (rec & 7u) || tmp < 64u * n || row + dstb + base != dst || row + dstb + locb != loc) goto out;
    const uint32_t bytes = ((bit + n) >> 3) + 1u;
    if (!r9l_apart(rec, 8u * n, dst, 64u * n) || !r9l_apart(rec, 8u * n, mask, bytes) || !r9l_apart(dst, 64u * n, mask, bytes)) goto out;
    uint32_t last = n - 1u;
    while (last && (ls[rec + 8u * last + 6u] & 0x80u)) last--;
    if (!last && (ls[rec + 6u] & 0x80u)) { RGN_RD(ls + rec, (int)(8u * n)); i = n - 1u; goto out; }
    uint32_t made = ~0u;
    for (; i < last; i++) {
        const uint8_t* const r = ls + rec + 8u * i;
        const uint32_t up = r9l_be16(r + 6);
        if (up & 0x8000u) continue;
        const uint32_t p = base + (up << 6);
        if ((r[0] & 0x60u) || p > tmp - 64u) break;
        if (!r9l_mul(ls + dst + 64u * i, ls + p, ls + loc + 64u * i)) break;
        RGN_RD(ls + p, 64);
        made = i;
        if ((ls[fl + i] & 3u) == 3u) ls[mask + ((bit + i) >> 3)] |= (uint8_t)(1u << ((bit + i) & 7u));
    }
    RGN_RD(ls + rec, (int)(8u * n)); RGN_RD(ls + loc, (int)(64u * n)); RGN_RD(ls + fl, (int)n); RGN_RD(ls + mask, (int)bytes);
    if (i) { RGN_WR(ls + dst, (int)(64u * i)); RGN_WR(ls + mask, (int)bytes); }
    if (made != ~0u) memcpy(ls + tmp, ls + dst + 64u * made, 64);   /* the lifted code's copy: a joint whose "parent" lies there reads it */
out:
    *orec = rec + 8u * i; *oloc = loc + 64u * i; *odst = dst + 64u * i; *ofl = fl + i; *oat = at + i; *obit = bit + i; *orow = row + 64u * i;
}
#endif
