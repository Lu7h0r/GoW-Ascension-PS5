/* RenJob12's culling in AVX2 (jobmod_c7742cdceab6, workload 12), beside its tiles and cells (rj12_tiles.h).
 *
 * The job takes a view (a box and six planes: a point and a direction each) and the scene's objects; an accepted object's
 * instances come in chunks of up to 32 (16 bytes each: a sphere, or a box packed into pairs of 16-bit numbers), and each
 * one is put into one of three lists or dropped. The view is then cut into regions, the lists' boxes are laid over a
 * region's grid of 8 x 8 x 4 cells, and the tiles look into the grid.
 *
 *   R12/9570  the scene's objects, 0x9570 to 0x99D8 with its calls (0x8550 the next object by the light's bits and its
 *             transfer, 0x6808 the box, 0x55D8 the six planes): the transfers one after another as before, the work on
 *             them four at a time.
 *   R12/A074  the instances of a chunk, 0xA074 to 0xA19C with its calls (0x6360 unpacks a box, 0x6808 and 0x55D8 test it):
 *             eight at a time, the planes as constants, no calls. The lifted code took the exact path twice an instance
 *             (spu__xs_fma_fix): 0x6360 scales a box by one over the group's extent, whose unused fourth number is 1 / 0;
 *             the native does not compute that number (the lifted code drops it as well).
 *   R12/B128  a region of the view, 0xB128 to 0xB710 / 0xB7D0 with its calls (0x55D8, 0x5980, 0x5ED0, 0x5D00, 0x5820, 0x5940,
 *   R12/B128e 0x6A80): the grid's cells against the planes, the boxes over the cells, the tiles. B128 is the first row's
 *             (inside 0xA770), B128e the later rows' (the function the lifter made of 0xB128): one native.
 *   R12/6A80  the tiles, for a region the native above gave back.
 *
 * The sums are the lifted code's, operation for operation, in the SPU's float mode, so the results are the same bits. A native
 * looks first and writes after: when a constant of the module, a place or a number is not as in the game (coordinates
 * below 2^40, directions below 2^20, so that no sum leaves the host's floats) it returns 0 and the lifted code runs. (A
 * region given back after its first writes is started again by the lifted code, which writes the same places first of all.)
 *
 * Left as they were: r2-r79 (no caller reads them after these pieces) and the frames below r1, which the lifted calls
 * fill and nothing reads again. Of r80-r127, by a walk over the module's branches and calls, these are not read again
 * before they are written:
 *   from 0xA19C on: r80-r86, r96, r99, r103, r114, r115, r117-r119
 *   from 0x99D8 on: r80-r90, r95-r98, r103, r104, r107, r109-r114, r117-r119, r126
 *   from 0xB710 and 0xB7D0 on: r80, r83-r92, r94-r96, r104-r106, r110, r113-r115 (from 0xB710 r81, r82, r93 and r108 as well)
 * The native writes those of them that cost nothing; the test leaves the rest out and compares all the others. The frame's link word
 * (r1 + 0x10) and r0 are as the lifted code's last call leaves them.
 * Off: GOWA_EDGE_OFF=R12, or live with the lab's "edge disable R12/A074". Test: tests/run_rj12_cull.sh. */
#ifndef GOWA_RJ12_CULL_H
#define GOWA_RJ12_CULL_H
#include "rj12_tiles.h"

#define R12_FAR40 0x53800000
#define R12_DIR20 0x49800000
static inline __m128 r12_reg(const spu_context* ctx, int r) { __m128 v; memcpy(&v, &ctx->gpr[r], 16); return v; }
static inline void r12_store(uint8_t* p, __m128 v)
{ _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(_mm_castps_si128(v), _mm_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3))); }
static inline void r12_be_out(uint8_t* p, uint32_t w) { w = __builtin_bswap32(w); memcpy(p, &w, 4); }
static inline void r12_be16_out(uint8_t* p, uint32_t w) { const uint16_t h = __builtin_bswap16((uint16_t)w); memcpy(p, &h, 2); }
/* a vector operation on a register: every word of it moves on */
static inline void r12_addi(spu_context* ctx, int r, uint32_t n) { for (int w = 0; w < 4; w++) ctx->gpr[r]._u32[w] += n; }
static inline void r12_splat(spu_context* ctx, int r, uint32_t v) { for (int w = 0; w < 4; w++) ctx->gpr[r]._u32[w] = v; }
static inline void r12_link(spu_context* ctx, int r, uint32_t v) { ctx->gpr[r]._u32[0] = v; for (int w = 1; w < 4; w++) ctx->gpr[r]._u32[w] = 0; }
static inline int r12_apart(uint32_t a, uint32_t an, uint32_t b, uint32_t bn) { return a + an <= b || b + bn <= a; }

/* six planes: a point and a direction each; at: which of a box's two ends lies further along it */
typedef struct r12_planes { float p[3][6], d[3][6]; uint8_t at[3][6]; } r12_planes;
static int r12_planes_in(r12_planes* o, const uint8_t* pt, const uint8_t* dir)
{
    __m128 P[6], D[6];
    for (int i = 0; i < 6; i++) { P[i] = r12_vec(pt + 16 * i); D[i] = r12_vec(dir + 16 * i); }
    if (!r12_small(P, 6, R12_FAR40) || !r12_small(D, 6, R12_DIR20)) return 0;
    for (int i = 0; i < 6; i++) {
        float p[4], d[4]; _mm_storeu_ps(p, P[i]); _mm_storeu_ps(d, D[i]);
        for (int c = 0; c < 3; c++) { o->p[c][i] = p[c]; o->d[c][i] = d[c]; o->at[c][i] = d[c] > 0.0f; }
    }
    return 1;
}

