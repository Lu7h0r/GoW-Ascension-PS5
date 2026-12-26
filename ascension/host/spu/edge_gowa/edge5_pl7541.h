/* edge5: plugin 0x7541C0's loop (pic_00721540, function 0x20338), every pass but the last (GOWA_PL7541_NAT; hook
 * "pl7541C0/338" before loc_00020338, which goes back to the label: the lifted code does the last pass and the
 * exit).
 *
 * The plugin decodes 16-byte vertices two at a time (a pass a pair): a position from three bit fields of the first
 * 12 bytes, as plugin 0x74E6F0 does (edge5_pl74e6.h), and a colour (bytes cuflt'ed, scaled by 1/255). One pass
 * deep: at the head of pass m (m >= 1), r28 / r24 hold pair m+1's quadwords I_{m+1} (loaded at the end of pass m-1
 * from r17), r2 / r3 pair m's position fields (vertex 0 by r43 from (A, B), vertex 1 by r38 from (B, B)), r36 / r29
 * its colours; pass m stores pair m's positions (r40 / r23) and colours (r31 / r21) at the offset r18 (= r16).
 *
 * Here, every pass from those registers' meaning, two at a time in AVX2 (edge5_common.h): pass 0 from the registers
 * the prologue left, the rest from the input; stores and loads in the lifted order (pass k's four stores, its two
 * loads, then pass k+1's), so outputs on the input or on each other, or wrapping at the end of the local store, come
 * out the same. Then the registers above as they are at the head of the last pass. Declines for fewer than 3 passes
 * or constants that are not the prologue's. tests/test_edge5.c checks it against the lifted loop. */
#ifndef GOWA_EDGE5_PL7541_H
#define GOWA_EDGE5_PL7541_H
#include "edge5_common.h"

