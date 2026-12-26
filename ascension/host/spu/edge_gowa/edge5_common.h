/* edge5: what the natives of plugins 0x74E6F0 and 0x7541C0 (edge5_pl74e6.h, edge5_pl7541.h) share: the SPU
 * operations their loops use, two quadwords at a time (one 128-bit half of a ymm each), each giving the bits the
 * runtime's helper (spu_helpers.h) gives in the lifted code of a plugin (SPU_XFLOAT_RESULT_CHECK, SPU_HELPERS2, FMA3,
 * the SPU float mode: MXCSR round to zero, FTZ, DAZ) for the operands the natives let through:
 *   - registers in the lift's layout (spu_xls_read's: each SPU word a host word, word 0 in the low lane);
 *   - fa / fs / fm / fma: the one SSE/FMA instruction and + 0.0 (spu__xs_pos0f: the SPU has no -0); the helper's
 *     exact path is taken only for a result at or above 2^128 (or exactly FLT_MAX), which the natives' range checks
 *     rule out;
 *   - csflt with scale 0: cvtdq2ps (exact scale 1.0, never out of range);
 *   - cuflt: the word as an unsigned number truncated to 24 bits, times 2^-s (the helper's cvtdq2ps for words below
 *     2^31, its double path above: the same truncation);
 *   - frsqest / fi: the helpers' table and integer steps, eight lanes at a time;
 *   - shufb: from a control known for the whole call, three byte shuffles prepared once (e5_shuf); from a control
 *     made per vertex, the helper's own form (every special byte, no branch).
 * Needs AVX2 + FMA (the PS5 build: clang's PS5 target is Zen 2). */
#ifndef GOWA_EDGE5_COMMON_H
#define GOWA_EDGE5_COMMON_H
#include <immintrin.h>
#include <stdint.h>
#include <string.h>
#include "edge3_switch.h"
#include "edge_lut.h"

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_ASSUME_SPU_FP)
#define EDGE5_OK 1
#else
#define EDGE5_OK 0
#endif

/* GOWA_PL74E6_NAT: plugin 0x74E6F0's loop 0x204C0 (edge5_pl74e6.h); GOWA_PL7541_NAT: plugin 0x7541C0's loop 0x20338
 * (edge5_pl7541.h). "0" in env.txt turns one off (the lifted loop runs); the lab's "edge disable pl74E6F0/4C0" and
 * "edge disable pl7541C0/338" do the same live. */
EDGE3_SWITCH(edge5_74e6_on, g_edge5_74e6, "GOWA_PL74E6_NAT", 1)
EDGE3_SWITCH(edge5_7541_on, g_edge5_7541, "GOWA_PL7541_NAT", 1)

#if EDGE5_OK
#define E5_INL static inline __attribute__((always_inline))
#define E5_LSQ 0x3FFF0u   /* SPU_LS_MASK & ~15: the quadword a local-store access touches */

/* ---- the local store, in the lift's register layout ---- */
E5_INL __m128i e5_bswap(void) { return _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); }
E5_INL __m128i e5_ld(const uint8_t* ls, uint32_t a)
{
    return _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(const void*)(ls + (a & E5_LSQ))), e5_bswap());
}
E5_INL void e5_st(uint8_t* ls, uint32_t a, __m128i v)
{
    _mm_storeu_si128((__m128i*)(void*)(ls + (a & E5_LSQ)), _mm_shuffle_epi8(v, e5_bswap()));
}
E5_INL __m128i e5_g(const spu_context* ctx, int n) { return _mm_loadu_si128((const __m128i*)(const void*)&ctx->gpr[n]); }
E5_INL __m256i e5_2(__m128i lo, __m128i hi) { return _mm256_inserti128_si256(_mm256_castsi128_si256(lo), hi, 1); }
E5_INL __m256i e5_b(__m128i v) { return _mm256_broadcastsi128_si256(v); }
E5_INL int e5_eq(__m128i a, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    const __m128i x = _mm_xor_si128(a, _mm_setr_epi32((int)w0, (int)w1, (int)w2, (int)w3));
    return _mm_testz_si128(x, x);
}
E5_INL int e5_splat(__m128i a, uint32_t w) { return e5_eq(a, w, w, w, w); }

