/* edge3 (v00.53, ours): fn_0000F538's loop F620, a group of 8 vertices (128 bytes) in registers.
 *
 * otavix's fn_0000F538_nativo (edge_otavix/fn_0000F538.h) copies each group to a 128-byte buffer, runs f538_dois on it
 * four times (each loads its 32 bytes back from the buffer and stores its result there) and copies the buffer to the
 * output: per group 8 extra loads and 8 extra stores, each load waiting on the store just before it. Here the four
 * blocks are loaded from the local store into registers, the same operations run on them (f538_dois's statements, in
 * its order: the same results bit for bit), and the four results are stored once all four are known, so out == in
 * still works. A group with a value out of the PC's float range (the max-of-moduli test of f538_dois) stores
 * nothing and returns 0: the caller then runs otavix's code for that group, which redoes the bad blocks exactly.
 * GOWA_F538_REG=0 (edge3_switch.h): otavix's path for every group. tests/test_edge3_f538.c: both paths on the same
 * states, the whole local store compared. */
#ifndef GOWA_EDGE3_F538_H
#define GOWA_EDGE3_F538_H
#include "edge3_switch.h"

#if F538_VETOR == 2
static inline __attribute__((always_inline)) __m256 f538r_um(const uint8_t* p, __m256 A, __m256 B, __m256 C, __m256 D,
                                                             __m256i* mx)
{
    const __m256i mod = _mm256_set1_epi32(0x7FFFFFFF);
    const __m256 v = F538_ZI(_mm256_castsi256_ps(f538_bswap8(_mm256_loadu_si256((const __m256i*)p))));
    __m256 m = _mm256_mul_ps(v, A);
    __m256i x = _mm256_and_si256(_mm256_castps_si256(m), mod);
    m = _mm256_fmadd_ps(_mm256_permute_ps(v, _MM_SHUFFLE(0, 3, 2, 1)), B, F538_ZI(m));
    x = _mm256_max_epu32(x, _mm256_and_si256(_mm256_castps_si256(m), mod));
    m = _mm256_fmadd_ps(_mm256_permute_ps(v, _MM_SHUFFLE(1, 0, 3, 2)), C, F538_ZI(m));
    x = _mm256_max_epu32(x, _mm256_and_si256(_mm256_castps_si256(m), mod));
    m = _mm256_fmadd_ps(_mm256_permute_ps(v, _MM_SHUFFLE(2, 1, 0, 3)), D, F538_ZI(m));
    *mx = _mm256_max_epu32(x, _mm256_and_si256(_mm256_castps_si256(m), mod));
    return m;
}
/* one group: 1 = done (128 bytes at po), 0 = some block out of range (nothing written) */
static inline __attribute__((always_inline)) int f538r_grupo(uint8_t* ls, uint32_t pi, uint32_t po, __m256 A, __m256 B,
                                                             __m256 C, __m256 D)
{
    __m256i x0, x1, x2, x3;
    const __m256 m0 = f538r_um(ls + pi, A, B, C, D, &x0), m1 = f538r_um(ls + pi + 32u, A, B, C, D, &x1);
    const __m256 m2 = f538r_um(ls + pi + 64u, A, B, C, D, &x2), m3 = f538r_um(ls + pi + 96u, A, B, C, D, &x3);
    const __m256i mx = _mm256_max_epu32(_mm256_max_epu32(x0, x1), _mm256_max_epu32(x2, x3));
    const __m256i ruim = _mm256_cmpgt_epi32(mx, _mm256_set1_epi32(0x7F7FFFFE));
    if (__builtin_expect(!_mm256_testz_si256(ruim, ruim), 0)) return 0;
    _mm256_storeu_si256((__m256i*)(ls + po), f538_bswap8(_mm256_castps_si256(f538_z8(m0))));
    _mm256_storeu_si256((__m256i*)(ls + po + 32u), f538_bswap8(_mm256_castps_si256(f538_z8(m1))));
    _mm256_storeu_si256((__m256i*)(ls + po + 64u), f538_bswap8(_mm256_castps_si256(f538_z8(m2))));
    _mm256_storeu_si256((__m256i*)(ls + po + 96u), f538_bswap8(_mm256_castps_si256(f538_z8(m3))));
    return 1;
}
#define F538R_GRUPO(ls, pi, po, A, B, C, D) (edge3_f538_on() && f538r_grupo((ls), (pi), (po), (A), (B), (C), (D)))
#else
#define F538R_GRUPO(ls, pi, po, A, B, C, D) 0
#endif
#endif