/* ---- the instances of a chunk ---- */
static __attribute__((noinline)) int rj12_items_a074(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    const u128* const g = ctx->gpr;
    const uint32_t r1 = g[1]._u32[0], items = g[82]._u32[0], view = g[94]._u32[0], first = g[81]._u32[0], n = g[85]._u32[0] - first, mask = g[86]._u32[0];
    const uint32_t pts = g[100]._u32[0], dirs = g[101]._u32[0];
    const uint32_t la = g[105]._u32[0], lb = g[107]._u32[0], lc = g[97]._u32[0], ia = g[88]._u32[0], ib = g[90]._u32[0], ic = g[89]._u32[0];
    if (n - 1 >= 64u || ((r1 | items | view | pts | dirs | la | lb | lc) & 15u) || ((ia | ib | ic) & 1u)) return 0;
    const uint32_t LIM = SPU_LS_SIZE - 0x480u;
    if (r1 > LIM || items > LIM || view > LIM || pts > LIM || dirs > LIM || la > LIM || lb > LIM || lc > LIM || ia > LIM || ib > LIM || ic > LIM || la < 0x1000u || ia < 0x1000u || r1 < 0x1000u) return 0;
    /* what it reads apart from what it writes */
    {
        const uint32_t w[6][2] = { { la - 16 * (n - 1), 16 * n }, { lb, 16 * n }, { lc, 16 * n }, { ia - 2 * (n - 1), 2 * n }, { ib, 2 * n }, { ic, 2 * n } };
        for (int i = 0; i < 6; i++)
            if (!r12_apart(w[i][0], w[i][1], items, 16 * n) || !r12_apart(w[i][0], w[i][1], r1 - 0x400u, 0x530u) || !r12_apart(w[i][0], w[i][1], pts, 96) ||
                !r12_apart(w[i][0], w[i][1], dirs, 96) || !r12_apart(w[i][0], w[i][1], view + 0x120u, 16) || w[i][0] < 0xE000u) return 0;
        if (!r12_apart(r1 - 0x400u, 0x530u, items, 16 * n) || !r12_apart(r1 - 0x400u, 0x530u, pts, 96) || !r12_apart(r1 - 0x400u, 0x530u, dirs, 96)) return 0;
    }
    static const uint32_t K470[4] = { 0, 0, 0, 0xFF7FFFFFu };
    for (int w = 0; w < 4; w++)
        if (g[84]._u32[w] != 0x00010203u || g[96]._u32[w] != (w == 3 ? ~0u : 0u) || r12_be(ls + 0xD470 + 4 * w) != K470[w] || r12_be(ls + 0xD690 + 4 * w) != 0x80000000u) return 0;
    r12_planes pl;
    if (!r12_planes_in(&pl, ls + pts, ls + dirs)) return 0;
    float M[4][4], lo_[4], hi_[4], acc[4][4];      /* acc: at r1 + 0x60: from (second test), from, to (second), to */
    {
        __m128 v[4], b[2] = { r12_reg(ctx, 87), r12_reg(ctx, 95) };
        for (int i = 0; i < 4; i++) { v[i] = r12_vec(ls + r1 + 0xE0 + 16 * i); _mm_storeu_ps(M[i], v[i]); }
        const __m128i mag = _mm_set1_epi32(0x7FFFFFFF);
        __m128i t = _mm_max_epi32(_mm_max_epi32(_mm_and_si128(_mm_castps_si128(v[0]), mag), _mm_and_si128(_mm_castps_si128(v[1]), mag)), _mm_and_si128(_mm_castps_si128(v[2]), mag));
        __m128i u = _mm_max_epi32(_mm_max_epi32(_mm_and_si128(_mm_castps_si128(b[0]), mag), _mm_and_si128(_mm_castps_si128(b[1]), mag)), _mm_and_si128(_mm_castps_si128(v[3]), mag));
        if (_mm_movemask_ps(_mm_castsi128_ps(_mm_and_si128(_mm_cmplt_epi32(t, _mm_set1_epi32(R12_DIR20)), _mm_cmplt_epi32(u, _mm_set1_epi32(R12_FAR40))))) != 15) return 0;
        _mm_storeu_ps(lo_, b[0]); _mm_storeu_ps(hi_, b[1]);
        for (int i = 0; i < 4; i++) for (int w = 0; w < 4; w++) {
            const uint32_t x = r12_be(ls + r1 + 0x60 + 16 * i + 4 * w), e = x >> 23 & 255;
            if (e == 255 || (e == 0 && x)) return 0;
            memcpy(&acc[i][w], &x, 4);
        }
    }
    const int spheres = ls[view + 0x12D] != 0;
    const __m256i vmask = _mm256_set1_epi32((int)mask), mag8 = _mm256_set1_epi32(0x7FFFFFFF), nil = _mm256_setzero_si256();
    const __m256i sw = _mm256_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3);
    const __m256i idx = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    float one = 0, S[4][4];                        /* S: box scale, box offset, one over the extent, minus the start over it */
    if (spheres) {
        const __m128 o = r12_reg(ctx, 116);
        one = _mm_cvtss_f32(_mm_shuffle_ps(o, o, 0xFF));
        uint32_t ob; memcpy(&ob, &one, 4); if ((ob & 0x7FFFFFFFu) >= R12_DIR20) return 0;
        __m256i top = nil;
        for (uint32_t i = 0; i < n; i += 8) {
            const __m256i valid = _mm256_cmpgt_epi32(_mm256_set1_epi32((int)(n - i)), idx);
            for (uint32_t k = 0; k < 8 && i + k < n; k += 2) {
                const __m256i q = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + items + 16 * (i + k))), sw);
                const __m256i off = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_shuffle_epi32(q, 0xFF), vmask), nil);
                const __m256i in = _mm256_permutevar8x32_epi32(valid, k == 0 ? _mm256_setr_epi32(0, 0, 0, 0, 1, 1, 1, 1) : k == 2 ? _mm256_setr_epi32(2, 2, 2, 2, 3, 3, 3, 3) : k == 4 ? _mm256_setr_epi32(4, 4, 4, 4, 5, 5, 5, 5) : _mm256_setr_epi32(6, 6, 6, 6, 7, 7, 7, 7));
                top = _mm256_max_epi32(top, _mm256_and_si256(_mm256_and_si256(_mm256_andnot_si256(off, q), mag8), in));
            }
        }
        if (_mm256_movemask_epi8(_mm256_cmpgt_epi32(top, _mm256_set1_epi32(R12_FAR40 - 1)))) return 0;
    } else {
        static const uint8_t reg[4] = { 103, 99, 110, 109 };
        __m128 v[4];
        for (int i = 0; i < 4; i++) { v[i] = r12_reg(ctx, reg[i]); _mm_storeu_ps(S[i], v[i]); }
        if (!r12_small(v, 4, R12_FAR40)) return 0;
    }

    const __m256 z8 = _mm256_setzero_ps(), sgn = _mm256_set1_ps(-0.0f);
    const __m256 q0 = _mm256_set1_ps(65535.0f), k16 = _mm256_set1_ps(65536.0f);
    __m256 A[4][4]; for (int i = 0; i < 4; i++) for (int c = 0; c < 4; c++) A[i][c] = _mm256_set1_ps(acc[i][c]);
    uint32_t na = 0, nb = 0, nc = 0, some = 0, hits = 0, last_in = 0;
    __m256 lastb[8]; uint32_t lastk = 0; union { __m256i v[4]; uint32_t w[4][8]; } out, lastout;
    for (uint32_t i = 0; i < n; i += 8) {
        __m256i X, Y, Z, W;
        {
            const uint8_t* const p = ls + items + 16 * i;     /* past the chunk's end: read, not used */
            const __m256i a0 = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)p), sw), a1 = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(p + 32)), sw);
            const __m256i a2 = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(p + 64)), sw), a3 = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(p + 96)), sw);
            const __m256i b0 = _mm256_permute2x128_si256(a0, a2, 0x20), b1 = _mm256_permute2x128_si256(a0, a2, 0x31), b2 = _mm256_permute2x128_si256(a1, a3, 0x20), b3 = _mm256_permute2x128_si256(a1, a3, 0x31);
            const __m256i u0 = _mm256_unpacklo_epi32(b0, b1), u1 = _mm256_unpacklo_epi32(b2, b3), u2 = _mm256_unpackhi_epi32(b0, b1), u3 = _mm256_unpackhi_epi32(b2, b3);
            X = _mm256_unpacklo_epi64(u0, u1); Y = _mm256_unpackhi_epi64(u0, u1); Z = _mm256_unpacklo_epi64(u2, u3); W = _mm256_unpackhi_epi64(u2, u3);
        }
        const uint32_t left = n - i, valid = left >= 8 ? 255u : (1u << left) - 1u;
        const __m256i fl = _mm256_and_si256(W, vmask);
        const uint32_t in = valid & ~(uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(fl, nil)));
        if (!in) continue;
        __m256 lo[4], hi[4];
        if (spheres) {
            const __m256 x = _mm256_castsi256_ps(X), y = _mm256_castsi256_ps(Y), z = _mm256_castsi256_ps(Z), r = _mm256_castsi256_ps(W), w1 = _mm256_set1_ps(one);
            for (int c = 0; c < 3; c++) {
                __m256 s = _mm256_mul_ps(_mm256_broadcast_ss(&M[0][c]), x);
                s = _mm256_fmadd_ps(_mm256_broadcast_ss(&M[1][c]), y, s);
                s = _mm256_fmadd_ps(_mm256_broadcast_ss(&M[2][c]), z, s);
                s = _mm256_add_ps(_mm256_fmadd_ps(_mm256_broadcast_ss(&M[3][c]), w1, s), z8);
                out.v[c] = _mm256_castps_si256(s);
                lo[c] = _mm256_add_ps(_mm256_sub_ps(s, r), z8); hi[c] = _mm256_add_ps(_mm256_add_ps(s, r), z8);
            }
            lo[3] = z8; hi[3] = _mm256_add_ps(_mm256_add_ps(r, r), z8);
        } else {
            /* an axis' word whole, and its low half, each over 2^31 (one rounding, as the SPU's unsigned conversion) */
            const __m256i q[3] = { X, Y, Z }; __m256 h[3], m[3];
            for (int c = 0; c < 3; c++) {
                const __m256 t = _mm256_cvtepi32_ps(_mm256_srli_epi32(q[c], 16)), l = _mm256_cvtepi32_ps(_mm256_and_si256(q[c], _mm256_set1_epi32(0xFFFF)));
                h[c] = _mm256_mul_ps(_mm256_mul_ps(_mm256_fmadd_ps(t, k16, l), _mm256_set1_ps(0x1p-31f)), _mm256_broadcast_ss(&S[0][c]));
                m[c] = _mm256_fmadd_ps(_mm256_mul_ps(l, _mm256_set1_ps(0x1p-15f)), _mm256_broadcast_ss(&S[0][c]), _mm256_broadcast_ss(&S[1][c]));
            }
            for (int c = 0; c < 4; c++) {
                const __m256 m0 = _mm256_broadcast_ss(&M[0][c]), m1 = _mm256_broadcast_ss(&M[1][c]), m2 = _mm256_broadcast_ss(&M[2][c]);
                const __m256 e = _mm256_add_ps(_mm256_andnot_ps(sgn, _mm256_mul_ps(h[2], m2)), _mm256_add_ps(_mm256_andnot_ps(sgn, _mm256_mul_ps(h[0], m0)), _mm256_andnot_ps(sgn, _mm256_mul_ps(h[1], m1))));
                const __m256 s = _mm256_add_ps(_mm256_fmadd_ps(m[2], m2, _mm256_fmadd_ps(m1, m[1], _mm256_mul_ps(m0, m[0]))), _mm256_broadcast_ss(&M[3][c]));
                hi[c] = _mm256_add_ps(_mm256_add_ps(s, e), z8); lo[c] = _mm256_add_ps(_mm256_sub_ps(s, e), z8);
            }
            for (int c = 0; c < 3; c++) {   /* packed again, over the group's extent */
                const __m256 a = _mm256_mul_ps(_mm256_fmadd_ps(hi[c], _mm256_broadcast_ss(&S[2][c]), _mm256_broadcast_ss(&S[3][c])), k16);
                const __m256 b = _mm256_mul_ps(_mm256_fmadd_ps(lo[c], _mm256_broadcast_ss(&S[2][c]), _mm256_broadcast_ss(&S[3][c])), k16);
                const __m256i ai = _mm256_cvttps_epi32(_mm256_min_ps(_mm256_max_ps(a, z8), q0)), bi = _mm256_cvttps_epi32(_mm256_min_ps(_mm256_max_ps(b, z8), q0));
                out.v[c] = _mm256_or_si256(_mm256_slli_epi32(ai, 16), bi);
            }
        }
        out.v[3] = W;
        some = 1; last_in = i + 31 - (uint32_t)__builtin_clz(in); lastk = last_in - i;
        for (int c = 0; c < 4; c++) { lastb[c] = lo[c]; lastb[4 + c] = hi[c]; }
        lastout = out;
        /* against the view's box: the first test, and the second, whose box reaches to the view box's far end in z */
        const __m256 rx = _mm256_broadcast_ss(&hi_[2]), hz2 = _mm256_max_ps(hi[2], rx);
        const __m256 cx = _mm256_sub_ps(_mm256_min_ps(hi[0], _mm256_broadcast_ss(&hi_[0])), _mm256_max_ps(lo[0], _mm256_broadcast_ss(&lo_[0])));
        const __m256 cy = _mm256_sub_ps(_mm256_min_ps(hi[1], _mm256_broadcast_ss(&hi_[1])), _mm256_max_ps(lo[1], _mm256_broadcast_ss(&lo_[1])));
        const __m256 lz = _mm256_max_ps(lo[2], _mm256_broadcast_ss(&lo_[2]));
        const __m256 cxy = _mm256_and_ps(_mm256_cmp_ps(cx, z8, _CMP_GT_OQ), _mm256_cmp_ps(cy, z8, _CMP_GT_OQ));
        const __m256 f1 = _mm256_castsi256_ps(_mm256_slli_epi32(fl, 31)), f2 = _mm256_castsi256_ps(_mm256_slli_epi32(fl, 30));
        __m256 t1 = _mm256_and_ps(cxy, _mm256_cmp_ps(_mm256_sub_ps(_mm256_min_ps(hi[2], rx), lz), z8, _CMP_GT_OQ));
        __m256 t2 = _mm256_and_ps(cxy, _mm256_cmp_ps(_mm256_sub_ps(_mm256_min_ps(hz2, rx), lz), z8, _CMP_GT_OQ));
        t1 = _mm256_and_ps(t1, f1); t2 = _mm256_and_ps(t2, f2);
        if (!((uint32_t)_mm256_movemask_ps(_mm256_or_ps(t1, t2)) & in)) continue;
        const __m256* const e[2] = { lo, hi };
        for (int k = 0; k < 6; k++) {
            const __m256 dz = _mm256_broadcast_ss(&pl.d[2][k]), pz = _mm256_broadcast_ss(&pl.p[2][k]);
            const __m256 sx = _mm256_mul_ps(_mm256_sub_ps(e[pl.at[0][k]][0], _mm256_broadcast_ss(&pl.p[0][k])), _mm256_broadcast_ss(&pl.d[0][k]));
            const __m256 sy = _mm256_mul_ps(_mm256_sub_ps(e[pl.at[1][k]][1], _mm256_broadcast_ss(&pl.p[1][k])), _mm256_broadcast_ss(&pl.d[1][k]));
            const __m256 s = _mm256_add_ps(sx, sy);
            t1 = _mm256_and_ps(t1, _mm256_cmp_ps(_mm256_add_ps(s, _mm256_mul_ps(_mm256_sub_ps(e[pl.at[2][k]][2], pz), dz)), z8, _CMP_GT_OQ));
            t2 = _mm256_and_ps(t2, _mm256_cmp_ps(_mm256_add_ps(s, _mm256_mul_ps(_mm256_sub_ps(pl.at[2][k] ? hz2 : lo[2], pz), dz)), z8, _CMP_GT_OQ));
        }
        t2 = _mm256_or_ps(t2, _mm256_and_ps(t1, f2));            /* inside the first: inside the second */
        /* f1, f2, t1, t2 by their sign bits: the words' other bits go no further */
        const uint32_t p1 = (uint32_t)_mm256_movemask_ps(t1) & in, p2 = (uint32_t)_mm256_movemask_ps(t2) & in;
        if (!(p1 | p2)) continue;
        hits = 1;
        const __m256i bit = _mm256_setr_epi32(1, 2, 4, 8, 16, 32, 64, 128);
        const __m256 v1 = _mm256_castsi256_ps(_mm256_cmpeq_epi32(_mm256_and_si256(_mm256_set1_epi32((int)p1), bit), bit)), v2 = _mm256_castsi256_ps(_mm256_cmpeq_epi32(_mm256_and_si256(_mm256_set1_epi32((int)p2), bit), bit));
        for (int c = 0; c < 4; c++) {
            const __m256 h2 = c == 2 ? hz2 : hi[c];
            A[0][c] = _mm256_min_ps(A[0][c], _mm256_blendv_ps(A[0][c], lo[c], v2)); A[1][c] = _mm256_min_ps(A[1][c], _mm256_blendv_ps(A[1][c], lo[c], v1));
            A[2][c] = _mm256_max_ps(A[2][c], _mm256_blendv_ps(A[2][c], h2, v2)); A[3][c] = _mm256_max_ps(A[3][c], _mm256_blendv_ps(A[3][c], hi[c], v1));
        }
        for (uint32_t b = p1 | p2; b; b &= b - 1) {
            const uint32_t k = (uint32_t)__builtin_ctz(b), at = first + i + k;
            uint8_t* q;
            if (!(p2 >> k & 1)) { q = ls + la - 16 * na; r12_be16_out(ls + ia - 2 * na, at); na++; }
            else if (!(p1 >> k & 1)) { q = ls + lb + 16 * nb; r12_be16_out(ls + ib + 2 * nb, at); nb++; }
            else { q = ls + lc + 16 * nc; r12_be16_out(ls + ic + 2 * nc, at); nc++; }
            for (int w = 0; w < 4; w++) r12_be_out(q + 4 * w, out.w[w][k]);
        }
    }
    if (some) {
        for (int w = 0; w < 4; w++) {
            r12_be_out(ls + r1 + 0x40 + 4 * w, ((const uint32_t*)&lastb[w])[lastk]); r12_be_out(ls + r1 + 0x30 + 4 * w, ((const uint32_t*)&lastb[4 + w])[lastk]);
            ctx->gpr[80]._u32[w] = lastout.w[w][lastk];
        }
        r12_link(ctx, 0, 0xA130); spu_ls_write128(ctx, r1 + 0x10, ctx->gpr[0]);     /* 0x6808 keeps it there */
    }
    if (hits) for (int i = 0; i < 4; i++) for (int c = 0; c < 4; c++) {
        __m128 a = _mm256_castps256_ps128(A[i][c]), b = _mm256_extractf128_ps(A[i][c], 1);
        a = i < 2 ? _mm_min_ps(a, b) : _mm_max_ps(a, b); b = _mm_movehl_ps(a, a); a = i < 2 ? _mm_min_ps(a, b) : _mm_max_ps(a, b); b = _mm_movehdup_ps(a); a = i < 2 ? _mm_min_ss(a, b) : _mm_max_ss(a, b);
        r12_be_out(ls + r1 + 0x60 + 16 * i + 4 * c, (uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(a)));
    }
    if (nb) {
        r12_be_out(ls + r1 + 0xAC, r12_be(ls + r1 + 0xAC) + nb);
        const __m128i q = r12_quad(ls + ((ib + 2 * (nb - 1)) & ~15u)); memcpy(&ctx->gpr[115], &q, 16);
    }
    if (nc) r12_be_out(ls + r1 + 0xB0, r12_be(ls + r1 + 0xB0) + nc);
    r12_splat(ctx, 83, r12_be(ls + items + 16 * (n - 1) + 12)); for (int w = 0; w < 4; w++) ctx->gpr[83]._u32[w] &= g[86]._u32[w];
    r12_addi(ctx, 81, n); r12_addi(ctx, 82, 16 * (n - 1));
    r12_addi(ctx, 105, 0u - 16 * na); r12_addi(ctx, 88, 0u - 2 * na); r12_addi(ctx, 107, 16 * nb); r12_addi(ctx, 90, 2 * nb); r12_addi(ctx, 97, 16 * nc); r12_addi(ctx, 89, 2 * nc);
    return 1;
}

