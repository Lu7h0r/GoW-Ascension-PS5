/* v00.99: the "smallest three" unit vectors of plugins 0x752710 (edge3_pl752.h) and 0x74EF90 (edge3_pl74e.h), four
 * vertexes (eight vectors) with the arithmetic done once.
 *
 * The plugins keep a pair of vertexes in one register, (a, b) of the first and (a, b) of the second, and work out the
 * third number c = sqrt(1 - a^2 - b^2) in all four places; only places 0 and 2 mean anything, 1 and 3 hold sums across
 * the two vertexes that no pattern of the plugins' tables picks. edge3_pl752.h does the same, a register for the first
 * vectors and one for the second. Here a, b and c have a register each and every place is one of the eight vectors, so
 * the reciprocal square root (the SPU's table and its interpolation, most of the work) runs once and not twice.
 *
 * The same numbers, bit for bit, for each of the 1024 x 1024 pairs of fields (tests/test_vec3_once.c tries them all):
 *  - a = rz(K * (1 + f / 2^23) - L) is one fma of the field itself with K / 2^23 and K - L: the same exact sum, rounded once.
 *  - a^2 + b^2 is at most 0.9998: u = 1 - that is never 0, negative or a denormal, so the estimate's cases for those go.
 *  - the interpolation (base * 2^11 - (step * x + 255 >> 8), then cut to 24 bits) rounds down twice, which is rounding
 *    down once: rz(base - step * x) in floats, one fma. The table below holds, for each of the 64 rows, the base moved
 *    to where the number's own mantissa (1..2) can be the x: base14 + step * (row's start + 16), and the step.
 *  - its exponent (190 - (e + 1) / 2) is a subtraction from the result's bits.
 *  - the selection: one byte shuffle of (c, a, b) and an OR, from the prepared pair of shuffles (v3o_make). c is never
 *    negative, so the AND that cleared its sign goes too.
 *
 * Left to edge3's loop, a batch at a time: selectors 12-15 (they read past the table). For a whole call, by reason:
 * 0 fewer than four vertexes; 1 a table with a pattern that picks places 1 or 3; 2 streams over one another, over the
 * input or past the local store's end (the order of reads and writes counts then).
 * GOWA_PL752_ONCE (g_edge_sw99[ESW_PL752_ONCE]): 1 on, 0 edge3's loop alone, 2 check (edge3's loop does the work, then
 * this one writes the same vertexes beside and the two are compared). */
#ifndef GOWA_VEC3_ONCE_H
#define GOWA_VEC3_ONCE_H
#include "edge_sw99.h"
#include <immintrin.h>

#define V3O(row, fr) (((0x2000u | (fr) >> 10) + ((fr) & 0x3FFu) * (((row) >> 1 & 15u) + 16u)) << 16 | ((fr) & 0x3FFu))
#define V3O2(row, a, b) V3O(row, a), V3O((row) + 1, b)
/* pl752_lut (frsqest's table, base and step as the SPU has them), a row an entry */
static const __attribute__((aligned(64))) uint32_t v3o_lut[64] = {
    V3O2(0, 0x350160u, 0x34E954u), V3O2(2, 0x2F993Du, 0x2F993Du), V3O2(4, 0x2AA523u, 0x2AA523u), V3O2(6, 0x26190Du, 0x26190Du),
    V3O2(8, 0x21E4F9u, 0x21E4F9u), V3O2(10, 0x1E00E9u, 0x1E00E9u), V3O2(12, 0x1A5CD9u, 0x1A5CD9u), V3O2(14, 0x16F8CBu, 0x16F8CBu),
    V3O2(16, 0x13CCC0u, 0x13CCC0u), V3O2(18, 0x10CCB3u, 0x10CCB3u), V3O2(20, 0x0E00AAu, 0x0E00AAu), V3O2(22, 0x0B58A1u, 0x0B58A1u),
    V3O2(24, 0x08D498u, 0x08D498u), V3O2(26, 0x067491u, 0x067491u), V3O2(28, 0x043089u, 0x043089u), V3O2(30, 0x020C83u, 0x020C83u),
    V3O2(32, 0x7FFDF4u, 0x7FD1DEu), V3O2(34, 0x7859C8u, 0x783DBAu), V3O2(36, 0x71559Cu, 0x71559Cu), V3O2(38, 0x6AE57Cu, 0x6AE57Cu),
    V3O2(40, 0x64F561u, 0x64F561u), V3O2(42, 0x5F7149u, 0x5F7149u), V3O2(44, 0x5A4D33u, 0x5A4D33u), V3O2(46, 0x55811Fu, 0x55811Fu),
    V3O2(48, 0x51050Fu, 0x51050Fu), V3O2(50, 0x4CC8FEu, 0x4CC8FEu), V3O2(52, 0x48D0F0u, 0x48D0F0u), V3O2(54, 0x4510E4u, 0x4510E4u),
    V3O2(56, 0x4180D7u, 0x4180D7u), V3O2(58, 0x3E24CCu, 0x3E24CCu), V3O2(60, 0x3AF4C3u, 0x3AF4C3u), V3O2(62, 0x37E8BAu, 0x37E8BAu)
};
#undef V3O2
#undef V3O

