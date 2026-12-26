/* jobmod_0be5cb89a80c_e41E8, General6's noise job: its pixel loop 0x63B4 with the noise in it, native, ours (v00.96).
 *
 * The loop (host/spu/g6_noise.c tells the job's story) is a fog volume's: a pixel is a ray, a cell 64 rays at 4 steps
 * along them. A pass takes 4 pixels: the four rows r88, r85, r83, r82 of the ray's matrix go through Mb (r104 r103 r102
 * r101) to the noise's space and through Ma (r99 r107 r98 r108) to the next pixel; step o's coordinates are
 *     ((m88 * a_o + m85 * b_o) + m83 * c_o) + m82 * d_o        (a..d: r122 r123 r124 r121; r120 r117 r118 r119;
 * r115 r116 r113 r114; r112 r110 r111 r109), the noise 0x4930 of each is added to the pixel's sum (the array at r125),
 * and the pixel's half-float alpha (the sum scaled, clamped) goes with r127's three channels to the array at r100.
 * With four calls of the four-point native NZ/4930 a pass this was 5.8% of the PS5 process's CPU in the town.
 *
 * Here a cell is done whole, eight pixels by four steps (32 points) at a time, to the same bits:
 *   - the pixels' m rows depend on Ma, Mb and the first pixel's rows only, and those are the same for every cell along
 *     the same rays: kept per thread (NZC_KEEP sets: the job goes along the rays of a row's two halves in turn), made
 *     again when one of the 12 registers differs;
 *   - the permutation lookups are byte lookups, 32 at once (pshufb on 16 rows, blended by the index's high bits): the
 *     module's table is 512 words, doubled, so an index is taken modulo 256; the last lookup's two neighbours (z and
 *     z + 1) come from one table of low nibbles. The module's tables and constants are compared with the ones built in
 *     here at each cell, and the native declines when they differ;
 *   - the gradients are 0 or +-1, so a dot is one rounding of the exact products however it is multiplied: here the
 *     offsets are halved and the gradients doubled (0x40000000 is one byte, a pshufb);
 *   - the other float ops are the lift's, each once and in its order, in the SPU's float mode (round to zero, FTZ, DAZ);
 *     a zero's sign is made + where a value leaves (pos0), as in nz_0be5cb89a80c.h;
 *   - no op's result comes near the range where the lift redoes it exactly (|r| >= 0x7F7FFFFF): the inputs are tested
 *     (a cell's constants, the rows, the sums), and the coordinates are bounded, from the rows' ranges when that shows
 *     1 <= |x| < 2^20 for the whole cell (nzc_run<fast>), else point by point (0 or 2^-100 <= |x| < 2^20; an offset
 *     too small to halve would be the only difference). Outside those the native declines before it writes anything.
 * The last pass is left to the lifted code, which leaves every register and the stack as ever; the results of its
 * first three noise calls are handed to it (nzc_served, at 0x4930's hook, by the call's return address, only if the
 * call's first point is the one expected), and the fourth runs, so the call's scratch registers and saves are its.
 *
 * Hook: tools/edge_hooks.py NZ/63B4 ("entrada_segue" at 0x63B4, after g6_noise.c's zero-noise cell shortcut);
 * GOWA_EDGE_OFF=NZ/63B4 or the lab's "edge disable NZ/63B4" turns it off. tests/run_nz_cell.sh: every register and the
 * whole local store against the lifted loop, on states saved from the game and on made ones.
 * AVX2 builds (PS5) only, as nz_0be5cb89a80c.h. */
#ifndef GOWA_NZ_CELL_H
#define GOWA_NZ_CELL_H
#include "nz_0be5cb89a80c.h"

#ifdef NZ_NATIVE
#define NZC_PASSES 16u                    /* a cell's passes at most; the game's cells have 16 */
#define NZC_PX (NZC_PASSES * 4u)

#define NZC_KEEP 4u

/* the rows kept: the 12 registers and the pass count they were made from, */
typedef struct nzc_set {
    u128 key[12] __attribute__((aligned(32)));   /* u128 alone is 8-aligned, and the PS5's emulated TLS gives no more */
    uint32_t key_n;                       /* 0: nothing kept */
    float m[4][3][NZC_PX];                /* m88, m85, m83, m82: x, y, z a pixel */
    float lo[4][3], hi[4][3];             /* their ranges over the cell */
    u128 last[4];                         /* r88, r85, r83, r82 as the last pass starts */
} nzc_set;
typedef struct nzc_tls {
    nzc_set set[NZC_KEEP];
    uint32_t next;                        /* the set to make next */
    /* the last pass's first three noise calls */
    uint32_t armed;
    float at[3][3];                       /* call c's first point */
    u128 res[3];                          /* and its result */
} nzc_tls;
static SPU_THREAD_LOCAL nzc_tls t_nzc;
_Static_assert(_Alignof(nzc_tls) == 32, "nzc_tls is read with aligned loads");