/* ---- the tiles, the whole of 0x6A80 ----
 * What 0x6A80 does before its tile loop (the corners of 8 x 8 tiles on a near and a far plane, the directions between
 * them, the planes between tiles: 387 vectors) and after it (the depths' last form), around rj12_tiles_6f88. */
static inline __m128 r12_of(u128 v) { __m128 r; memcpy(&r, &v, 16); return r; }
static inline u128 r12_u(__m128 v) { u128 r; memcpy(&r, &v, 16); return r; }
static inline u128 r12_all(uint32_t w) { u128 r; for (int i = 0; i < 4; i++) r._u32[i] = w; return r; }
/* all four numbers of n vectors below a limit in magnitude */
static int r12_small4(const __m128* v, int n, uint32_t lim)
{
    __m128i top = _mm_setzero_si128(); const __m128i mag = _mm_set1_epi32(0x7FFFFFFF);
    for (int i = 0; i < n; i++) top = _mm_max_epi32(top, _mm_and_si128(_mm_castps_si128(v[i]), mag));
    return _mm_movemask_ps(_mm_castsi128_ps(_mm_cmplt_epi32(top, _mm_set1_epi32((int)lim)))) == 15;
}
static void r12_put(uint8_t* p, const __m128* v, int n)
{
    const __m256i sw = _mm256_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3);
    int i = 0;
    for (; i + 2 <= n; i += 2) _mm256_storeu_si256((__m256i*)(p + 16 * i), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)&v[i]), sw));
    if (i < n) r12_store(p + 16 * i, v[i]);
}
static __attribute__((noinline)) int rj12_tiles_6a80(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    u128* const g = ctx->gpr;
    const uint32_t r1 = g[1]._u32[0], views = g[6]._u32[0], ws = g[15]._u32[0], bx = g[3]._u32[0], objs = g[7]._u32[0];
    if (((r1 | views | ws | bx | objs) & 15u) || r1 < 0x3000u || r1 > SPU_LS_SIZE - 0x20u || views > SPU_LS_SIZE - 0xA0u || ws > SPU_LS_SIZE - 0x1830u || bx > SPU_LS_SIZE - 0x2000u || objs > SPU_LS_SIZE - 0x20u || ws < 0xE000u) return 0;
    const uint32_t f = r1 - 1424u;                                  /* the frame: its calls' go a little below it */
    if (!r12_apart(ws, 0x1830, f - 0x200u, 0x7B0u) || !r12_apart(ws, 0x1830, views, 0xA0) || !r12_apart(ws, 0x1830, bx, 0x2000) || !r12_apart(ws, 0x1830, objs, 0x20) ||
        !r12_apart(f - 0x200u, 0x7B0u, views, 0xA0) || !r12_apart(f - 0x200u, 0x7B0u, bx, 0x2000) || !r12_apart(f - 0x200u, 0x7B0u, objs, 0x20)) return 0;
    if (!r12_consts(ls)) return 0;
    for (uint32_t w = 0; w < 4; w++) if (r12_be(ls + 0xD700 + 4 * w) != (const uint32_t[]){ 0x04050607u, 0x08090A0Bu, 0x00010203u, 0x00010203u }[w]) return 0;
    __m128 V[8];
    for (int i = 0; i < 8; i++) V[i] = r12_vec(ls + views + 16 * i);
    const __m128 a11 = r12_of(g[11]), a12 = r12_of(g[12]), a13 = r12_of(g[13]), a14 = r12_of(g[14]);
    { const __m128 a[4] = { a11, a12, a13, a14 }; if (!r12_small4(V, 8, R12_FAR40) || !r12_small4(a, 4, R12_FAR40)) return 0; }

    const __m128 z4 = _mm_setzero_ps(), sgn = _mm_set1_ps(-0.0f), one = _mm_set1_ps(1.0f), half = _mm_set1_ps(0.5f);
    __m128 P[162], N[84], C[74], R[74];
    {
        const __m128 e0 = _mm_sub_ps(V[0], V[4]), e1 = _mm_sub_ps(V[1], V[7]), e2 = _mm_sub_ps(V[5], V[6]), e3 = _mm_sub_ps(V[2], V[3]);
        for (int x = 0; x < 9; x++) {
            const __m128 u = _mm_set1_ps((float)x * 0.125f);
            const __m128 n0 = _mm_fmadd_ps(e3, u, V[3]), n1 = _mm_fmadd_ps(e0, u, V[4]), f0 = _mm_fmadd_ps(e2, u, V[6]), f1 = _mm_fmadd_ps(e1, u, V[7]);
            const __m256 d = _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_sub_ps(n1, n0)), _mm_sub_ps(f1, f0), 1), o = _mm256_insertf128_ps(_mm256_castps128_ps256(n0), f0, 1);
            for (int y = 0; y < 8; y++) {
                const __m256 q = _mm256_add_ps(_mm256_fmadd_ps(d, _mm256_set1_ps((float)y * 0.125f), o), _mm256_setzero_ps());
                P[9 * y + x] = _mm256_castps256_ps128(q); P[81 + 9 * y + x] = _mm256_extractf128_ps(q, 1);
            }
            P[72 + x] = _mm_add_ps(n1, z4); P[153 + x] = _mm_add_ps(f1, z4);
        }
    }
    for (int i = 0; i < 81; i += 4) {   /* near to far, of length one: four at a time */
        const int n = i + 4 <= 81 ? 4 : 81 - i;
        __m128 d[4], s[4], l;
        for (int k = 0; k < 4; k++) { const int j = i + (k < n ? k : 0); d[k] = _mm_sub_ps(P[81 + j], P[j]); s[k] = _mm_mul_ps(d[k], d[k]); }
        { __m128 a = s[0], b = s[1], c = s[2], e = s[3]; _MM_TRANSPOSE4_PS(a, b, c, e); (void)e; l = _mm_add_ps(_mm_add_ps(_mm_add_ps(a, b), c), z4); }
        const u128 q = r12_u(l); const __m128 r = r12_of(spu_fi(q, spu_frsqest(q)));
        const __m128 far = _mm_cmpgt_ps(l, _mm_castsi128_ps(_mm_set1_epi32(0x0DA2425F)));
        const __m128 k1 = _mm_fmadd_ps(_mm_fnmadd_ps(l, _mm_mul_ps(r, r), one), _mm_mul_ps(r, half), r);
        const __m128 w0 = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0));
        { float kk[4]; uint32_t ff_[4]; _mm_storeu_ps(kk, k1); _mm_storeu_ps((float*)ff_, far);
          for (int k = 0; k < n; k++) N[i + k] = _mm_and_ps(_mm_add_ps(ff_[k] ? _mm_mul_ps(d[k], _mm_set1_ps(kk[k])) : d[k], z4), w0); }
    }
    {
        const __m256 w0 = _mm256_castsi256_ps(_mm256_setr_epi32(-1, -1, -1, 0, -1, -1, -1, 0)), z8 = _mm256_setzero_ps();
#define R12_YZX(v) _mm256_shuffle_ps(v, v, _MM_SHUFFLE(3, 0, 2, 1))
#define R12_CROSS(o, pa, pb) do { const __m256 a = _mm256_loadu_ps((const float*)(pa)), b = _mm256_loadu_ps((const float*)(pb)); \
                                  const __m256 t = _mm256_fnmadd_ps(b, R12_YZX(a), _mm256_mul_ps(a, R12_YZX(b))); \
                                  _mm256_storeu_ps((float*)(o), _mm256_and_ps(_mm256_add_ps(R12_YZX(t), z8), w0)); } while (0)
        N[81] = N[82] = N[83] = z4;
        for (int i = 0; i < 72; i += 2) R12_CROSS(&C[i], &N[i], &N[i + 9]);
        for (int y = 0; y < 9; y++) for (int x = 0; x < 8; x += 2) R12_CROSS(&R[8 * y + x], &N[9 * y + x], &N[9 * y + x + 1]);
