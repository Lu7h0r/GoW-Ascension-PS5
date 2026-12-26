/* v00.99: 0xD640's cull (edge_otavix/fn_0000D640.h), its two halves made faster; the same bits. Switches: edge_sw99.h.
 *
 * GOWA_D640_PACK: the kept triangles put together. The native took the lifted loop's data path as it was: every group of
 * four triangles went through the loop's shuffles one after another, three 16-byte stores a pass and a load of the quadword
 * just stored, so a pass waited for the one before (9-11 ns a group on the PC). Here a group's 24 bytes of indices are put
 * together by three byte shuffles from a table by the group's mask (bit 3 = the first triangle, 1 = out) and stored at the
 * end of the list so far; the only thing a group waits for is that end's address (~1 ns). What the lifted loop leaves
 * behind stays the same byte for byte: it stores 48 bytes a pass at the end of the list rounded down to 16, and that
 * address never goes back, so all that is left of a pass is the kept triangles and what the last pass stored after them.
 * So this does all groups but the last two or three, puts the loop's registers to what they are at that pass (d640f_pack) and
 * the loop does the rest: its last passes are the ones whose stores the limits in r65 may turn to the stack.
 *
 *   pass p of the loop (p = 0 .. ng + 1): reads group p + 1, puts group p - 2 together (passes 0 and 1: mask 15, nothing)
 *   after m groups (passes 0 .. m + 1):  r10/r12 = group m, r64/r30 = group m + 1, r54/r32 = the quadwords of group m + 2,
 *     r33 = where group m - 1 went, r9 = its bytes, r41 = (the end) & 15, r8 = r41 * 16, r3 = -r41, r46 = triangles kept,
 *     r47 = 24 (m + 2), r34 = passes left, r5 = group m's mask, r48 = the group's shuffle (turned by r68 every pass)
 *
 * In place this is safe: group k is read at 24 k, and nothing before it was stored past that. It takes the loop's state only
 * as 0xD8C8 sets it up (every register the passes use, the tables' 768 bytes and the limits are compared); anything else is
 * the old loop's, from pass 0.
 *
 * GOWA_D640_CULL: the decision with fewer steps a triangle: the 24 indices of eight triangles turned to addresses in three
 * registers instead of one by one, and only the words that are used turned to host order. The arithmetic is the same. */
#ifndef GOWA_D640_FAST_H
#define GOWA_D640_FAST_H
#include <immintrin.h>
#include "edge_sw99.h"

/* [mask]: bytes 0-15 of the kept triangles out of the group's bytes 0-15 (a) and 8-23 (b), bytes 16-23 (c, out of 8-23);
 * the rest 0, as the lifted tables have it. n: the bytes kept */