static const uint8_t nzc_perm[16][32] __attribute__((aligned(32))) = {   /* 16 entries a row, in both lanes */
    { 151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225, 151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225 },
    { 140, 36, 103, 30, 69, 142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148, 140, 36, 103, 30, 69, 142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148 },
    { 247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219, 203, 117, 35, 11, 32, 247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219, 203, 117, 35, 11, 32 },
    { 57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175, 57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175 },
    { 74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122, 74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122 },
    { 60, 211, 133, 230, 220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54, 60, 211, 133, 230, 220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54 },
    { 65, 25, 63, 161, 1, 216, 80, 73, 209, 76, 132, 187, 208, 89, 18, 169, 65, 25, 63, 161, 1, 216, 80, 73, 209, 76, 132, 187, 208, 89, 18, 169 },
    { 200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173, 186, 3, 64, 200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173, 186, 3, 64 },
    { 52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85, 212, 52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85, 212 },
    { 207, 206, 59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170, 213, 207, 206, 59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170, 213 },
    { 119, 248, 152, 2, 44, 154, 163, 70, 221, 153, 101, 155, 167, 43, 172, 9, 119, 248, 152, 2, 44, 154, 163, 70, 221, 153, 101, 155, 167, 43, 172, 9 },
    { 129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232, 178, 185, 112, 104, 129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232, 178, 185, 112, 104 },
    { 218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191, 179, 162, 241, 218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191, 179, 162, 241 },
    { 81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31, 181, 199, 106, 157, 81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31, 181, 199, 106, 157 },
    { 184, 84, 204, 176, 115, 121, 50, 45, 127, 4, 150, 254, 138, 236, 205, 93, 184, 84, 204, 176, 115, 121, 50, 45, 127, 4, 150, 254, 138, 236, 205, 93 },
    { 222, 114, 67, 29, 24, 72, 243, 141, 128, 195, 78, 66, 215, 61, 156, 180, 222, 114, 67, 29, 24, 72, 243, 141, 128, 195, 78, 66, 215, 61, 156, 180 },
};
/* perm[i] & 15 | (perm[i + 1] & 15) << 4 */
static const uint8_t nzc_last[16][32] __attribute__((aligned(32))) = {   /* 16 entries a row, in both lanes */
    { 7, 144, 185, 171, 250, 63, 211, 157, 249, 15, 80, 37, 146, 121, 23, 193, 7, 144, 185, 171, 250, 63, 211, 157, 249, 15, 80, 37, 146, 121, 23, 193 },
    { 76, 116, 231, 94, 229, 142, 56, 83, 5, 80, 165, 122, 231, 110, 70, 116, 76, 116, 231, 94, 229, 142, 56, 83, 5, 80, 165, 122, 231, 110, 70, 116 },
    { 135, 168, 186, 11, 160, 90, 229, 238, 206, 188, 187, 91, 53, 179, 11, 144, 135, 168, 186, 11, 160, 90, 229, 238, 206, 188, 187, 91, 53, 179, 11, 144 },
    { 25, 17, 129, 216, 93, 133, 120, 231, 78, 212, 141, 184, 139, 72, 244, 175, 25, 17, 129, 216, 93, 133, 120, 231, 78, 212, 141, 184, 139, 72, 244, 175 },
    { 90, 117, 103, 182, 11, 176, 107, 214, 45, 226, 126, 55, 243, 95, 165, 202, 90, 117, 103, 182, 11, 176, 107, 214, 45, 226, 126, 55, 243, 95, 165, 202 },
    { 60, 83, 101, 198, 156, 201, 156, 121, 231, 94, 133, 72, 100, 246, 111, 22, 60, 83, 101, 198, 156, 201, 156, 121, 231, 94, 133, 72, 100, 246, 111, 22 },
    { 145, 249, 31, 17, 129, 8, 144, 25, 193, 76, 180, 11, 144, 41, 146, 137, 145, 249, 31, 17, 129, 8, 144, 25, 193, 76, 180, 11, 144, 41, 146, 137 },
    { 72, 116, 39, 66, 196, 252, 111, 70, 68, 212, 109, 214, 173, 58, 3, 64, 72, 116, 39, 66, 196, 252, 111, 70, 68, 212, 109, 214, 173, 58, 3, 64 },
    { 148, 41, 162, 202, 188, 91, 165, 106, 54, 99, 230, 254, 47, 82, 69, 244, 148, 41, 162, 202, 188, 91, 165, 106, 54, 99, 230, 254, 47, 82, 69, 244 },
    { 239, 190, 59, 243, 15, 160, 26, 97, 214, 205, 172, 250, 127, 167, 90, 117, 239, 190, 59, 243, 15, 160, 26, 97, 214, 205, 172, 250, 127, 167, 90, 117 },
    { 135, 136, 40, 194, 172, 58, 99, 214, 157, 89, 181, 123, 183, 203, 156, 25, 135, 136, 40, 194, 172, 58, 99, 214, 157, 89, 181, 123, 183, 203, 156, 25 },
    { 97, 118, 215, 61, 35, 194, 236, 254, 31, 1, 128, 40, 146, 9, 128, 168, 97, 118, 215, 61, 35, 194, 236, 254, 31, 1, 128, 40, 146, 9, 128, 168 },
    { 106, 22, 65, 180, 43, 34, 18, 225, 46, 2, 192, 252, 63, 35, 18, 17, 106, 22, 65, 180, 43, 34, 18, 225, 46, 2, 192, 252, 63, 35, 18, 17 },
    { 49, 19, 177, 155, 233, 254, 191, 27, 1, 96, 246, 95, 117, 167, 218, 141, 49, 19, 177, 155, 233, 254, 191, 27, 1, 96, 246, 95, 117, 167, 218, 141 },
    { 72, 196, 12, 48, 147, 41, 210, 253, 79, 100, 230, 174, 202, 220, 221, 237, 72, 196, 12, 48, 147, 41, 210, 253, 79, 100, 230, 174, 202, 220, 221, 237 },
    { 46, 50, 211, 141, 136, 56, 211, 13, 48, 227, 46, 114, 215, 205, 76, 116, 46, 50, 211, 141, 136, 56, 211, 13, 48, 227, 46, 114, 215, 205, 76, 116 },
};