#undef R12_CROSS
#undef R12_YZX
    }
    r12_put(ls + ws, P, 162); r12_put(ls + ws + 2592, R, 72); r12_put(ls + ws + 3744, C, 72); r12_put(ls + ws + 4896, N, 81);
    /* what the tile loop reads of the frame */
    {
        const u128 five = r12_all(0x40A00000u), r = spu_fi(five, spu_frest(five));
        for (uint32_t k = 1; k < 5; k++) {
            const u128 n = r12_u(_mm_set1_ps((float)k)), a = spu_fm(n, r);
            spu_ls_write128(ctx, f + 0x60 + 16 * k, spu_fma(spu_fnms(a, five, n), r, a));
        }
        spu_ls_write128(ctx, f + 0xB0, r12_all(0x3F800000u));
    }
    static const struct { uint16_t at; uint8_t reg; } kept[] = { { 0x1A0, 6 }, { 0x210, 15 }, { 0x180, 4 }, { 0x190, 5 }, { 0x1B0, 7 }, { 0x1C0, 8 }, { 0x1D0, 9 }, { 0x1E0, 10 }, { 0x1F0, 13 }, { 0x200, 14 } };
    for (unsigned i = 0; i < sizeof kept / sizeof kept[0]; i++) spu_ls_write128(ctx, f + kept[i].at, g[kept[i].reg]);
    const __m128 n11 = _mm_xor_ps(a11, sgn);
    r12_store(ls + f + 0x220, _mm_add_ps(_mm_sub_ps(_mm_xor_ps(a12, sgn), n11), z4));
    static const uint8_t used[] = { 1, 95, 105, 106, 112, 114, 116, 117, 119, 125, 127 };
    u128 was[sizeof used];
    for (unsigned i = 0; i < sizeof used; i++) was[i] = g[used[i]];
    r12_addi(ctx, 1, 0u - 1424u); g[95] = g[3]; g[106] = g[15]; g[105] = g[15]; r12_addi(ctx, 105, 4896); g[112] = g[15]; r12_addi(ctx, 112, 1296);
    g[114] = g[125] = g[127] = r12_all(0); g[116] = g[117] = r12_all(0x3E000000u); g[119] = r12_all(0x3F000000u);
    const int ok = rj12_tiles_6f88(ctx);
    const uint32_t count = g[127]._u32[0];
    for (unsigned i = 0; i < sizeof used; i++) g[used[i]] = was[i];
    if (!ok) return 0;
    /* the depths: over the view's, 0..1, a little outwards */
    {
        const u128 s16 = r12_u(_mm_xor_ps(_mm_shuffle_ps(a13, a13, 0), sgn)), s14 = r12_u(_mm_shuffle_ps(a14, a14, 0)), s118 = r12_u(_mm_shuffle_ps(n11, n11, 0)), u1 = r12_all(0x3F800000u), h = r12_all(0x3F000000u), nil = r12_all(0), eps = r12_all(0x34000000u);
        for (uint32_t i = 0; i < count; i += 2) {
            uint8_t* const p = ls + ws + 4896 + 16 * i; const int two = i + 1 < count;
            u128 d; d._u32[0] = r12_be(p + 8); d._u32[1] = r12_be(p + 12); d._u32[2] = r12_be(p + (two ? 24 : 8)); d._u32[3] = r12_be(p + (two ? 28 : 12));
            const u128 a = spu_fa(s118, d), n = spu_fma(a, s16, s14), r = spu_fi(a, spu_frest(a)), q = spu_fma(spu_fma(spu_fnms(r, a, u1), r, r), n, nil), t = spu_fma(q, h, h);
            const u128 lo = spu_fs(t, eps), hi = spu_fa(t, eps), l = spu_selb(nil, lo, spu_fcgt(lo, nil)), m = spu_selb(hi, u1, spu_fcgt(hi, u1));
            r12_be_out(p + 8, l._u32[0]); r12_be_out(p + 12, m._u32[1]);
            if (two) { r12_be_out(p + 24, l._u32[2]); r12_be_out(p + 28, m._u32[3]); }
        }
    }
    spu_ls_write128(ctx, r1 + 0x10, g[0]);
    r12_splat(ctx, 3, count);
    return 1;
}

