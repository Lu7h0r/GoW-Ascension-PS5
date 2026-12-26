/* v01.05: the EDGE job's index decompression (0xDCB0: 0xDCC0 with its return 0xB600) as one function.
 *
 * Every drawn job unpacks its mesh segment's triangle list here. Its five loops had natives, each called from lifted code that
 * keeps every register in the context: 12,000 to 13,000 time-stamp cycles a job on the PS5, a third of a depth or shadow job.
 * Here the same work is done on plain variables from the stream's header to the list's end.
 *
 * The stream at r4 (16-byte aligned; T = the triangles, the halfword at [r3 + 0x190] / 3):
 *   +0 n, the packed values; +2 bias; +4 m, the bytes of the mask; byte 6 w, the bits of a value; +8 the mask, one bit an index;
 *   then the triangles' controls, two bits each, and the values. All in the SPU's byte order, the first in the highest bits.
 * 1. The values, w bits each, in blocks of 32, to halfwords at D (the next 16-byte boundary after the controls); each is the one
 *    eight before it plus itself less the bias.
 * 2. The indices, 16 a halfword of mask, at F = r4 + 6 T rounded up to 16: a set bit takes the next value from D, a clear one
 *    the next number that no clear bit had yet.
 * 3. The controls, copied behind them, to E.
 * 4. The triangles, eight a time, from r4 on: 0 (a, c, new), 1 (c, b, new), 2 (b, a, new) of the triangle before (a, b, c), 3 three
 *    new ones.
 * The list's end, rounded up to 16, goes to the word at [r3 + 0x50] + 8.
 *
 * Everything the lifted code leaves in the local store is written, what lies between the parts too, and where they may overlap
 * (all is done in place) reads and writes come in its order. What it
 * does not do goes to the lifted code: w = 16 (whose results there are not the plain field) or more, no indices, a stream
 * that is not aligned, one that is larger than any segment (a wrong header). The registers it leaves are dead (edge_rgn.h).
 *
 * Off: GOWA_EDGE_IDX=0, or live with the lab's "sw idx 0". Test: tests/run_edge_rgn.sh states | fuzz <seed> <rounds> E4D0. */
#ifndef GOWA_EDGE_IDX_H
#define GOWA_EDGE_IDX_H
#include <immintrin.h>
#include <stdint.h>
#include <string.h>
#include "edge3_switch.h"
EDGE3_SWITCH(edge_idx_on, g_edge_idx, "GOWA_EDGE_IDX", 1)

#if defined(__AVX2__) && defined(__POPCNT__)
#define EDGE_IDX 1
static struct {
    uint8_t tri[256][2][16];   /* four controls: where each byte of the four triangles is, 0-5 the triangle before, 6 and on the new indices; + 0x70:
                                  a place from 16 on has the top bit, for a shuffle of the first 16, and with that bit turned one of the rest */
    uint8_t mask[256][16];     /* eight bits of the mask: a set bit's two bytes in the values, a clear one's in the counters, with the top bit */
    uint8_t cut[16][2][16];    /* eight fields of w bits in 16 bytes: the two bytes a field begins in, and the one after them (in the high byte) */
    uint16_t mul[16][8];       /* what brings each to the top of its halfword */
    uint16_t step[9][8];       /* 8 - the set bits, in every halfword */
    uint8_t used[256];         /* four controls: the bytes of new indices they take */
} s_ix __attribute__((aligned(64)));
static __attribute__((constructor)) void edge_idx_tables(void)
{
    for (uint32_t k = 0; k < 256u; k++) {
        uint8_t t[24], prev[6] = { 0, 1, 2, 3, 4, 5 }; uint32_t q = 6;
        for (int i = 0; i < 4; i++) {
            static const uint8_t from[3][2] = { { 0, 4 }, { 4, 2 }, { 2, 0 } };
            const uint32_t c = k >> (6 - 2 * i) & 3u; uint8_t* o = t + 6 * i;
            if (c == 3u) for (int b = 0; b < 6; b++) o[b] = (uint8_t)q++;
            else for (int b = 0; b < 2; b++) { o[b] = prev[from[c][0] + b]; o[2 + b] = prev[from[c][1] + b]; o[4 + b] = (uint8_t)q++; }
            memcpy(prev, o, 6);
        }
        s_ix.used[k] = (uint8_t)(q - 6u);
        for (int b = 0; b < 16; b++) { s_ix.tri[k][0][b] = (uint8_t)(t[b] + 0x70u); s_ix.tri[k][1][b] = (uint8_t)(t[8 + b] + 0x70u); }
        uint32_t set = 0, clear = 0;
        for (int b = 0; b < 8; b++) {
            uint8_t* o = &s_ix.mask[k][2 * b];
            if (k >> (7 - b) & 1u) { o[0] = (uint8_t)(2u * set); o[1] = (uint8_t)(2u * set + 1u); set++; }
            else { o[0] = (uint8_t)(0x80u | (2u * clear + 1u)); o[1] = (uint8_t)(0x80u | 2u * clear); clear++; }   /* the counters are the host's halfwords */
        }
    }
    for (uint32_t w = 0; w < 16u; w++) for (uint32_t l = 0; l < 8u; l++) {
        const uint32_t bit = l * w, o = bit >> 3;
        s_ix.cut[w][0][2u * l] = (uint8_t)(o + 1u); s_ix.cut[w][0][2u * l + 1u] = (uint8_t)o;
        s_ix.cut[w][1][2u * l] = 0x80u; s_ix.cut[w][1][2u * l + 1u] = (uint8_t)(o + 2u);   /* (o + 2 <= 15) */
        s_ix.mul[w][l] = (uint16_t)(1u << (bit & 7u));
    }
    for (uint32_t k = 0; k < 9u; k++) for (int l = 0; l < 8; l++) s_ix.step[k][l] = (uint16_t)(8u - k);
}
static inline uint32_t ix_be16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }

