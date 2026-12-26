/* edge3 (v00.53, ours): fn_0000DCC0_e3c4_nativo's block of 8 triangles (48 bytes) put together in registers.
 *
 * otavix's SIMD loop stores each pair of triangles (12 bytes of a 16-byte shufb result) at tmp + 12j, four overlapping
 * 16-byte stores, and then copies the 48 bytes to the output: those loads each need bytes of two of the stores just
 * made, which no CPU forwards (on Zen 2 the load waits for the stores to reach the cache), once or more per block.
 * Here the four results are merged with byte shifts and blends into the three 16-byte quadwords of the block and stored
 * at the same point of the loop (after the next window's snapshot, as before), so the local store gets the same bytes
 * in the same order. GOWA_E3C4_REG=0 (edge3_switch.h): tmp as before. tests/test_edge3_e3c4.c: both on the same states. */
#ifndef GOWA_EDGE3_E3C4_H
#define GOWA_EDGE3_E3C4_H
#include <immintrin.h>
#include "edge3_switch.h"

/* bytes 0-11 of p0..p3 one after the other: 48 bytes at o */
static inline __attribute__((always_inline)) void e3c4r_bloco(uint8_t* o, __m128i p0, __m128i p1, __m128i p2, __m128i p3)
{
    const __m128i a = _mm_blendv_epi8(p0, _mm_slli_si128(p1, 12),
                                      _mm_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, -1, -1, -1));
    const __m128i b = _mm_blendv_epi8(_mm_srli_si128(p1, 4), _mm_slli_si128(p2, 8),
                                      _mm_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, -1, -1, -1, -1, -1, -1, -1, -1));
    const __m128i c = _mm_blendv_epi8(_mm_srli_si128(p2, 8), _mm_slli_si128(p3, 4),
                                      _mm_setr_epi8(0, 0, 0, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1));
    _mm_storeu_si128((__m128i*)o, a);
    _mm_storeu_si128((__m128i*)(o + 16), b);
    _mm_storeu_si128((__m128i*)(o + 32), c);
}
#endif
