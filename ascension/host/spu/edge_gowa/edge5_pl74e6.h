/* edge5: plugin 0x74E6F0's loop (pic_0071BA70, function 0x204C0), every pass but the last (GOWA_PL74E6_NAT; hook
 * "pl74E6F0/4C0" before loc_000204C0, which goes back to the label: the lifted code does the last pass and the
 * exit).
 *
 * The plugin decodes 16-byte vertices two at a time (a pass a pair): a position from three bit fields of the first
 * 12 bytes (each field masked, biased, split into a signed integer part and a fraction by the format's bit counts:
 * csflt + cuflt, w from a constant), two "smallest three" unit vectors and a colour from the last 4 bytes (the
 * vectors as in plugins 0x752710 / 0x751B20: two 10-bit fields into the mantissa of 1.0, fma(11595.62, x,
 * -11596.33), the third component u * fi(u, frsqest(u)) with u = 1 - a^2 - b^2, a selector picking a pattern of
 * the table the prologue copied to the stack: signs and the byte order; the colour bytes cuflt'ed and scaled by
 * 1/255). It is software-pipelined two passes deep. At the head of pass m (m >= 1), for the pairs' input quadwords
 * I_j (pair j's 32 bytes as the loop loaded them):
 *   r34 / r33   I_{m+1} (loaded at the end of pass m-1 from r43)
 *   r7 / r18    the position fields of I_m (vertex 0 by r91 from (A, B), vertex 1 by r79 from (B, B)); r70 / r67 its
 *               colours
 *   r48 r47 r46 r45   I_m's vector fields (selector in word 0) of vector 1 vertex A / B, vector 2 A / B; r61 / r60
 *               the vectors' a, b (fma); r36 / r11 their squares
 *   r42 / r44, r56 / r53, r55 r54 r57 r58   I_{m-1}'s a, b; third components c; table entries
 * and pass m stores I_m's positions and colours and I_{m-1}'s vectors (a pass late), at r32 / r6 (= r32 - 32).
 *
 * Here, every pass from those registers' meaning, two passes at a time in AVX2 (one in each half of a ymm; the
 * operations in edge5_common.h give the helpers' bits): pass 0 from the registers the prologue left, pass 1's
 * vectors too, then from the input. The stores and loads go in the lifted order (a pass's eight stores, its two
 * loads, then the next pass's), so outputs that overlap the input (or each other, or wrap at the end of the local
 * store) come out the same. Then the registers above, as they are at the head of the last pass. The registers the
 * loop only writes are left: the last pass writes them. Declines (0: the lifted loop runs) for fewer than 3
 * passes, a store on the table, or constants that are not the prologue's (the float ops are exact only in the
 * range those give). tests/test_edge5.c checks it all against the lifted loop. Credit: the vector decode follows
 * otavix010's pl_00751B20.h and pl_00752710.h (gow-ascension-pc, MIT; edge_otavix/LICENSE); written for this plugin
 * from its lift. */
#ifndef GOWA_EDGE5_PL74E6_H
#define GOWA_EDGE5_PL74E6_H
#include "edge5_common.h"

#if EDGE5_OK
typedef struct {
    e5_fields f0, f1;              /* the position fields: vertex 0 (shufb(A, B, r91)), vertex 1 (shufb(B, B, r79)) */
    e5_pos pos;
    e5_shuf c63a, c63b, f66a, f66b, f65a, f65b, s90;
    __m256i r75, r73, r52n, r50, r51, r78, r77, r81;
    __m128i r41, r40, r39, r76;
    const uint8_t* ls;
    uint32_t tab;
} e5a_k;
typedef struct { __m256i x48, x47, x46, x45, ab1, ab2, q1, q2; } e5a_v;