typedef struct d640f_ent { uint8_t a[16], b[16], c[16]; uint32_t n, pad[3]; } d640f_ent;
#define D6F_N 0x80
static const d640f_ent d640f_k[16] __attribute__((aligned(64))) = {
#define D6F_8N D6F_N, D6F_N, D6F_N, D6F_N, D6F_N, D6F_N, D6F_N, D6F_N
#define D6F_6N D6F_N, D6F_N, D6F_N, D6F_N, D6F_N, D6F_N
#define D6F_4N D6F_N, D6F_N, D6F_N, D6F_N
    { { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, { D6F_8N, D6F_8N }, { 8, 9, 10, 11, 12, 13, 14, 15, D6F_8N }, 24, { 0 } },
    { { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, { D6F_8N, D6F_8N }, { 8, 9, D6F_6N, D6F_8N }, 18, { 0 } },
    { { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, D6F_4N }, { D6F_8N, D6F_4N, 10, 11, 12, 13 }, { 14, 15, D6F_6N, D6F_8N }, 18, { 0 } },
    { { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, D6F_4N }, { D6F_8N, D6F_8N }, { D6F_8N, D6F_8N }, 12, { 0 } },
    { { 0, 1, 2, 3, 4, 5, 12, 13, 14, 15, D6F_6N }, { D6F_8N, D6F_N, D6F_N, 8, 9, 10, 11, 12, 13 }, { 14, 15, D6F_6N, D6F_8N }, 18, { 0 } },
    { { 0, 1, 2, 3, 4, 5, 12, 13, 14, 15, D6F_6N }, { D6F_8N, D6F_N, D6F_N, 8, 9, D6F_4N }, { D6F_8N, D6F_8N }, 12, { 0 } },
    { { 0, 1, 2, 3, 4, 5, D6F_6N, D6F_4N }, { D6F_6N, 10, 11, 12, 13, 14, 15, D6F_4N }, { D6F_8N, D6F_8N }, 12, { 0 } },
    { { 0, 1, 2, 3, 4, 5, D6F_6N, D6F_4N }, { D6F_8N, D6F_8N }, { D6F_8N, D6F_8N }, 6, { 0 } },
    { { 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, D6F_6N }, { D6F_8N, D6F_N, D6F_N, 8, 9, 10, 11, 12, 13 }, { 14, 15, D6F_6N, D6F_8N }, 18, { 0 } },
    { { 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, D6F_6N }, { D6F_8N, D6F_N, D6F_N, 8, 9, D6F_4N }, { D6F_8N, D6F_8N }, 12, { 0 } },
    { { 6, 7, 8, 9, 10, 11, D6F_6N, D6F_4N }, { D6F_6N, 10, 11, 12, 13, 14, 15, D6F_4N }, { D6F_8N, D6F_8N }, 12, { 0 } },
    { { 6, 7, 8, 9, 10, 11, D6F_6N, D6F_4N }, { D6F_8N, D6F_8N }, { D6F_8N, D6F_8N }, 6, { 0 } },
    { { 12, 13, 14, 15, D6F_8N, D6F_4N }, { D6F_4N, 8, 9, 10, 11, 12, 13, 14, 15, D6F_4N }, { D6F_8N, D6F_8N }, 12, { 0 } },
    { { 12, 13, 14, 15, D6F_8N, D6F_4N }, { D6F_4N, 8, 9, D6F_6N, D6F_4N }, { D6F_8N, D6F_8N }, 6, { 0 } },
    { { D6F_8N, D6F_8N }, { 10, 11, 12, 13, 14, 15, D6F_6N, D6F_4N }, { D6F_8N, D6F_8N }, 6, { 0 } },
    { { D6F_8N, D6F_8N }, { D6F_8N, D6F_8N }, { D6F_8N, D6F_8N }, 0, { 0 } },
#undef D6F_8N
#undef D6F_6N
#undef D6F_4N
};
#undef D6F_N

/* the loop's own tables, as the module has them at 0xFF90 (r62: bytes 0-15 of the kept triangles by mask), 0x10090 (r60:
 * bytes 16-23) and 0x10190 (r61: the new bytes moved up by the end's place in its quadword): what is above stands for
 * these, so the local store must hold these */
static const uint8_t d640f_tab[768] __attribute__((aligned(64))) = {
#define D6T(x) (uint8_t)(0x ## x)
#define D6R(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p) \
    D6T(a), D6T(b), D6T(c), D6T(d), D6T(e), D6T(f), D6T(g), D6T(h), D6T(i), D6T(j), D6T(k), D6T(l), D6T(m), D6T(n), D6T(o), D6T(p)
    D6R(00, 01, 02, 03, 04, 05, 06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f), D6R(00, 01, 02, 03, 04, 05, 06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f),
    D6R(00, 01, 02, 03, 04, 05, 06, 07, 08, 09, 0a, 0b, 12, 13, 14, 15), D6R(00, 01, 02, 03, 04, 05, 06, 07, 08, 09, 0a, 0b, 80, 80, 80, 80),
    D6R(00, 01, 02, 03, 04, 05, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15), D6R(00, 01, 02, 03, 04, 05, 0c, 0d, 0e, 0f, 10, 11, 80, 80, 80, 80),
    D6R(00, 01, 02, 03, 04, 05, 12, 13, 14, 15, 16, 17, 80, 80, 80, 80), D6R(00, 01, 02, 03, 04, 05, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15), D6R(06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 80, 80, 80, 80),
    D6R(06, 07, 08, 09, 0a, 0b, 12, 13, 14, 15, 16, 17, 80, 80, 80, 80), D6R(06, 07, 08, 09, 0a, 0b, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15, 16, 17, 80, 80, 80, 80), D6R(0c, 0d, 0e, 0f, 10, 11, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(12, 13, 14, 15, 16, 17, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80), D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(10, 11, 12, 13, 14, 15, 16, 17, 80, 80, 80, 80, 80, 80, 80, 80), D6R(10, 11, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(16, 17, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80), D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(16, 17, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80), D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80), D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(16, 17, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80), D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80), D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80), D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80), D6R(80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80),
    D6R(10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 1a, 1b, 1c, 1d, 1e, 1f), D6R(0f, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 1a, 1b, 1c, 1d, 1e),
    D6R(0e, 0f, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 1a, 1b, 1c, 1d), D6R(0d, 0e, 0f, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 1a, 1b, 1c),
    D6R(0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 1a, 1b), D6R(0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 1a),
    D6R(0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19), D6R(09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15, 16, 17, 18),
    D6R(08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15, 16, 17), D6R(07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15, 16),
    D6R(06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14, 15), D6R(05, 06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13, 14),
    D6R(04, 05, 06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12, 13), D6R(03, 04, 05, 06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11, 12),
    D6R(02, 03, 04, 05, 06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10, 11), D6R(01, 02, 03, 04, 05, 06, 07, 08, 09, 0a, 0b, 0c, 0d, 0e, 0f, 10),
#undef D6R
#undef D6T
};