/* 1: done; 0: nothing was changed */
static __attribute__((noinline)) int edge_idx_run(uint8_t* ls, uint32_t r3, uint32_t at)
{
    const uint32_t r4 = at & 0x3FFFFu;
    if ((r4 & 15u) || r4 >= 0x3C000u) return 0;
    uint8_t* const s = ls + r4;
    const uint32_t tri = (ix_be16(ls + ((r3 + 0x190u) & 0x3FFF0u)) * 0xAAABu) & 0xFFFFu;
    const uint32_t n = ix_be16(s), m = ix_be16(s + 4), w = s[6];
    if (tri - 1u >= 4096u || n > 4096u || m - 1u >= 1536u || w > 15u || (n == 0u && w)) return 0;
    const uint32_t ctl = (2u * tri + 7u) >> 3, src = 8u + m + ctl, d = (src + 15u) & ~15u, n32 = (n + 31u) >> 5;
    const uint32_t f = (6u * tri + 15u) & ~15u, b16 = (m + 1u) >> 1, e = f + 32u * b16, k16 = (ctl + 15u) >> 4, b8 = (tri + 7u) >> 3;
    if (r4 + d + 64u * n32 + 64u > 0x40000u || r4 + e + 16u * k16 + 64u > 0x40000u || f < 8u + m + 2u || e < 8u + m + 16u * k16) return 0;
    uint8_t* const D = s + d; uint8_t* const F = s + f; uint8_t* const E = s + e;

    /* 1. the values */
    const __m128i swap = _mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
    if (w) {
        uint8_t in[60u * 128u + 64u] __attribute__((aligned(32)));   /* 4,096 values of 15 bits; the values are written over the stream */
        for (uint32_t i = 0, len = 4u * w * n32 + 16u; i < len; i += 32u) _mm256_store_si256((__m256i*)(in + i), _mm256_loadu_si256((const __m256i*)(s + src + i)));
        const __m256i two = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)s_ix.cut[w][0])), third = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)s_ix.cut[w][1]));
        const __m256i mul = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)s_ix.mul[w])), bias = _mm256_set1_epi16((short)ix_be16(s + 2)), sw = _mm256_broadcastsi128_si256(swap);
        const __m128i down = _mm_cvtsi32_si128((int)(16u - w)); __m256i acc = _mm256_setzero_si256();
        const uint8_t* q = in;
        for (uint32_t i = 0; i < 64u * n32; i += 32u, q += 2u * w) {
            const __m256i raw = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)q)), _mm_loadu_si128((const __m128i*)(q + w)), 1);
            const __m256i top = _mm256_or_si256(_mm256_mullo_epi16(_mm256_shuffle_epi8(raw, two), mul), _mm256_mulhi_epu16(_mm256_shuffle_epi8(raw, third), mul));
            __m256i x = _mm256_sub_epi16(_mm256_srl_epi16(top, down), bias);   /* eight and eight; the second are eight after the first */
            x = _mm256_add_epi16(acc, _mm256_add_epi16(x, _mm256_permute2x128_si256(x, x, 0x08)));
            acc = _mm256_permute2x128_si256(x, x, 0x11);
            _mm256_storeu_si256((__m256i*)(D + i), _mm256_shuffle_epi8(x, sw));
        }
    } else if (n) {
        const uint32_t z = 16u * ((n + 7u) >> 3);   /* no bits: zeros, and behind them, to the end of the block of 32, what is there */
        const __m128i bias = _mm_set1_epi16((short)ix_be16(s + 2)); __m128i acc = _mm_setzero_si128();
        for (uint32_t i = 0; i < 64u * n32; i += 16u) {
            const __m128i x = i < z ? _mm_setzero_si128() : _mm_shuffle_epi8(_mm_load_si128((const __m128i*)(D + i)), swap);
            acc = _mm_add_epi16(acc, _mm_sub_epi16(x, bias));
            _mm_store_si128((__m128i*)(D + i), _mm_shuffle_epi8(acc, swap));
        }
    }

    /* 2. the indices (of a halfword of mask the values are read before its indices are written: a stream's F may come before the end of its D) */
    const uint8_t* v = D; __m128i cnt = _mm_setr_epi16(0, 1, 2, 3, 4, 5, 6, 7); const __m128i other = _mm_set1_epi8((char)0x80);
    const uint8_t* mk = s + 8; uint8_t* o = F;
    { uint16_t h; memcpy(&h, D, 2); _mm256_storeu_si256((__m256i*)F, _mm256_set1_epi16((short)h)); }   /* the loop's first pass, before it has a block:
                                                    it is there to read when a small stream's D is where its F is (a quad's last, unused triangles) */
    for (uint32_t i = 0; i < b16; i++, mk += 2, o += 32) {
        __m128i r[2];
#define IX_EIGHT(k) do { const uint32_t b_ = mk[k], c_ = (uint32_t)__builtin_popcount(b_); const __m128i t_ = _mm_load_si128((const __m128i*)s_ix.mask[b_]); \
        r[k] = _mm_or_si128(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)v), t_), _mm_shuffle_epi8(cnt, _mm_xor_si128(t_, other))); \
        v += 2u * c_; cnt = _mm_add_epi16(cnt, _mm_load_si128((const __m128i*)s_ix.step[c_])); } while (0)
        IX_EIGHT(0); IX_EIGHT(1);
