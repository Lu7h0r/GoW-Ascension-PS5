/* edge3 (v00.89, ours): EDGE plugin 0x757930's loop (pl_00757930.h, pl757_escreve) with its batches in registers,
 * as edge3_pl752.h does for its two-vector cousin 0x752710.
 *
 * pl757_escreve was the hottest single function in a heavy scene of the v00.88 play (5.1% of all samples, 1778
 * draws a frame, SPU-bound): per batch of two pairs it cut the fields into arrays a bit field at a time, loaded them
 * back into vectors (pl752_contas: eight scalar inserts), stored the results to arrays, and then made each output
 * vector with pl752_sel: the SPU's selb and shufb emulated one vertex at a time, its four mask constants built in a
 * loop on every call. Here a vertex's 24 bits are one 64-bit lane, both fields are cut out with two shifts and masks,
 * pl752_contas's statements run on the registers (pl752v_contas: the same results bit for bit) and the selection is
 * pl752_sel_rapido's pshufb form with the table's sixteen entries prepared once and kept per SPU context while the
 * table stays the same (the plugin's preparation copies the same twelve patterns to the stack on every call).
 * The writes are the same and in the same order. Used only when no output stream comes within the table's 256 bytes
 * (the selection could change under it); otherwise pl757_escreve goes on as before.
 * GOWA_PL757_VEC=0 (edge3_switch.h): the old path. tests/test_edge3_pl757.c: both paths on the same states. */
#ifndef GOWA_EDGE3_PL757_H
#define GOWA_EDGE3_PL757_H
#include "edge3_switch.h"
#include "edge3_pl752.h"

#if EDGE3_PL752
#define EDGE3_PL757 1
/* four vertices' 24 bits (lane i = vertex i) -> lane 2i = bits 14-23, lane 2i + 1 = bits 4-13 (the arrays' order) */
static inline __attribute__((always_inline)) __m256i pl757v_campos(__m256i bv)
{
    const __m256i m = _mm256_set1_epi64x(0x3FF);
    return _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi64(bv, 14), m), _mm256_slli_epi64(_mm256_and_si256(_mm256_srli_epi64(bv, 4), m), 32));
}
/* a vertex's 24 bits: bytes 12-14 of the 15-byte vertex at v (big-endian), a 4-byte load ending there */
static inline uint32_t pl757v_bits(const uint8_t* v)
{
    uint32_t w;
    memcpy(&w, v + 11, 4);
    return __builtin_bswap32(w) & 0xFFFFFFu;
}
typedef struct {
    spu_context* volatile ctx;
    int valid;
    uint8_t key[192];
    pl752_sh sh[24];
} pl757v_cache;
static __attribute__((aligned(64))) pl757v_cache s_pl757v_cache[64];
static pl757v_cache* pl757v_cache_of(spu_context* ctx)
{
    for (int i = 0; i < 64; i++) {
        spu_context* c = __atomic_load_n(&s_pl757v_cache[i].ctx, __ATOMIC_ACQUIRE);
        if (c == ctx) return &s_pl757v_cache[i];
        if (!c) {
            spu_context* z = NULL;
            if (__atomic_compare_exchange_n(&s_pl757v_cache[i].ctx, &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == ctx)
                return &s_pl757v_cache[i];
        }
    }
    return NULL;
}
/* pl757_escreve's batches after its first write (the zeros past the vector stream): positions at po, vectors at vo,
 * P pairs from the 15-byte vertices at inp, the selection table at tab. 0 = not taken (an output stream near the
 * table, or no cache slot): pl757_escreve goes on as before. */
static __attribute__((noinline)) int pl757v_pares(spu_context* ctx, uint32_t inp, uint32_t po, uint32_t vo, uint32_t P, uint32_t tab)
{
    uint8_t* ls = SPU_LS_BASE(ctx);
    const uint32_t tb = tab & SPU_LS_MASK & ~15u, no = 32u * P + 32u;
#define PL757V_ENC(a) (((a) & SPU_LS_MASK) < tb + 256u && tb < ((a) & SPU_LS_MASK) + no)
    if (PL757V_ENC(po) || PL757V_ENC(vo) || tb + 256u > SPU_LS_SIZE) return 0;
#undef PL757V_ENC
    pl757v_cache* cc = pl757v_cache_of(ctx);
    if (!cc) return 0;
    if (!cc->valid || memcmp(cc->key, ls + tb, 192)) {
        for (uint32_t s = 0; s < 12u; s++) pl752v_prep1(ctx, tb, s, &cc->sh[2u * s]);
        memcpy(cc->key, ls + tb, 192);
        cc->valid = 1;
    }
    pl752_sh hi[8];
    unsigned hi_made = 0;
#define PL757V_X(s, b) (__builtin_expect((s) < 12u, 1) ? &cc->sh[2u * (s) + (b)] : \
    ((hi_made >> ((s) - 12u) & 1u) ? 0 : (pl752v_prep1(ctx, tb, (s), &hi[2u * ((s) - 12u)]), hi_made |= 1u << ((s) - 12u)), \
     &hi[2u * ((s) - 12u) + (b)]))
    for (uint32_t p0 = 0; p0 < P; p0 += 2u) {
        uint32_t bits[4];
        for (uint32_t i = 0; i < 4u; i++) bits[i] = pl757v_bits(&ls[(inp + 30u * p0 + 15u * i) & SPU_LS_MASK]);
        __m256 ab, c;
        pl752v_contas(pl757v_campos(_mm256_setr_epi64x(bits[0], bits[1], bits[2], bits[3])), &ab, &c);
        for (uint32_t q = 0; q < 2u && p0 + q < P; q++) {
            const uint32_t p = p0 + q;
            const __m128i C = q ? _mm256_extracti128_si256(_mm256_castps_si256(c), 1) : _mm256_castsi256_si128(_mm256_castps_si256(c));
            const __m128i A = q ? _mm256_extracti128_si256(_mm256_castps_si256(ab), 1) : _mm256_castsi256_si128(_mm256_castps_si256(ab));
            const uint32_t sA = bits[2u * q] & 0xFu, sB = bits[2u * q + 1u] & 0xFu;
            pl752_pos(ls, po + 32u * p, &ls[inp + 30u * p]);
            pl752_pos(ls, po + 32u * p + 16u, &ls[inp + 30u * p + 15u]);
            pl752v_sel(ls, vo + 32u * p, C, A, PL757V_X(sA, 0u));
            pl752v_sel(ls, vo + 32u * p + 16u, C, A, PL757V_X(sB, 1u));
        }
    }
#undef PL757V_X
    return 1;
}
#else
#define EDGE3_PL757 0
#endif
#endif