#define D640F_MIN 4u        /* groups: the fewest that leave one to do here (at 4: 89 ns against 119, all of the native, PC) */

static inline __attribute__((always_inline)) __m128i d640f_x(const u128* r) { return _mm_loadu_si128((const __m128i*)r); }
static inline __attribute__((always_inline)) u128 d640f_4(uint32_t v)
{
    u128 r;
    _mm_storeu_si128((__m128i*)&r, _mm_set1_epi32((int)v));
    return r;
}

/* 0: the state is the one 0xD8C8 leaves, else the reason (edge_sw99.h's why[]); m: the groups to do here */
static inline __attribute__((always_inline)) int d640f_why(const spu_context* ctx, const uint8_t* ls, uint32_t ib, uint32_t ng, uint32_t* m)
{
    const u128* const g = ctx->gpr;
    /* the registers the passes start from, and their constants */
    const __m128i seq = _mm_setr_epi32(0x00010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F);
    __m128i z = _mm_or_si128(_mm_or_si128(d640f_x(&g[3]), d640f_x(&g[5])), _mm_or_si128(d640f_x(&g[8]), d640f_x(&g[9])));
    z = _mm_or_si128(z, _mm_or_si128(d640f_x(&g[41]), d640f_x(&g[47])));
    z = _mm_or_si128(z, _mm_xor_si128(d640f_x(&g[31]), _mm_setr_epi32(15, 15, 0, 0)));
    z = _mm_or_si128(z, _mm_xor_si128(d640f_x(&g[34]), _mm_set1_epi32((int)(ng + 2u))));
    z = _mm_or_si128(z, _mm_xor_si128(d640f_x(&g[35]), _mm_set1_epi32(0x00010203)));
    z = _mm_or_si128(z, _mm_xor_si128(d640f_x(&g[48]), seq));
    z = _mm_or_si128(z, _mm_xor_si128(d640f_x(&g[69]), seq));
    z = _mm_or_si128(z, _mm_xor_si128(d640f_x(&g[68]), _mm_setr_epi32(0x08080808, 0x08080808, 0x18181818, 0x18181818)));
    z = _mm_or_si128(z, _mm_xor_si128(d640f_x(&g[71]), _mm_set1_epi32(-1)));
    if (!_mm_testz_si128(z, z)) return 1;
    /* the kept triangles go where the list is, and its second pointer is its first + 16 (ib: r58, a local-store address) */
    z = _mm_xor_si128(d640f_x(&g[33]), _mm_set1_epi32((int)ib));
    if (!_mm_testz_si128(z, z) || g[58]._u32[0] != ib || g[59]._u32[0] != ib + 16u) return 2;
    /* group 0 is in registers already: it must be what the list has */
    const u128 l0 = spu_ls_read128(ctx, ib), l1 = spu_ls_read128(ctx, ib + 16u);
    z = _mm_or_si128(_mm_xor_si128(d640f_x(&g[54]), d640f_x(&l0)), _mm_xor_si128(d640f_x(&g[32]), d640f_x(&l1)));
    if (!_mm_testz_si128(z, z)) return 2;
    /* the tables: where they are, what they hold, and that the list does not run into them */
    const uint32_t t = g[62]._u32[0];
    if ((t & 15u) || t > SPU_LS_SIZE - 768u || g[60]._u32[0] != t + 256u || g[61]._u32[0] != t + 512u) return 3;
    __m256i y = _mm256_setzero_si256();
    for (uint32_t i = 0; i < 768u; i += 32u)
        y = _mm256_or_si256(y, _mm256_xor_si256(_mm256_loadu_si256((const __m256i*)(ls + t + i)), _mm256_load_si256((const __m256i*)(d640f_tab + i))));
    if (!_mm256_testz_si256(y, y)) return 3;
    if (ib < t + 768u && t < ib + 24u * ng + 48u) return 4;
    /* no store of a pass done here, or of the one after them, may be one the limits turn away: those passes store at
     * ib + 24 m at most. Two passes left, or three when the last group is short and the limits come early. */
    const int32_t e1 = (int32_t)g[65]._u32[0], e2 = (int32_t)g[65]._u32[1], l = e1 < e2 ? e1 : e2;
    *m = ng - 2u;
    if ((int32_t)(ib + 24u * *m) > l && (int32_t)(ib + 24u * --*m) > l) return 5;
    return 0;
}