#define NZC_K(v) _mm256_set1_epi32((int)(v))
NZ_INL __m256 nzc_f(__m256i x) { return _mm256_castsi256_ps(x); }
NZ_INL __m256i nzc_i(__m256 x) { return _mm256_castps_si256(x); }

/* 32 bytes looked up in a 256-byte table */
NZ_INL __m256i nzc_lut(const uint8_t t[16][32], __m256i i)
{
    const __m256i* T = (const __m256i*)t;
    const __m256i k80 = _mm256_set1_epi8((char)0x80);
    const __m256i a = _mm256_or_si256(_mm256_and_si256(i, _mm256_set1_epi8(0x0F)), _mm256_and_si256(_mm256_slli_epi16(i, 3), k80));
    const __m256i b = _mm256_xor_si256(a, k80);   /* a: rows with bit 4 clear, b: set (the other gives 0) */
    const __m256i s5 = _mm256_slli_epi16(i, 2), s6 = _mm256_slli_epi16(i, 1);
#define NZC_TWO(k) _mm256_or_si256(_mm256_shuffle_epi8(T[k], a), _mm256_shuffle_epi8(T[(k) + 1], b))
#define NZC_FOUR(k) _mm256_blendv_epi8(NZC_TWO(k), NZC_TWO((k) + 2), s5)
    const __m256i l = _mm256_blendv_epi8(NZC_FOUR(0), NZC_FOUR(4), s6);
    const __m256i h = _mm256_blendv_epi8(NZC_FOUR(8), NZC_FOUR(12), s6);
#undef NZC_FOUR
#undef NZC_TWO
    return _mm256_blendv_epi8(l, h, i);
}

/* byte 4 o + i of each lane as the top byte of its word i */
static const uint8_t nzc_top[4][32] __attribute__((aligned(32))) = {
#define NZC_T(o) { 128, 128, 128, 4 * (o), 128, 128, 128, 4 * (o) + 1, 128, 128, 128, 4 * (o) + 2, 128, 128, 128, 4 * (o) + 3, \
                   128, 128, 128, 4 * (o), 128, 128, 128, 4 * (o) + 1, 128, 128, 128, 4 * (o) + 2, 128, 128, 128, 4 * (o) + 3 }
    NZC_T(0), NZC_T(1), NZC_T(2), NZC_T(3)
#undef NZC_T
};
/* the gradients' x, y, z by index, doubled: the top byte of 2.0, -2.0 or 0 */
static const uint8_t nzc_g[3][32] __attribute__((aligned(32))) = {
    { 0x40, 0xC0, 0x40, 0xC0, 0x40, 0xC0, 0x40, 0xC0, 0, 0, 0, 0, 0, 0, 0, 0,
        0x40, 0xC0, 0x40, 0xC0, 0x40, 0xC0, 0x40, 0xC0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 0x40, 0x40, 0xC0, 0xC0, 0, 0, 0, 0, 0x40, 0xC0, 0x40, 0xC0, 0x40, 0xC0, 0x40, 0xC0,
        0x40, 0x40, 0xC0, 0xC0, 0, 0, 0, 0, 0x40, 0xC0, 0x40, 0xC0, 0x40, 0xC0, 0x40, 0xC0 },
    { 0, 0, 0, 0, 0x40, 0x40, 0xC0, 0xC0, 0x40, 0x40, 0xC0, 0xC0, 0, 0x40, 0, 0xC0,
        0, 0, 0, 0, 0x40, 0x40, 0xC0, 0xC0, 0x40, 0x40, 0xC0, 0xC0, 0, 0x40, 0, 0xC0 },
};

/* the module's data the noise reads: the constants at 0x8430-0x84FF, the gradients at 0x8580, the permutation at
 * 0x8680 (512 big-endian words) */
