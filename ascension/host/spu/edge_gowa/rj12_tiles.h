/* v00.97: RenJob12's screen tiles and grid cells (jobmod_c7742cdceab6, workload 12): the tile loop of 0x6A80, from
 * 0x6F88 to 0x75C8, and 0x5980 (below).
 *
 * 0x6A80 cuts a view into 8 x 8 tiles and finds, for each, whether it holds any cell of a grid of 8 x 8 x 4 cells (each
 * with a box of what is in it) and the depth range of those it holds. A tile is a frustum: four corners on a near
 * plane, four on a far one. It is walked in five slices; each slice's bounds give the grid cells they touch (0x5820,
 * a call); the boxes of those cells that have one (a bit each, found one by one: 0x5940, a call) are tested against the
 * tile's six planes, and an accepted box widens the depth range. ~1.1 us a tile on the PC, ~70 us a call of 0x6A80:
 * 26% of the job. The lifted code before it (the corners and the planes) and after it (the depths' last form) stays.
 *
 * The native: the same sums in the same order (in the SPU's float mode the results are the same bits), the corners two
 * at a time and the six planes at once in AVX2, the grid as 64-bit words, no calls. It writes the tiles' records
 * (16 bytes each at r105: two halfword corners, two depths; a record of a tile that holds nothing is written over by
 * the next, as the lifted code leaves it), r105 and r127 (their count). The lifted loop's other registers and its frame
 * are dead at 0x75C8. It declines (and the lifted loop runs) when a constant of the module, a place or a number is not
 * as in the game: every coordinate below 2^40 and every direction below 2^20, so that no sum leaves the host's floats.
 * Off: GOWA_EDGE_OFF=R12, or live with the lab's "edge disable R12/6F88". Test: tests/run_rj_cull.sh. */
#ifndef GOWA_RJ12_TILES_H
#define GOWA_RJ12_TILES_H
#include <stdint.h>
#include <string.h>
#include <immintrin.h>

static inline uint32_t r12_be(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return __builtin_bswap32(w); }
static inline __m128i r12_quad(const uint8_t* p)
{ return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), _mm_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3)); }
static inline __m128 r12_vec(const uint8_t* p) { return _mm_castsi128_ps(r12_quad(p)); }
/* x, y, z of n vectors all below the limit in magnitude */
static int r12_small(const __m128* v, int n, uint32_t lim)
{
    __m128i top = _mm_setzero_si128(); const __m128i mag = _mm_set1_epi32(0x7FFFFFFF);
    for (int i = 0; i < n; i++) top = _mm_max_epi32(top, _mm_and_si128(_mm_castps_si128(v[i]), mag));
    return (_mm_movemask_ps(_mm_castsi128_ps(_mm_cmplt_epi32(top, _mm_set1_epi32((int)lim)))) & 7) == 7;
}