/* groups 0 .. m - 1 of the list, and the registers as they are before pass m + 2 of the loop; that pass, or 0: nothing
 * done, all of it is the loop's */
static __attribute__((noinline)) uint32_t d640f_pack(spu_context* ctx, uint8_t* ls, uint32_t ib, uint32_t ng, const uint8_t* mask)
{
    u128* const g = ctx->gpr;
    uint32_t m = 0;
    if (ng < D640F_MIN) {
        if (g_edge_sw99[8 + ESW_D640_PACK]) esw_left(ESW_D640_PACK, 0);
        return 0;
    }
    const int why = d640f_why(ctx, ls, ib, ng, &m);
    if (__builtin_expect(why != 0, 0)) {
        esw_left(ESW_D640_PACK, why);
        return 0;
    }
    const uint8_t* s = ls + ib;
    uint8_t* d = ls + ib;
    uint32_t n = 0;
    for (uint32_t i = 0; i < m; i++, s += 24) {
        const d640f_ent* const e = &d640f_k[mask[i] & 15u];
        const __m128i a = _mm_loadu_si128((const __m128i*)s), b = _mm_loadu_si128((const __m128i*)(s + 8));
        const __m128i lo = _mm_or_si128(_mm_shuffle_epi8(a, _mm_load_si128((const __m128i*)e->a)), _mm_shuffle_epi8(b, _mm_load_si128((const __m128i*)e->b)));
        const __m128i hi = _mm_shuffle_epi8(b, _mm_load_si128((const __m128i*)e->c));
        _mm_storeu_si128((__m128i*)d, lo);
        _mm_storel_epi64((__m128i*)(d + 16), hi);
        n = e->n;
        d += n;
    }
    /* the registers */
    const uint32_t p = m + 2u, end = (uint32_t)(d - ls), at = end & 15u;
    const u128 even = g[48], odd = spu_xor(g[48], g[68]);
    u128 q[4];
    for (uint32_t k = 0; k < 2; k++) {
        const u128 x = spu_ls_read128(ctx, ib + 24u * (m + k)), y = spu_ls_read128(ctx, ib + 24u * (m + k) + 16u);
        const u128 c = (m + k) & 1u ? odd : even;
        q[2 * k] = spu_shufb(x, y, c);
        q[2 * k + 1] = spu_shufb(y, y, c);
    }
    const u128 zero = d640f_4(0);
    u128 r5 = zero;
    r5._u32[0] = mask[m];
    g[10] = q[0]; g[12] = q[1]; g[64] = q[2]; g[30] = q[3];
    g[54] = spu_ls_read128(ctx, ib + 24u * p);
    g[32] = spu_ls_read128(ctx, ib + 24u * p + 16u);
    g[3] = d640f_4(0u - at); g[5] = r5; g[8] = d640f_4(at << 4); g[9] = d640f_4(n); g[31] = zero;
    g[33] = d640f_4(end - n); g[34] = d640f_4(ng + 2u - p); g[41] = d640f_4(at);
    g[46] = spu_a(g[46], d640f_4((end - ib) / 6u));
    g[47] = d640f_4(24u * p);
    if (p & 1u) g[48] = odd;
    esw_done(ESW_D640_PACK);
    return p;
}

