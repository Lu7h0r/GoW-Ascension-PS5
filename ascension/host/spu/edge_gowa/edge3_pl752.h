/* edge3 (v00.53, ours): the "smallest three" unit vectors of plugins 0x752710 (pl_00752710.h, pl752_pares) and
 * 0x74EF90 (pl74e_rapido.h), a batch of two pairs (four vertices) in registers.
 *
 * Until now each batch went through memory three times: the fields cut out a bit field at a time into arrays
 * (f1, f2, s1, s2), loaded back into vectors (pl752_contas: eight scalar inserts each), its results stored to arrays
 * (ab, c) and loaded back 16 bytes at a time by pl752_sel_rapido. Here the four vertices' 48 bits are one 64-bit lane
 * each, both fields of both vectors are cut out with two shifts and masks a vector, pl752_contas's statements run on
 * the registers (copied in its order: the same results bit for bit) and each 16-byte half goes straight to the
 * selection (pl752_sel_rapido's statements on registers). The lanes are those of the arrays: vertex i (pair q = i / 2,
 * vertex k = i % 2) in lanes 2i (first component) and 2i + 1 (second).
 * GOWA_PL752_VEC=0 (edge3_switch.h): the arrays as before. tests/test_edge3_pl752.c: both paths on the same states. */
#ifndef GOWA_EDGE3_PL752_H
#define GOWA_EDGE3_PL752_H
#include "edge3_switch.h"