#if EDGE5_OK
static int edge5_pl7541_body(spu_context* ctx)
{
    if (!edge5_7541_on()) return 0;
    const u128* g = ctx->gpr;
    const int32_t r16 = (int32_t)g[16]._u32[0];
    if (r16 >= 0 || (r16 & 31) || r16 <= -(int32_t)SPU_LS_SIZE) return 0;
    const uint32_t P = (uint32_t)(-r16) >> 5;
    if (P < 3u) return 0;
    if (!e5_eq(e5_g(ctx, 34), 0, ~0u, 0, ~0u) || !e5_eq(e5_g(ctx, 41), 0, 0, ~0u, ~0u) ||
        !e5_splat(e5_g(ctx, 37), 0x3B808080u) || !e5_splat(e5_g(ctx, 35), 0))
        return 0;
    uint8_t* ls = ctx->ls;
    e5_fields f0, f1;
    e5_pos pos;
    e5_shuf ca, cb1;
    {
        uint32_t cb[4], cB[4];
        cb[0] = cB[0] = g[27]._u32[0]; cb[1] = cB[1] = g[26]._u32[0]; cb[2] = cB[2] = g[25]._u32[0];
        cb[3] = g[25]._u32[0]; cB[3] = g[22]._u32[0];
        f0 = e5_fields_make(e5_g(ctx, 43), cb, cB);
        f1 = e5_fields_bb(e5_fields_make(e5_g(ctx, 38), cb, cB));
        pos = e5_pos_make(e5_g(ctx, 30), e5_g(ctx, 33), e5_g(ctx, 19), e5_g(ctx, 20), e5_g(ctx, 39), e5_g(ctx, 42));
        ca = e5_shuf_make(e5_g(ctx, 32)); cb1 = e5_shuf_bb(ca);
    }
    const __m256i r37 = e5_b(e5_g(ctx, 37)), r35 = e5_b(e5_g(ctx, 35));
    const uint32_t sA = g[40]._u32[0], sB = g[23]._u32[0], cA = g[31]._u32[0], cBs = g[21]._u32[0], r17 = g[17]._u32[0];
    const uint32_t off0 = (uint32_t)r16;
    __m128i IA[4], IB[4];   /* pair j's quadwords as the loop loaded them, at j & 3 */
    IA[0] = IB[0] = _mm_setzero_si128();
    IA[1] = e5_g(ctx, 28); IB[1] = e5_g(ctx, 24);
    /* pass 0: the prologue's registers */
    {
        const __m256i pp = e5_pos_t(&pos, e5_2(e5_g(ctx, 2), e5_g(ctx, 3)));
        const uint32_t o = g[18]._u32[0];
        e5_st(ls, sA + o, e5_lo(pp));
        e5_st(ls, sB + o, e5_hi(pp));
        e5_st(ls, cA + o, e5_g(ctx, 36));
        e5_st(ls, cBs + o, e5_g(ctx, 29));
        IA[2] = e5_ld(ls, r17); IB[2] = e5_ld(ls, r17 + 16u);
    }
    /* passes 1..P-2, two at a time */
    for (uint32_t k = 1; k <= P - 2u; k += 2) {
        const __m256i a = e5_2(IA[k & 3], IA[(k + 1) & 3]), b = e5_2(IB[k & 3], IB[(k + 1) & 3]);
        const __m256i q0 = e5_pos_t(&pos, e5_fields_get(&f0, a, b)), q1 = e5_pos_t(&pos, e5_fields_get_b(&f1, b));
        const __m256i k0 = e5_fma_nz(e5_cuflt(e5_shuf_ab(&ca, a, b), -16), r37, r35);
        const __m256i k1 = e5_fma_nz(e5_cuflt(e5_shuf_b(&cb1, b), -16), r37, r35);
        for (uint32_t h = 0; h < 2u && k + h <= P - 2u; h++) {
#define E5B_H(x) (h ? e5_hi(x) : e5_lo(x))
            const uint32_t o = off0 + 32u * (k + h);
            e5_st(ls, sA + o, E5B_H(q0));
            e5_st(ls, sB + o, E5B_H(q1));
            e5_st(ls, cA + o, E5B_H(k0));
            e5_st(ls, cBs + o, E5B_H(k1));
#undef E5B_H
            const uint32_t j = k + h + 2u, ad = r17 + 32u * (k + h);   /* I_j at r17 + 32 (j - 2) */
            IA[j & 3] = e5_ld(ls, ad);
            IB[j & 3] = e5_ld(ls, ad + 16u);
        }
    }
    /* the registers at the head of the last pass L = P-1: pair L's fields and colours, I_P's quadwords, the counters
     * (ai: every word) */
    {
        const uint32_t L = P - 1u;
        const __m256i a = e5_b(IA[L & 3]), b = e5_b(IB[L & 3]);
        const __m128i d = _mm_set1_epi32((int)(32u * L));
        u128* G = ctx->gpr;
#define E5B_W(n, x) _mm_storeu_si128((__m128i*)(void*)&G[n], (x))
        E5B_W(2, e5_lo(e5_fields_get(&f0, a, b)));
        E5B_W(3, e5_lo(e5_fields_get_b(&f1, b)));
        E5B_W(36, e5_lo(e5_fma_nz(e5_cuflt(e5_shuf_ab(&ca, a, b), -16), r37, r35)));
        E5B_W(29, e5_lo(e5_fma_nz(e5_cuflt(e5_shuf_b(&cb1, b), -16), r37, r35)));
        E5B_W(28, IA[P & 3]); E5B_W(24, IB[P & 3]);
        E5B_W(18, _mm_add_epi32(e5_g(ctx, 16), d));
        E5B_W(17, _mm_add_epi32(e5_g(ctx, 17), d));
        E5B_W(16, _mm_add_epi32(e5_g(ctx, 16), d));
#undef E5B_W
    }
    return 1;
}
#else
static int edge5_pl7541_body(spu_context* ctx) { (void)ctx; return 0; }
#endif

static __attribute__((noinline)) int edge5_pl7541_338(spu_context* ctx) { return edge5_pl7541_body(ctx); }
#endif