NZ_INL int nzc_data_ok(const uint8_t* ls)
{
    static const uint32_t k_c[52] = {
        0xBF800000u, 0xBF800000u, 0, 0,                         0xBF800000u, 0, 0xBF800000u, 0,
        0x04050607u, 0x08090A0Bu, 0x0C0D0E0Fu, 0x10111213u,     0, 0xBF800000u, 0xBF800000u, 0,
        0xBF800000u, 0xBF800000u, 0xBF800000u, 0,               0x08090A0Bu, 0x0C0D0E0Fu, 0x10111213u, 0x14151617u,
        0x40C00000u, 0x40C00000u, 0x40C00000u, 0,               0x41700000u, 0x41700000u, 0x41700000u, 0,
        0x41200000u, 0x41200000u, 0x41200000u, 0,               0, 0x3F800000u, 0, 0,
        0, 0, 0, 0x3F800000u,                                   0x3F800000u, 0, 0, 0,
        0, 0, 0x3F800000u, 0 };
    const __m128i bs = NZ_BSWAP;
    __m128i d = _mm_setzero_si128();
    for (int i = 0; i < 13; i++)
        d = _mm_or_si128(d, _mm_xor_si128(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ls[0x8430 + 16 * i]), bs),
                                          _mm_loadu_si128((const __m128i*)&k_c[4 * i])));
    for (int i = 0; i < 16; i++) {
        const __m128i g = _mm_setr_epi32((int)((uint32_t)nzc_g[0][i] << 24), (int)((uint32_t)nzc_g[1][i] << 24),
                                         (int)((uint32_t)nzc_g[2][i] << 24), 0);
        /* +-1 is +-2 less one of the exponent's steps; 0 stays */
        const __m128i one = _mm_sub_epi32(g, _mm_andnot_si128(_mm_cmpeq_epi32(g, _mm_setzero_si128()), _mm_set1_epi32(0x00800000)));
        d = _mm_or_si128(d, _mm_xor_si128(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ls[0x8580 + 16 * i]), bs), one));
    }
    __m256i e = _mm256_setzero_si256();
    for (int r = 0; r < 16; r++)   /* a row of 16 entries: 64 bytes, twice */
        for (int h = 0; h < 2; h++) {
            const __m256i w = _mm256_slli_epi32(_mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)&nzc_perm[r][8 * h])), 24);
            const uint8_t* const p = &ls[0x8680 + 64 * r + 32 * h];
            e = _mm256_or_si256(e, _mm256_or_si256(_mm256_xor_si256(w, _mm256_loadu_si256((const __m256i*)p)),
                                                   _mm256_xor_si256(w, _mm256_loadu_si256((const __m256i*)(p + 1024)))));
        }
    return _mm_testz_si128(d, d) && _mm256_testz_si256(e, e);
}

/* the largest |v| << 1 */
NZ_INL __m128i nzc_max(__m128i acc, __m128i v) { return _mm_max_epu32(acc, _mm_add_epi32(v, v)); }

/* the cell's rows of m, a pixel each, from r88 r85 r83 r82 and the two matrices */
static __attribute__((noinline)) int nzc_rows(nzc_set* t, const spu_context* ctx, uint32_t n)
{
    static const uint8_t reg[12] = { 99, 107, 98, 108, 104, 103, 102, 101, 88, 85, 83, 82 };
    __m256 c[8];
    __m128i acc = _mm_setzero_si128();
    t->key_n = 0;
    for (int i = 0; i < 12; i++) {
        t->key[i] = ctx->gpr[reg[i]];
        acc = nzc_max(acc, nz_ld(&t->key[i]));
        if (i < 8) c[i] = _mm256_broadcast_ps((const __m128*)&t->key[i]);
    }
    __m256 a = _mm256_loadu2_m128((const float*)&t->key[9], (const float*)&t->key[8]);     /* r88 | r85 */
    __m256 b = _mm256_loadu2_m128((const float*)&t->key[11], (const float*)&t->key[10]);   /* r83 | r82 */
    __m256i big = _mm256_setzero_si256();
    const uint32_t px = n * 4u;
    /* the matrix whose columns are c[k..k + 3], by the rows in v */
#define NZC_S(v, i) _mm256_shuffle_ps(v, v, 0x55 * (i))
#define NZC_MUL(k, v) _mm256_fmadd_ps(c[(k) + 3], NZC_S(v, 3), _mm256_fmadd_ps(c[(k) + 2], NZC_S(v, 2), \
                      _mm256_fmadd_ps(c[(k) + 1], NZC_S(v, 1), _mm256_mul_ps(c[k], NZC_S(v, 0)))))
    float r[4][4] __attribute__((aligned(32)));
    for (uint32_t p = 0; p < px; p++) {
        if (p == px - 4u) {
            const __m256 a0 = _mm256_add_ps(a, _mm256_setzero_ps()), b0 = _mm256_add_ps(b, _mm256_setzero_ps());
            _mm256_storeu_ps((float*)&t->last[0], a0);
            _mm256_storeu_ps((float*)&t->last[2], b0);
        }
        const __m256 ma = NZC_MUL(4, a), mb = NZC_MUL(4, b);
        _mm256_store_ps(r[0], ma);
        _mm256_store_ps(r[2], mb);
        a = NZC_MUL(0, a);
        b = NZC_MUL(0, b);
        big = _mm256_max_epu32(big, _mm256_max_epu32(_mm256_max_epu32(_mm256_slli_epi32(nzc_i(ma), 1), _mm256_slli_epi32(nzc_i(mb), 1)),
                                                     _mm256_max_epu32(_mm256_slli_epi32(nzc_i(a), 1), _mm256_slli_epi32(nzc_i(b), 1))));
        for (int k = 0; k < 4; k++)
            for (int w = 0; w < 3; w++) t->m[k][w][p] = r[k][w];
    }