/* ---- integer ---- */
E5_INL __m256i e5_selb(__m256i a, __m256i b, __m256i m) { return _mm256_or_si256(_mm256_andnot_si256(m, a), _mm256_and_si256(b, m)); }

/* shufb by a control known for the call: per host byte, the index into a (0x80: not a), into b, and the constant
 * byte of the special selectors (0x80 / 0xC0 / 0xE0 classes) */
typedef struct { __m256i ia, ib, k; } e5_shuf;
E5_INL e5_shuf e5_shuf_make(__m128i c)
{
    const __m128i idx = _mm_xor_si128(_mm_and_si128(c, _mm_set1_epi8(0x0F)), _mm_set1_epi8(3));
    const __m128i sp = _mm_cmplt_epi8(c, _mm_setzero_si128());
    const __m128i isb = _mm_cmpeq_epi8(_mm_and_si128(c, _mm_set1_epi8(0x10)), _mm_set1_epi8(0x10));
    const __m128i none = _mm_set1_epi8((char)0x80);
    const __m128i ia = _mm_blendv_epi8(idx, none, _mm_or_si128(sp, isb));
    const __m128i ib = _mm_blendv_epi8(none, idx, _mm_andnot_si128(sp, isb));
    const __m128i mC0 = _mm_cmpeq_epi8(_mm_and_si128(c, _mm_set1_epi8((char)0xC0)), _mm_set1_epi8((char)0xC0));
    const __m128i mE0 = _mm_cmpeq_epi8(_mm_and_si128(c, _mm_set1_epi8((char)0xE0)), _mm_set1_epi8((char)0xE0));
    const __m128i k = _mm_and_si128(sp, _mm_blendv_epi8(mC0, none, mE0));
    e5_shuf s = { e5_b(ia), e5_b(ib), e5_b(k) };
    return s;
}
/* one quadword's form of it */
typedef struct { __m128i ia, ib, k; } e5_shuf1;
E5_INL e5_shuf1 e5_shuf_make1(__m128i c)
{
    const e5_shuf s = e5_shuf_make(c);
    e5_shuf1 r = { _mm256_castsi256_si128(s.ia), _mm256_castsi256_si128(s.ib), _mm256_castsi256_si128(s.k) };
    return r;
}
/* the same shuffle followed by a byte gather p of its result (host byte h <- result byte p[h]; 0x80: zero) */
E5_INL e5_shuf e5_shuf_then(e5_shuf s, __m128i p)
{
    const __m256i P = e5_b(p), hi = _mm256_and_si256(P, _mm256_set1_epi8((char)0x80));
    e5_shuf r = { _mm256_or_si256(_mm256_shuffle_epi8(s.ia, P), hi), _mm256_or_si256(_mm256_shuffle_epi8(s.ib, P), hi),
                  _mm256_shuffle_epi8(s.k, P) };
    return r;
}
E5_INL __m256i e5_shuf_ab(const e5_shuf* s, __m256i a, __m256i b)
{
    return _mm256_or_si256(_mm256_or_si256(_mm256_shuffle_epi8(a, s->ia), _mm256_shuffle_epi8(b, s->ib)), s->k);
}
/* the same shuffle for shufb(b, b, c): one index (a byte names a's or b's, the same bytes) */
E5_INL e5_shuf e5_shuf_bb(e5_shuf s)
{
    e5_shuf r = { _mm256_blendv_epi8(s.ia, s.ib, s.ia), _mm256_set1_epi8((char)0x80), s.k };   /* ia's 0x80: take ib */
    return r;
}
E5_INL __m256i e5_shuf_b(const e5_shuf* s, __m256i b) { return _mm256_or_si256(_mm256_shuffle_epi8(b, s->ia), s->k); }
/* shufb with a control made per vertex, one quadword */
E5_INL __m128i e5_shufb1(__m128i a, __m128i b, __m128i c)
{
    const __m128i idx = _mm_xor_si128(_mm_and_si128(c, _mm_set1_epi8(0x0F)), _mm_set1_epi8(3));
    const __m128i r = _mm_blendv_epi8(_mm_shuffle_epi8(a, idx), _mm_shuffle_epi8(b, idx), _mm_slli_epi16(c, 3));
    const __m128i mC0 = _mm_cmpeq_epi8(_mm_and_si128(c, _mm_set1_epi8((char)0xC0)), _mm_set1_epi8((char)0xC0));
    const __m128i mE0 = _mm_cmpeq_epi8(_mm_and_si128(c, _mm_set1_epi8((char)0xE0)), _mm_set1_epi8((char)0xE0));
    return _mm_blendv_epi8(r, _mm_blendv_epi8(mC0, _mm_set1_epi8((char)0x80), mE0), c);
}
E5_INL __m128i e5_selb1(__m128i a, __m128i b, __m128i m) { return _mm_or_si128(_mm_andnot_si128(m, a), _mm_and_si128(b, m)); }
E5_INL __m128i e5_lo(__m256i x) { return _mm256_castsi256_si128(x); }
E5_INL __m128i e5_hi(__m256i x) { return _mm256_extracti128_si256(x, 1); }
/* shufb with a control made per vertex: the helper's steps (spu_shufb), the special bytes always */
E5_INL __m256i e5_shufb(__m256i a, __m256i b, __m256i c)
{
    const __m256i idx = _mm256_xor_si256(_mm256_and_si256(c, _mm256_set1_epi8(0x0F)), _mm256_set1_epi8(3));
    const __m256i r = _mm256_blendv_epi8(_mm256_shuffle_epi8(a, idx), _mm256_shuffle_epi8(b, idx), _mm256_slli_epi16(c, 3));
    const __m256i mC0 = _mm256_cmpeq_epi8(_mm256_and_si256(c, _mm256_set1_epi8((char)0xC0)), _mm256_set1_epi8((char)0xC0));
    const __m256i mE0 = _mm256_cmpeq_epi8(_mm256_and_si256(c, _mm256_set1_epi8((char)0xE0)), _mm256_set1_epi8((char)0xE0));
    return _mm256_blendv_epi8(r, _mm256_blendv_epi8(mC0, _mm256_set1_epi8((char)0x80), mE0), c);
}

