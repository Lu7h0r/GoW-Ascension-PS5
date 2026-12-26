/* edge3 (v00.53, ours): pl74e_r_escreve's vector loop (plugin 0x74EF90) with edge3_pl752.h's batches in registers:
 * the same fields, arithmetic, selections and writes, in the same order. Included by pl74e_rapido.h after its cache.
 * GOWA_PL752_VEC=0: the arrays as before. */
#ifndef GOWA_EDGE3_PL74E_H
#define GOWA_EDGE3_PL74E_H
#include "edge3_pl752.h"

#if EDGE3_PL752
static __attribute__((noinline)) void pl74ev_vetores(uint8_t* ls, uint32_t ent, uint32_t v1, uint32_t v2, uint32_t n, uint32_t tb,
                           pl74e_r_cache* cc, pl752_sh* hi, unsigned* hi_made)
{
    const uint32_t oo[2] = { v1, v2 };
    const int once = v3o_start(&cc->once, ent, 12u, oo, 2u, 2u * n);   /* v00.99: vec3_once.h (GOWA_PL752_ONCE) */
    for (uint32_t p0 = 0; p0 < n; p0 += 2u) {
        if (once == 1 && (p0 += v3o_74e(ls + ent, NULL, ls + v1, ls + v2, 2u * p0, 2u * n, &cc->once) / 2u) >= n) break;
        uint64_t bits[4];
        for (uint32_t q = 0; q < 2u; q++) {
            const uint32_t p = p0 + q < n ? p0 + q : n - 1u;   /* past the end: the last again (not written) */
            bits[2u * q] = pl752v_bits(ls + ent + 24u * p + 6u);
            bits[2u * q + 1u] = pl752v_bits(ls + ent + 24u * p + 18u);
        }
        __m256i f1, f2;
        pl752v_campos(_mm256_setr_epi64x((long long)bits[0], (long long)bits[1], (long long)bits[2], (long long)bits[3]), &f1, &f2);
        __m256 ab1, c1, ab2, c2;
        pl752v_contas(f1, &ab1, &c1);
        pl752v_contas(f2, &ab2, &c2);
        for (uint32_t q = 0; q < 2u && p0 + q < n; q++) {
            const uint32_t p = p0 + q;
            const uint64_t bA = bits[2u * q], bB = bits[2u * q + 1u];
            const uint32_t sel[4] = { (uint32_t)(bA >> 24) & 0xFu, (uint32_t)(bB >> 24) & 0xFu, (uint32_t)bA & 0xFu, (uint32_t)bB & 0xFu };
            const pl752_sh* x[4];
            for (int k = 0; k < 4; k++) {
                const uint32_t s = sel[k], bb = (uint32_t)k & 1u;
                if (__builtin_expect(s < 12u, 1)) { x[k] = &cc->sh[2u * s + bb]; continue; }
                if (!(*hi_made >> (s - 12u) & 1u)) { pl74e_r_prep1(ls, tb, s, &hi[2u * (s - 12u)]); *hi_made |= 1u << (s - 12u); }
                x[k] = &hi[2u * (s - 12u) + bb];
            }
            const __m128i C1 = q ? _mm256_extracti128_si256(_mm256_castps_si256(c1), 1) : _mm256_castsi256_si128(_mm256_castps_si256(c1));
            const __m128i A1 = q ? _mm256_extracti128_si256(_mm256_castps_si256(ab1), 1) : _mm256_castsi256_si128(_mm256_castps_si256(ab1));
            const __m128i C2 = q ? _mm256_extracti128_si256(_mm256_castps_si256(c2), 1) : _mm256_castsi256_si128(_mm256_castps_si256(c2));
            const __m128i A2 = q ? _mm256_extracti128_si256(_mm256_castps_si256(ab2), 1) : _mm256_castsi256_si128(_mm256_castps_si256(ab2));
            pl752v_sel(ls, v1 + 32u * p, C1, A1, x[0]);
            pl752v_sel(ls, v1 + 32u * p + 16u, C1, A1, x[1]);
            pl752v_sel(ls, v2 + 32u * p, C2, A2, x[2]);
            pl752v_sel(ls, v2 + 32u * p + 16u, C2, A2, x[3]);
        }
    }
    if (__builtin_expect(once == 2, 0)) v3o_compare(v3o_74e, ls, ent, oo, 2u, 2u * n, &cc->once);
}
#endif
#endif