/* ---- check mode ---- */
typedef struct d640f_chk {
    int on;                     /* 1: the fast path's result is being made, 2: the old one's */
    uint32_t lo, n, at;         /* the list with all a pass can store (lo, n bytes) and the stack's two quadwords (at) */
    uint8_t* mem;               /* twice n + 64: before, the fast path's */
    u128 g0[128], g1[128];
} d640f_chk;

static __attribute__((noinline, cold)) void d640f_save(const spu_context* ctx, const d640f_chk* c, uint8_t* to)
{
    memcpy(to, ctx->ls + c->lo, c->n);
    memcpy(to + c->n, ctx->ls + c->at, 48);
}

/* the start: the state kept in mode 2. Gives the pass the loop starts at. */
static inline __attribute__((always_inline)) uint32_t d640f_begin(spu_context* ctx, uint8_t* ls, uint32_t ib, uint32_t ng, const uint8_t* mask, d640f_chk** cp)
{
    const int mode = esw_mode(ESW_D640_PACK);
    *cp = NULL;
    if (__builtin_expect(mode == 1, 1)) return d640f_pack(ctx, ls, ib, ng, mask);
    if (mode == 0) return 0;
    d640f_chk* const c = (d640f_chk*)malloc(sizeof *c);
    if (!c) return 0;
    c->lo = ib;
    c->n = 24u * ng + 160u;
    c->at = (ctx->gpr[67]._u32[0] + 0x10u) & SPU_LS_MASK & ~15u;
    if (c->at > SPU_LS_SIZE - 48u) c->at = SPU_LS_SIZE - 48u;
    c->mem = (uint8_t*)malloc(2u * (c->n + 64u));
    if (!c->mem) { free(c); return 0; }
    memcpy(c->g0, ctx->gpr, sizeof c->g0);
    d640f_save(ctx, c, c->mem);
    const uint32_t p = d640f_pack(ctx, ls, ib, ng, mask);
    if (!p) { free(c->mem); free(c); return 0; }
    c->on = 1;
    *cp = c;
    return p;
}

/* after the loop: 1 = once more, from pass 0 on the state as it was; then the two are compared and the loop's stays */
static __attribute__((noinline, cold)) int d640f_compare(spu_context* ctx, d640f_chk** cp, uint32_t ng)
{
    d640f_chk* const c = *cp;
    uint8_t* const m1 = c->mem + c->n + 64u;
    if (c->on == 1) {
        memcpy(c->g1, ctx->gpr, sizeof c->g1);
        d640f_save(ctx, c, m1);
        memcpy(ctx->gpr, c->g0, sizeof c->g0);
        memcpy(ctx->ls + c->at, c->mem + c->n, 48);
        memcpy(ctx->ls + c->lo, c->mem, c->n);
        c->on = 2;
        return 1;
    }
    uint32_t r = 0, b = 0;
    while (r < 128u && !memcmp(&c->g1[r], &ctx->gpr[r], 16)) r++;
    while (b < c->n && m1[b] == ctx->ls[c->lo + b]) b++;
    const int same = r == 128u && b == c->n && !memcmp(m1 + c->n, ctx->ls + c->at, 48);
    esw_checked(ESW_D640_PACK, same, r < 128u ? "register, groups" : b < c->n ? "list byte, groups" : "stack, groups", r < 128u ? r : b, ng);
    free(c->mem);
    free(c);
    *cp = NULL;
    return 0;
}
static inline __attribute__((always_inline)) int d640f_again(spu_context* ctx, d640f_chk** cp, uint32_t ng, uint32_t* pass)
{
    if (__builtin_expect(*cp == NULL, 1)) return 0;
    *pass = 0;
    return d640f_compare(ctx, cp, ng);
}

/* ---- the decision ---- */
#if D640_L == 8
/* the value as it is, in a register or in memory, for the compiler: without them clang takes the stored addresses out of the
 * vector registers one by one, makes four byte shuffles and two blends of two shuffles and two byte swaps, and packs the
 * result to bytes before it takes its bits (all three seen; slower) */
#if defined(__GNUC__) || defined(__clang__)
#define D6F_REG(v) __asm__("" : "+x"(v))
#define D6F_MEM(m) __asm__("" : "+m"(m))
#else
#define D6F_REG(v) ((void)0)
#define D6F_MEM(m) ((void)0)
#endif