/* ---- the bit fields of a position: word i of rotqmbybi(rotqmbi(X, cb[i]), cB[i]) for each lane i, X the
 * quadword shufb(a, b, ctl) makes. With word 0 the most significant, that is a right shift of the 128-bit X by
 * T = b + 8 * B bits (b = -cb & 7, B = -(cb' >> 3) & 31; 16 bytes or more: 0), and word i of the result is the
 * 32 bits of X starting S = T + 32 * (3 - i) bits from the bottom: (word 3 - S/32) >> S%32 | (word 2 - S/32) <<
 * (32 - S%32). The two words are gathered from a and b by one composed shuffle each. ---- */
typedef struct { e5_shuf lo, hi; __m256i rs, ls; } e5_fields;
E5_INL e5_fields e5_fields_make(__m128i ctl, const uint32_t cb[4], const uint32_t cB[4])
{
    uint8_t plo[16], phi[16];
    uint32_t rs[4], lsh[4];
    for (int i = 0; i < 4; i++) {
        const uint32_t b = (0u - cb[i]) & 7u, B = (uint32_t)(0 - ((int32_t)cB[i] >> 3)) & 0x1Fu;
        const uint32_t S = b + 8u * B + 32u * (3u - (uint32_t)i);
        int wlo = -1, whi = -1;
        uint32_t r = 0;
        if (B < 16u && S < 128u) {
            wlo = 3 - (int)(S >> 5);
            whi = wlo - 1;
            r = S & 31u;
        }
        for (int j = 0; j < 4; j++) {
            plo[4 * i + j] = wlo >= 0 ? (uint8_t)(4 * wlo + j) : 0x80;
            phi[4 * i + j] = (whi >= 0 && r) ? (uint8_t)(4 * whi + j) : 0x80;
        }
        rs[i] = r;
        lsh[i] = 32u - r;
    }
    const e5_shuf s = e5_shuf_make(ctl);
    e5_fields f;
    f.lo = e5_shuf_then(s, _mm_loadu_si128((const __m128i*)(const void*)plo));
    f.hi = e5_shuf_then(s, _mm_loadu_si128((const __m128i*)(const void*)phi));
    f.rs = e5_b(_mm_loadu_si128((const __m128i*)(const void*)rs));
    f.ls = e5_b(_mm_loadu_si128((const __m128i*)(const void*)lsh));
    return f;
}
E5_INL __m256i e5_fields_get(const e5_fields* f, __m256i a, __m256i b)
{
    return _mm256_or_si256(_mm256_srlv_epi32(e5_shuf_ab(&f->lo, a, b), f->rs), _mm256_sllv_epi32(e5_shuf_ab(&f->hi, a, b), f->ls));
}

