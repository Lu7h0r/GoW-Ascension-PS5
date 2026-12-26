/* edge3 (v00.53, ours): the bit unpacking of DCC0's loops DE6C (w <= 8) and DFF0 (9 <= w <= 15) in AVX2, for
 * otavix's fn_0000DCC0_de6c.h / fn_0000DCC0_dff0.h.
 *
 * Their block: 32 indices of w bits, MSB first, from byte f: index j = the w bits at bit j*w, each read through a 16-bit
 * (DE6C) or 24-bit (DFF0) big-endian window at byte f + (j*w >> 3), shifted by the window's width - w - (j*w & 7):
 * a byte loop of 32 steps a block. Every window holds the whole field ((j*w & 7) + w <= 16, resp. 24), so the value is
 * the field itself, which is also what a 32-bit window gives. Here 8 indices an operation: group g (indices 8g..8g+7)
 * starts at byte f + g*w (8w bits = w bytes, bit phase 0); indices 0-3 of the group come from 16 bytes loaded at its
 * start, 4-7 from 16 bytes at its start + (4w >> 3); a byte shuffle builds each index's 32-bit big-endian window, a
 * variable shift and the mask cut the field, and a shuffle packs the 8 values as big-endian u16 (the bytes the loops
 * store). Reads at most f + 3w + (4w >> 3) + 16 <= f + 68: inside the bounds both loops check (no wrap at the end of
 * the local store). The loops' order of reads and writes is kept (each block is still read into the ring before the
 * writes of that pass). GOWA_DCC0_UNPACK=0 (edge3_switch.h): the byte loops. tests/test_edge3_unpack.c. */
#ifndef GOWA_EDGE3_UNPACK_H
#define GOWA_EDGE3_UNPACK_H
#include <immintrin.h>
#include <stdint.h>
#include "edge3_switch.h"

#if defined(__AVX2__)
#define EDGE3_UNPACK 1
typedef struct { __m256i ctl, sh, mask; uint32_t b1, w; } e3u_plan;
/* the shuffle, shifts and second-half offset for width w (1..15) */
static inline void e3u_plano(e3u_plan* pl, uint32_t w)
{
    uint8_t c[32];
    uint32_t s[8];
    const uint32_t b1 = (4u * w) >> 3;
    for (uint32_t l = 0; l < 8u; l++) {
        const uint32_t bo = l * w, base = l < 4u ? 0u : b1, o = (bo >> 3) - base;   /* o <= 9 */
        for (uint32_t k = 0; k < 4u; k++) c[4u * l + k] = (uint8_t)(o + 3u - k);       /* little-endian u32 = BE window */
        s[l] = 32u - w - (bo & 7u);
    }
    pl->ctl = _mm256_loadu_si256((const __m256i*)c);
    pl->sh = _mm256_loadu_si256((const __m256i*)s);
    pl->mask = _mm256_set1_epi32((int)((1u << w) - 1u));
    pl->b1 = b1;
    pl->w = w;
}
/* the 32 indices of a block at p, as big-endian u16, to v (64 bytes) */
static inline __attribute__((always_inline)) void e3u_bloco(const uint8_t* p, const e3u_plan* pl, uint16_t* v)
{
    const __m256i pk = _mm256_setr_epi8(1, 0, 5, 4, 9, 8, 13, 12, -1, -1, -1, -1, -1, -1, -1, -1,
                                        1, 0, 5, 4, 9, 8, 13, 12, -1, -1, -1, -1, -1, -1, -1, -1);
    for (uint32_t g = 0; g < 4u; g++) {
        const uint8_t* q = p + g * pl->w;
        const __m256i raw = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)q)),
                                                    _mm_loadu_si128((const __m128i*)(q + pl->b1)), 1);
        const __m256i x = _mm256_and_si256(_mm256_srlv_epi32(_mm256_shuffle_epi8(raw, pl->ctl), pl->sh), pl->mask);
        const __m256i h = _mm256_permute4x64_epi64(_mm256_shuffle_epi8(x, pk), _MM_SHUFFLE(3, 1, 2, 0));
        _mm_storeu_si128((__m128i*)(v + 8u * g), _mm256_castsi256_si128(h));
    }
}
#else
#define EDGE3_UNPACK 0
#endif
#endif