/* the addresses of eight indices */
static inline __attribute__((always_inline)) void d640f_at(uint32_t* at, const uint8_t* ix, __m256i base, __m256i in_ls)
{
    /* index << 8 in each word, then down to index << 4 */
    const __m256i up = _mm256_setr_epi8(-1, 1, 0, -1, -1, 3, 2, -1, -1, 5, 4, -1, -1, 7, 6, -1,
                                        -1, 9, 8, -1, -1, 11, 10, -1, -1, 13, 12, -1, -1, 15, 14, -1);
    const __m256i i = _mm256_srli_epi32(_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)ix)), up), 4);
    _mm256_store_si256((__m256i*)at, _mm256_and_si256(_mm256_add_epi32(i, base), in_ls));
}
/* two vertices, of triangles t and t + 4 */
static inline __attribute__((always_inline)) __m256 d640f_two(const uint8_t* ls, uint32_t a, uint32_t b)
{
    return _mm256_castsi256_ps(_mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)(ls + a))), _mm_loadu_si128((const __m128i*)(ls + b)), 1));
}
/* one corner of eight triangles out of its vertices (0 and 4, 1 and 5, 2 and 6, 3 and 7): x and y as numbers, the flags as in memory */
static inline __attribute__((always_inline)) void d640f_corner(__m256 A, __m256 B, __m256 C, __m256 D, __m256* x, __m256* y, __m256i* f)
{
    const __m256i be = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12,
                                        3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m256 u0 = _mm256_unpacklo_ps(A, B), u1 = _mm256_unpackhi_ps(A, B), u2 = _mm256_unpacklo_ps(C, D), u3 = _mm256_unpackhi_ps(C, D);
    __m256i xr = _mm256_castps_si256(_mm256_shuffle_ps(u0, u2, _MM_SHUFFLE(1, 0, 1, 0))), yr = _mm256_castps_si256(_mm256_shuffle_ps(u0, u2, _MM_SHUFFLE(3, 2, 3, 2)));
    D6F_REG(xr);
    D6F_REG(yr);
    *x = _mm256_castsi256_ps(_mm256_shuffle_epi8(xr, be));
    *y = _mm256_castsi256_ps(_mm256_shuffle_epi8(yr, be));
    *f = _mm256_castps_si256(_mm256_shuffle_ps(u1, u3, _MM_SHUFFLE(1, 0, 1, 0)));
}

/* d640_decide's AVX2 path. at[]: vertex v of triangle t of the eight is address 3 t + v; a triangle past nt has any address
 * in the local store, and its bits are set at the end as there. */
static __attribute__((noinline)) int d640f_decide(const uint8_t* ls, uint32_t ib, uint32_t pb, uint32_t nt, uint32_t ng, uint8_t* mask, float esc)
{
    const float lim_f = 1073741824.0f / esc;
    int32_t lim_b;
    memcpy(&lim_b, &lim_f, 4);
    const __m256i base = _mm256_set1_epi32((int)pb), in_ls = _mm256_set1_epi32((int)(SPU_LS_MASK & ~15u)), zi = _mm256_setzero_si256();
    const __m256i absm = _mm256_set1_epi32(0x7FFFFFFF), lim = _mm256_set1_epi32(lim_b - 1);
    const __m256 half = _mm256_set1_ps(0.5f), S = _mm256_set1_ps(esc);
    const uint8_t* ix = ls + ib;
    uint32_t at[24] __attribute__((aligned(32)));
    for (uint32_t g = 0; g < ng; g += 2, ix += 48) {
        d640f_at(at, ix, base, in_ls);
        d640f_at(at + 8, ix + 16, base, in_ls);
        d640f_at(at + 16, ix + 32, base, in_ls);
        D6F_MEM(at);
        __m256 xa, xb, xc, ya, yb, yc;
        __m256i f, A, O;
#define D6F_CORNER(v, x, y) d640f_corner(d640f_two(ls, at[v], at[(v) + 12]), d640f_two(ls, at[(v) + 3], at[(v) + 15]), \
                                         d640f_two(ls, at[(v) + 6], at[(v) + 18]), d640f_two(ls, at[(v) + 9], at[(v) + 21]), x, y, &f)
        D6F_CORNER(0, &xa, &ya);
        A = O = f;
        D6F_CORNER(1, &xb, &yb);
        A = _mm256_and_si256(A, f);
        O = _mm256_or_si256(O, f);
        D6F_CORNER(2, &xc, &yc);
        A = _mm256_and_si256(A, f);   /* the flags all three have, and any of them */
        O = _mm256_or_si256(O, f);
#undef D6F_CORNER
        /* a number too large for the grid's integers (or Inf, NaN) in a triangle of the list: the lifted loop does the call */
#define D6F_ABS(r) _mm256_and_si256(_mm256_castps_si256(r), absm)
        const __m256i big = _mm256_max_epu32(_mm256_max_epu32(_mm256_max_epu32(D6F_ABS(xa), D6F_ABS(xb)), _mm256_max_epu32(D6F_ABS(xc), D6F_ABS(ya))),
                                             _mm256_max_epu32(D6F_ABS(yb), D6F_ABS(yc)));
#undef D6F_ABS
        const uint32_t left = nt > 4u * g ? nt - 4u * g : 0u, in = left >= 8u ? 0xFFu : (1u << left) - 1u;
        if ((uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(big, lim))) & in) return 0;
        /* in the view: no bit but 0 and 1 in all three; tested (the sign bit): bit 1 in all three, bit 2 in none. The word's
         * last byte is the register's top one. */
        const __m256i view = _mm256_cmpeq_epi32(_mm256_and_si256(A, _mm256_set1_epi32((int)0xFC000000)), zi);
        const __m256i test = _mm256_andnot_si256(_mm256_slli_epi32(O, 5), _mm256_slli_epi32(A, 6));