/* the module's constants the two loops read, as they are in the game */
static int r12_consts(const uint8_t* ls)
{
    static const uint32_t K[] = {   /* a word's address, how many, the words */
        0xD420, 4, 0x04050607u, 0x08090A0Bu, 0x0C0D0E0Fu, 0x10111213u, 0xD430, 1, 0x08090A0Bu,
        0xD440, 4, ~0u, ~0u, ~0u, 0xFFFFFFFEu,
        0xD580, 32, ~0u, ~0u, ~0u, 0xFFFFFFFEu, 4, 4, 0, 0, 0x70, 0x70, 3, 0, 4, 3, 2, 1, 0x08090A0Bu, 0x08090A0Bu, 0x0C0D0E0Fu, 0x0C0D0E0Fu,
                    0x00010203u, 0x00010203u, 0x04050607u, 0x04050607u, 0x60, 0x40, 0x20, 0, 0x08080801u, 0x01020204u, 0x04040408u, 0x08080808u,
        0xD600, 36, 0x00010203u, 0x00010203u, 0x00010203u, 0x00010203u, 0x04050607u, 0x04050607u, 0x04050607u, 0x04050607u,
                    0x08090A0Bu, 0x08090A0Bu, 0x08090A0Bu, 0x08090A0Bu, 0x00010203u, 0x10111213u, 0x00010203u, 0x10111213u,
                    0x00010203u, 0x04050607u, 0x18191A1Bu, 0x1C1D1E1Fu, 0x04050607u, 0x14151617u, 0x04050607u, 0x14151617u,
                    0x08090A0Bu, 0x18191A1Bu, 0x08090A0Bu, 0x18191A1Bu, 0x00010203u, 0x04050607u, 0x08090A0Bu, 0x0C0D0E0Fu,
                    0x10111213u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu,
        0x3C4B0, 8, 0, 0, 0, 0, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0 };
    for (const uint32_t* k = K; *k; k += 2 + k[1]) for (uint32_t i = 0; i < k[1]; i++) if (r12_be(ls + k[0] + 4 * i) != k[2 + i]) return 0;
    for (uint32_t i = 0; i < 8; i++) for (uint32_t w = 0; w < 4; w++)
        if (r12_be(ls + 0xD710 + 16 * i + 4 * w) != (0xFFu << i & 0xFFu) * 0x01010101u || r12_be(ls + 0xD790 + 16 * i + 4 * w) != (0xFFu >> (7 - i)) * 0x01010101u) return 0;
    return 1;
}
/* a grid axis' cells from..to as masks of a level's 64 cells (bit = 8 y + x) */
typedef struct r12_axes { uint64_t xa[16], xb[8], ya[16], yb[8]; } r12_axes;
static void r12_make_axes(r12_axes* t)
{   /* 0xD710's table goes on into 0xD790's, as the lifted code reads it */
    for (uint32_t i = 0; i < 16; i++) {
        const uint32_t a = i < 8 ? 0xFFu << i & 0xFFu : 0xFFu >> (15 - i), b = 0xFFu >> (7 - (i & 7));
        uint64_t ya = 0, yb = 0; for (uint32_t k = 0; k < 8; k++) { if (a >> k & 1) ya |= 0xFFull << (8 * k); if (b >> k & 1) yb |= 0xFFull << (8 * k); }
        t->xa[i] = a * 0x0101010101010101ull; t->ya[i] = ya; if (i < 8) { t->xb[i] = b * 0x0101010101010101ull; t->yb[i] = yb; }
    }
}

typedef struct r12_box { float lo[4], hi[4]; } r12_box;