/* ---- float, in the SPU float mode ---- */
E5_INL __m256 e5_f(__m256i x) { return _mm256_castsi256_ps(x); }
E5_INL __m256i e5_i(__m256 x) { return _mm256_castps_si256(x); }
E5_INL __m256i e5_p0(__m256 r) { return e5_i(_mm256_add_ps(r, _mm256_setzero_ps())); }                 /* no -0 */
E5_INL __m256i e5_fa(__m256i a, __m256i b) { return e5_p0(_mm256_add_ps(e5_f(a), e5_f(b))); }
E5_INL __m256i e5_fs(__m256i a, __m256i b) { return e5_p0(_mm256_add_ps(e5_f(a), e5_f(_mm256_xor_si256(b, _mm256_set1_epi32((int)0x80000000u))))); }
E5_INL __m256i e5_fm(__m256i a, __m256i b) { return e5_p0(_mm256_mul_ps(e5_f(a), e5_f(b))); }
E5_INL __m256i e5_fma(__m256i a, __m256i b, __m256i c) { return e5_p0(_mm256_fmadd_ps(e5_f(a), e5_f(b), e5_f(c))); }
/* the same without the + 0.0, where the result cannot be -0: no negative operand that could make an exact zero
 * (x + y = 0 is +0 rounding toward zero), no product or sum that could flush to zero below 2^-126 */
E5_INL __m256i e5_fa_nz(__m256i a, __m256i b) { return e5_i(_mm256_add_ps(e5_f(a), e5_f(b))); }
E5_INL __m256i e5_fs_nz(__m256i a, __m256i b) { return e5_i(_mm256_add_ps(e5_f(a), e5_f(_mm256_xor_si256(b, _mm256_set1_epi32((int)0x80000000u))))); }
E5_INL __m256i e5_fm_nz(__m256i a, __m256i b) { return e5_i(_mm256_mul_ps(e5_f(a), e5_f(b))); }
/* (the colours: a cuflt'ed word, never negative, times 1/255 plus +0: +0 or at least 2^-24) */
E5_INL __m256i e5_fma_nz(__m256i a, __m256i b, __m256i c) { return e5_i(_mm256_fmadd_ps(e5_f(a), e5_f(b), e5_f(c))); }
E5_INL __m256i e5_csflt0(__m256i x) { return e5_i(_mm256_cvtepi32_ps(x)); }
/* the unsigned word truncated to a single: below 2^31 as signed; above, half of it (whose truncation to 24 bits
 * keeps the same bits) doubled */