E5_INL void e5a_vec(const e5a_k* K, __m256i va, __m256i vb, e5a_v* v)
{
    v->x48 = e5_selb(K->r51, _mm256_srlv_epi32(e5_shuf_ab(&K->f66a, va, vb), K->r52n), K->r50);
    v->x47 = e5_selb(K->r51, _mm256_srlv_epi32(e5_shuf_b(&K->f66b, vb), K->r52n), K->r50);
    v->x46 = e5_selb(K->r51, _mm256_srlv_epi32(e5_shuf_ab(&K->f65a, va, vb), K->r52n), K->r50);
    v->x45 = e5_selb(K->r51, _mm256_srlv_epi32(e5_shuf_b(&K->f65b, vb), K->r52n), K->r50);
    v->ab1 = e5_fma(K->r78, e5_shuf_ab(&K->s90, v->x48, v->x47), K->r77);
    v->ab2 = e5_fma(K->r78, e5_shuf_ab(&K->s90, v->x46, v->x45), K->r77);
    /* squares, their sums, 1 - the sum, u * fi: never -0 (nothing negative but 1 - sum, which is +0 at worst), and
     * |a|, |b| stay above 2^-40 (the fma's exact result), so nothing flushes */
    v->q1 = e5_fm_nz(v->ab1, v->ab1);
    v->q2 = e5_fm_nz(v->ab2, v->ab2);
}
/* the third component from the squares: u = 1 - (q + q's next word), u * fi(u, frsqest(u)) */
E5_INL __m256i e5a_c(const e5a_k* K, __m256i q)
{
    const __m256i u = e5_fs_nz(K->r81, e5_fa_nz(q, _mm256_srli_si256(q, 4)));
    return e5_fm_nz(u, e5_fi(u, e5_frsqest(u)));
}
E5_INL __m128i e5a_T(const e5a_k* K, __m128i x) { return e5_ld(K->ls, K->tab + (uint32_t)_mm_cvtsi128_si32(x)); }
/* a vector out: shufb(selb(c, T, r41), ab, selb(r40, T, r39) [+ r76 for vertex B]) */
E5_INL __m128i e5a_out(const e5a_k* K, __m128i c, __m128i ab, __m128i T, int vb)
{
    __m128i ctl = e5_selb1(K->r40, T, K->r39);
    if (vb) ctl = _mm_add_epi32(ctl, K->r76);
    return e5_shufb1(e5_selb1(c, T, K->r41), ab, ctl);
}
/* the same, prepared for a table entry: the shuffle of its control, and its sign bits (T & r41) */
typedef struct { __m128i ia, ib, k, sg; } e5a_o;
E5_INL e5a_o e5a_prep(const e5a_k* K, __m128i T, int vb)
{
    __m128i ctl = e5_selb1(K->r40, T, K->r39);
    if (vb) ctl = _mm_add_epi32(ctl, K->r76);
    const e5_shuf1 s = e5_shuf_make1(ctl);
    e5a_o o = { s.ia, s.ib, s.k, _mm_and_si128(T, K->r41) };
    return o;
}
/* cm = c & ~r41 */
E5_INL __m128i e5a_outp(const e5a_o* o, __m128i cm, __m128i ab)
{
    return _mm_or_si128(_mm_or_si128(_mm_shuffle_epi8(_mm_or_si128(cm, o->sg), o->ia), _mm_shuffle_epi8(ab, o->ib)), o->k);
}
/* Entries 0-11 prepared and kept per SPU context while the table's 192 bytes and r39 / r40 / r41 / r76 stay the same
 * (the prologue copies the plugin's twelve patterns there on every call); 12-15 (the caller's frame past them) are
 * prepared in the call that uses them, as edge3_pl752.h does for plugin 0x752710. */