/* ---- a region of the view: 0xB128 to 0xB710, with its calls ----
 * The region's grid (8 x 8 x 4 cells): which cells the six planes let through (0xB208, a call of 0x55D8 a cell), the boxes
 * of the drawn things over them (0x5980, rj12_tiles.h), the cells with nothing in them out (0x5ED0), then every instance
 * the light reaches laid over the cells that are left (0x5D00, 0x5820 and 0x5940 a cell): a second grid of boxes, and a bit an
 * instance that touches one; the cells nothing touches out (0x5ED0), and the tiles (0x6A80, above).
 * Returns 1: on at 0xB710 (nothing in it), 2: at 0xB7D0 (tiles to draw), 3: at 0xB6A8 (the tiles declined). */
static __attribute__((noinline)) int rj12_region_b128(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    u128* const g = ctx->gpr;
    const uint32_t r1 = g[1]._u32[0], ws = g[100]._u32[0], view = g[101]._u32[0], bits = g[107]._u32[0];
    const uint32_t LISTS = ws + 0x2160, LISTS_END = ws + 0x22160, GA = ws + 0x2A8A0, GB = ws + 0x2C8A0;
    /* the places, as the job lays them out */
    if (((r1 | ws | view) & 15u) || ws < 0xD800u || ws > 0x12000u || r1 < ws + 0x2F000u || r1 > SPU_LS_SIZE - 0x6D0u || view > SPU_LS_SIZE - 0x140u || view < r1) return 0;
    if (g[102]._u32[0] != ws + 0x221E0u || g[103]._u32[0] != ws + 0x22160u || bits != r1 + 496u) return 0;
    const uint32_t masks = r12_be(ls + r1 + 0x6A0), full = r12_be(ls + r1 + 0x6B0), z0 = r12_be(ls + r1 + 0x650), z1 = r12_be(ls + r1 + 0x660), at109 = g[109]._u32[0];
    if (masks != r1 + 80u || full != r1 + 112u || z0 > SPU_LS_SIZE - 16u || z1 > SPU_LS_SIZE - 16u || at109 > SPU_LS_SIZE - 32u) return 0;
    if (!r12_apart(z0 & ~15u, 16, GA, 0x4000) || !r12_apart(z1 & ~15u, 16, GA, 0x4000) || !r12_apart(at109 & ~15u, 32, GA, 0x4000) || !r12_apart(at109 & ~15u, 32, r1 - 0xA00u, 0xA00u + 0x5F0u) ||
        !r12_apart(z0 & ~15u, 16, r1 - 0xA00u, 0xA00u + 0x5F0u) || !r12_apart(z1 & ~15u, 16, r1 - 0xA00u, 0xA00u + 0x5F0u)) return 0;
    for (int w = 0; w < 4; w++) {
        static const uint32_t K[4][4] = { { 0, 0, 0x3F800000u, 0 }, { 0x7F7FFFFFu, 0x7F7FFFFFu, 0x7F7FFFFFu, 0 }, { 0xFF7FFFFFu, 0xFF7FFFFFu, 0xFF7FFFFFu, 0 }, { 0, 0, 0, 1 } };
        if (r12_be(ls + 0xD4A0 + 4 * w) != K[0][w] || r12_be(ls + 0xD510 + 4 * w) != K[1][w] || r12_be(ls + 0xD520 + 4 * w) != K[2][w] || r12_be(ls + 0xD570 + 4 * w) != K[3][w]) return 0;
        for (int i = 0; i < 3; i++) if (g[97 + i]._u32[w] != ((int)w == i ? 0x00010203u : 0x10111213u + 0x04040404u * (uint32_t)w)) return 0;
    }
    if (!r12_consts(ls)) return 0;
    const uint32_t e2 = r12_be(ls + ws + 0x2A880), b3 = r12_be(ls + ws + 0x2A888 + 8 - (0x2A888 & 15)), e3 = r12_be(ls + ws + 0x2A884 + 4 - (0x2A884 & 15)), b1 = r12_be(ls + ws + 0x2A88C + 12 - (0x2A88C & 15));
    if (((e2 | b3 | e3 | b1) & 15u) || e2 < LISTS || e2 > LISTS_END || b3 < LISTS || e3 < b3 || e3 > LISTS_END || b1 < LISTS || b1 > ws + 0x22150u) return 0;
    r12_planes pl;
    if (!r12_planes_in(&pl, ls + g[103]._u32[0], ls + g[102]._u32[0])) return 0;

    /* the region's box, a cell's size and one over it */
    u128 org, end, cell, inv;
    {
        const u128 r125 = g[125];
        const uint32_t w = g[120]._u32[0] < g[112]._u32[0] ? g[120]._u32[0] : g[112]._u32[0];
        const u128 x0 = spu_fm(spu_csflt(r12_all(g[119]._u32[0]), 155), r125), x1 = spu_fm(spu_csflt(r12_all(g[119]._u32[0] + 12u + w), 155), r125);
        const u128 y0 = spu_fm(r12_all(g[124]._u32[0]), r125), y1 = spu_fm(r12_all(g[123]._u32[0]), r125);
        u128 a, b, k;
        a._u32[0] = x0._u32[0]; a._u32[1] = y0._u32[0]; a._u32[2] = r12_be(ls + (z0 & ~15u) + 8); a._u32[3] = 0;
        end._u32[0] = x1._u32[0]; end._u32[1] = y1._u32[0]; end._u32[2] = r12_be(ls + (z1 & ~15u) + 8); end._u32[3] = 0;
        for (int i = 0; i < 4; i++) { b._u32[i] = r12_be(ls + 0xD4A0 + 4 * i); k._u32[i] = r12_be(ls + 0xD530 + 4 * i); }
        org = spu_fs(a, b); cell = spu_fma(spu_fs(end, org), k, r12_all(0));
        const u128 e = spu_fi(cell, spu_frest(cell));
        inv = spu_fa(spu_fma(spu_fnms(e, cell, r12_all(0x3F800000u)), e, e), r12_all(0));
    }
    const __m128 vo = r12_of(org), ve = r12_of(end), vc = r12_of(cell), vi = r12_of(inv), z4 = _mm_setzero_ps();
    const __m128 BS = r12_vec(ls + ws + 0x2A860), BO = r12_vec(ls + ws + 0x2A870), ext = _mm_sub_ps(ve, vo);
    { const __m128 v[5] = { vo, ve, vc, BS, BO }; if (!r12_small4(v, 5, R12_FAR40) || !r12_small(&vi, 1, R12_DIR20)) return 0; }
    if ((_mm_movemask_ps(_mm_cmpgt_ps(vi, z4)) & 7) != 7 || (_mm_movemask_ps(_mm_cmplt_ps(_mm_mul_ps(ext, vi), _mm_set1_ps(16.0f))) & 7) != 7) return 0;
    const uint32_t farz = g[127]._u32[2];
    if ((farz & 0x7FFFFFFFu) >= R12_FAR40 || ((farz & 0x7F800000u) == 0 && farz)) return 0;
    const int spheres = ls[view + 0x12D] != 0;
    const uint32_t n2 = (e2 - LISTS) >> 4, n3 = (e3 - b3) >> 4, i3 = (b3 - LISTS) >> 4;
    if (spheres) for (int k = 0; k < 2; k++) {
        const uint8_t* const p = ls + (k ? b3 : LISTS); const uint32_t n = k ? n3 : n2;
        __m128i top = _mm_setzero_si128(); const __m128i mag = _mm_set1_epi32(0x7FFFFFFF);
        for (uint32_t i = 0; i < n; i++) top = _mm_max_epi32(top, _mm_and_si128(r12_quad(p + 16 * i), mag));
        if (_mm_movemask_ps(_mm_castsi128_ps(_mm_cmplt_epi32(top, _mm_set1_epi32(R12_FAR40)))) != 15) return 0;
    }

    /* the cells inside the planes (a cell's corners by axis: 8 x, 8 y, 4 z a plane) */
    uint64_t want[4];
    {
        float o[4], c[4]; _mm_storeu_ps(o, vo); _mm_storeu_ps(c, vc);
        float tx[6][8] __attribute__((aligned(32))), ty[6][8], tz[6][4];
        for (int a = 0; a < 3; a++) {
            const __m256 lo = _mm256_fmadd_ps(_mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7), _mm256_set1_ps(c[a]), _mm256_set1_ps(o[a])), hi = _mm256_add_ps(lo, _mm256_set1_ps(c[a]));
            for (int k = 0; k < 6; k++) {
                const __m256 t = _mm256_mul_ps(_mm256_sub_ps(pl.at[a][k] ? hi : lo, _mm256_set1_ps(pl.p[a][k])), _mm256_set1_ps(pl.d[a][k]));
                if (a == 0) _mm256_store_ps(tx[k], t); else if (a == 1) _mm256_storeu_ps(ty[k], t); else _mm_storeu_ps(tz[k], _mm256_castps256_ps128(t));
            }
        }
        uint8_t m[4][8]; memset(m, 0xFF, sizeof m);
        const __m256 z8 = _mm256_setzero_ps();
        for (int k = 0; k < 6; k++) {
            const __m256 x = _mm256_load_ps(tx[k]), a = _mm256_broadcast_ss(&tz[k][0]), b = _mm256_broadcast_ss(&tz[k][1]), d = _mm256_broadcast_ss(&tz[k][2]), e = _mm256_broadcast_ss(&tz[k][3]);
            for (int y = 0; y < 8; y++) {
                const __m256 s = _mm256_add_ps(x, _mm256_broadcast_ss(&ty[k][y]));
                m[0][y] &= (uint8_t)_mm256_movemask_ps(_mm256_cmp_ps(_mm256_add_ps(s, a), z8, _CMP_GT_OQ)); m[1][y] &= (uint8_t)_mm256_movemask_ps(_mm256_cmp_ps(_mm256_add_ps(s, b), z8, _CMP_GT_OQ));
                m[2][y] &= (uint8_t)_mm256_movemask_ps(_mm256_cmp_ps(_mm256_add_ps(s, d), z8, _CMP_GT_OQ)); m[3][y] &= (uint8_t)_mm256_movemask_ps(_mm256_cmp_ps(_mm256_add_ps(s, e), z8, _CMP_GT_OQ));
            }
        }
        memcpy(want, m, sizeof want);
    }
    /* from here it writes: what the lifted code writes first of all as well */
    {
        const __m256i init = _mm256_loadu_si256((const __m256i*)(ls + 0xD510)), nil = _mm256_setzero_si256();
        for (uint32_t i = 0; i < 0x4000; i += 64) { _mm256_storeu_si256((__m256i*)(ls + GA + i), init); _mm256_storeu_si256((__m256i*)(ls + GA + i + 32), init); }
        _mm256_storeu_si256((__m256i*)(ls + full), nil);
        for (uint32_t i = 0; i < 1024; i += 32) _mm256_storeu_si256((__m256i*)(ls + bits + i), nil);
    }