#undef NZC_MUL
#undef NZC_S
    acc = _mm_max_epu32(acc, _mm_max_epu32(_mm256_castsi256_si128(big), _mm256_extracti128_si256(big, 1)));
    if (nz_over(acc, 0x4E800000u))   /* 2^30 */
        return 0;
    for (int k = 0; k < 4; k++)
        for (int w = 0; w < 3; w++) {
            float lo = t->m[k][w][0], hi = lo;
            for (uint32_t p = 1; p < px; p++) {
                const float v = t->m[k][w][p];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            t->lo[k][w] = lo;
            t->hi[k][w] = hi;
            for (uint32_t p = px; p < ((px + 7u) & ~7u); p++) t->m[k][w][p] = t->m[k][w][px - 1u];
        }
    t->key_n = n;
    return 1;
}

typedef struct nzc_cell {
    uint32_t px;
    float c[4][4][3];                     /* step o: a, b, c, d by x, y, z */
    float scale[4], mul, add, lo, hi, amp;/* r24; lane 0 of r60, r59, r105, r106; r78's lane 0 */
    uint64_t rgb;                         /* a pixel's 8 bytes without the alpha */
    float sum[NZC_PX] __attribute__((aligned(32)));    /* in, and out */
    uint64_t out[NZC_PX] __attribute__((aligned(32)));
    float xyz[3][3];                      /* the last pass's first point at steps 0-2 */
    float res[3][NZC_PX] __attribute__((aligned(32))); /* the noise at steps 0-2 */
} nzc_cell;

/* every pixel of the cell. fast: a and b are zero and every |x| is in [1, 2^20). 0: a point out of range */
NZ_INL int nzc_run(nzc_cell* q, const nzc_set* t, const int fast)
{
    const __m256 one_m = _mm256_set1_ps(0.99999994f), half = _mm256_set1_ps(0.5f);
    const __m256 k6 = _mm256_set1_ps(6.0f), k15 = _mm256_set1_ps(-15.0f), k10 = _mm256_set1_ps(10.0f);
    __m256i big = _mm256_setzero_si256(), small = _mm256_set1_epi32(-1);
    for (uint32_t p = 0; p < q->px; p += 8) {
        __m256 f[4][3];                   /* the points' offsets in their lattice cubes */
        __m256i b[3];                     /* the cubes, a byte a point: lane l has pixels 4 l .. 4 l + 3 of each step */
        for (int w = 0; w < 3; w++) {
            const __m256 m0 = _mm256_loadu_ps(&t->m[0][w][p]), m1 = _mm256_loadu_ps(&t->m[1][w][p]);
            const __m256 m2 = _mm256_loadu_ps(&t->m[2][w][p]), m3 = _mm256_loadu_ps(&t->m[3][w][p]);
            __m256i v[4];
#pragma clang loop unroll(full)
            for (int o = 0; o < 4; o++) {
                const float (*k)[3] = q->c[o];
                __m256 x;
                if (fast) x = _mm256_mul_ps(m2, _mm256_broadcast_ss(&k[2][w]));
                else x = _mm256_fmadd_ps(m2, _mm256_broadcast_ss(&k[2][w]),
                                         _mm256_fmadd_ps(m1, _mm256_broadcast_ss(&k[1][w]), _mm256_mul_ps(m0, _mm256_broadcast_ss(&k[0][w]))));
                x = _mm256_fmadd_ps(m3, _mm256_broadcast_ss(&k[3][w]), x);
                if (!fast) {
                    const __m256i d = _mm256_slli_epi32(nzc_i(x), 1);
                    big = _mm256_max_epu32(big, d);
                    small = _mm256_min_epu32(small, _mm256_add_epi32(d, _mm256_set1_epi32(-1)));   /* 0 is allowed */
                }
                const __m256 y = _mm256_sub_ps(x, _mm256_and_ps(nzc_f(_mm256_srai_epi32(nzc_i(x), 31)), one_m));
                const __m256i i = _mm256_cvttps_epi32(y);
                f[o][w] = _mm256_sub_ps(x, _mm256_cvtepi32_ps(i));
                v[o] = _mm256_and_si256(i, NZC_K(0xFF));
                if (o < 3 && p + 8u >= q->px) {   /* the last block: the last pass's first point */
                    float l[8];
                    _mm256_storeu_ps(l, _mm256_add_ps(x, _mm256_setzero_ps()));
                    q->xyz[o][w] = l[q->px - 4u - p];
                }
            }
            b[w] = _mm256_packus_epi16(_mm256_packus_epi32(v[0], v[1]), _mm256_packus_epi32(v[2], v[3]));
        }
        /* the hashes */
        const __m256i u1 = _mm256_set1_epi8(1), n4 = _mm256_set1_epi8(0x0F);
        const __m256i A = _mm256_add_epi8(nzc_lut(nzc_perm, b[0]), b[1]);
        const __m256i B = _mm256_add_epi8(nzc_lut(nzc_perm, _mm256_add_epi8(b[0], u1)), b[1]);
        const __m256i h00 = nzc_lut(nzc_last, _mm256_add_epi8(nzc_lut(nzc_perm, A), b[2]));
        const __m256i h10 = nzc_lut(nzc_last, _mm256_add_epi8(nzc_lut(nzc_perm, B), b[2]));
        const __m256i h01 = nzc_lut(nzc_last, _mm256_add_epi8(nzc_lut(nzc_perm, _mm256_add_epi8(A, u1)), b[2]));
        const __m256i h11 = nzc_lut(nzc_last, _mm256_add_epi8(nzc_lut(nzc_perm, _mm256_add_epi8(B, u1)), b[2]));
        __m256i g[8][3];                  /* corner x + 2 y + 4 z: the gradients' bytes */
#define NZC_G(c, h) do { const __m256i l_ = _mm256_and_si256(h, n4), u_ = _mm256_and_si256(_mm256_srli_epi16(h, 4), n4); \
        for (int w = 0; w < 3; w++) { const __m256i G_ = _mm256_load_si256((const __m256i*)nzc_g[w]); \
            g[c][w] = _mm256_shuffle_epi8(G_, l_); g[(c) + 4][w] = _mm256_shuffle_epi8(G_, u_); } } while (0)
        NZC_G(0, h00); NZC_G(1, h10); NZC_G(2, h01); NZC_G(3, h11);
#undef NZC_G
        __m256 s = _mm256_load_ps(&q->sum[p]);
#pragma clang loop unroll(full)
        for (int o = 0; o < 4; o++) {
            const __m256i top = _mm256_load_si256((const __m256i*)nzc_top[o]);
            __m256 e[3][2], fade[3];
            for (int w = 0; w < 3; w++) {
                const __m256 u = f[o][w];
                e[w][0] = _mm256_mul_ps(u, half);
                e[w][1] = _mm256_sub_ps(e[w][0], half);
                fade[w] = _mm256_mul_ps(_mm256_mul_ps(_mm256_mul_ps(u, u), u),
                                        _mm256_fmadd_ps(u, _mm256_fmadd_ps(u, k6, k15), k10));
            }
#define NZC_E(c, w) nzc_f(_mm256_shuffle_epi8(g[c][w], top))
#define NZC_DOT(c) _mm256_fmadd_ps(e[2][(c) >> 2], NZC_E(c, 2), _mm256_fmadd_ps(e[1][(c) >> 1 & 1], NZC_E(c, 1), \
                                   _mm256_mul_ps(e[0][(c) & 1], NZC_E(c, 0))))
