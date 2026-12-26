/* v01.00: four loops of RenJob9 (jobmod_78608e19aeca, workload 9) beside the sphere test of rj9_cull.h:
 *
 *   R9/A924  0xA898-0xAAA4: a skeleton's joints, each its parent's matrix by its own (up to
 *            174 a skeleton): records of 8 bytes (r81: flags +0, parent +6), local matrices (r83), world matrices
 *            (r89 the base, r85 this joint's), a bit in a mask (r92, r90) when the joint's byte (r87) has both low bits
 *   R9/AADC  0xAAC8-0xABC4: those matrices by a second list (r23), in place (r22)
 *   R9/5E68  0x5E68 at 0x5EC0: n matrices against n others; bit i of a mask (r17) when a row's squared distance is over
 *            1e-4, and r30 when any is
 *   R9/6FE8  0x6FE8 at 0x70E0: the ~250 light records, for those an object can take: two of them pass the flag words in
 *            every state saved from the fight, the others cost a pass of 15 operations and two jumps each
 *
 * Every native stops before the loop's last pass (in A924: before the last joint that has a parent; the ones after it
 * only step the counters), sets the loop's own registers as they are there, and the lifted code does that pass and
 * leaves the loop. The body writes all its other registers in that pass, so every register is what the lifted loop
 * leaves, dead or not: nothing counts on a register being dead. Those it does not are set here: r71-r79 of 0x5E68, which a
 * pass writes only on some of its ways, its r23, and r76 of 0x6FE8.
 * They also stop, and the lifted code goes on from there, at: a joint of the other kind (flags 0x6000: 0xB7F8 rebuilds
 * its matrix), a number over 2^60 (Inf, NaN and the SPU's own large numbers with it: no sum of four products of
 * smaller ones can reach the host's Inf or FLT_MAX), an address outside the local store or not aligned as the game's.
 * The multiply-adds are the lifted ones, in their order, two rows at a time; a zero comes out as +0, as from the SPU.
 * Off: GOWA_EDGE_OFF=R9/A924 (and so on; R9: all five), or live with the lab's "edge disable R9/A924".
 * Test: tests/run_rj9_loops.sh. */
#ifndef GOWA_RJ9_LOOPS_H
#define GOWA_RJ9_LOOPS_H
#include <stdint.h>
#include <string.h>
#include <immintrin.h>

#define R9L_BIG 0x5D800000   /* 2^60 */
#define R9L_SWAP _mm256_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3)

/* a register's four words, each plus k */
static inline __attribute__((always_inline)) void r9l_add(spu_context* ctx, int r, uint32_t k)
{
    _mm_storeu_si128((__m128i*)&ctx->gpr[r], _mm_add_epi32(_mm_loadu_si128((const __m128i*)&ctx->gpr[r]), _mm_set1_epi32((int)k)));
}
static inline __attribute__((always_inline)) int r9l_is(const spu_context* ctx, int r, uint32_t w)   /* w in all four words */
{
    const __m128i x = _mm_xor_si128(_mm_loadu_si128((const __m128i*)&ctx->gpr[r]), _mm_set1_epi32((int)w));
    return _mm_testz_si128(x, x);
}
static inline __attribute__((always_inline)) uint32_t r9l_be16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }

/* d = the matrix p by l's rows: d[k] = ((p0 * l[k].x + p1 * l[k].y) + p2 * l[k].z) + p3 * l[k].w. 0: a number too large. */
static inline __attribute__((always_inline)) int r9l_mul(uint8_t* d, const uint8_t* p, const uint8_t* l)
{
    const __m256i sw = R9L_SWAP, mag = _mm256_set1_epi32(0x7FFFFFFF);
#define R9L_ROW(k) _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)(p + 16 * (k)))), sw)
    const __m256i p0 = R9L_ROW(0), p1 = R9L_ROW(1), p2 = R9L_ROW(2), p3 = R9L_ROW(3);
#undef R9L_ROW
    const __m256i a = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)l), sw), b = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(l + 32)), sw);
#define R9L_ABS(x) _mm256_and_si256((x), mag)
    const __m256i m = _mm256_max_epi32(_mm256_max_epi32(_mm256_max_epi32(R9L_ABS(p0), R9L_ABS(p1)), _mm256_max_epi32(R9L_ABS(p2), R9L_ABS(p3))),
                                       _mm256_max_epi32(R9L_ABS(a), R9L_ABS(b)));