#define R12_MASKS_OUT(m) do { const uint64_t o_[4] = { __builtin_bswap64((m)[1]), __builtin_bswap64((m)[0]), __builtin_bswap64((m)[3]), __builtin_bswap64((m)[2]) }; memcpy(ls + masks, o_, 32); } while (0)
    R12_MASKS_OUT(want);
    g[93] = org; g[108] = end; g[83] = cell; g[105] = inv; g[104] = g[100]; r12_addi(ctx, 104, 0x2A8A0); g[106] = g[100]; r12_addi(ctx, 106, 0x2C8A0);
    for (int k = 0; k < 2; k++) {
        const uint32_t from = k ? b3 : b1 + 16, n = k ? n3 : (ws + 0x22150u - b1) >> 4;
        r12_link(ctx, 0, k ? 0xB3F0 : 0xB378); r12_splat(ctx, 3, n); r12_splat(ctx, 4, from); g[5] = g[104]; g[6] = r12_u(BS); g[7] = r12_u(BO); g[8] = org; g[9] = end; g[10] = cell; g[11] = inv;
        r12_splat(ctx, 12, 8); r12_splat(ctx, 13, 8); r12_splat(ctx, 14, 4); r12_splat(ctx, 17, full); r12_splat(ctx, 18, spheres ? 1 : 0);
        for (int i = 0; i < 2; i++) { g[15 + i]._u32[0] = (uint32_t)(want[2 * i + 1] >> 32); g[15 + i]._u32[1] = (uint32_t)want[2 * i + 1]; g[15 + i]._u32[2] = (uint32_t)(want[2 * i] >> 32); g[15 + i]._u32[3] = (uint32_t)want[2 * i]; }
        if (!rj12_cells_5980(ctx)) return 0;
    }
    /* the cells with something in them; their boxes as from, -to */
    __m256 A[256], B[256];
    const __m256 flip = _mm256_setr_ps(0.0f, 0.0f, 0.0f, 0.0f, -0.0f, -0.0f, -0.0f, -0.0f);
    const __m256i sw = _mm256_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3);
    const __m256 none = _mm256_xor_ps(_mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + 0xD510)), sw)), flip);
    for (uint32_t z = 0; z < 4; z++) for (uint64_t b = want[z]; b; b &= b - 1) {
        const uint32_t i = 64 * z + (uint32_t)__builtin_ctzll(b);
        const __m256 q = _mm256_xor_ps(_mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + GA + 32 * i)), sw)), flip);
        /* from - to above zero on some axis: empty (from + -to, one half on the other) */
        const __m128 e = _mm_add_ps(_mm256_castps256_ps128(q), _mm256_extractf128_ps(q, 1));
        if (_mm_movemask_ps(_mm_cmpgt_ps(e, z4)) & 7) want[z] &= ~(b & -b);
        A[i] = q; B[i] = none;
    }
    /* the instances over them */
    uint64_t touched[4] = { 0, 0, 0, 0 };
    if (want[0] | want[1] | want[2] | want[3]) {
        r12_axes ax; r12_make_axes(&ax);
        const __m128i last = _mm_setr_epi32(7, 7, 3, 0), lo16 = _mm_set1_epi32(0xFFFF);
        const __m128 fz = _mm_castsi128_ps(_mm_set1_epi32((int)farz)), sgn = _mm_set1_ps(-0.0f);
        for (int k = 0; k < 2; k++) {
            const uint8_t* const p = ls + (k ? b3 : LISTS); const uint32_t n = k ? n3 : n2, base = k ? i3 : 0;
            for (uint32_t i = 0; i < n; i++) {
                __m128 mx, mn;
                const __m128i q = r12_quad(p + 16 * i);
                if (spheres) { const __m128 s = _mm_castsi128_ps(q), w = _mm_shuffle_ps(s, s, 0xFF); mx = _mm_add_ps(s, w); mn = _mm_add_ps(_mm_sub_ps(s, w), z4); }
                else {
                    const __m128 h = _mm_cvtepi32_ps(_mm_srli_epi32(q, 16)), l = _mm_cvtepi32_ps(_mm_and_si128(q, lo16));
                    mx = _mm_fmadd_ps(_mm_mul_ps(_mm_fmadd_ps(h, _mm_set1_ps(65536.0f), l), _mm_set1_ps(0x1p-31f)), BS, BO);
                    mn = _mm_add_ps(_mm_fmadd_ps(_mm_mul_ps(l, _mm_set1_ps(0x1p-15f)), BS, BO), z4);
                }
                mx = _mm_blend_ps(_mm_add_ps(mx, z4), fz, 4);           /* as far in z as the light goes */
                const __m128 hi = _mm_min_ps(_mm_sub_ps(mx, vo), ext), lo = _mm_max_ps(_mm_sub_ps(mn, vo), z4);
                if ((_mm_movemask_ps(_mm_cmpgt_ps(_mm_sub_ps(hi, lo), z4)) & 7) != 7) continue;
                const __m128i ih = _mm_min_epi32(_mm_cvttps_epi32(_mm_mul_ps(hi, vi)), last), il = _mm_cvttps_epi32(_mm_mul_ps(lo, vi));
                const uint64_t hxy = (uint64_t)_mm_cvtsi128_si64(ih), lxy = (uint64_t)_mm_cvtsi128_si64(il);
                const uint64_t m = ax.xa[lxy & 15] & ax.xb[hxy & 7] & ax.ya[lxy >> 32 & 15] & ax.yb[hxy >> 32 & 7];
                const int zh = _mm_extract_epi32(ih, 2);
                const __m256 box = _mm256_insertf128_ps(_mm256_castps128_ps256(mn), _mm_xor_ps(mx, sgn), 1);
                uint64_t any = 0;
                for (int z = _mm_extract_epi32(il, 2); z <= zh; z++) for (uint64_t b = m & want[z]; b; b &= b - 1) {
                    const uint32_t c = 64 * (uint32_t)z + (uint32_t)__builtin_ctzll(b);
                    const __m256 t = _mm256_max_ps(box, A[c]);          /* the part in the cell's box: empty where from is above to */
                    if (_mm_movemask_ps(_mm_cmpgt_ps(_mm256_castps256_ps128(t), _mm_xor_ps(_mm256_extractf128_ps(t, 1), sgn)))) continue;
                    B[c] = _mm256_min_ps(B[c], t); touched[z] |= b & -b; any = 1;
                }
                if (any) { const uint32_t at = base + i; ls[bits + 16 * (at >> 7) + 15 - (at >> 3 & 15)] |= (uint8_t)(1u << (at & 7)); }
            }
        }
    }
    for (uint32_t z = 0; z < 4; z++) for (uint64_t b = touched[z]; b; b &= b - 1) {
        const uint32_t i = 64 * z + (uint32_t)__builtin_ctzll(b);
        _mm256_storeu_si256((__m256i*)(ls + GB + 32 * i), _mm256_shuffle_epi8(_mm256_castps_si256(_mm256_xor_ps(B[i], flip)), sw));
    }
    R12_MASKS_OUT(touched);
#undef R12_MASKS_OUT
    r12_link(ctx, 0, 0xB664); spu_ls_write128(ctx, r1 + 0x10, g[0]);
    if (!(touched[0] | touched[1] | touched[2] | touched[3])) return 1;
    {
        const u128 p = g[109], q = spu_ai(p, 4);
        const u128 a = spu_shl(r12_all(1), spu_rotqby(spu_ls_read128(ctx, at109), p)), b = spu_shl(r12_all(1), spu_rotqby(spu_ls_read128(ctx, at109 + 4), q));
        g[3] = spu_or(a, b);
        if (g[3]._u32[0]) {   /* 0xBDC8: the transfer out of the tiles' place must be over */
            spu_wrch_k(ctx, MFC_WrTagMask, g[3]); spu_wrch_k(ctx, MFC_WrTagUpdate, spu_make_preferred_u32(2)); (void)spu_rdch_k(ctx, MFC_RdTagStat);
        }
    }
    g[10] = inv; g[3] = g[106]; g[4] = r12_all(1280); g[5] = r12_all(720); g[6] = g[100]; r12_addi(ctx, 6, 0x2A440); g[7] = spu_ls_read128(ctx, r1 + 0x6A0); g[8] = org; g[9] = end;
    g[11] = r12_all(r12_be(ls + view + 0x18)); g[12] = r12_all(r12_be(ls + view + 0x1C)); g[13] = r12_all(r12_be(ls + view + 0x24)); g[14] = r12_all(r12_be(ls + view + 0x28)); g[15] = spu_ls_read128(ctx, r1 + 0x670);
    r12_link(ctx, 0, 0xB708);
    if (!rj12_tiles_6a80(ctx)) { r12_link(ctx, 0, 0xB664); return 3; }
    if (!g[3]._u32[0]) return 1;
    g[82] = g[3]; g[81] = r12_all(0x00010203u);
    return 2;
}