/* ---- the tiles ---- */
static __attribute__((noinline)) int rj12_tiles_6f88(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    const u128* const g = ctx->gpr;
    const uint32_t r1 = g[1]._u32[0], bx = g[95]._u32[0], out0 = g[105]._u32[0], ws = g[106]._u32[0];
    if (((r1 | bx | out0 | ws) & 15u) || r1 > SPU_LS_SIZE - 0x5C0u || ws > SPU_LS_SIZE - 0x1720u || bx > SPU_LS_SIZE - 0x2000u) return 0;
    if (out0 != ws + 4896u || g[112]._u32[0] != ws + 1296u || r12_be(ls + r1 + 0x210) != ws) return 0;
    if (g[125]._u32[0] || g[114]._u32[0] || g[127]._u32[0] || g[116]._u32[0] != 0x3E000000u || g[117]._u32[0] != 0x3E000000u || g[119]._u32[0] != 0x3F000000u) return 0;
    const uint32_t views = r12_be(ls + r1 + 0x1A0), objs = r12_be(ls + r1 + 0x1B0);
    if (((views | objs) & 15u) || views > SPU_LS_SIZE - 0xA0u || objs > SPU_LS_SIZE - 0x20u) return 0;
    /* what it reads apart from what it writes */
    const uint32_t w0 = out0, w1 = out0 + 64u * 16u;
#define R12_HIT(a, n) ((a) < w1 && (a) + (n) > w0)
    if (R12_HIT(bx, 0x2000u) || R12_HIT(views, 0xA0u) || R12_HIT(objs, 0x20u) || R12_HIT(r1, 0x5C0u)) return 0;
#undef R12_HIT
    if (!r12_consts(ls)) return 0;

    /* the corners: 9 x 9 near, 9 x 9 far; the planes between columns (9 x 8 rows) and between rows (8 x 9 rows) */
    __m128 P[162], C[72], R[72], T[5], V[6];
    for (uint32_t i = 0; i < 162; i++) P[i] = r12_vec(ls + ws + 16 * i);
    for (uint32_t i = 0; i < 72; i++) { C[i] = r12_vec(ls + ws + 3744 + 16 * i); R[i] = r12_vec(ls + ws + 2592 + 16 * i); }
    for (uint32_t i = 0; i < 5; i++) T[i] = r12_vec(ls + r1 + 0x70 + 16 * i);
    V[0] = r12_vec(ls + views + 0x80); V[1] = r12_vec(ls + views + 0x90);                     /* the near and far planes */
    V[2] = r12_vec(ls + r1 + 0x1C0); V[3] = r12_vec(ls + r1 + 0x1D0); V[4] = r12_vec(ls + r1 + 0x1E0);   /* the grid: from, to, cells a unit */
    const uint32_t FAR40 = 0x53800000u, DIR20 = 0x49800000u;
    if (!r12_small(P, 162, FAR40) || !r12_small(C, 72, DIR20) || !r12_small(R, 72, DIR20) || !r12_small(T, 5, 0x40000000u) || !r12_small(V, 2, DIR20) ||
        !r12_small(V + 2, 2, FAR40) || !r12_small(V + 4, 1, DIR20)) return 0;
    const __m128 z4 = _mm_setzero_ps(), org = V[2], ext = _mm_sub_ps(V[3], org), scale = V[4];
    if ((_mm_movemask_ps(_mm_cmpgt_ps(scale, z4)) & 7) != 7 || (_mm_movemask_ps(_mm_cmplt_ps(_mm_mul_ps(ext, scale), _mm_set1_ps(16.0f))) & 7) != 7) return 0;
    /* the cells that hold something, and their boxes */
    uint64_t M[4]; static const uint8_t at[4] = { 8, 0, 24, 16 };
    r12_box box[256] __attribute__((aligned(32)));
    __m128i top = _mm_setzero_si128();
    for (uint32_t z = 0; z < 4; z++) {
        memcpy(&M[z], ls + objs + at[z], 8); M[z] = __builtin_bswap64(M[z]);
        for (uint64_t b = M[z]; b; b &= b - 1) {
            const uint32_t i = 64 * z + (uint32_t)__builtin_ctzll(b);
            const __m128i l = r12_quad(ls + bx + 32 * i), h = r12_quad(ls + bx + 32 * i + 16), mag = _mm_set1_epi32(0x7FFFFFFF);
            _mm_storeu_si128((__m128i*)box[i].lo, l); _mm_storeu_si128((__m128i*)box[i].hi, h);
            top = _mm_max_epi32(top, _mm_max_epi32(_mm_and_si128(l, mag), _mm_and_si128(h, mag)));
        }
    }
    if ((_mm_movemask_ps(_mm_castsi128_ps(_mm_cmplt_epi32(top, _mm_set1_epi32((int)FAR40)))) & 7) != 7) return 0;
    r12_axes ax; r12_make_axes(&ax);
    /* the tiles' corners on the screen: column * 0.125 * width + 0.5, whole */
    uint16_t sx[9], sy[9];
    {
        const float w = (float)(uint64_t)r12_be(ls + r1 + 0x180), h = (float)(uint64_t)r12_be(ls + r1 + 0x190);
        if (!(w < 65536.0f) || !(h < 65536.0f)) return 0;
        for (int i = 0; i < 9; i++) {
            const __m128 c = _mm_set_ss((float)i * 0.125f), half = _mm_set_ss(0.5f);
            sx[i] = (uint16_t)_mm_cvttss_si32(_mm_fmadd_ss(c, _mm_set_ss(w), half)); sy[i] = (uint16_t)_mm_cvttss_si32(_mm_fmadd_ss(c, _mm_set_ss(h), half));
        }
    }
    const __m128 range = _mm_set_ss(_mm_cvtss_f32(r12_vec(ls + r1 + 0x220)));
    if (((uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(range)) & 0x7FFFFFFFu) >= FAR40) return 0;
    const __m128 sgn = _mm_set1_ps(-0.0f), big = _mm_castsi128_ps(_mm_cvtsi32_si128(0x7F7FFFFF)), low = _mm_castsi128_ps(_mm_cvtsi32_si128((int)0xFF7FFFFFu));
    const __m128i last = _mm_setr_epi32(7, 7, 3, 0);
    const __m128 dir = V[0], dpos = _mm_cmpgt_ps(dir, z4);
    const __m256 zero = _mm256_setzero_ps();
    uint32_t out = out0, count = 0;
    for (uint32_t y = 0; y < 8; y++) for (uint32_t x = 0; x < 8; x++) {
        const __m128 *n = P + 9 * y + x, *f = n + 81;
        const __m256 n01 = _mm256_loadu_ps((const float*)n), n23 = _mm256_loadu_ps((const float*)(n + 9));
        const __m256 d01 = _mm256_sub_ps(_mm256_loadu_ps((const float*)f), n01), d23 = _mm256_sub_ps(_mm256_loadu_ps((const float*)(f + 9)), n23);
        __m256 mx = _mm256_max_ps(n01, n23), mn = _mm256_min_ps(n01, n23);
        __m128 pmx = _mm_max_ps(_mm256_castps256_ps128(mx), _mm256_extractf128_ps(mx, 1)), pmn = _mm_min_ps(_mm256_castps256_ps128(mn), _mm256_extractf128_ps(mn, 1));
        uint64_t A[4] = { 0, 0, 0, 0 };
        for (int s = 0; s < 5; s++) {
            const __m256 t = _mm256_broadcast_ps(&T[s]);
            const __m256 a = _mm256_fmadd_ps(d01, t, n01), b = _mm256_fmadd_ps(d23, t, n23);
            mx = _mm256_max_ps(a, b); mn = _mm256_min_ps(a, b);
            const __m128 cmx = _mm_max_ps(_mm256_castps256_ps128(mx), _mm256_extractf128_ps(mx, 1)), cmn = _mm_min_ps(_mm256_castps256_ps128(mn), _mm256_extractf128_ps(mn, 1));
            const __m128 hi = _mm_min_ps(_mm_sub_ps(_mm_max_ps(pmx, cmx), org), ext), lo = _mm_max_ps(_mm_sub_ps(_mm_min_ps(pmn, cmn), org), z4);
            pmx = cmx; pmn = cmn;
            if ((_mm_movemask_ps(_mm_cmpgt_ps(_mm_sub_ps(hi, lo), z4)) & 7) != 7) continue;
            const __m128i ih = _mm_min_epi32(_mm_cvttps_epi32(_mm_mul_ps(hi, scale)), last), il = _mm_cvttps_epi32(_mm_mul_ps(lo, scale));
            const uint64_t hxy = (uint64_t)_mm_cvtsi128_si64(ih), lxy = (uint64_t)_mm_cvtsi128_si64(il);
            const uint64_t m = ax.xa[lxy & 15] & ax.xb[hxy & 7] & ax.ya[lxy >> 32 & 15] & ax.yb[hxy >> 32 & 7];
            const int zh = _mm_extract_epi32(ih, 2);
            for (int z = _mm_extract_epi32(il, 2); z <= zh; z++) A[z] |= m;
        }
        __m128 near_ = big, far_ = low;
        int hit = 0;
        if ((A[0] & M[0]) | (A[1] & M[1]) | (A[2] & M[2]) | (A[3] & M[3])) {
            /* the six planes: near, far, right, left, below, above (their directions into the tile) and a point of each */
            const __m128 q[8] = { V[0], V[1], _mm_xor_ps(C[9 * y + x + 1], sgn), C[9 * y + x], R[8 * y + x + 8], _mm_xor_ps(R[8 * y + x], sgn) };
            const __m128 p[8] = { n[1], f[1], n[1], n[0], n[9], n[0] };
#define R12_SOA(v, X, Y, Z) do { const __m256 e0 = _mm256_insertf128_ps(_mm256_castps128_ps256((v)[0]), (v)[4], 1), e1 = _mm256_insertf128_ps(_mm256_castps128_ps256((v)[1]), (v)[5], 1), \
                                          e2 = _mm256_insertf128_ps(_mm256_castps128_ps256((v)[2]), (v)[4], 1), e3 = _mm256_insertf128_ps(_mm256_castps128_ps256((v)[3]), (v)[5], 1); \
                                  const __m256 u0 = _mm256_unpacklo_ps(e0, e1), u1 = _mm256_unpacklo_ps(e2, e3), u2 = _mm256_unpackhi_ps(e0, e1), u3 = _mm256_unpackhi_ps(e2, e3); \
                                  X = _mm256_shuffle_ps(u0, u1, 0x44); Y = _mm256_shuffle_ps(u0, u1, 0xEE); Z = _mm256_shuffle_ps(u2, u3, 0x44); } while (0)
            __m256 nx, ny, nz, px, py, pz;
            R12_SOA(q, nx, ny, nz); R12_SOA(p, px, py, pz);
#undef R12_SOA
            const __m256 gx = _mm256_cmp_ps(nx, zero, _CMP_GT_OQ), gy = _mm256_cmp_ps(ny, zero, _CMP_GT_OQ), gz = _mm256_cmp_ps(nz, zero, _CMP_GT_OQ);
            for (uint32_t z = 0; z < 4; z++) for (uint64_t b = A[z] & M[z]; b; b &= b - 1) {
                const r12_box* const o = &box[64 * z + (uint32_t)__builtin_ctzll(b)];
                /* the box's corner furthest along each plane's direction: outside one of them, outside the tile */
                const __m256 hx = _mm256_blendv_ps(_mm256_broadcast_ss(&o->lo[0]), _mm256_broadcast_ss(&o->hi[0]), gx);
                const __m256 hy = _mm256_blendv_ps(_mm256_broadcast_ss(&o->lo[1]), _mm256_broadcast_ss(&o->hi[1]), gy);
                const __m256 hz = _mm256_blendv_ps(_mm256_broadcast_ss(&o->lo[2]), _mm256_broadcast_ss(&o->hi[2]), gz);
                __m256 d = _mm256_mul_ps(_mm256_sub_ps(hx, px), nx);
                d = _mm256_fmadd_ps(_mm256_sub_ps(hy, py), ny, d);
                d = _mm256_fmadd_ps(_mm256_sub_ps(hz, pz), nz, d);
                if (_mm256_movemask_ps(_mm256_cmp_ps(d, zero, _CMP_LT_OQ))) continue;
                hit = 1;
                const __m128 l = _mm_load_ps(o->lo), h = _mm_load_ps(o->hi);
                const __m128 a = _mm_mul_ps(_mm_sub_ps(_mm_blendv_ps(h, l, dpos), n[1]), dir), c = _mm_mul_ps(_mm_sub_ps(_mm_blendv_ps(l, h, dpos), n[1]), dir);
                near_ = _mm_min_ss(near_, _mm_add_ss(_mm_add_ss(a, _mm_movehdup_ps(a)), _mm_movehl_ps(a, a)));
                far_ = _mm_max_ss(far_, _mm_add_ss(_mm_add_ss(c, _mm_movehdup_ps(c)), _mm_movehl_ps(c, c)));
            }
        }
        /* within 0..the view's depth; + 0: the SPU has no -0 */
        near_ = _mm_add_ss(_mm_max_ss(near_, z4), z4);
        far_ = _mm_comilt_ss(range, far_) ? range : _mm_add_ss(far_, z4);
        const uint32_t be[2] = { __builtin_bswap32((uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(near_))), __builtin_bswap32((uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(far_))) };
        memcpy(ls + out + 8, be, 8);
        if (hit) {
            const uint16_t c[4] = { __builtin_bswap16(sx[x]), __builtin_bswap16(sy[y]), __builtin_bswap16(sx[x + 1]), __builtin_bswap16(sy[y + 1]) };
            memcpy(ls + out, c, 8);
            out += 16; count++;
        }
    }
    for (int w = 0; w < 4; w++) { ctx->gpr[127]._u32[w] = count; ctx->gpr[105]._u32[w] += 16u * count; }
    return 1;
}