/* a selector's shuffle of (c, a, b, -) in host order and its constant bytes, for a pair's first and second vertex */
typedef struct { __m128i m, o; } v3o_sh;
typedef struct { v3o_sh s[12][2]; uint32_t ok[4]; } v3o_tab;

/* from edge3's prepared entries (sh[2 s + vertex]) */
static __attribute__((noinline)) void v3o_make(v3o_tab* t, const pl752_sh* sh)
{
    uint32_t ok = 1;
    for (uint32_t i = 0; i < 24u; i++) {
        uint8_t mc[16], mab[16], m[16];
        memcpy(mc, &sh[i].mc, 16); memcpy(mab, &sh[i].mab, 16);
        for (int j = 0; j < 16; j++) {
            m[j] = 0x80;
            if (mc[j] < 16u) { ok &= mc[j] >> 2 == 2u * (i & 1u); m[j] = (uint8_t)(3u - (mc[j] & 3u)); }
            else if (mab[j] < 16u) { ok &= mab[j] >> 3 == (i & 1u); m[j] = (uint8_t)(4u + (mab[j] & 4u) + 3u - (mab[j] & 3u)); }
        }
        memcpy(&t->s[i >> 1][i & 1u].m, m, 16);
        t->s[i >> 1][i & 1u].o = sh[i].o;
    }
    t->ok[0] = ok;
}

/* a register whose value the compiler does not look into (it would split shuffles and loads into slower ones) */
#define V3O_REG(x) __asm__("" : "+x"(x))

/* a, b, c of eight fields pairs (a: bits 14-23 of a word, b: bits 4-13) */
static inline __attribute__((always_inline)) void v3o_abc(__m256i d, __m256* pa, __m256* pb, __m256* pc)
{
    const __m256 k = _mm256_set1_ps(-0.70703125f);      /* K - L: 0x46352E7C - 0x46353150 */
    const __m256 a = _mm256_fmadd_ps(_mm256_cvtepi32_ps(_mm256_and_si256(d, _mm256_set1_epi32(0xFFC000))),
                                     _mm256_castsi256_ps(_mm256_set1_epi32(0x46352E7C - (37 << 23))), k);
    const __m256 b = _mm256_fmadd_ps(_mm256_cvtepi32_ps(_mm256_and_si256(d, _mm256_set1_epi32(0x3FF0))),
                                     _mm256_castsi256_ps(_mm256_set1_epi32(0x46352E7C - (27 << 23))), k);
    const __m256 u = _mm256_sub_ps(_mm256_set1_ps(1.0f), _mm256_add_ps(_mm256_mul_ps(a, a), _mm256_mul_ps(b, b)));
    const __m256i ui = _mm256_castps_si256(u);
    /* the row: the exponent's last bit and the mantissa's first five (bits 23..18) */
    const __m256i i = _mm256_srli_epi32(ui, 18), b3 = _mm256_slli_epi32(ui, 10), b4 = _mm256_slli_epi32(ui, 9), b5 = _mm256_slli_epi32(ui, 8);
    const __m256i r01 = edge_lut_pick(edge_lut_row(v3o_lut, i), edge_lut_row(v3o_lut + 8, i), b3);
    const __m256i r23 = edge_lut_pick(edge_lut_row(v3o_lut + 16, i), edge_lut_row(v3o_lut + 24, i), b3);
    const __m256i r45 = edge_lut_pick(edge_lut_row(v3o_lut + 32, i), edge_lut_row(v3o_lut + 40, i), b3);
    const __m256i r67 = edge_lut_pick(edge_lut_row(v3o_lut + 48, i), edge_lut_row(v3o_lut + 56, i), b3);
    const __m256i e = edge_lut_pick(edge_lut_pick(r01, r23, b4), edge_lut_pick(r45, r67, b4), b5);
    const __m256 step = _mm256_cvtepi32_ps(_mm256_and_si256(e, _mm256_set1_epi32(0x3FF))), base = _mm256_cvtepi32_ps(_mm256_srli_epi32(e, 16));
    const __m256 x = _mm256_castsi256_ps(_mm256_or_si256(_mm256_and_si256(ui, _mm256_set1_epi32(0x7FFFFF)), _mm256_set1_epi32(0x41800000)));
    const __m256i f = _mm256_castps_si256(_mm256_fnmadd_ps(step, x, base));
    /* f is the estimate x 2^((e + 1) / 2 - 50) */
    const __m256i ex = _mm256_and_si256(_mm256_srli_epi32(_mm256_add_epi32(ui, _mm256_set1_epi32((1 - 100) * (1 << 23))), 1), _mm256_set1_epi32(0x7F800000));
    *pa = a;
    *pb = b;
    *pc = _mm256_mul_ps(u, _mm256_castsi256_ps(_mm256_sub_epi32(f, ex)));
}