#undef R9L_ABS
    const __m256i over = _mm256_cmpgt_epi32(m, _mm256_set1_epi32(R9L_BIG));
    if (__builtin_expect(!_mm256_testz_si256(over, over), 0)) return 0;
#define R9L_F(x) _mm256_castsi256_ps(x)
#define R9L_LANE(x, k) _mm256_permute_ps(R9L_F(x), (k) * 0x55)
#define R9L_PROD(x) _mm256_add_ps(_mm256_fmadd_ps(R9L_F(p3), R9L_LANE(x, 3), _mm256_fmadd_ps(R9L_F(p2), R9L_LANE(x, 2), \
                    _mm256_fmadd_ps(R9L_F(p1), R9L_LANE(x, 1), _mm256_mul_ps(R9L_F(p0), R9L_LANE(x, 0))))), _mm256_setzero_ps())
    const __m256 u = R9L_PROD(a), v = R9L_PROD(b);
#undef R9L_PROD
#undef R9L_LANE
#undef R9L_F
    _mm256_storeu_si256((__m256i*)d, _mm256_shuffle_epi8(_mm256_castps_si256(u), sw));
    _mm256_storeu_si256((__m256i*)(d + 32), _mm256_shuffle_epi8(_mm256_castps_si256(v), sw));
    return 1;
}
static inline __attribute__((always_inline)) int r9l_apart(uint32_t a, uint32_t an, uint32_t b, uint32_t bn) { return a + an <= b || b + bn <= a; }

/* 0xA924's entry: the pass of joint r88 of r94 begins */
static __attribute__((noinline)) int rj9_joints_a924(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    const u128* const g = ctx->gpr;
    const uint32_t n = g[94]._u32[0] - g[88]._u32[0];   /* passes left, this one too */
    if (g[94]._u32[0] <= g[88]._u32[0] || n < 2u || n > 0x1000u) return 0;
    const uint32_t rec = g[81]._u32[0], loc = g[83]._u32[0], dst = g[85]._u32[0], fl = g[87]._u32[0], base = g[89]._u32[0], bit = g[90]._u32[0];
    const uint32_t mask = g[92]._u32[0], tmp = g[1]._u32[0] + 0x90u;   /* tmp: the lifted code's own copy of the row, on its stack */
    /* the game keeps all of it below its stack */
    if (tmp > SPU_LS_SIZE - 0x40u || rec > tmp - 8u * n || loc > tmp - 64u * n || dst > tmp - 64u * n || fl > tmp - n || base > tmp || mask > tmp - 0x400u ||
        bit > 0x1000u || ((loc | dst | base | tmp) & 15u) || (rec & 7u) || tmp < 64u * n) return 0;
    if (g[91]._u32[0] + g[93]._u32[0] + base != dst || g[91]._u32[0] + g[93]._u32[0] + g[95]._u32[0] != loc ||
        (g[106]._u32[0] & g[107]._u32[0]) != 0x6000u || g[110]._u32[0] != 1u || !r9l_is(ctx, 80, 0x00010203u)) return 0;
    const uint32_t bytes = ((bit + n) >> 3) + 1u;
    if (!r9l_apart(rec, 8u * n, dst, 64u * n) || !r9l_apart(rec, 8u * n, mask, bytes) || !r9l_apart(dst, 64u * n, mask, bytes)) return 0;
    uint32_t last = n - 1u;   /* the last joint with a parent: the lifted code's */
    while (last && (ls[rec + 8u * last + 6u] & 0x80u)) last--;
    uint32_t i = 0, made = ~0u;
    for (; i < last; i++) {
        const uint8_t* const r = ls + rec + 8u * i;
        const uint32_t up = r9l_be16(r + 6);
        if (up & 0x8000u) continue;
        const uint32_t p = base + (up << 6);
        if ((r[0] & 0x60u) || p > tmp - 64u) break;
        if (!r9l_mul(ls + dst + 64u * i, ls + p, ls + loc + 64u * i)) break;
        made = i;
        if ((ls[fl + i] & 3u) == 3u) ls[mask + ((bit + i) >> 3)] |= (uint8_t)(1u << ((bit + i) & 7u));
    }
    if (!i) return 0;
    if (made != ~0u) memcpy(ls + tmp, ls + dst + 64u * made, 64);   /* the lifted code's copy: a joint whose "parent" lies there reads it */
    r9l_add(ctx, 88, i); r9l_add(ctx, 91, 64u * i); r9l_add(ctx, 85, 64u * i); r9l_add(ctx, 87, i); r9l_add(ctx, 90, i);
    r9l_add(ctx, 83, 64u * i); r9l_add(ctx, 81, 8u * i);
    return 1;
}