#define NZC_LERP(t, a, b) _mm256_fmadd_ps(t, _mm256_sub_ps(b, a), a)
            const __m256 d0 = NZC_DOT(0), d1 = NZC_DOT(1), x00 = NZC_LERP(fade[0], d0, d1);
            const __m256 d2 = NZC_DOT(2), d3 = NZC_DOT(3), x10 = NZC_LERP(fade[0], d2, d3);
            const __m256 y0 = NZC_LERP(fade[1], x00, x10);
            const __m256 d4 = NZC_DOT(4), d5 = NZC_DOT(5), x01 = NZC_LERP(fade[0], d4, d5);
            const __m256 d6 = NZC_DOT(6), d7 = NZC_DOT(7), x11 = NZC_LERP(fade[0], d6, d7);
            const __m256 y1 = NZC_LERP(fade[1], x01, x11);
            const __m256 r = NZC_LERP(fade[2], y0, y1);
#undef NZC_LERP
#undef NZC_DOT
#undef NZC_E
            if (o < 3) _mm256_store_ps(&q->res[o][p], r);
            s = _mm256_add_ps(s, r);
        }
        s = _mm256_add_ps(s, _mm256_setzero_ps());
        _mm256_store_ps(&q->sum[p], s);
        /* the alphas */
        const __m256 hi = _mm256_broadcast_ss(&q->hi), lo = _mm256_broadcast_ss(&q->lo);
        __m256 v = _mm256_fmadd_ps(_mm256_mul_ps(s, _mm256_broadcast_ps((const __m128*)q->scale)), _mm256_broadcast_ss(&q->mul), _mm256_broadcast_ss(&q->add));
        v = _mm256_blendv_ps(v, hi, _mm256_cmp_ps(v, hi, _CMP_GT_OQ));
        v = _mm256_blendv_ps(lo, v, _mm256_cmp_ps(v, lo, _CMP_GT_OQ));
        v = _mm256_mul_ps(_mm256_mul_ps(v, _mm256_broadcast_ss(&q->amp)), nzc_f(NZC_K(0x07800000)));
        v = _mm256_add_ps(v, _mm256_setzero_ps());
        const __m256i z = nzc_i(v);
        const __m256i h = _mm256_srli_epi32(_mm256_or_si256(_mm256_slli_epi32(z, 3), _mm256_and_si256(z, NZC_K(0x80000000u))), 16);
        const __m256i to = _mm256_setr_epi8(-1, -1, -1, -1, -1, -1, 1, 0, -1, -1, -1, -1, -1, -1, 9, 8,
                                            -1, -1, -1, -1, -1, -1, 1, 0, -1, -1, -1, -1, -1, -1, 9, 8);
        const __m256i rgb = _mm256_set1_epi64x((long long)q->rgb);
        _mm256_store_si256((__m256i*)&q->out[p], _mm256_or_si256(rgb, _mm256_shuffle_epi8(_mm256_cvtepu32_epi64(_mm256_castsi256_si128(h)), to)));
        _mm256_store_si256((__m256i*)&q->out[p + 4], _mm256_or_si256(rgb, _mm256_shuffle_epi8(_mm256_cvtepu32_epi64(_mm256_extracti128_si256(h, 1)), to)));
    }
    if (fast) return 1;
    /* |x| < 2^20, and 0 or at least 2^-100 */
    const __m256i top = NZC_K(0x49800000u << 1), least = NZC_K(0x0D800000u << 1);
    return _mm256_testz_si256(_mm256_xor_si256(_mm256_max_epu32(big, top), top), _mm256_set1_epi32(-1)) &&
           _mm256_testz_si256(_mm256_xor_si256(_mm256_min_epu32(small, least), least), _mm256_set1_epi32(-1));
}
static __attribute__((noinline)) int nzc_run_fast(nzc_cell* q, const nzc_set* t) { return nzc_run(q, t, 1); }
static __attribute__((noinline)) int nzc_run_any(nzc_cell* q, const nzc_set* t) { return nzc_run(q, t, 0); }