/* ---- the scene's objects: 0x9570 to 0x99D8, with its calls (0x8550 finds the next object and fetches it, 0x6808 and
 * 0x55D8 test it) ----
 * Each object the light's bits name comes in by its own transfer, one ahead of the work, as in the lifted code: the same
 * commands, tag waits and order. The work on them, which is on local data alone, is done four objects at a time once up
 * to 64 are in. An object that is not faded out and inside the box and the planes gets a byte (how far it is faded) and
 * an 8-byte entry. The sums are the lifted code's own functions (spu_fma and the rest), an object a lane, so any number
 * will do; only the six planes have a short way for ordinary ones.
 * Returns 1: on at 0x99D8. 0 at once when a place is not as in the game, and 0 between two objects, with every register as
 * the lifted code has it there, when that code is to do the next one: a full list, or an object with boxes to stay out of
 * (0x65C8; none in the states seen). */
typedef struct r12_fetched { uint8_t o[48]; uint32_t index, flags; } r12_fetched;
typedef struct r12_objects {
    uint8_t at[6][3]; u128 P[6][3], D[6][3];            /* the planes, a number a vector */
    u128 M[4][3], eye[3], depth, lo[4], hi[4], least[4];
    u128 A[3], B[3], R2[3], R3[3], aw, bw, step;        /* the two points on the screen (x, y, w): what is the same for every object */
    u128 near1, near2, far1, far2;                      /* the boxes round what each list got */
    uint8_t *bytes, *entries;
    uint32_t n;
} r12_objects;
static inline u128 r12_lower(u128 a, u128 b) { return spu_selb(a, b, spu_fcgt(a, b)); }    /* b where a is above it */
static inline u128 r12_upper(u128 a, u128 b) { return spu_selb(b, a, spu_fcgt(a, b)); }    /* a where it is above b */
static inline int r12_lanes(u128 m) { return _mm_movemask_ps(r12_of(m)); }
static inline u128 r12_recip(u128 x, u128 one) { const u128 e = spu_fi(x, spu_frest(x)); return spu_fma(spu_fnms(e, x, one), e, e); }
/* the six planes: which of four boxes are inside */
static inline int r12_boxes_in(const r12_objects* k, const u128* mn, const u128* mx)
{
    const __m128 v[6] = { r12_of(mn[0]), r12_of(mn[1]), r12_of(mn[2]), r12_of(mx[0]), r12_of(mx[1]), r12_of(mx[2]) };
    const int plain = r12_small4(v, 6, R12_FAR40); int in = 15;
    for (int i = 0; i < 6 && in; i++) {
        if (__builtin_expect(plain, 1)) {
            __m128 t[3]; for (int c = 0; c < 3; c++) t[c] = _mm_mul_ps(_mm_sub_ps(v[c + (k->at[i][c] ? 3 : 0)], r12_of(k->P[i][c])), r12_of(k->D[i][c]));
            in &= _mm_movemask_ps(_mm_cmpgt_ps(_mm_add_ps(_mm_add_ps(t[0], t[1]), t[2]), _mm_setzero_ps()));
        } else {
            u128 t[3]; for (int c = 0; c < 3; c++) t[c] = spu_fm(spu_fs(k->at[i][c] ? mx[c] : mn[c], k->P[i][c]), k->D[i][c]);
            in &= r12_lanes(spu_fcgt(spu_fa(spu_fa(t[0], t[1]), t[2]), r12_all(0)));
        }
    }
    return in;
}
/* is there anything of the box inside lo..hi, in all four numbers of it (0x68F0, 0x696C) */
static inline int r12_boxes_meet(const r12_objects* k, const u128* mn, const u128* mx)
{
    int in = 15;
    for (int c = 0; c < 4; c++) in &= r12_lanes(spu_fcgt(spu_fs(r12_lower(mx[c], k->hi[c]), r12_upper(mn[c], k->lo[c])), k->least[c]));
    return in;
}
/* up to four of them; returns which came to the box test (0x96D8) */
static int r12_four(r12_objects* k, const r12_fetched* f, uint32_t m)
{
    static const r12_fetched none;
    const u128 one = r12_all(0x3F800000u), nil = r12_all(0), half = r12_all(0x3F000000u), sign = r12_all(0x80000000u);
    const uint8_t* const p[4] = { f[0].o, (m > 1 ? &f[1] : &none)->o, (m > 2 ? &f[2] : &none)->o, (m > 3 ? &f[3] : &none)->o };
    __m128 a = r12_vec(p[0]), b = r12_vec(p[1]), c = r12_vec(p[2]), d = r12_vec(p[3]); _MM_TRANSPOSE4_PS(a, b, c, d);
    const u128 X = r12_u(a), Y = r12_u(b), Z = r12_u(c), rad = r12_u(d);
    int f1 = 0, f2 = 0; for (uint32_t i = 0; i < m; i++) { f1 |= (int)(f[i].flags & 1) << i; f2 |= (int)(f[i].flags >> 1 & 1) << i; }

    const u128 ex = spu_fs(k->eye[0], X), ey = spu_fs(k->eye[1], Y), ez = spu_fs(k->eye[2], Z);
    const u128 d2 = spu_fa(spu_fa(spu_fm(ex, ex), spu_fm(ey, ey)), spu_fm(ez, ez));
    const u128 e = spu_fi(d2, spu_frsqest(d2));
    const u128 dist = spu_selb(nil, spu_fm(spu_fma(spu_fnms(d2, spu_fm(e, e), one), spu_fm(e, half), e), d2), spu_fcgt(d2, r12_all(0x00800000u)));
    const u128 out = spu_fcgt(dist, rad);
    u128 fade = nil; int here = (1 << m) - 1;
    if (r12_lanes(out) & here) {                /* the eye is outside it: 0x9840 */
        u128 v7, v8; for (int i = 0; i < 4; i++) { v7._u32[i] = r12_be(p[i] + 28); v8._u32[i] = r12_be(p[i] + 32); }
        const u128 pos = spu_or(spu_fcgt(v7, nil), spu_fcgt(v8, nil));
        u128 by = r12_all(0xC347FFFEu), from = r12_all(0x40BFFFFDu);
        if (r12_lanes(pos)) {
            const u128 z = r12_recip(spu_fs(v8, v7), one);
            from = spu_selb(from, spu_fma(z, spu_xor(sign, v7), nil), pos); by = spu_selb(by, spu_fa(z, nil), pos);
        }
        /* how large it is on the screen: two points as far as its near end */
        const u128 az = spu_fa(spu_fs(k->depth, dist), rad), bz = spu_fa(az, k->step);
        u128 A[3], B[3];
        for (int i = 0; i < 3; i++) { A[i] = spu_fma(k->R3[i], k->aw, spu_fma(k->R2[i], az, k->A[i])); B[i] = spu_fma(k->R3[i], k->bw, spu_fma(k->R2[i], bz, k->B[i])); }
        const u128 ia = r12_recip(A[2], one), ib = r12_recip(B[2], one);
        u128 g[2]; for (int i = 0; i < 2; i++) g[i] = spu_andc(spu_fs(spu_fma(ib, B[i], nil), spu_fma(ia, A[i], nil)), sign);
        u128 s = spu_fma(spu_fm(spu_fm(r12_upper(g[0], g[1]), half), rad), by, from);
        s = spu_selb(s, one, spu_fcgt(s, one)); s = spu_selb(nil, s, spu_fcgt(s, nil));
        fade = spu_and(spu_and(spu_cfltu(spu_fm(s, r12_all(0x42FE0000u)), 173), r12_all(255)), out);
        here &= ~r12_lanes(spu_ceqi(fade, 127));
        if (!here) return 0;
    }
    /* 0x6808: the box and the planes, for each of the two lists the object is for */
    u128 mn[4], mx[4];
    for (int i = 0; i < 3; i++) {
        const u128 v = spu_fma(k->M[3][i], one, spu_fma(k->M[2][i], Z, spu_fma(k->M[1][i], Y, spu_fm(k->M[0][i], X))));
        mn[i] = spu_fs(v, rad); mx[i] = spu_fa(v, rad);
    }
    mn[3] = spu_fs(rad, rad); mx[3] = spu_fa(rad, rad);
    f1 &= here; f2 &= here;
    int in1 = f1 ? f1 & r12_boxes_meet(k, mn, mx) : 0, in2 = 0;
    if (in1) in1 &= r12_boxes_in(k, mn, mx);
    const u128 z1 = mx[2];
    if (f2) {
        mx[2] = r12_upper(k->hi[2], z1);        /* as far in z as the light goes */
        in2 = f2 & in1; const int ask = f2 & ~in1;
        if (ask) { const int r = ask & r12_boxes_meet(k, mn, mx); if (r) in2 |= r & r12_boxes_in(k, mn, mx); }
    }
    for (uint32_t i = 0; i < m; i++) if ((in1 | in2) >> i & 1) {
        const uint32_t in = (uint32_t)((in1 >> i & 1) | (in2 >> i & 1) << 1);
        u128 lo, hi; for (int w = 0; w < 4; w++) { lo._u32[w] = mn[w]._u32[i]; hi._u32[w] = mx[w]._u32[i]; }
        if (in & 2) { k->near2 = r12_lower(k->near2, lo); k->far2 = r12_upper(k->far2, hi); }
        if (in & 1) { hi._u32[2] = z1._u32[i]; k->near1 = r12_lower(k->near1, lo); k->far1 = r12_upper(k->far1, hi); }
        k->bytes[k->n] = (uint8_t)fade._u32[i];
        uint8_t* const to = k->entries + 8 * k->n++;
        memcpy(to, p[i] + 16, 4); memcpy(to + 4, p[i] + 40, 2); r12_be16_out(to + 6, in << 14 | (f[i].index & 0x3FFFu));
    }
    return here;
}