typedef struct {
    spu_context* volatile ctx;
    int valid;
    uint8_t key[192 + 64];
    e5a_o o[24];
} e5a_cache;
static __attribute__((aligned(64))) e5a_cache s_e5a_cache[64];
static e5a_cache* e5a_cache_of(spu_context* ctx)
{
    for (int i = 0; i < 64; i++) {
        spu_context* c = __atomic_load_n(&s_e5a_cache[i].ctx, __ATOMIC_ACQUIRE);
        if (c == ctx) return &s_e5a_cache[i];
        if (!c) {
            spu_context* z = NULL;
            if (__atomic_compare_exchange_n(&s_e5a_cache[i].ctx, &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == ctx)
                return &s_e5a_cache[i];
        }
    }
    return NULL;
}
typedef struct { const e5a_o* lo; e5a_o hi[8]; unsigned made; } e5a_sel;
E5_INL const e5a_o* e5a_get(const e5a_k* K, e5a_sel* S, __m128i x, int vb)
{
    const uint32_t s = ((uint32_t)_mm_cvtsi128_si32(x) >> 4) & 15u;   /* word 0 is a multiple of 16 below 256 (r50, r51) */
    if (__builtin_expect(s < 12u, 1)) return &S->lo[2u * s + (uint32_t)vb];
    const uint32_t h = s - 12u;
    if (!(S->made >> h & 1u)) {
        const __m128i T = e5_ld(K->ls, K->tab + 16u * s);
        S->hi[2u * h] = e5a_prep(K, T, 0);
        S->hi[2u * h + 1u] = e5a_prep(K, T, 1);
        S->made |= 1u << h;
    }
    return &S->hi[2u * h + (uint32_t)vb];
}
typedef struct { uint32_t p0, p1, c0, c1, v1a, v1b, v2a, v2b; } e5a_s;
/* one pass's stores in the lifted order: positions, the four vectors (at ov), the colours */
E5_INL void e5a_store(uint8_t* ls, const e5a_s* s, uint32_t o, uint32_t ov, __m128i p0, __m128i p1, __m128i v1a, __m128i v1b,
                      __m128i v2a, __m128i v2b, __m128i c0, __m128i c1)
{
    e5_st(ls, s->p0 + o, p0);
    e5_st(ls, s->p1 + o, p1);
    e5_st(ls, s->v1a + ov, v1a);
    e5_st(ls, s->v1b + ov, v1b);
    e5_st(ls, s->v2a + ov, v2a);
    e5_st(ls, s->v2b + ov, v2b);
    e5_st(ls, s->c0 + o, c0);
    e5_st(ls, s->c1 + o, c1);
}

static int edge5_pl74e6_body(spu_context* ctx)
{
    if (!edge5_74e6_on()) return 0;
    const u128* g = ctx->gpr;
    const int32_t r32 = (int32_t)g[32]._u32[0];
    if (r32 >= 0 || (r32 & 31) || r32 <= -(int32_t)SPU_LS_SIZE) return 0;
    const uint32_t P = (uint32_t)(-r32) >> 5;
    if (P < 3u) return 0;
    /* the prologue's constants: the float ops' range rests on them */
    if (!e5_eq(e5_g(ctx, 50), 0xF0u, 0x3FFu, 0x3FFu, 0) || !e5_eq(e5_g(ctx, 51), 0, 0x3F800000u, 0x3F800000u, 0) ||
        !e5_splat(e5_g(ctx, 77), 0xC6353150u) || !e5_splat(e5_g(ctx, 78), 0x46352E7Cu) || !e5_splat(e5_g(ctx, 81), 0x3F800000u) ||
        !e5_splat(e5_g(ctx, 75), 0x3B808080u) || !e5_splat(e5_g(ctx, 73), 0) ||
        !e5_eq(e5_g(ctx, 64), 0, ~0u, 0, ~0u) || !e5_eq(e5_g(ctx, 88), 0, 0, ~0u, ~0u) ||
        !e5_eq(e5_g(ctx, 90), 0x04050607u, 0x08090A0Bu, 0x14151617u, 0x18191A1Bu))
        return 0;
    /* pair 0's vector registers, which pass 1 uses as they are: selectors that are table offsets (word 0 a multiple of
     * 16 below 256), a and b as the fields give them (|x| <= 0.7070675: then u = 1 - a^2 - b^2 > 0 and the float ops
     * stay in range) and their squares as fm makes them -- what the prologue always leaves */
    {
        const __m128i sel = _mm_setr_epi32((int)g[45]._u32[0], (int)g[46]._u32[0], (int)g[47]._u32[0], (int)g[48]._u32[0]);
        const __m128i bad = _mm_and_si128(sel, _mm_set1_epi32((int)~0xF0u));
        const __m128i lim = _mm_set1_epi32(0x3F350260);   /* 0.7070675: the largest |a| a 10-bit field gives; 2 a^2 < 0.99989 */
        const __m128i a61 = _mm_and_si128(e5_g(ctx, 61), _mm_set1_epi32(0x7FFFFFFF)), a60 = _mm_and_si128(e5_g(ctx, 60), _mm_set1_epi32(0x7FFFFFFF));
        const __m128i big = _mm_or_si128(_mm_cmpgt_epi32(a61, lim), _mm_cmpgt_epi32(a60, lim));
        const __m128 f61 = _mm_castsi128_ps(e5_g(ctx, 61)), f60 = _mm_castsi128_ps(e5_g(ctx, 60));
        const __m128i sq = _mm_or_si128(_mm_xor_si128(_mm_castps_si128(_mm_add_ps(_mm_mul_ps(f61, f61), _mm_setzero_ps())), e5_g(ctx, 36)),
                                        _mm_xor_si128(_mm_castps_si128(_mm_add_ps(_mm_mul_ps(f60, f60), _mm_setzero_ps())), e5_g(ctx, 11)));
        if (!_mm_testz_si128(bad, bad) || !_mm_testz_si128(big, big) || !_mm_testz_si128(sq, sq)) return 0;
    }
    /* no store of passes 0..P-2 on the table (the passes after them read it) */
    const uint32_t tab = g[49]._u32[0] & E5_LSQ, off0 = (uint32_t)r32, span = 32u * (P - 2u) + 16u;
    if (tab + 256u > SPU_LS_SIZE) return 0;   /* (the table wrapping at the end: never, it is on the stack) */
    e5a_s S = { g[86]._u32[0], g[82]._u32[0], g[87]._u32[0], g[80]._u32[0], g[68]._u32[0], g[83]._u32[0], g[71]._u32[0], g[84]._u32[0] };
    {
        const uint32_t sb[8] = { S.p0, S.p1, S.c0, S.c1, S.v1a, S.v1b, S.v2a, S.v2b };
        for (int i = 0; i < 8; i++) {
            if (e5_meet((sb[i] + off0) & E5_LSQ, span, tab, 256u)) return 0;
            if (i >= 4 && e5_meet((sb[i] + g[6]._u32[0]) & E5_LSQ, 16u, tab, 256u)) return 0;
        }
    }
    uint8_t* ls = ctx->ls;
    e5a_k K;
    {
        uint32_t cb[4], cB[4];
        cb[0] = cB[0] = g[37]._u32[0]; cb[1] = cB[1] = g[38]._u32[0]; cb[2] = cB[2] = g[35]._u32[0];
        cb[3] = g[35]._u32[0]; cB[3] = g[59]._u32[0];
        K.f0 = e5_fields_make(e5_g(ctx, 91), cb, cB);
        K.f1 = e5_fields_bb(e5_fields_make(e5_g(ctx, 79), cb, cB));
        K.pos = e5_pos_make(e5_g(ctx, 74), e5_g(ctx, 62), e5_g(ctx, 69), e5_g(ctx, 72), e5_g(ctx, 85), e5_g(ctx, 89));
        K.c63a = e5_shuf_make(e5_g(ctx, 63)); K.c63b = e5_shuf_bb(K.c63a);
        K.f66a = e5_shuf_make(e5_g(ctx, 66)); K.f66b = e5_shuf_bb(K.f66a);
        K.f65a = e5_shuf_make(e5_g(ctx, 65)); K.f65b = e5_shuf_bb(K.f65a);
        K.s90 = e5_shuf_make(e5_g(ctx, 90));
        K.r75 = e5_b(e5_g(ctx, 75)); K.r73 = e5_b(e5_g(ctx, 73));
        K.r52n = _mm256_and_si256(_mm256_sub_epi32(_mm256_setzero_si256(), e5_b(e5_g(ctx, 52))), _mm256_set1_epi32(63));
        K.r50 = e5_b(e5_g(ctx, 50)); K.r51 = e5_b(e5_g(ctx, 51)); K.r78 = e5_b(e5_g(ctx, 78)); K.r77 = e5_b(e5_g(ctx, 77));
        K.r81 = e5_b(e5_g(ctx, 81));
        K.r41 = e5_g(ctx, 41); K.r40 = e5_g(ctx, 40); K.r39 = e5_g(ctx, 39); K.r76 = e5_g(ctx, 76);
        K.ls = ls; K.tab = tab;
    }
    /* the table entries' prepared outputs */
    e5a_sel SEL;
    e5a_o own[24];
    {
        e5a_cache* cc = e5a_cache_of(ctx);
        uint8_t key[192 + 64];
        memcpy(key, ls + tab, 192);
        memcpy(key + 192, &g[39], 16); memcpy(key + 208, &g[40], 16); memcpy(key + 224, &g[41], 16); memcpy(key + 240, &g[76], 16);
        e5a_o* dst = cc ? cc->o : own;
        if (!cc || !cc->valid || memcmp(cc->key, key, sizeof key)) {
            for (uint32_t s = 0; s < 12u; s++) {
                const __m128i T = e5_ld(ls, tab + 16u * s);
                dst[2u * s] = e5a_prep(&K, T, 0);
                dst[2u * s + 1u] = e5a_prep(&K, T, 1);
            }
            if (cc) { memcpy(cc->key, key, sizeof key); cc->valid = 1; }
        }
        SEL.lo = dst;
        SEL.made = 0;
    }
    const __m128i nr41 = _mm_xor_si128(K.r41, _mm_set1_epi32(-1));
    const uint32_t r43 = g[43]._u32[0];
    __m128i IA[4], IB[4];   /* pair j's quadwords as the loop loaded them, at j & 3 */
    IA[0] = IB[0] = _mm_setzero_si128();
    IA[1] = e5_g(ctx, 34); IB[1] = e5_g(ctx, 33);
    /* pass 0: everything from the registers */
    {
        const __m256i pp = e5_pos_t(&K.pos, e5_2(e5_g(ctx, 7), e5_g(ctx, 18)));
        const __m128i c56 = e5_g(ctx, 56), c53 = e5_g(ctx, 53), a42 = e5_g(ctx, 42), a44 = e5_g(ctx, 44);
        e5a_store(ls, &S, off0, g[6]._u32[0], e5_lo(pp), e5_hi(pp), e5a_out(&K, c56, a42, e5_g(ctx, 55), 0),
                  e5a_out(&K, c56, a42, e5_g(ctx, 54), 1), e5a_out(&K, c53, a44, e5_g(ctx, 57), 0),
                  e5a_out(&K, c53, a44, e5_g(ctx, 58), 1), e5_g(ctx, 70), e5_g(ctx, 67));
        IA[2] = e5_ld(ls, r43); IB[2] = e5_ld(ls, r43 + 16u);
    }
    /* passes 1..P-2, two at a time: positions and colours of pairs k, k+1; vectors of pairs k-1, k (pair 0's from
     * the registers the prologue left) */
    for (uint32_t k = 1; k <= P - 2u; k += 2) {
        const __m256i a = e5_2(IA[k & 3], IA[(k + 1) & 3]), b = e5_2(IB[k & 3], IB[(k + 1) & 3]);
        const __m256i p0 = e5_pos_t(&K.pos, e5_fields_get(&K.f0, a, b)), p1 = e5_pos_t(&K.pos, e5_fields_get_b(&K.f1, b));
        const __m256i c0 = e5_fma_nz(e5_cuflt(e5_shuf_ab(&K.c63a, a, b), -16), K.r75, K.r73);
        const __m256i c1 = e5_fma_nz(e5_cuflt(e5_shuf_b(&K.c63b, b), -16), K.r75, K.r73);
        e5a_v v;
        e5a_vec(&K, e5_2(IA[(k - 1) & 3], IA[k & 3]), e5_2(IB[(k - 1) & 3], IB[k & 3]), &v);
        if (k == 1) {   /* pair 0: the prologue's */
#define E5A_P0(x, n) (x) = _mm256_blend_epi32((x), _mm256_castsi128_si256(e5_g(ctx, n)), 0x0F)
            E5A_P0(v.x48, 48); E5A_P0(v.x47, 47); E5A_P0(v.x46, 46); E5A_P0(v.x45, 45);
            E5A_P0(v.ab1, 61); E5A_P0(v.ab2, 60); E5A_P0(v.q1, 36); E5A_P0(v.q2, 11);
#undef E5A_P0
        }
        const __m256i u1 = e5a_c(&K, v.q1), u2 = e5a_c(&K, v.q2);
        for (uint32_t h = 0; h < 2u && k + h <= P - 2u; h++) {
#define E5A_H(x) (h ? e5_hi(x) : e5_lo(x))
            const __m128i cm1 = _mm_and_si128(E5A_H(u1), nr41), cm2 = _mm_and_si128(E5A_H(u2), nr41);
            const __m128i ab1 = E5A_H(v.ab1), ab2 = E5A_H(v.ab2);
            const uint32_t o = off0 + 32u * (k + h);
            e5a_store(ls, &S, o, o - 32u, E5A_H(p0), E5A_H(p1), e5a_outp(e5a_get(&K, &SEL, E5A_H(v.x48), 0), cm1, ab1),
                      e5a_outp(e5a_get(&K, &SEL, E5A_H(v.x47), 1), cm1, ab1), e5a_outp(e5a_get(&K, &SEL, E5A_H(v.x46), 0), cm2, ab2),
                      e5a_outp(e5a_get(&K, &SEL, E5A_H(v.x45), 1), cm2, ab2), E5A_H(c0), E5A_H(c1));
#undef E5A_H
            const uint32_t j = k + h + 2u, ad = r43 + 32u * (k + h);   /* I_j at r43 + 32 (j - 2) */
            IA[j & 3] = e5_ld(ls, ad);
            IB[j & 3] = e5_ld(ls, ad + 16u);
        }
    }
    /* the registers at the head of the last pass L = P-1: I_L's fields, colours and vector registers, I_{L-1}'s a, b,
     * c and table entries, I_P's quadwords, the counters */
    {
        const uint32_t L = P - 1u;
        const __m256i a = e5_b(IA[L & 3]), b = e5_b(IB[L & 3]);
        const __m256i f0 = e5_fields_get(&K.f0, a, b), f1 = e5_fields_get_b(&K.f1, b);
        const __m256i c0 = e5_fma_nz(e5_cuflt(e5_shuf_ab(&K.c63a, a, b), -16), K.r75, K.r73);
        const __m256i c1 = e5_fma_nz(e5_cuflt(e5_shuf_b(&K.c63b, b), -16), K.r75, K.r73);
        e5a_v v;   /* lo: I_{L-1}, hi: I_L */
        e5a_vec(&K, e5_2(IA[(L - 1) & 3], IA[L & 3]), e5_2(IB[(L - 1) & 3], IB[L & 3]), &v);
        const __m256i u1 = e5a_c(&K, v.q1), u2 = e5a_c(&K, v.q2);
        u128* G = ctx->gpr;
#define E5A_W(n, x) _mm_storeu_si128((__m128i*)(void*)&G[n], (x))
        const __m128i d = _mm_set1_epi32((int)(32u * L));
        E5A_W(6, _mm_add_epi32(e5_g(ctx, 32), _mm_set1_epi32((int)(32u * (L - 1u)))));
        E5A_W(43, _mm_add_epi32(e5_g(ctx, 43), d));
        E5A_W(32, _mm_add_epi32(e5_g(ctx, 32), d));
        E5A_W(34, IA[P & 3]); E5A_W(33, IB[P & 3]);
        E5A_W(7, e5_lo(f0)); E5A_W(18, e5_lo(f1)); E5A_W(70, e5_lo(c0)); E5A_W(67, e5_lo(c1));
        E5A_W(48, e5_hi(v.x48)); E5A_W(47, e5_hi(v.x47)); E5A_W(46, e5_hi(v.x46)); E5A_W(45, e5_hi(v.x45));
        E5A_W(61, e5_hi(v.ab1)); E5A_W(60, e5_hi(v.ab2)); E5A_W(36, e5_hi(v.q1)); E5A_W(11, e5_hi(v.q2));
        E5A_W(42, e5_lo(v.ab1)); E5A_W(44, e5_lo(v.ab2)); E5A_W(56, e5_lo(u1)); E5A_W(53, e5_lo(u2));
        E5A_W(55, e5a_T(&K, e5_lo(v.x48))); E5A_W(54, e5a_T(&K, e5_lo(v.x47)));
        E5A_W(57, e5a_T(&K, e5_lo(v.x46))); E5A_W(58, e5a_T(&K, e5_lo(v.x45)));
#undef E5A_W
    }
    return 1;
}
#else
static int edge5_pl74e6_body(spu_context* ctx) { (void)ctx; return 0; }
#endif

static __attribute__((noinline)) int edge5_pl74e6_4c0(spu_context* ctx) { return edge5_pl74e6_body(ctx); }
#endif
