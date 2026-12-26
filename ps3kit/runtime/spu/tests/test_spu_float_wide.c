/* spu_helpers.h, SPU_XF_WIDE: fa, fs, fm, fma, fms, fnms in the SPU's float mode against the scalar references, bit for bit:
 * every pair and triple of 40 corner values, then random words, exponents near each other, near the ends of the range and near
 * cancellation. Build as the title does (its float defines, AVX2, FMA3):
 *   clang -std=gnu17 -O2 -march=x86-64-v3 -ffp-contract=off -frounding-math -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK
 *         -DSPU_HELPERS2 -I.. -I../../../include test_spu_float_wide.c -lm && ./a.out [millions of random quadwords] [seed] */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"
static uint64_t s_x = 88172645463325252ull;
static uint32_t rnd(void) { s_x ^= s_x << 13; s_x ^= s_x >> 7; s_x ^= s_x << 17; return (uint32_t)(s_x >> 20); }
static long bad, n;
static void one(u128 a, u128 b, u128 c)
{
    static const char* nm[] = { "fa", "fs", "fm", "fma", "fms", "fnms", "wide fa", "wide fm", "wide fma" }; u128 r[9], w[9];
    r[0] = spu_fa(a, b); r[1] = spu_fs(a, b); r[2] = spu_fm(a, b); r[3] = spu_fma(a, b, c); r[4] = spu_fms(a, b, c); r[5] = spu_fnms(a, b, c);
#ifdef SPU__XW
    r[6] = spu__xs_st(spu__xw_fa(spu__xs_ld(a), spu__xs_ld(b))); r[7] = spu__xs_st(spu__xw_fm(spu__xs_ld(a), spu__xs_ld(b)));
    r[8] = spu__xs_st(spu__xw_fma(spu__xs_ld(a), spu__xs_ld(b), spu__xs_ld(c)));
#endif
    const unsigned was = _mm_getcsr(); _mm_setcsr(0x1F80);
    w[0] = spu_fa_ref(a, b); w[1] = spu_fs_ref(a, b); w[2] = spu_fm_ref(a, b); w[3] = spu_fma_ref(a, b, c); w[4] = spu_fms_ref(a, b, c); w[5] = spu_fnms_ref(a, b, c);
    _mm_setcsr(was); w[6] = w[0]; w[7] = w[2]; w[8] = w[3]; n++;
#ifdef SPU__XW
    const int ops = 9;
#else
    const int ops = 6;
#endif
    for (int o = 0; o < ops; o++) for (int k = 0; k < 4; k++) if (r[o]._u32[k] != w[o]._u32[k] && bad++ < 20)
        printf("%s %08X %08X %08X: %08X, not %08X\n", nm[o], a._u32[k], b._u32[k], c._u32[k], r[o]._u32[k], w[o]._u32[k]);
}
static uint32_t val(int how, uint32_t near)
{
    const uint32_t x = rnd() << 16 ^ rnd();
    switch (how) {
    case 0: return x;
    case 1: return (x & 0x807FFFFF) | (0x70 + rnd() % 0x20) << 23;
    case 2: return (x & 0x807FFFFF) | (0xF8 + rnd() % 8) << 23;
    case 3: return (x & 0x807FFFFF) | (rnd() % 4) << 23;
    case 4: return near ^ 0x80000000u ^ (rnd() % 16);
    case 5: return near + (rnd() % 5 << 23);
    case 6: return x & 0x80000000u;
    default: return (x & 0x80000000u) | 0x7FFFFFFF >> rnd() % 3;
    }
}
int main(int argc, char** argv)
{
    static const uint32_t e[20] = { 0, 1, 0x007FFFFF, 0x00800000, 0x00800001, 0x00FFFFFF, 0x01000000, 0x1F800000, 0x33FFFFFF, 0x34000000, 0x3F000000, 0x3F7FFFFF,
                                    0x3F800000, 0x3F800001, 0x5F7FFFFF, 0x7F000000, 0x7F7FFFFF, 0x7F800000, 0x7FC00000, 0x7FFFFFFF };
    const long m = argc > 1 ? atol(argv[1]) : 5; if (argc > 2) s_x ^= strtoull(argv[2], 0, 0) * 0x9E3779B97F4A7C15ull;
    _mm_setcsr(0x1F80 | SPU_MXCSR_SPU_BITS);
#define E(i) (e[(i) % 20] | ((i) / 20 % 2 ? 0x80000000u : 0))
    for (int i = 0; i < 40; i++) for (int j = 0; j < 40; j++) for (int k = 0; k < 40; k += 4) {
        u128 a, b, c; for (int l = 0; l < 4; l++) a._u32[l] = E(i), b._u32[l] = E(j), c._u32[l] = E(k + l); one(a, b, c); }
    for (long q = 0; q < m * 1000000; q++) {
        u128 a, b, c; const uint32_t h = rnd(); for (int l = 0; l < 4; l++) { a._u32[l] = val(h & 7 & ~4, 0); b._u32[l] = val(h >> 3 & 7, a._u32[l]); c._u32[l] = val(h >> 6 & 7, a._u32[l]); }
        if (h & 512) { const u128 p = spu_fm(a, b); for (int l = 0; l < 4; l++) c._u32[l] = p._u32[l] ^ 0x80000000u ^ rnd() % 4; }
        one(a, b, c);
    }
    printf("%ld quadwords, each operation: %ld lanes differ\n", n, bad); return bad != 0;
}