#if PL752_VETOR && PL752_PARES == 2 && defined(__AVX2__)
#define EDGE3_PL752 1
/* pl752_contas (the AVX2 form), on registers */
static inline __attribute__((always_inline)) void pl752v_contas(__m256i fi, __m256* pab, __m256* pc)
{
    const __m256 x = _mm256_castsi256_ps(_mm256_or_si256(fi, _mm256_set1_epi32(0x3F800000)));
    const __m256 ab = _mm256_fmadd_ps(_mm256_castsi256_ps(_mm256_set1_epi32(0x46352E7C)), x, _mm256_castsi256_ps(_mm256_set1_epi32((int)0xC6353150u)));
    const __m256 q = _mm256_mul_ps(ab, ab);
    const __m256 sm = _mm256_add_ps(q, _mm256_castsi256_ps(_mm256_bsrli_epi128(_mm256_castps_si256(q), 4)));
    const __m256 u = _mm256_sub_ps(_mm256_set1_ps(1.0f), sm);
    const __m256i ui = _mm256_castps_si256(u);
    const __m256i e = _mm256_and_si256(_mm256_srli_epi32(ui, 23), _mm256_set1_epi32(0xFF));
    const __m256i idx = _mm256_and_si256(_mm256_srli_epi32(ui, 18), _mm256_set1_epi32(0x3F));
    const __m256i fr = edge_lut64(pl752_lut, idx);
    const __m256i rexp = _mm256_blendv_epi8(_mm256_sub_epi32(_mm256_set1_epi32(190), _mm256_srli_epi32(_mm256_add_epi32(e, _mm256_set1_epi32(1)), 1)),
                                            _mm256_set1_epi32(0xFF), _mm256_cmpeq_epi32(e, _mm256_setzero_si256()));
    const __m256i est = _mm256_or_si256(_mm256_slli_epi32(rexp, 23), _mm256_and_si256(fr, _mm256_set1_epi32(0x7FFFFF)));
    const __m256i fe = _mm256_and_si256(_mm256_srli_epi32(est, 23), _mm256_set1_epi32(0xFF));
    const __m256i base = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(est, 10), _mm256_set1_epi32(0x1FFF)), _mm256_set1_epi32(0x2000));
    const __m256i prod = _mm256_mullo_epi32(_mm256_and_si256(est, _mm256_set1_epi32(0x3FF)), _mm256_and_si256(ui, _mm256_set1_epi32(0x7FFFF)));
    const __m256i m8 = _mm256_sub_epi32(_mm256_slli_epi32(base, 11), _mm256_srli_epi32(_mm256_add_epi32(prod, _mm256_set1_epi32(255)), 8));
    const __m256i baixo = _mm256_cmpgt_epi32(_mm256_set1_epi32(1 << 24), m8);
    const __m256i frac = _mm256_and_si256(_mm256_blendv_epi8(_mm256_srli_epi32(m8, 1), m8, baixo), _mm256_set1_epi32(0x7FFFFF));
    const __m256i e2 = _mm256_add_epi32(fe, baixo);
    __m256i fiv = _mm256_or_si256(_mm256_and_si256(est, _mm256_set1_epi32((int)0x80000000u)), _mm256_or_si256(_mm256_slli_epi32(e2, 23), frac));
    fiv = _mm256_andnot_si256(_mm256_or_si256(_mm256_cmpeq_epi32(fe, _mm256_setzero_si256()), _mm256_cmpeq_epi32(e2, _mm256_setzero_si256())), fiv);
    *pab = ab;
    *pc = _mm256_mul_ps(u, _mm256_castsi256_ps(fiv));
}
/* four vertices' 48 bits (lane i = vertex i) -> the fields of vector 1 (bits 38-47, 28-37) and vector 2 (14-23, 4-13) */
static inline __attribute__((always_inline)) void pl752v_campos(__m256i bv, __m256i* f1, __m256i* f2)
{
    const __m256i m = _mm256_set1_epi64x(0x3FF);
    *f1 = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi64(bv, 38), m), _mm256_slli_epi64(_mm256_and_si256(_mm256_srli_epi64(bv, 28), m), 32));
    *f2 = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi64(bv, 14), m), _mm256_slli_epi64(_mm256_and_si256(_mm256_srli_epi64(bv, 4), m), 32));
}
/* pl752_sel_rapido with c and ab in registers (host order, as the arrays held them) */
static inline __attribute__((always_inline)) void pl752v_sel(uint8_t* ls, uint32_t dst, __m128i c, __m128i ab, const pl752_sh* x)
{
    const __m128i be = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m128i cb = _mm_shuffle_epi8(c, be), abb = _mm_shuffle_epi8(ab, be);
    const __m128i v = _mm_or_si128(_mm_and_si128(_mm_or_si128(_mm_shuffle_epi8(cb, x->mc), _mm_shuffle_epi8(abb, x->mab)), x->e), x->o);
    _mm_storeu_si128((__m128i*)&ls[dst & SPU_LS_MASK & ~15u], v);
}
/* the 48 bits of a vertex whose 6 field bytes end at p + 6 (big-endian): an 8-byte load ending there */
static inline uint64_t pl752v_bits(const uint8_t* p)
{
    uint64_t w;
    memcpy(&w, p - 2, 8);
    return __builtin_bswap64(w) & 0xFFFFFFFFFFFFull;
}
/* pl752_prepara for one selector s: its two entries (vertex A, vertex B of a pair), from the table at tb (aligned) */
static void pl752v_prep1(spu_context* ctx, uint32_t tb, uint32_t s, pl752_sh* t2)
{
    const u128 e = spu_ls_read128(ctx, tb + 16u * s);
    for (uint32_t b = 0; b < 2u; b++) {
        uint32_t ctl[4];
        for (int i = 0; i < 3; i++) ctl[i] = (e._u32[i] & 0x7FFFFFFFu) + (b ? 0x08080808u : 0u);
        ctl[3] = 0x0C0D0E0Fu;
        uint8_t mc[16], mab[16], an[16], ou[16];
        for (uint32_t j = 0; j < 16u; j++) {
            const uint32_t c = pl752_be8(ctl, j);
            mc[j] = mab[j] = 0x80; an[j] = 0; ou[j] = 0;
            if (c & 0x80u) ou[j] = (c & 0xC0u) == 0x80u ? 0x00 : (c & 0xE0u) == 0xC0u ? 0xFF : 0x80;
            else if ((c & 0x1Fu) >= 16u) { mab[j] = (uint8_t)((c & 0x1Fu) - 16u); an[j] = 0xFF; }
            else {
                const uint32_t k = c & 0x0Fu;
                if (k >= 12u) ou[j] = pl752_be8(e._u32, k);
                else if (!(k & 3u)) { mc[j] = (uint8_t)k; an[j] = 0x7F; ou[j] = (uint8_t)((e._u32[k >> 2] >> 24) & 0x80u); }
                else { mc[j] = (uint8_t)k; an[j] = 0xFF; }
            }
        }
        pl752_sh* x = &t2[b];
        x->mc = _mm_loadu_si128((const __m128i*)mc); x->mab = _mm_loadu_si128((const __m128i*)mab);
        x->e = _mm_loadu_si128((const __m128i*)an); x->o = _mm_loadu_si128((const __m128i*)ou);
    }
}
#include "vec3_once.h"      /* v00.99: GOWA_PL752_ONCE, the arithmetic once for both vectors */
/* Selectors 0-11 prepared, kept per SPU context while the table's first 192 bytes stay the same (plugin 0x752710
 * copies its own twelve patterns there on every call, so they are the same call after call: pl752_prepara's 512 byte
 * steps a call were ~25% of pl_00752710_inteiro in the v00.51 profile); 12-15 (the bytes past them: the caller's
 * frame) made in the call that uses them. The same idea as pl74e_rapido.h's cache, for this plugin's table. */