#undef IX_EIGHT
        _mm_store_si128((__m128i*)o, r[0]); _mm_store_si128((__m128i*)(o + 16), r[1]);
    }

    /* 3. the controls */
    for (uint32_t i = 0; i < k16; i++) _mm_store_si128((__m128i*)(E + 16u * i), _mm_loadu_si128((const __m128i*)(s + 8u + m + 16u * i)));

    /* 4. the triangles, four a control byte (the last of the four before is at the top of P) */
    const uint8_t* q = F; const uint8_t* c = E; __m128i P = _mm_setzero_si128(); o = s;
    for (uint32_t i = 0; i < 2u * b8; i++, o += 24) {
        const uint32_t k = *c++; const __m128i ta = _mm_load_si128((const __m128i*)s_ix.tri[k][0]), tb = _mm_load_si128((const __m128i*)s_ix.tri[k][1]);
        const __m128i x = _mm_alignr_epi8(_mm_loadu_si128((const __m128i*)q), P, 10), y = _mm_loadu_si128((const __m128i*)(q + 10));
        const __m128i a = _mm_or_si128(_mm_shuffle_epi8(x, ta), _mm_shuffle_epi8(y, _mm_xor_si128(ta, other)));
        P = _mm_or_si128(_mm_shuffle_epi8(x, tb), _mm_shuffle_epi8(y, _mm_xor_si128(tb, other)));
        q += s_ix.used[k];
        _mm_storeu_si128((__m128i*)o, a); _mm_storeu_si128((__m128i*)(o + 8), P);
    }
    const uint32_t end = __builtin_bswap32((at + 48u * b8 + 15u) & ~15u);
    memcpy(ls + ((r3 + 0x50u) & 0x3FFF0u) + 8, &end, 4);
    return 1;
}
#endif
#endif
