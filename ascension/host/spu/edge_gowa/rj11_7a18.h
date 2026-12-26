#ifndef GOWA_RJ11_7A18_H
#define GOWA_RJ11_7A18_H
#include "spu_region.h"
/* RenJob11's 0x7A18, by hand (rj11_batch.h includes this): which of the listed lights (four at a time, 32-byte entries:
 * x y z radius ...) reach a sphere (r10's byte 0 clear: centre and radius r8) or a box (centre r8, half sizes r11). Each
 * hit goes to the list at r5, with 0x8000 when the byte at r6 + index is still 255 ("no slot yet"); the entry behind the
 * last hit is written too, as the lifted code does. It ends at 50 hits. The compares are the helpers', element by
 * element; when no operand is near the ends of the number range (all below 2^40) the plain operations give the same
 * (MXCSR rounds to zero and flushes, as the SPU does). */
static __attribute__((noinline)) void rj11b_07A18(spu_context* ctx, uint8_t* ls, uint32_t r3, uint32_t r4, uint32_t r5, uint32_t r6, uint32_t r7, __m128i r8, uint32_t r9, uint32_t r10, __m128i r11, uint32_t* o3)
{
    const uint32_t groups = (r3 + 3u) >> 2; uint32_t n = 0, fresh = 0;
    const __m128i abs4 = _mm_set1_epi32(0x7FFFFFFF), big = _mm_set1_epi32(0x53800000);   /* 2^40 */
    const int box = (uint8_t)r10 != 0;
    const __m128i cx = _mm_shuffle_epi32(r8, 0x00), cy = _mm_shuffle_epi32(r8, 0x55), cz = _mm_shuffle_epi32(r8, 0xAA), cr = _mm_shuffle_epi32(r8, 0xFF);
    const __m128i ex = _mm_shuffle_epi32(r11, 0x00), ey = _mm_shuffle_epi32(r11, 0x55), ez = _mm_shuffle_epi32(r11, 0xAA);
    __m128i m = _mm_and_si128(r8, abs4);
    if (box) { const __m128i e3 = _mm_and_si128(r11, _mm_setr_epi32(0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0)); m = _mm_max_epu32(_mm_shuffle_epi32(m, 0xA4), e3); }
    const __m128i m0 = m;
    RGN_COV(0x7A18); if (groups) RGN_COV(0x7A48); if (!groups) RGN_COV(0x7DD4);
    for (uint32_t g = 0; g < groups; ) {
        const uint8_t* const p = ls + ((r7 + 16u * (g >> 1)) & 0x3FFF0u) + 8u * (g & 1u); RGN_RD(p, 8);
        uint32_t ix[4], at[4]; RGN_COV(0x7A88);
        for (int i = 0; i < 4; i++) { uint16_t w; memcpy(&w, p + 2 * i, 2); ix[i] = __builtin_bswap16(w); at[i] = (ix[i] << 5 & 0xFFFFu) + r4; }
        const __m128 a = _mm_castsi128_ps(spu_xv(rgn_lq(ctx, ls, at[0]))), b = _mm_castsi128_ps(spu_xv(rgn_lq(ctx, ls, at[1])));
        const __m128 c = _mm_castsi128_ps(spu_xv(rgn_lq(ctx, ls, at[2]))), d = _mm_castsi128_ps(spu_xv(rgn_lq(ctx, ls, at[3])));
        const __m128 ab0 = _mm_unpacklo_ps(a, b), cd0 = _mm_unpacklo_ps(c, d), ab1 = _mm_unpackhi_ps(a, b), cd1 = _mm_unpackhi_ps(c, d);
        const __m128i x = _mm_castps_si128(_mm_movelh_ps(ab0, cd0)), y = _mm_castps_si128(_mm_movehl_ps(cd0, ab0));
        const __m128i z = _mm_castps_si128(_mm_movelh_ps(ab1, cd1)), r = _mm_castps_si128(_mm_movehl_ps(cd1, ab1));
        m = _mm_max_epu32(_mm_max_epu32(_mm_and_si128(x, abs4), _mm_and_si128(y, abs4)), _mm_max_epu32(_mm_max_epu32(_mm_and_si128(z, abs4), _mm_and_si128(r, abs4)), m0));
        int hit;
        if (__builtin_expect(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(big, m))) == 15, 1)) {
#define F_(v) _mm_castsi128_ps(v)
            if (box) {
                const __m128 s = F_(abs4), rr = F_(r); RGN_COV(0x7AD8);
                const __m128 o = _mm_or_ps(_mm_or_ps(_mm_cmpgt_ps(_mm_and_ps(_mm_sub_ps(F_(cx), F_(x)), s), _mm_add_ps(rr, F_(ex))),
                                                     _mm_cmpgt_ps(_mm_and_ps(_mm_sub_ps(F_(cy), F_(y)), s), _mm_add_ps(rr, F_(ey)))),
                                           _mm_cmpgt_ps(_mm_and_ps(_mm_sub_ps(F_(cz), F_(z)), s), _mm_add_ps(rr, F_(ez))));
                hit = ~_mm_movemask_ps(o) & 15;
            } else {
                const __m128 dx = _mm_sub_ps(F_(x), F_(cx)), dy = _mm_sub_ps(F_(y), F_(cy)), dz = _mm_sub_ps(F_(z), F_(cz)), s = _mm_add_ps(F_(r), F_(cr)); RGN_COV(0x7B68);
                hit = _mm_movemask_ps(_mm_cmpgt_ps(_mm_mul_ps(s, s), _mm_add_ps(_mm_add_ps(_mm_mul_ps(dx, dx), _mm_mul_ps(dy, dy)), _mm_mul_ps(dz, dz))));
            }
#undef F_
        } else if (box) {
            const u128 sg = spu_xu(_mm_set1_epi32((int)0x80000000u)), rr = spu_xu(r);
            const __m128i ox = spu_xv(spu_fcgt(spu_andc(spu_fs(spu_xu(cx), spu_xu(x)), sg), spu_fa(rr, spu_xu(ex))));
            const __m128i oy = spu_xv(spu_fcgt(spu_andc(spu_fs(spu_xu(cy), spu_xu(y)), sg), spu_fa(rr, spu_xu(ey))));
            const __m128i oz = spu_xv(spu_fcgt(spu_andc(spu_fs(spu_xu(cz), spu_xu(z)), sg), spu_fa(rr, spu_xu(ez))));
            hit = ~_mm_movemask_ps(_mm_castsi128_ps(_mm_or_si128(_mm_or_si128(ox, oy), oz))) & 15;
        } else {
            const u128 dx = spu_fs(spu_xu(x), spu_xu(cx)), dy = spu_fs(spu_xu(y), spu_xu(cy)), dz = spu_fs(spu_xu(z), spu_xu(cz)), s = spu_fa(spu_xu(r), spu_xu(cr));
            hit = _mm_movemask_ps(_mm_castsi128_ps(spu_xv(spu_fcgt(spu_fm(s, s), spu_fa(spu_fa(spu_fm(dx, dx), spu_fm(dy, dy)), spu_fm(dz, dz))))));
        }
        for (int i = 0; i < 4; i++) {
            const uint32_t h = (uint32_t)hit >> i & 1u, nw = h & (uint32_t)(rgn_l8(ls + ((ix[i] + r6) & 0x3FFFFu)) == 255u);
            rgn_s16(ls + ((2u * n + r5) & 0x3FFFEu), ix[i] | nw << 15); n += h; fresh += nw;
        }
        RGN_COV(0x7BE4); g++;
        if (n > 49u || g >= groups) { RGN_COV(0x7DC0); RGN_COV(0x7DD4); break; }
        RGN_COV(0x7DA8);
    }
    rgn_s32(ls + (r9 & 0x3FFFCu), fresh > 49u ? 50u : fresh);
    *o3 = n > 49u ? 50u : n;
}
#endif