/* ---- the grid's cells ----
 * 0x5980 (a whole call, "entrada") fills the grid the tiles look into: n boxes (packed: a pair of 16-bit numbers an axis;
 * or spheres), and for every cell a box touches that is asked for (r15, r16) and not full yet (r17's 32 bytes, kept up to
 * date), the cell's own box is widened by the part of the box in it; a cell whose box is all of it is full. r3: how many of
 * the boxes touched a cell. Two calls a box and one a cell found in the lifted code, and an exact-path float operation
 * for each axis' scale, as its unused fourth number is a NaN. The same declines as above; nothing is written before them. */
static __attribute__((noinline)) int rj12_cells_5980(spu_context* ctx)
{
    uint8_t* const ls = ctx->ls;
    const u128* const g = ctx->gpr;
    const uint32_t n = g[3]._u32[0], pts = g[4]._u32[0], bx = g[5]._u32[0], full = g[17]._u32[0], r1 = g[1]._u32[0];
    if (((pts | bx | full | r1) & 15u) || n > 0x1000u || pts > SPU_LS_SIZE - 16u * n || bx > SPU_LS_SIZE - 0x2000u || full > SPU_LS_SIZE - 0x20u ||
        r1 < 0x400u || r1 > SPU_LS_SIZE - 0x20u) return 0;
#define R12_HIT(a, an, b, bn) ((a) < (b) + (bn) && (b) < (a) + (an))
    if (R12_HIT(full, 0x20u, r1 - 0x300u, 0x320u)) return 0;
    if (n) {
        if (R12_HIT(bx, 0x2000u, pts, 16u * n) || R12_HIT(bx, 0x2000u, full, 0x20u) || R12_HIT(bx, 0x2000u, r1 - 0x300u, 0x320u) || R12_HIT(pts, 16u * n, r1 - 0x300u, 0x320u) || !r12_consts(ls)) return 0;
        __m128 v[6]; const __m128 z4 = _mm_setzero_ps();
        for (int i = 0; i < 6; i++) memcpy(&v[i], &g[6 + i], 16);   /* box scale, box offset, grid from, to, cell size, cells a unit */
        const __m128i exp = _mm_set1_epi32(0x7F800000), mag = _mm_set1_epi32(0x7FFFFFFF), far40 = _mm_set1_epi32(0x53800000);
        __m128i top = _mm_setzero_si128();
        for (int i = 0; i < 5; i++) top = _mm_max_epi32(top, _mm_and_si128(_mm_castps_si128(v[i]), mag));
        const int spheres = (g[18]._u32[0] & 0xFFu) != 0;
        if (spheres) for (uint32_t i = 0; i < n; i++) top = _mm_max_epi32(top, _mm_and_si128(r12_quad(ls + pts + 16 * i), mag));
        if (_mm_movemask_ps(_mm_castsi128_ps(_mm_cmplt_epi32(top, far40))) != 15 || !r12_small(v + 5, 1, 0x49800000u)) return 0;
        /* the cells' boxes: no word the host reads as Inf or NaN, and no denormal (its min and max would store a zero) */
        __m128i odd = _mm_setzero_si128(); const __m128i nil = _mm_setzero_si128();
        for (uint32_t i = 0; i < 512; i++) {
            const __m128i w = r12_quad(ls + bx + 16 * i), e = _mm_and_si128(w, exp);
            odd = _mm_or_si128(odd, _mm_or_si128(_mm_cmpeq_epi32(e, exp), _mm_andnot_si128(_mm_cmpeq_epi32(_mm_and_si128(w, mag), nil), _mm_cmpeq_epi32(e, nil))));
        }
        if (_mm_movemask_epi8(odd)) return 0;
        const __m128 org = v[2], ext = _mm_sub_ps(v[3], org), cell = v[4], scale = v[5];
        if ((_mm_movemask_ps(_mm_cmpgt_ps(scale, z4)) & 7) != 7 || (_mm_movemask_ps(_mm_cmplt_ps(_mm_mul_ps(ext, scale), _mm_set1_ps(16.0f))) & 7) != 7) return 0;
        uint64_t want[4] = { (uint64_t)g[15]._u32[2] << 32 | g[15]._u32[3], (uint64_t)g[15]._u32[0] << 32 | g[15]._u32[1],
                             (uint64_t)g[16]._u32[2] << 32 | g[16]._u32[3], (uint64_t)g[16]._u32[0] << 32 | g[16]._u32[1] };
        static const uint8_t at[4] = { 8, 0, 24, 16 };
        uint64_t done[4]; for (int z = 0; z < 4; z++) { memcpy(&done[z], ls + full + at[z], 8); done[z] = __builtin_bswap64(done[z]); }
        r12_axes ax; r12_make_axes(&ax);
        const __m128i last = _mm_setr_epi32(7, 7, 3, 0), lo16 = _mm_set1_epi32(0xFFFF);
        const __m128i sw = _mm_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3);
        uint32_t count = 0;
        for (uint32_t i = 0; i < n; i++) {
            __m128 mx, mn;
            if (spheres) {
                const __m128 p = r12_vec(ls + pts + 16 * i), w = _mm_shuffle_ps(p, p, 0xFF);
                mx = _mm_add_ps(_mm_add_ps(p, w), z4); mn = _mm_sub_ps(p, w);
            } else {
                /* the whole word and its low half, each over 2^31, as the SPU's unsigned conversion: one rounding */
                const __m128i q = r12_quad(ls + pts + 16 * i);
                const __m128 h = _mm_cvtepi32_ps(_mm_srli_epi32(q, 16)), l = _mm_cvtepi32_ps(_mm_and_si128(q, lo16)), k = _mm_set1_ps(0x1p-31f);
                mx = _mm_add_ps(_mm_fmadd_ps(_mm_mul_ps(_mm_fmadd_ps(h, _mm_set1_ps(65536.0f), l), k), v[0], v[1]), z4);
                mn = _mm_add_ps(_mm_fmadd_ps(_mm_mul_ps(l, _mm_set1_ps(0x1p-15f)), v[0], v[1]), z4);
            }
            const __m128 hi = _mm_min_ps(_mm_sub_ps(mx, org), ext), lo = _mm_max_ps(_mm_sub_ps(mn, org), z4);
            if ((_mm_movemask_ps(_mm_cmpgt_ps(_mm_sub_ps(hi, lo), z4)) & 7) != 7) continue;
            const __m128i ih = _mm_min_epi32(_mm_cvttps_epi32(_mm_mul_ps(hi, scale)), last), il = _mm_cvttps_epi32(_mm_mul_ps(lo, scale));
            const uint64_t hxy = (uint64_t)_mm_cvtsi128_si64(ih), lxy = (uint64_t)_mm_cvtsi128_si64(il);
            const uint64_t m = ax.xa[lxy & 15] & ax.xb[hxy & 7] & ax.ya[lxy >> 32 & 15] & ax.yb[hxy >> 32 & 7];
            const int zh = _mm_extract_epi32(ih, 2);
            int any = 0;
            for (int z = _mm_extract_epi32(il, 2); z <= zh; z++) for (uint64_t b = m & want[z] & ~done[z]; b; b &= b - 1) {
                const uint32_t c = (uint32_t)__builtin_ctzll(b);
                uint8_t* const o = ls + bx + 32 * (64 * (uint32_t)z + c);
                const __m128 from = _mm_add_ps(_mm_fmadd_ps(_mm_cvtepi32_ps(_mm_setr_epi32((int)(c & 7), (int)(c >> 3), z, 0)), cell, org), z4);
                const __m128 to = _mm_add_ps(_mm_add_ps(from, cell), z4), bl = r12_vec(o), bh = r12_vec(o + 16);
                const __m128 l = _mm_blendv_ps(from, mn, _mm_cmpgt_ps(mn, from)), h = _mm_blendv_ps(mx, to, _mm_cmpgt_ps(mx, to));
                const __m128 nl = _mm_blendv_ps(bl, l, _mm_cmpgt_ps(bl, l)), nh = _mm_blendv_ps(h, bh, _mm_cmpgt_ps(bh, h));
                if ((_mm_movemask_ps(_mm_and_ps(_mm_cmpeq_ps(nl, from), _mm_cmpeq_ps(nh, to))) & 7) == 7) done[z] |= b & -b;
                _mm_storeu_si128((__m128i*)o, _mm_shuffle_epi8(_mm_castps_si128(nl), sw)); _mm_storeu_si128((__m128i*)(o + 16), _mm_shuffle_epi8(_mm_castps_si128(nh), sw));
                any = 1;
            }
            count += (uint32_t)any;
        }
        for (int z = 0; z < 4; z++) { const uint64_t w = __builtin_bswap64(done[z]); memcpy(ls + full + at[z], &w, 8); }
        for (int w = 0; w < 4; w++) ctx->gpr[3]._u32[w] = count;
    } else {
        for (int w = 0; w < 4; w++) ctx->gpr[3]._u32[w] = 0;
    }
#undef R12_HIT
    spu_ls_write128(ctx, r1 + 0x10, ctx->gpr[0]);
    return 1;
}
#endif