/* a and b zero, and the rows' ranges put every coordinate in 1 <= |x| < 2^20 */
NZ_INL int nzc_is_fast(const nzc_cell* q, const nzc_set* t)
{
    for (int o = 0; o < 4; o++)
        for (int w = 0; w < 3; w++) {
            const float c = q->c[o][2][w], d = q->c[o][3][w];
            if (q->c[o][0][w] != 0.0f || q->c[o][1][w] != 0.0f) return 0;
            const float p = c * t->lo[2][w], r = c * t->hi[2][w], s = d * t->lo[3][w], u = d * t->hi[3][w];
            const float lo = (p < r ? p : r) + (s < u ? s : u), hi = (p > r ? p : r) + (s > u ? s : u);
            /* the few roundings against these: far below 1/64 when |c m| and |d m| are below 2^15 */
            const float m = 32768.0f;
            if (!(p < m && p > -m && r < m && r > -m && s < m && s > -m && u < m && u > -m)) return 0;
            if (!(lo > 1.015625f || hi < -1.015625f)) return 0;
        }
    return 1;
}

NZ_INL int nzc_apart(uint32_t a, uint32_t an, uint32_t b, uint32_t bn) { return a + an <= b || b + bn <= a; }

/* every pass of the cell but the last ("entrada_segue" at 0x63B4): 1 done, 0 nothing written */
static int nz_cell_63b4(spu_context* ctx)
{
    static const uint8_t reg[12] = { 99, 107, 98, 108, 104, 103, 102, 101, 88, 85, 83, 82 };
    static const uint8_t creg[4][4] = { { 122, 123, 124, 121 }, { 120, 117, 118, 119 }, { 115, 116, 113, 114 }, { 112, 110, 111, 109 } };
    nzc_tls* const t = &t_nzc;
    t->armed = 0;
    uint8_t* const ls = ctx->ls;
    const uint32_t r1 = ctx->gpr[1]._u32[0], sum = ctx->gpr[125]._u32[0], out = ctx->gpr[100]._u32[0];
    /* the frame inside the store, above the noise's saves and apart from the module's tables; the arrays likewise */
    if ((r1 & 15u) || r1 < 0x9000u || r1 > SPU_LS_SIZE - 0xC00u || ((sum | out) & 15u)) return 0;
    const uint32_t n = nz_lw(ls, r1 + 0x870u, 0);
    if (nz_lw(ls, r1 + 0x9B0u, 0) || n < 2u || n > NZC_PASSES) return 0;
    if (sum < 0x9000u || out < 0x9000u || sum > SPU_LS_SIZE - n * 16u || out > SPU_LS_SIZE - n * 32u ||
        !nzc_apart(sum, n * 16u, out, n * 32u) || !nzc_apart(sum, n * 16u, r1 - 0x130u, 0xD30u) ||
        !nzc_apart(out, n * 32u, r1 - 0x130u, 0xD30u))
        return 0;
    {
        const __m128i d = _mm_xor_si128(nz_ld(&ctx->gpr[97]), NZ_K(0x00010203));   /* the loop's splat control */
        if (!_mm_testz_si128(d, d) || !nzc_data_ok(ls)) return 0;
    }
    /* the rows, kept or made */
    nzc_set* m = NULL;
    for (uint32_t s = 0; s < NZC_KEEP; s++) {
        const nzc_set* const e = &t->set[s];
        __m128i d = _mm_setzero_si128();
        if (e->key_n != n) continue;
        for (int i = 0; i < 12; i++) d = _mm_or_si128(d, _mm_xor_si128(nz_ld(&ctx->gpr[reg[i]]), nz_ld(&e->key[i])));
        if (_mm_testz_si128(d, d)) { m = &t->set[s]; break; }
    }
    if (!m) {
        m = &t->set[t->next];
        t->next = (t->next + 1u) % NZC_KEEP;
        if (!nzc_rows(m, ctx, n)) return 0;
    }

    nzc_cell q;
    q.px = n * 4u;
    __m128i acc = _mm_setzero_si128();
    for (int o = 0; o < 4; o++)
        for (int k = 0; k < 4; k++) {
            const __m128i v = nz_ld(&ctx->gpr[creg[o][k]]);
            acc = nzc_max(acc, v);
            float w[4];
            _mm_storeu_ps(w, nz_f(v));
            q.c[o][k][0] = w[0]; q.c[o][k][1] = w[1]; q.c[o][k][2] = w[2];
        }
    const __m128i bs = NZ_BSWAP;
    const __m128i r24 = _mm_shuffle_epi8(nz_raw(ls, r1 + 0x8E0u), bs), r60 = _mm_shuffle_epi8(nz_raw(ls, r1 + 0x8D0u), bs);
    const __m128i r59 = _mm_shuffle_epi8(nz_raw(ls, r1 + 0x8C0u), bs), r78 = _mm_shuffle_epi8(nz_raw(ls, r1 + 0x9C0u), bs);
    const __m128i r105 = nz_ld(&ctx->gpr[105]), r106 = nz_ld(&ctx->gpr[106]);
    acc = nzc_max(nzc_max(nzc_max(nzc_max(nzc_max(nzc_max(acc, r24), r60), r59), r78), r105), r106);
    for (uint32_t i = 0; i < n; i++) {
        const __m128i v = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ls[sum + 16u * i]), bs);
        acc = nzc_max(acc, v);
        _mm_store_si128((__m128i*)&q.sum[4u * i], v);
    }
    if (n & 1u) _mm_store_si128((__m128i*)&q.sum[4u * n], _mm_setzero_si128());
    if (nz_over(acc, 0x4B800000u)) return 0;   /* 2^24 */
    _mm_storeu_ps(q.scale, nz_f(r24));
    q.mul = _mm_cvtss_f32(nz_f(r60)); q.add = _mm_cvtss_f32(nz_f(r59)); q.amp = _mm_cvtss_f32(nz_f(r78));
    q.lo = _mm_cvtss_f32(nz_f(r105)); q.hi = _mm_cvtss_f32(nz_f(r106));
    q.rgb = (uint64_t)__builtin_bswap32(ctx->gpr[127]._u32[0]) | (uint64_t)__builtin_bswap32(ctx->gpr[127]._u32[1]) << 32;

    if (!(nzc_is_fast(&q, m) ? nzc_run_fast(&q, m) : nzc_run_any(&q, m))) return 0;

    /* all but the last pass to the store, and the state that pass starts from */
    const uint32_t k = n - 1u;
    for (uint32_t i = 0; i < k; i++)
        _mm_storeu_si128((__m128i*)&ls[sum + 16u * i], _mm_shuffle_epi8(_mm_load_si128((const __m128i*)&q.sum[4u * i]), bs));
    memcpy(&ls[out], q.out, k * 32u);
    nz_sw(ls, r1 + 0x9B0u, _mm_add_epi32(_mm_shuffle_epi8(nz_raw(ls, r1 + 0x9B0u), bs), NZ_K(k)));
    nz_st(&ctx->gpr[125], _mm_add_epi32(nz_ld(&ctx->gpr[125]), NZ_K(k * 16u)));
    nz_st(&ctx->gpr[100], _mm_add_epi32(nz_ld(&ctx->gpr[100]), NZ_K(k * 32u)));
    ctx->gpr[88] = m->last[0]; ctx->gpr[85] = m->last[1]; ctx->gpr[83] = m->last[2]; ctx->gpr[82] = m->last[3];
    for (int o = 0; o < 3; o++) {
        _mm_storeu_ps((float*)&t->res[o], _mm_add_ps(_mm_load_ps(&q.res[o][4u * k]), _mm_setzero_ps()));
        for (int w = 0; w < 3; w++) t->at[o][w] = q.xyz[o][w];
    }
    t->armed = 1;
    return 1;
}

/* 0x4930 called by the last pass: its result, when the cell has made it (calls 1-3); the fourth call runs */
static int nzc_served(spu_context* ctx)
{
    nzc_tls* const t = &t_nzc;
    if (!t->armed) return 0;
    const uint32_t link = ctx->gpr[0]._u32[0];
    const int o = link == 0x6898u ? 0 : link == 0x68B0u ? 1 : link == 0x68E0u ? 2 : -1;
    if (o < 0) { t->armed = 0; return 0; }
    if (memcmp(&ctx->gpr[3], t->at[o], 12)) return 0;
    ctx->gpr[3] = t->res[o];
    return 1;
}
/* 0x4930's hook, in place of nz_4930 */
static int nzc_4930(spu_context* ctx)
{
    if (SPU_X_IRQ(ctx) || ctx->host_depth == t_spu_direct.depth) return 0;
    return nzc_served(ctx) || nz_4930_body(ctx);
}
#else
static int nz_cell_63b4(spu_context* ctx) { (void)ctx; return 0; }
static int nzc_4930(spu_context* ctx) { (void)ctx; return 0; }
#endif

#endif