#define D6F_GRID(r) _mm256_cvttps_epi32(_mm256_fmadd_ps((r), S, half))
        const __m256i ga = D6F_GRID(xa), gb = D6F_GRID(xb), gc = D6F_GRID(xc), ha = D6F_GRID(ya), hb = D6F_GRID(yb), hc = D6F_GRID(yc);
#undef D6F_GRID
        const __m256i flat = _mm256_or_si256(_mm256_and_si256(_mm256_cmpeq_epi32(ga, gb), _mm256_cmpeq_epi32(gb, gc)),
                                             _mm256_and_si256(_mm256_cmpeq_epi32(ha, hb), _mm256_cmpeq_epi32(hb, hc)));
        const __m256 ex1 = _mm256_sub_ps(xb, xa), ey1 = _mm256_sub_ps(yb, ya), ex2 = _mm256_sub_ps(xc, xa), ey2 = _mm256_sub_ps(yc, ya);
        const __m256 cr = _mm256_fmsub_ps(ex1, ey2, _mm256_mul_ps(ey1, ex2));
        const __m256i back = _mm256_castps_si256(_mm256_cmp_ps(cr, _mm256_setzero_ps(), _CMP_LT_OQ));
        __m256i keep = _mm256_andnot_si256(_mm256_and_si256(test, _mm256_or_si256(flat, back)), view);
        D6F_REG(keep);
        const uint32_t out = ~((uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(keep)) & in);
        mask[g] = d640_inv4[out & 15u];
        if (g + 1u < ng) mask[g + 1u] = d640_inv4[(out >> 4) & 15u];
    }
    return 1;
}
#else
#define d640f_decide d640_decide
#endif

static __attribute__((noinline, cold)) int d640f_decide_both(const uint8_t* ls, uint32_t ib, uint32_t pb, uint32_t nt, uint32_t ng, uint8_t* mask, float esc)
{
    uint8_t m1[2048 + 8];
    const int r1 = d640f_decide(ls, ib, pb, nt, ng, m1, esc), r0 = d640_decide(ls, ib, pb, nt, ng, mask, esc);
    esw_checked(ESW_D640_CULL, r1 == r0 && (!r0 || !memcmp(m1, mask, ng)), "groups, triangles", ng, nt);
    return r0;
}
static inline __attribute__((always_inline)) int d640f_cull(const uint8_t* ls, uint32_t ib, uint32_t pb, uint32_t nt, uint32_t ng, uint8_t* mask, float esc)
{
    const int mode = esw_mode(ESW_D640_CULL);
    if (__builtin_expect(mode == 1, 1)) {
        const int r = d640f_decide(ls, ib, pb, nt, ng, mask, esc);
        if (__builtin_expect(!r, 0)) { if (g_edge_sw99[8 + ESW_D640_CULL]) esw_left(ESW_D640_CULL, 0); }
        else esw_done(ESW_D640_CULL);
        return r;
    }
    return mode ? d640f_decide_both(ls, ib, pb, nt, ng, mask, esc) : d640_decide(ls, ib, pb, nt, ng, mask, esc);
}
#endif