typedef struct {
    spu_context* volatile ctx;
    int valid;
    uint8_t key[192];
    pl752_sh sh[24];
    v3o_tab once;
} pl752v_cache;
static __attribute__((aligned(64))) pl752v_cache s_pl752v_cache[64];
static pl752v_cache* pl752v_cache_of(spu_context* ctx)
{
    for (int i = 0; i < 64; i++) {
        spu_context* c = __atomic_load_n(&s_pl752v_cache[i].ctx, __ATOMIC_ACQUIRE);
        if (c == ctx) return &s_pl752v_cache[i];
        if (!c) {
            spu_context* z = NULL;
            if (__atomic_compare_exchange_n(&s_pl752v_cache[i].ctx, &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == ctx)
                return &s_pl752v_cache[i];
        }
    }
    return NULL;
}
/* pl752_pares's batches when the selection can be precomputed (its "rapido": no output stream within the table's
 * 256 bytes at tb, aligned): the same writes in the same order. 0 = no cache slot (pl752_pares goes on as before). */
static __attribute__((noinline)) int pl752v_pares(spu_context* ctx, uint32_t inp, uint32_t b0, uint32_t b1, uint32_t b2, uint32_t P,
                                                 uint32_t tb)
{
    uint8_t* ls = SPU_LS_BASE(ctx);
    pl752v_cache* cc = pl752v_cache_of(ctx);
    if (!cc) return 0;
    if (!cc->valid || memcmp(cc->key, ls + tb, 192)) {
        for (uint32_t s = 0; s < 12u; s++) pl752v_prep1(ctx, tb, s, &cc->sh[2u * s]);
        v3o_make(&cc->once, cc->sh);
        memcpy(cc->key, ls + tb, 192);
        cc->valid = 1;
    }
    pl752_sh hi[8];
    unsigned hi_made = 0;
#define PL752V_X(s, b) (__builtin_expect((s) < 12u, 1) ? &cc->sh[2u * (s) + (b)] : \
    ((hi_made >> ((s) - 12u) & 1u) ? 0 : (pl752v_prep1(ctx, tb, (s), &hi[2u * ((s) - 12u)]), hi_made |= 1u << ((s) - 12u)), \
     &hi[2u * ((s) - 12u) + (b)]))
    const uint32_t oo[3] = { b0, b1, b2 };
    const int once = v3o_start(&cc->once, inp, 18u, oo, 3u, 2u * P);
    for (uint32_t p0 = 0; p0 < P; p0 += 2u) {
        if (once == 1 && (p0 += v3o_752(ls + inp, ls + b0, ls + b1, ls + b2, 2u * p0, 2u * P, &cc->once) / 2u) >= P) break;
        uint64_t bits[4];
        for (uint32_t i = 0; i < 4u; i++)
            bits[i] = pl752v_bits(&ls[(inp + 36u * p0 + 18u * i + 12u) & SPU_LS_MASK]);
        __m256i f1, f2;
        pl752v_campos(_mm256_setr_epi64x((long long)bits[0], (long long)bits[1], (long long)bits[2], (long long)bits[3]), &f1, &f2);
        __m256 ab1, c1, ab2, c2;
        pl752v_contas(f1, &ab1, &c1);
        pl752v_contas(f2, &ab2, &c2);
        for (uint32_t q = 0; q < 2u && p0 + q < P; q++) {
            const uint32_t p = p0 + q;
            const __m128i C1 = q ? _mm256_extracti128_si256(_mm256_castps_si256(c1), 1) : _mm256_castsi256_si128(_mm256_castps_si256(c1));
            const __m128i A1 = q ? _mm256_extracti128_si256(_mm256_castps_si256(ab1), 1) : _mm256_castsi256_si128(_mm256_castps_si256(ab1));
            const __m128i C2 = q ? _mm256_extracti128_si256(_mm256_castps_si256(c2), 1) : _mm256_castsi256_si128(_mm256_castps_si256(c2));
            const __m128i A2 = q ? _mm256_extracti128_si256(_mm256_castps_si256(ab2), 1) : _mm256_castsi256_si128(_mm256_castps_si256(ab2));
            const uint64_t bA = bits[2u * q], bB = bits[2u * q + 1u];
            pl752_pos(ls, b0 + 32u * p, &ls[inp + 36u * p]);
            pl752_pos(ls, b0 + 32u * p + 16u, &ls[inp + 36u * p + 18u]);
            const uint32_t s0 = (uint32_t)(bA >> 24) & 0xFu, s1 = (uint32_t)(bB >> 24) & 0xFu, s2 = (uint32_t)bA & 0xFu, s3 = (uint32_t)bB & 0xFu;
            pl752v_sel(ls, b1 + 32u * p, C1, A1, PL752V_X(s0, 0u));
            pl752v_sel(ls, b1 + 32u * p + 16u, C1, A1, PL752V_X(s1, 1u));
            pl752v_sel(ls, b2 + 32u * p, C2, A2, PL752V_X(s2, 0u));
            pl752v_sel(ls, b2 + 32u * p + 16u, C2, A2, PL752V_X(s3, 1u));
        }
    }
#undef PL752V_X
    if (__builtin_expect(once == 2, 0)) v3o_compare(v3o_752, ls, inp, oo, 3u, 2u * P, &cc->once);
    return 1;
}
#else
#define EDGE3_PL752 0
#endif
#endif