/* Vertexes `v`.. of `n`, four a time, until a batch has a selector above 11: the count done. Records `step` bytes apart from
 * `in`, a vertex's 48 bits at `at`; its vectors to o1 + 16 v and o2 + 16 v, and (o0) its first 12 bytes and 1.0 to o0. */
static inline __attribute__((always_inline)) uint32_t v3o_run(const uint8_t* in, const uint32_t step, const uint32_t at, uint8_t* o0,
                                                              uint8_t* o1, uint8_t* o2, uint32_t v, uint32_t n, const v3o_tab* t)
{
    const uint32_t from = v;
    const __m256i words = _mm256_setr_epi8(4, 3, 2, -1, 7, 6, 5, -1, 12, 11, 10, -1, 15, 14, 13, -1,
                                           4, 3, 2, -1, 7, 6, 5, -1, 12, 11, 10, -1, 15, 14, 13, -1);
    const __m128i one = _mm_setr_epi32(0, 0, 0, 0x803F);
    const uint8_t* const tab = (const uint8_t*)t->s;
    for (; v + 4u <= n; v += 4u) {
        const uint8_t* const r = in + step * v;
        const uint8_t* const q = r + at - 2;
        const __m128i lo = _mm_castpd_si128(_mm_loadh_pd(_mm_load_sd((const double*)q), (const double*)(q + step)));
        const __m128i hi = _mm_castpd_si128(_mm_loadh_pd(_mm_load_sd((const double*)(q + 2 * step)), (const double*)(q + 3 * step)));
        /* vectors 0.1 0.2 1.1 1.2 | 2.1 2.2 3.1 3.2: a, b and the selector in a word's low 24 bits */
        const __m256i d = _mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(lo), hi, 1), words);
        const __m256i s = _mm256_and_si256(_mm256_slli_epi32(d, 6), _mm256_set1_epi32(15 << 6));
        if (__builtin_expect(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(s, _mm256_set1_epi32(11 << 6)))), 0)) break;
        __attribute__((aligned(32))) uint32_t w[8];
        _mm256_store_si256((__m256i*)w, s);
        __asm__("" : "+m"(w));
        __m256 a, b, c;
        v3o_abc(d, &a, &b, &c);
        const __m256 l = _mm256_unpacklo_ps(c, a), h = _mm256_unpackhi_ps(c, a);
        __m256i x01 = _mm256_castps_si256(_mm256_shuffle_ps(l, b, _MM_SHUFFLE(0, 0, 1, 0)));   /* 0.1 and 2.1 */
        __m256i x02 = _mm256_castps_si256(_mm256_shuffle_ps(l, b, _MM_SHUFFLE(1, 1, 3, 2)));   /* 0.2 and 2.2 */
        __m256i x11 = _mm256_castps_si256(_mm256_shuffle_ps(h, b, _MM_SHUFFLE(2, 2, 1, 0)));   /* 1.1 and 3.1 */
        __m256i x12 = _mm256_castps_si256(_mm256_shuffle_ps(h, b, _MM_SHUFFLE(3, 3, 3, 2)));   /* 1.2 and 3.2 */
        V3O_REG(x01); V3O_REG(x02); V3O_REG(x11); V3O_REG(x12);
#define V3O_PUT(to, k, x, sel) do { const v3o_sh* const p = (const v3o_sh*)(tab + (sel)) + ((k) & 1); \
        _mm_storeu_si128((__m128i*)((to) + 16u * (v + (k))), _mm_or_si128(_mm_shuffle_epi8(x, p->m), p->o)); } while (0)
