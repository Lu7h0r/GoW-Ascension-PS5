/* The checking build of src/recomp-ipra (tools/ipra_patch.py): with -DPPU_IPRA_POISON=1 whatever the new text no longer keeps is
 * filled with values nothing can mistake for its own. Empty in the normal build.
 *   PI_IN    at a function's entry: ctx slots its caller did not promise
 *   PI_OUT   before a return or a jump: ctx slots nobody is promised any more
 *   PI_SLOT  where the lifted text saved a register, LR, the back chain or the TOC on the guest stack
 * Poison: 0xBAD0BAD0FDADrr00 in a GPR (rr: its number; as an address it faults), -1.5e300 in an FPR, 0xFDADrr00 words in a VR,
 * 0xBAD0BAD0FDAD7700 in a stack slot. Slots that callers still count on are never touched. */
#pragma once
#if defined(PPU_IPRA_POISON) && PPU_IPRA_POISON
#include <immintrin.h>
#include <string.h>
static const uint64_t pi_nib[16][4] __attribute__((aligned(32))) = {
#define PI_N(a) {(a) & 1 ? ~0ull : 0, (a) & 2 ? ~0ull : 0, (a) & 4 ? ~0ull : 0, (a) & 8 ? ~0ull : 0}
    PI_N(0), PI_N(1), PI_N(2), PI_N(3), PI_N(4), PI_N(5), PI_N(6), PI_N(7), PI_N(8), PI_N(9), PI_N(10), PI_N(11), PI_N(12), PI_N(13), PI_N(14), PI_N(15)};
#undef PI_N
static __attribute__((noinline, target("avx2"))) void pi_fill(ppu_context* c, uint32_t g, uint32_t f, uint32_t v, uint32_t s)
{
    const __m256i step = _mm256_set1_epi64x(0x400), fp = _mm256_castpd_si256(_mm256_set1_pd(-1.5e300));
    __m256i p = _mm256_set_epi64x(0xBAD0BAD0FDAD0300ll, 0xBAD0BAD0FDAD0200ll, 0xBAD0BAD0FDAD0100ll, 0xBAD0BAD0FDAD0000ll);
    for (int i = 0; i < 32; i += 4, p = _mm256_add_epi64(p, step)) {
        __m256i* d = (__m256i*)&c->gpr[i]; const uint32_t m = g >> i & 15, n = f >> i & 15;
        if (m) _mm256_storeu_si256(d, _mm256_blendv_epi8(_mm256_loadu_si256(d), p, _mm256_load_si256((const __m256i*)pi_nib[m])));
        d = (__m256i*)&c->fpr[i];
        if (n) _mm256_storeu_si256(d, _mm256_blendv_epi8(_mm256_loadu_si256(d), fp, _mm256_load_si256((const __m256i*)pi_nib[n])));
    }
    for (; v; v &= v - 1) { const int i = __builtin_ctz(v); _mm_storeu_si128((__m128i*)&c->vr[i], _mm_set1_epi32((int)0x0000ADFD | i << 16)); }
    if (s & 1) c->ctr = 0xBAD0BAD0FDADC000ull;
    if (s & 2) c->lr = 0xBAD0BAD0FDADD000ull;
}
static inline void pi_slot(uint64_t ea, int n)
{
    const uint64_t v = __builtin_bswap64(0xBAD0BAD0FDAD7700ull);
    for (int i = 0; i < n; i += 8) memcpy(vm_base + (uint32_t)(ea + i), &v, 8);
}
#define PI_IN(g, f, v, s) pi_fill(ctx, g, f, v, s)
#define PI_OUT(g, f, v, s) pi_fill(ctx, g, f, v, s)
#define PI_SLOT(ea, n) pi_slot(ea, n)
#else
#define PI_IN(g, f, v, s) ((void)0)
#define PI_OUT(g, f, v, s) ((void)0)
#define PI_SLOT(ea, n) ((void)0)
#endif