static __attribute__((noinline)) int rj12_objects_9570(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    u128* const g = ctx->gpr;
    const uint32_t r1 = g[1]._u32[0], ws = g[92]._u32[0], view = g[94]._u32[0], bufs = g[93]._u32[0], bits = g[95]._u32[0], pts = g[100]._u32[0], dirs = g[101]._u32[0], tag = g[91]._u32[0];
    const uint32_t FULL = 1536, BYTES = ws + 0x22E40, ENTRIES = ws + 0x23440, ROWS = ws + 0x2E9A0, LIM = SPU_LS_SIZE - 0x120u;
    const uint32_t n0 = g[99]._u32[0]; uint32_t flags = g[83]._u32[0], cur = g[86]._u32[0];
    const int stay_out = g[119]._u32[0] != 0;
    if (n0 >= FULL || ((flags & 2) && stay_out)) return 0;
    if (((r1 | ws | view | bufs | pts | dirs) & 15u) || ws < 0xD800u || ws > 0x12000u || r1 < ws + 0x2F000u || r1 > LIM || view > LIM || bufs > LIM || pts > LIM || dirs > LIM || bits > LIM) return 0;
    if (tag > 31 || cur > 1 || g[89]._u32[0] != cur || g[85]._u32[0] != ws + 8 * n0 || g[96]._u32[0] != 0x23440u || g[116]._u32[3] != 0x3F800000u) return 0;
    const uint32_t base = r12_be(ls + view + 0x30), count = r12_be(ls + view + 0x34);
    uint32_t at = r12_be(ls + r1 + 0x20);
    if ((base & 15u) || count > 16384u || at >= count) return 0;
    {   /* what it reads and keeps, apart from what it writes: the two places the objects come to, the frame, the lists */
        const uint32_t r[5][2] = { { view, 0x40 }, { pts, 96 }, { dirs, 96 }, { bits, count / 4 + 16 }, { ROWS, 64 } }, w[3][2] = { { bufs, 96 }, { r1 - 0x500u, 0x620u }, { BYTES, 0x3600u } };
        for (int i = 0; i < 5; i++) for (int k = 0; k < 3; k++) if (!r12_apart(r[i][0], r[i][1], w[k][0], w[k][1])) return 0;
        if (!r12_apart(bufs, 96, r1 - 0x500u, 0x620u) || !r12_apart(bufs, 96, BYTES, 0x3600u) || bits + count / 4 + 16 > SPU_LS_SIZE || bufs < 0xE000u) return 0;
    }
    if (r12_be(ls + 0xD420) != 0x04050607u || r12_be(ls + 0xD430) != 0x08090A0Bu) return 0;
    for (int w = 0; w < 4; w++) {
        if (g[90]._u32[w] != 0x3F800000u || g[98]._u32[w] || g[107]._u32[w] != 0x3F000000u || g[109]._u32[w] != 0x80000000u) return 0;
        if (g[81]._u32[w] != 0x00010203u || g[104]._u32[w] != (w == 3 ? ~0u : 0u) || g[117]._u32[w] != (w == 2 ? ~0u : 0u) || r12_be(ls + 0xD470 + 4 * w) != (w == 3 ? 0xFF7FFFFFu : 0u)) return 0;
    }
    r12_planes pl;
    if (!r12_planes_in(&pl, ls + pts, ls + dirs)) return 0;

    r12_objects k; k.n = n0; k.bytes = ls + BYTES; k.entries = ls + ENTRIES;
    for (int i = 0; i < 6; i++) for (int c = 0; c < 3; c++) { k.at[i][c] = pl.at[c][i]; k.P[i][c] = r12_u(_mm_set1_ps(pl.p[c][i])); k.D[i][c] = r12_u(_mm_set1_ps(pl.d[c][i])); }
    for (int w = 0; w < 4; w++) { k.lo[w] = r12_all(g[106]._u32[w]); k.hi[w] = r12_all(g[105]._u32[w]); k.least[w] = r12_all(w == 3 ? 0xFF7FFFFFu : 0u); }
    for (int c = 0; c < 3; c++) {
        for (int i = 0; i < 4; i++) k.M[i][c] = r12_all(r12_be(ls + r1 + 0xE0 + 16 * i + 4 * c));
        k.eye[c] = r12_all(g[103]._u32[c]);
        const uint32_t w = c == 2 ? 3 : (uint32_t)c;
        u128 R[4]; for (int i = 0; i < 4; i++) R[i] = r12_all(r12_be(ls + ROWS + 16 * i + 4 * w));
        const u128 ax = r12_all(g[114]._u32[0]), ay = r12_all(g[114]._u32[1]);
        k.A[c] = spu_fma(R[1], ay, spu_fm(R[0], ax)); k.B[c] = spu_fma(R[1], spu_fa(ay, r12_all(g[113]._u32[1])), spu_fm(R[0], spu_fa(ax, r12_all(g[113]._u32[0]))));
        k.R2[c] = R[2]; k.R3[c] = R[3];
    }
    k.aw = r12_all(g[114]._u32[3]); k.bw = spu_fa(k.aw, r12_all(g[113]._u32[3])); k.step = r12_all(g[113]._u32[2]); k.depth = r12_all(r12_be(ls + view + 0x14));
    k.near2 = spu_ls_read128(ctx, r1 + 0x60); k.near1 = spu_ls_read128(ctx, r1 + 0x70); k.far2 = spu_ls_read128(ctx, r1 + 0x80); k.far1 = spu_ls_read128(ctx, r1 + 0x90);
    const u128 mask = r12_all(1u << tag), two = r12_all(2), nil = r12_all(0), size = r12_all(48), get = r12_all(0x40), tg = r12_all(tag);
    const uint32_t wait2 = g[102]._u32[0];

    r12_fetched f[64]; int came, on = -1; uint32_t m;
    do {
        const uint32_t room = FULL - k.n < 64 ? FULL - k.n : 64;
        for (m = 0; m < room && on < 0; m++) {
            memcpy(f[m].o, ls + bufs + 48 * (cur ^ 1), 48); f[m].index = at; f[m].flags = flags;
            /* 0x8550: the next object whose two bits are not both 0, into the place that is free */
            const uint32_t there = bufs + 48 * cur; uint32_t next = 0;
            cur ^= 1;
            for (at++; at < count; at += 29) {
                uint64_t b; memcpy(&b, ls + bits + (at >> 2), 8); b >>= 2 * (at & 3);     /* 29 of them or more */
                if (b) { const uint32_t s = (uint32_t)__builtin_ctzll(b) & ~1u; at += s >> 1; if (at < count) next = (uint32_t)(b >> s) & 3; break; }
            }
            if (!next) { at = count; on = 1; continue; }
            spu_wrch_k(ctx, MFC_LSA, r12_all(there)); spu_wrch_k(ctx, MFC_EAH, nil); spu_wrch_k(ctx, MFC_EAL, r12_all(base + 144 + 336 * at)); spu_wrch_k(ctx, MFC_Size, size);
            spu_wrch_k(ctx, MFC_TagID, tg); spu_wrch(ctx, MFC_Cmd, get);
            spu_wrch_k(ctx, MFC_WrTagMask, mask); spu_wrch(ctx, MFC_WrTagUpdate, two); (void)spu_rdch_k(ctx, MFC_RdTagStat);
            flags = next;
            if (wait2) { spu_wrch_k(ctx, MFC_WrTagMask, g[110]); spu_wrch(ctx, MFC_WrTagUpdate, g[118]); (void)spu_rdch_k(ctx, MFC_RdTagStat); }
            if ((flags & 2) && stay_out) on = 0;
        }
        came = 0; for (uint32_t i = 0; i < m; i += 4) came = r12_four(&k, f + i, m - i < 4 ? m - i : 4);
        if (on < 0 && k.n >= FULL) on = 0;
    } while (on < 0);
    spu_ls_write128(ctx, r1 + 0x60, k.near2); spu_ls_write128(ctx, r1 + 0x70, k.near1); spu_ls_write128(ctx, r1 + 0x80, k.far2); spu_ls_write128(ctx, r1 + 0x90, k.far1);
    r12_be_out(ls + r1 + 0x20, at);
    r12_link(ctx, 0, came >> ((m - 1) & 3) & 1 ? 0x971C : 0x95B8); spu_ls_write128(ctx, r1 + 0x10, g[0]);
    r12_addi(ctx, 99, k.n - n0); r12_addi(ctx, 85, 8 * (k.n - n0)); r12_splat(ctx, 83, flags); r12_splat(ctx, 86, cur); r12_splat(ctx, 89, cur);
    return on;
}
#endif