#define V3O_POS(k) _mm_storeu_si128((__m128i*)(o0 + 16u * (v + (k))), _mm_blend_epi32(_mm_loadu_si128((const __m128i*)(r + (k) * step)), one, 8))
        if (o0) { V3O_POS(0u); V3O_POS(1u); V3O_POS(2u); V3O_POS(3u); }
        V3O_PUT(o1, 0u, _mm256_castsi256_si128(x01), w[0]);
        V3O_PUT(o1, 1u, _mm256_castsi256_si128(x11), w[2]);
        V3O_PUT(o1, 2u, _mm256_extracti128_si256(x01, 1), w[4]);
        V3O_PUT(o1, 3u, _mm256_extracti128_si256(x11, 1), w[6]);
        V3O_PUT(o2, 0u, _mm256_castsi256_si128(x02), w[1]);
        V3O_PUT(o2, 1u, _mm256_castsi256_si128(x12), w[3]);
        V3O_PUT(o2, 2u, _mm256_extracti128_si256(x02, 1), w[5]);
        V3O_PUT(o2, 3u, _mm256_extracti128_si256(x12, 1), w[7]);
#undef V3O_PUT
#undef V3O_POS
    }
    return v - from;
}
/* 0x752710: 18 bytes a vertex (12 of position, then the 48 bits); 0x74EF90: 12 (6 of position, done elsewhere) */
static __attribute__((noinline)) uint32_t v3o_752(const uint8_t* in, uint8_t* o0, uint8_t* o1, uint8_t* o2, uint32_t v, uint32_t n, const v3o_tab* t)
{
    return v3o_run(in, 18u, 12u, o0, o1, o2, v, n, t);
}
static __attribute__((noinline)) uint32_t v3o_74e(const uint8_t* in, uint8_t* o0, uint8_t* o1, uint8_t* o2, uint32_t v, uint32_t n, const v3o_tab* t)
{
    (void)o0;
    return v3o_run(in, 12u, 6u, NULL, o1, o2, v, n, t);
}
typedef uint32_t (*v3o_fn)(const uint8_t*, uint8_t*, uint8_t*, uint8_t*, uint32_t, uint32_t, const v3o_tab*);

/* a call of `n` vertexes, records of `step` bytes at `in`, outputs at the local-store addresses o[0..k-1]: the mode it runs in */
static inline __attribute__((always_inline)) int v3o_start(const v3o_tab* t, uint32_t in, uint32_t step, const uint32_t* o, uint32_t k, uint32_t n)
{
    const int mode = esw_mode(ESW_PL752_ONCE);
    if (!mode) return 0;
    int why = 0;
    if (n < 4u) { if (g_edge_sw99[8 + ESW_PL752_ONCE]) esw_left(ESW_PL752_ONCE, 0); return 0; }
    if (!t->ok[0]) why = 1;
    const uint32_t ni = step * n, no = 16u * n;
    if (in > SPU_LS_SIZE || in + ni > SPU_LS_SIZE) why = 2;
    for (uint32_t i = 0; i < k; i++) {
        if ((o[i] & 15u) || o[i] > SPU_LS_SIZE || o[i] + no > SPU_LS_SIZE || (o[i] < in + ni && in < o[i] + no)) why = 2;
        for (uint32_t j = 0; j < i; j++) if (o[i] < o[j] + no && o[j] < o[i] + no) why = 2;
    }
    if (__builtin_expect(why, 0)) { esw_left(ESW_PL752_ONCE, why); return 0; }
    if (mode == 1) esw_done(ESW_PL752_ONCE);
    return mode;
}

/* check mode, after edge3's loop: the same vertexes beside, compared */
ESW_FN void v3o_compare(v3o_fn fn, const uint8_t* ls, uint32_t in, const uint32_t* o, uint32_t k, uint32_t n, const v3o_tab* t)
{
    uint8_t* const b = (uint8_t*)malloc(48u * n);
    if (!b) return;
    uint32_t bad = ~0u, what = 0;
    for (uint32_t v = 0; v + 4u <= n;) {
        const uint32_t d = fn(ls + in, b, b + 16u * n, b + 32u * n, v, n, t);
        for (uint32_t i = 0; i < k && d; i++)
            for (uint32_t x = v; x < v + d && bad == ~0u; x++)
                if (memcmp(b + 16u * (n * (i + 3u - k) + x), ls + o[i] + 16u * x, 16)) { bad = x; what = i + 3u - k; }
        v += d;
        if (v + 4u <= n) v += 4u;      /* a batch with a selector above 11: edge3's */
    }
    esw_checked(ESW_PL752_ONCE, bad == ~0u, "vertex, stream", bad, what);
    free(b);
}
#endif