E5_INL __m256i e5_cuflt(__m256i x, int e)
{
    const __m256i big = _mm256_srai_epi32(x, 31);
    const __m256 f = _mm256_cvtepi32_ps(_mm256_blendv_epi8(x, _mm256_srli_epi32(x, 1), big));
    const __m256 g = _mm256_blendv_ps(f, _mm256_add_ps(f, f), e5_f(big));
    return e5_i(_mm256_mul_ps(g, e5_f(_mm256_set1_epi32((e + 127) << 23))));
}
E5_INL __m256i e5_frsqest(__m256i u)
{
    const __m256i e = _mm256_and_si256(_mm256_srli_epi32(u, 23), _mm256_set1_epi32(0xFF));
    const __m256i idx = _mm256_and_si256(_mm256_srli_epi32(u, 18), _mm256_set1_epi32(0x3F));
    const __m256i rexp = _mm256_blendv_epi8(_mm256_sub_epi32(_mm256_set1_epi32(190), _mm256_srli_epi32(_mm256_add_epi32(e, _mm256_set1_epi32(1)), 1)),
                                            _mm256_set1_epi32(0xFF), _mm256_cmpeq_epi32(e, _mm256_setzero_si256()));
    return _mm256_or_si256(_mm256_slli_epi32(rexp, 23), _mm256_and_si256(edge_lut64(spu_frsqest_fraction_lut, idx), _mm256_set1_epi32(0x7FFFFF)));
}
E5_INL __m256i e5_fi(__m256i a, __m256i b)
{
    const __m256i y = _mm256_and_si256(a, _mm256_set1_epi32(0x7FFFF));
    const __m256i sign = _mm256_and_si256(b, _mm256_set1_epi32((int)0x80000000u));
    const __m256i ex = _mm256_and_si256(_mm256_srli_epi32(b, 23), _mm256_set1_epi32(0xFF));
    const __m256i A = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(b, 10), _mm256_set1_epi32(0x1FFF)), _mm256_set1_epi32(1 << 13));
    const __m256i Pm = _mm256_mullo_epi32(_mm256_and_si256(b, _mm256_set1_epi32(0x3FF)), y);
    const __m256i m1 = _mm256_sub_epi32(_mm256_slli_epi32(A, 18), _mm256_srli_epi32(_mm256_add_epi32(Pm, _mm256_set1_epi32(1)), 1));
    const __m256i low = _mm256_cmpgt_epi32(m1, _mm256_set1_epi32(-1));
    const __m256i frac = _mm256_and_si256(_mm256_blendv_epi8(_mm256_srli_epi32(m1, 8), _mm256_srli_epi32(m1, 7), low), _mm256_set1_epi32(0x7FFFFF));
    const __m256i ex2 = _mm256_add_epi32(ex, low);
    const __m256i zero = _mm256_or_si256(_mm256_cmpeq_epi32(ex, _mm256_setzero_si256()), _mm256_cmpeq_epi32(ex2, _mm256_setzero_si256()));
    return _mm256_andnot_si256(zero, _mm256_or_si256(_mm256_or_si256(sign, _mm256_slli_epi32(ex2, 23)), frac));
}

/* ---- the position decode both plugins share: t = (fields & mask) + bias; csflt(t >>a frac, 155) +
 * cuflt(t << (32 - frac), 123); the w word from the constant ---- */
typedef struct { __m256i mask, bias, sra, sll, w, wsel; } e5_pos;
/* from the fields word (the register the loop keeps them in) to the quadword stored */
E5_INL __m256i e5_pos_t(const e5_pos* p, __m256i fields)
{
    const __m256i t = _mm256_add_epi32(_mm256_and_si256(fields, p->mask), p->bias);
    /* an integer (cvtdq2ps of a word: never -0) plus a fraction in [0, 1): zero only as +0 + +0 */
    const __m256i v = e5_fa_nz(e5_csflt0(_mm256_srav_epi32(t, p->sra)), e5_cuflt(_mm256_sllv_epi32(t, p->sll), -32));
    return e5_selb(v, p->w, p->wsel);
}
/* the fields of shufb(b, b, ctl): the gathers with one index each */
E5_INL e5_fields e5_fields_bb(e5_fields f) { f.lo = e5_shuf_bb(f.lo); f.hi = e5_shuf_bb(f.hi); return f; }
E5_INL __m256i e5_fields_get_b(const e5_fields* f, __m256i b)
{
    return _mm256_or_si256(_mm256_srlv_epi32(e5_shuf_b(&f->lo, b), f->rs), _mm256_sllv_epi32(e5_shuf_b(&f->hi, b), f->ls));
}
E5_INL e5_pos e5_pos_make(__m128i mask, __m128i bias, __m128i nsra, __m128i sll, __m128i w, __m128i wsel)
{
    e5_pos p;
    p.mask = e5_b(mask); p.bias = e5_b(bias);
    p.sra = _mm256_and_si256(_mm256_sub_epi32(_mm256_setzero_si256(), e5_b(nsra)), _mm256_set1_epi32(63));   /* rotma: -count */
    p.sll = _mm256_and_si256(e5_b(sll), _mm256_set1_epi32(63));
    p.w = e5_b(w); p.wsel = e5_b(wsel);
    return p;
}
/* (a range of length n at a) and (one of length m at b) share a byte, in the local store's circle */
E5_INL int e5_meet(uint32_t a, uint32_t n, uint32_t b, uint32_t m)
{
    return ((b - a) & SPU_LS_MASK) < n || ((a - b) & SPU_LS_MASK) < m;
}
#endif
#endif