/* 0xAADC's entry: pass r24 (from 1) of r94; the second list's first two rows are loaded (r45, r42), r107 says if it is the last */
static __attribute__((noinline)) int rj9_joints_aadc(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    u128* const g = ctx->gpr;
    const uint32_t n = g[94]._u32[0] - g[24]._u32[0];   /* passes before the last */
    if (n - 1u >= 0x1000u) return 0;
    const uint32_t d = g[22]._u32[0], l = g[23]._u32[0], end = SPU_LS_SIZE - 64u * n - 64u;
    if (d > end || l > end || ((d | l) & 15u) || g[107]._u32[0] != 0u || !r9l_is(ctx, 21, 0x00010203u)) return 0;
    const __m128i sw = _mm256_castsi256_si128(R9L_SWAP);
    const __m128i was = _mm_or_si128(_mm_xor_si128(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + l)), sw), _mm_loadu_si128((const __m128i*)&g[45])),
                                     _mm_xor_si128(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + l + 16)), sw), _mm_loadu_si128((const __m128i*)&g[42])));
    if (!_mm_testz_si128(was, was)) return 0;
    uint32_t i = 0;
    for (; i < n; i++)
        if (!r9l_mul(ls + d + 64u * i, ls + d + 64u * i, ls + l + 64u * i)) break;
    if (!i) return 0;
    r9l_add(ctx, 24, i); r9l_add(ctx, 23, 64u * i); r9l_add(ctx, 22, 64u * i);
    _mm_storeu_si128((__m128i*)&g[107], _mm_cmpeq_epi32(_mm_loadu_si128((const __m128i*)&g[94]), _mm_loadu_si128((const __m128i*)&g[24])));
    _mm_storeu_si128((__m128i*)&g[45], _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + l + 64u * i)), sw));
    _mm_storeu_si128((__m128i*)&g[42], _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + l + 64u * i + 16)), sw));
    return 1;
}

/* 0x5EC0, on the way into the loop of 0x5E68: matrix r19 of r29 */
static __attribute__((noinline)) int rj9_same_5e68(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    u128* const g = ctx->gpr;
    const uint32_t i0 = g[19]._u32[0], n = g[29]._u32[0] - i0 - 1u;   /* passes before the last */
    if (n - 1u >= 0x400u || i0 > 0x1000u) return 0;
    const uint32_t a = g[16]._u32[0], b = g[15]._u32[0], m = g[17]._u32[0], end = SPU_LS_SIZE - 64u * n;
    if (a > end || b > end || ((a | b) & 15u) || m > SPU_LS_SIZE - 0x400u || g[22]._u32[0] != 0x04050607u || g[21]._u32[0] != 0x08090A0Bu ||
        g[20]._u32[0] != 0x0C0D0E0Fu || !r9l_is(ctx, 18, 0x00010203u) || !r9l_is(ctx, 28, 0x38D1B717u)) return 0;
    const __m256i sw = R9L_SWAP, mag = _mm256_set1_epi32(0x7FFFFFFF), big = _mm256_set1_epi32(R9L_BIG);
    const __m128 eps = _mm_castsi128_ps(_mm_set1_epi32(0x38D1B717));
    __m128 sums[0x400];
    uint32_t i = 0, any = 0, at[3] = { ~0u, ~0u, ~0u };   /* at: the last pass that got to the second, third and fourth row's test */
    for (; i < n; i++) {
        const uint8_t *x = ls + a + 64u * i, *y = ls + b + 64u * i;
#define R9L_DIF(o) _mm256_sub_ps(_mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(x + (o))), sw)), \
                                 _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(y + (o))), sw)))
        const __m256 u = R9L_DIF(0), v = R9L_DIF(32);
#undef R9L_DIF
        const __m256i over = _mm256_cmpgt_epi32(_mm256_max_epi32(_mm256_and_si256(_mm256_castps_si256(u), mag), _mm256_and_si256(_mm256_castps_si256(v), mag)), big);
        if (__builtin_expect(!_mm256_testz_si256(over, over), 0)) break;
        const __m256 uu = _mm256_mul_ps(u, u), vv = _mm256_mul_ps(v, v), lo = _mm256_unpacklo_ps(uu, vv), hi = _mm256_unpackhi_ps(uu, vv);
        const __m128 l0 = _mm256_castps256_ps128(lo), l1 = _mm256_extractf128_ps(lo, 1), h0 = _mm256_castps256_ps128(hi), h1 = _mm256_extractf128_ps(hi, 1);
        const __m128 s = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_unpacklo_ps(l0, l1), _mm_unpackhi_ps(l0, l1)), _mm_unpacklo_ps(h0, h1)), _mm_unpackhi_ps(h0, h1));
        const uint32_t over_eps = (uint32_t)_mm_movemask_ps(_mm_cmpgt_ps(s, eps)), k = i0 + i;
        sums[i] = s;
        at[0] = over_eps & 1u ? at[0] : i; at[1] = over_eps & 3u ? at[1] : i; at[2] = over_eps & 7u ? at[2] : i;
        if (over_eps) { any = 1; ls[m + (k >> 3)] |= (uint8_t)(1u << (k & 7u)); }
    }
    if (!i) return 0;
    r9l_add(ctx, 19, i); r9l_add(ctx, 16, 64u * i); r9l_add(ctx, 15, 64u * i);
    if (any) _mm_storeu_si128((__m128i*)&g[30], _mm_set1_epi32(1));
    _mm_storeu_ps((float*)&g[23], sums[i - 1]);   /* the last pass puts its sums in one by one */
    /* r73, r76, r79: the four sums turned by 1, 2, 3 words; r72, r75, r78: the first word of that in all four; r71, r74, r77: its test */
#define R9L_SIDE(k, imm) if (at[(k) - 1] != ~0u) { const __m128 s = sums[at[(k) - 1]], w = _mm_permute_ps(s, (k) * 0x55); \
        _mm_storeu_ps((float*)&g[70 + 3 * (k)], _mm_permute_ps(s, (imm))); _mm_storeu_ps((float*)&g[69 + 3 * (k)], w); \
        _mm_storeu_ps((float*)&g[68 + 3 * (k)], _mm_cmpgt_ps(w, eps)); }
    R9L_SIDE(1, 0x39) R9L_SIDE(2, 0x4E) R9L_SIDE(3, 0x93)
#undef R9L_SIDE
    return 1;
}

/* 0x70E0, the head of 0x6FE8's first loop: on to the next light record the flag words let through (or the last) */
static __attribute__((noinline)) int rj9_lights_6fe8(spu_context* ctx)
{
    const uint8_t* const ls = ctx->ls;
    u128* const g = ctx->gpr;
    const uint32_t n = g[26]._u32[0] - g[19]._u32[0] - 1u, a = g[17]._u32[0];   /* n: records before the last */
    if (n - 1u >= 0x1000u || a > SPU_LS_SIZE - 32u - 32u * n || (a & 15u) || !r9l_is(ctx, 33, 0u)) return 0;
    /* a record goes on when (word 4 & r27's first or word 5 & its second) and word 6 & 16: a 64-bit half each */
    const uint64_t k0 = (uint64_t)__builtin_bswap32(g[27]._u32[0]) | (uint64_t)__builtin_bswap32(g[27]._u32[1]) << 32, k1 = (uint64_t)__builtin_bswap32(16u);
    const __m256i k = _mm256_set_epi64x((long long)k1, (long long)k0, (long long)k1, (long long)k0), zero = _mm256_setzero_si256();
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
    if (!i) return 0;
    r9l_add(ctx, 19, i); r9l_add(ctx, 17, 32u * i); r9l_add(ctx, 18, 32u * i);
    _mm_storeu_si128((__m128i*)&g[76], _mm_cmpeq_epi32(_mm_loadu_si128((const __m128i*)&g[26]), _mm_loadu_si128((const __m128i*)&g[19])));
    return 1;
}
#endif
